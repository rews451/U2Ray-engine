// ============================================================================
// Main.cpp — Stalker360_Native Thin Engine Entry Point & State Loop
// Target: Xbox 360 (PowerPC Xenon, 720p, 512 MB unified RAM, XEDK 21256.3)
//
// Controls (Xbox 360 Controller via XInput):
//   Left Stick       : Move / Strafe (with smooth 3D AABB wall sliding)
//   Left Stick Click : Sprint (drains Stamina)
//   Right Stick      : Smooth Camera Look (radial deadzone, 0.55x in ADS)
//   LT               : Aim Down Sights (FOV 65 -> 48, center AK-74 sights)
//   RT               : Fire AK-74 (600 RPM, raycast spread, tracer, muzzle FX)
//   Y                : Reload AK-74
//   LB               : Toggle Flashlight (spotlight cone + click SFX)
//   Back             : Toggle Debug Telemetry Overlay (FPS, UPD/RND, DATA, RAM)
//   Start            : Pause menu (Continue / Save / Load / Restart / Exit), or Restart when Dead
//   Back + Start     : Exit cleanly to Aurora Dashboard
// ============================================================================

#include <xtl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "Engine/EngineConfig.h"
#include "Engine/Log360.h"
#include "Engine/Input360.h"
#include "Engine/Renderer360.h"
#include "Engine/Audio360.h"
#include "Engine/Stream360.h"
#include "Engine/LevelManager360.h"
#include "Engine/SaveSystem360.h"
#include "Engine/Dialogue360.h"
#include "Engine/NpcAnim360.h"
#include "Engine/Cutscene360.h"
#include "Engine/Viewmodel360.h"
#include "Engine/Entity360.h"
#include "Engine/Physics360.h"
#include "Engine/Script360.h"
#include "Engine/DebugDraw360.h"
#include "Engine/VideoPlayer360.h"
#include "Engine/Combat360.h"
#include "Engine/IGame360.h"
#include "Engine/DebugOverlay360.h"
#include "Game/PlayerWeapon360.h"
#include "Game/StalkerGame360.h"
#include "Game/DemoSandbox360.h"
#include "Game/CordonScene.h"

namespace
{
    inline FLOAT LerpF(FLOAT a, FLOAT b, FLOAT t)
    {
        return a + (b - a) * t;
    }

    // --- STATE_MAIN_MENU: SoC-2007 style main menu state + helpers ---
    static const int MENU_ITEM_COUNT = 4;   // 0 new game, 1 continue, 2 settings, 3 exit
    static const int MENU_SET_COUNT  = 3;   // 0 weather, 1 telemetry, 2 back

    struct MenuState
    {
        IDirect3DTexture9* bgTex;      // menu_bg.t360 (NULL -> built-in gradient)
        int   sel;                    // selected main item
        int   saveSlot;               // 0 = none, 1..3 = latest valid slot
        bool  settingsOpen;           // НАСТРОЙКИ sub-menu active
        int   settingsSel;
        bool  firstFrame;             // re-arm the edge buffer on the first menu frame
        int   navDir;                 // stick/DPad autorepeat state
        FLOAT navT;
        bool  startGame;              // set when A confirmed a starting item
    };

    // Edge + autorepeat: first step at once, then every 0.12 s after a 0.40 s hold
    // (same scheme as the pause menu).
    static int MenuNavRepeat(int dir, int& lastDir, FLOAT& timer, FLOAT dt)
    {
        if (dir == 0)
        {
            lastDir = 0;
            timer   = 0.0f;
            return 0;
        }
        if (dir != lastDir)
        {
            lastDir = dir;
            timer   = 0.40f;
            return dir;
        }
        timer -= dt;
        if (timer > 0.0f) return 0;
        timer = 0.12f;
        return dir;
    }

    // Splash -> main menu handover (timer / skip / load-failed exits share it)
    static void MenuEnter(MenuState& m)
    {
        Log360::Write("[MENU] Entering STATE_MAIN_MENU");
        m.bgTex = Renderer360::LoadSplashTexture("game:\\Data\\Menu\\menu_bg.t360");
        Log360::Write("[MENU] Background: %s",
                      (m.bgTex != NULL) ? "menu_bg.t360 loaded" : "fallback gradient (file missing)");
        m.saveSlot = CordonScene::FindLatestSaveSlot();
        if (m.saveSlot > 0)
        {
            Log360::Write("[MENU] Save found (latest slot %d)", m.saveSlot);
        }
        else
        {
            Log360::Write("[MENU] No valid save (ПРОДОЛЖИТЬ disabled)");
        }
        m.sel          = (m.saveSlot > 0) ? 1 : 0;   // default: continue when possible
        m.settingsOpen = false;
        m.settingsSel  = 0;
        m.firstFrame   = true;
        m.navDir       = 0;
        m.navT         = 0.0f;
        m.startGame    = false;
        // the task requires the press buffer reset on entry; Update() clears the
        // flag first thing, so menu.firstFrame re-arms it for the first reads
        Input360::SuppressPressed(0xFFFF);
        Audio360::PlayMenuMusic();
        Log360::Flush();
    }
}

void __cdecl main()
{
    Log360::Init("game:\\stalker_log.txt");
    Log360::Write("[BOOT] U2Ray Engine v0.4.0 (XenRay) starting...");

    if (!Renderer360::Init())
    {
        Log360::Write("[FATAL] Renderer360::Init failed, exiting.");
        Log360::Shutdown();
        return;
    }

    Input360::Init();
    DebugOverlay360::Init();

    bool useSandbox = false;
    {
        HANDLE hCfg = CreateFileA(
            "game:\\Data\\game_config.txt",
            GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hCfg != INVALID_HANDLE_VALUE)
        {
            char cfgBuf[2048];
            DWORD got = 0;
            if (ReadFile(hCfg, cfgBuf, sizeof(cfgBuf) - 1, &got, NULL) && got > 0)
            {
                cfgBuf[got] = '\0';
                const char* p = strstr(cfgBuf, "\ngame");
                if (!p && strncmp(cfgBuf, "game", 4) == 0) p = cfgBuf;
                if (p)
                {
                    const char* eq = strchr(p, '=');
                    if (eq)
                    {
                        ++eq;
                        while (*eq == ' ' || *eq == '\t') ++eq;
                        if (strncmp(eq, "sandbox", 7) == 0) useSandbox = true;
                    }
                }
            }
            CloseHandle(hCfg);
        }
    }

    IGame360* g_activeGame = useSandbox
        ? DemoSandbox360::GetInstance()
        : StalkerGame360::GetInstance();
    g_activeGame->OnInit();
    Log360::Write("[ENGINE] Active game: %s", g_activeGame->GetName());

    if (!Audio360::Init())
    {
        Log360::Write("[WARN] Continuing without XAudio2 sound.");
    }

#if ENGINE_ENABLE_STREAM
    if (!Stream360::Init())
    {
        Log360::Write("[WARN] Live preview stream unavailable.");
    }
#endif

    // XENRAY splash intro runs BEFORE the heavy Cordon/NPC load
    Log360::Write("[SPLASH] Entering STATE_SPLASH_INTRO");
    IDirect3DTexture9* splashTex = Renderer360::LoadSplashTexture("game:\\Data\\Splash\\xenray_logo.t360");
    Log360::Write("[SPLASH] Texture load result: %s",
                  (splashTex != NULL) ? "OK (2048x1024 DXT1, content 1280x720)" : "FAILED (see detail above)");

    CordonScene::SceneState gameState = CordonScene::STATE_SPLASH_INTRO;
    FLOAT splashTime       = 0.0f;
    bool  splashFirstFrame = false;
    MenuState menu;
    static const FLOAT SPLASH_DURATION  = 3.5f;
    static const FLOAT SPLASH_FADE_IN   = 0.8f;
    static const FLOAT SPLASH_FADE_OUT  = 0.8f;
    static const FLOAT SPLASH_SKIP_WAIT = 0.40f;

    Log360::Write("[SPLASH] Started (path=game:\\Data\\Splash\\xenray_logo.t360, loaded=%d)",
                  (splashTex != NULL) ? 1 : 0);
    if (splashTex == NULL)
    {
        Log360::Write("[SPLASH] Fallback black splash active (texture missing)");
    }

    LARGE_INTEGER freq, prevTime, currTime;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&prevTime);
    const DOUBLE invFreq = 1.0 / (DOUBLE)freq.QuadPart;

    DOUBLE elapsedSec    = 0.0;
    FLOAT  smoothDt      = 1.0f / 60.0f;
    FLOAT  smoothFps     = 60.0f;
    FLOAT  smoothFrameMs = 16.7f;
    FLOAT  smoothUpdMs   = 0.0f;
    FLOAT  smoothRndMs   = 0.0f;

    Log360::Write("[BOOT] Entering 60Hz main loop.");
    Log360::Flush();

    for (;;)
    {
        QueryPerformanceCounter(&currTime);
        FLOAT rawDt = (FLOAT)((currTime.QuadPart - prevTime.QuadPart) * invFreq);
        prevTime = currTime;

        if (rawDt < 0.0001f) rawDt = 0.0001f;
        if (rawDt > 0.05f)   rawDt = 0.05f;
        smoothDt = LerpF(smoothDt, rawDt, 0.35f);
        if (smoothDt > 0.05f) smoothDt = 0.05f;
        FLOAT dt = smoothDt;

        // Generic cross-genre sandbox loop (zero S.T.A.L.K.E.R. code paths)
        if (useSandbox)
        {
            Input360::Update();
            if (Input360::IsHeld(XINPUT_GAMEPAD_BACK) && Input360::IsHeld(XINPUT_GAMEPAD_START))
            {
                g_activeGame->OnShutdown();
                Input360::Shutdown();
                Renderer360::Shutdown();
                Audio360::Shutdown();
                Log360::Shutdown();
                XLaunchNewImage("", 0);
            }
            if (Input360::IsPressed(XINPUT_GAMEPAD_BACK))
            {
                DebugOverlay360::Toggle();
            }

            FLOAT telA = 1.0f - expf(-6.0f * rawDt);
            smoothFrameMs = LerpF(smoothFrameMs, rawDt * 1000.0f, telA);
            smoothFps     = LerpF(smoothFps, 1.0f / rawDt, telA);

            g_activeGame->OnUpdate(dt);
            g_activeGame->OnRender3D();
            g_activeGame->OnRenderHUD();
            Renderer360::EndFrame(true);

            DWORD sbCalls = 0, sbTris = 0;
            FLOAT sbPresent = 0.0f;
            Renderer360::TakeFrameStats(sbCalls, sbTris, sbPresent);
            float cx = 0.0f, cy = 0.0f, cz = 0.0f, cyaw = 0.0f, cpitch = 0.0f;
            DemoSandbox360::GetCameraState(cx, cy, cz, cyaw, cpitch);
            DebugOverlay360::Update(
                rawDt, smoothFps, smoothFrameMs, g_activeGame->GetName(),
                XMFLOAT3(cx, cy, cz), cyaw, cpitch, sbCalls, sbTris);
            continue;
        }
        if (gameState == CordonScene::STATE_SPLASH_INTRO)
        {
            Input360::Update();
            splashTime += dt;

            bool canSkip = (splashTime >= SPLASH_SKIP_WAIT);
            bool skip = canSkip &&
                (Input360::IsPressed(XINPUT_GAMEPAD_A) || Input360::IsPressed(XINPUT_GAMEPAD_START));
            bool done = (splashTime >= SPLASH_DURATION);

            FLOAT alpha = 1.0f;
            if (splashTime < SPLASH_FADE_IN)
                alpha = splashTime / SPLASH_FADE_IN;
            else if (splashTime > SPLASH_DURATION - SPLASH_FADE_OUT)
                alpha = (SPLASH_DURATION - splashTime) / SPLASH_FADE_OUT;
            if (alpha < 0.0f) alpha = 0.0f;
            if (alpha > 1.0f) alpha = 1.0f;

            Renderer360::RenderSplash(splashTex, alpha);
            Renderer360::EndFrame(true);
            if (!splashFirstFrame)
            {
                splashFirstFrame = true;
                Log360::Write("[SPLASH] First frame drawn");
                Log360::Flush();
            }

            if (skip || done)
            {
                Audio360::StopSplash();
                Renderer360::ReleaseSplashTexture(splashTex);
                if (skip)
                {
                    Input360::SuppressPressed(XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START);
                    Log360::Write("[SPLASH] Exiting (reason: skip at %.2fs)", splashTime);
                }
                else
                {
                    Log360::Write("[SPLASH] Exiting (reason: timer)");
                }
                Log360::Flush();
                MenuEnter(menu);
                gameState = CordonScene::STATE_MAIN_MENU;
                QueryPerformanceCounter(&prevTime);
            }
            continue;
        }

        if (gameState == CordonScene::STATE_MAIN_MENU)
        {
            Input360::Update();
            if (menu.firstFrame)
            {
                // Update() clears the suppress flag first thing, so the edge buffer
                // is re-armed here to also cover this very frame's reads
                Input360::SuppressPressed(0xFFFF);
                menu.firstFrame = false;
            }

            const bool up   = Input360::IsPressed(XINPUT_GAMEPAD_DPAD_UP);
            const bool down = Input360::IsPressed(XINPUT_GAMEPAD_DPAD_DOWN);
            FLOAT sx = 0.0f, sy = 0.0f;
            Input360::GetMoveStick(sx, sy);
            int stickRow = 0;   // dominant axis only (diagonals must not skip rows)
            if (fabsf(sy) >= fabsf(sx))
            {
                if (sy >  0.55f) stickRow = -1;
                if (sy < -0.55f) stickRow =  1;
            }
            const int dir = up ? -1 : (down ? 1 : stickRow);

            if (menu.settingsOpen)
            {
                const int step = MenuNavRepeat(dir, menu.navDir, menu.navT, dt);
                if (step != 0)
                {
                    menu.settingsSel = (menu.settingsSel + step + MENU_SET_COUNT) % MENU_SET_COUNT;
                }

                if (Input360::IsPressed(XINPUT_GAMEPAD_B))
                {
                    menu.settingsOpen = false;
                    Input360::SuppressPressed(XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B);
                }
                else if (Input360::IsPressed(XINPUT_GAMEPAD_A))
                {
                    if (menu.settingsSel == 0)
                    {
                        CordonScene::SetWeatherMode((CordonScene::GetWeatherMode() + 1) % 3);
                    }
                    else if (menu.settingsSel == 1)
                    {
                        CordonScene::SetDebugOverlay(!CordonScene::GetDebugOverlay());
                    }
                    else
                    {
                        menu.settingsOpen = false;
                    }
                    Input360::SuppressPressed(XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B);
                }
            }
            else
            {
                const int step = MenuNavRepeat(dir, menu.navDir, menu.navT, dt);
                if (step != 0)
                {
                    int guard = 0;
                    do
                    {
                        menu.sel = (menu.sel + step + MENU_ITEM_COUNT) % MENU_ITEM_COUNT;
                        ++guard;
                    } while (menu.sel == 1 && menu.saveSlot <= 0 && guard < MENU_ITEM_COUNT);
                }

                if (Input360::IsPressed(XINPUT_GAMEPAD_A))
                {
                    switch (menu.sel)
                    {
                    case 0:   // НОВАЯ ИГРА
                        Log360::Write("[MENU] Selected: НОВАЯ ИГРА");
                        CordonScene::Init();
                        LevelManager360::LoadTransitions();
                        LevelManager360::LogMemoryAudit();
                        if (!VideoPlayer360::Play("game:\\Data\\Video\\intro_truck.wmv"))
                        {
                            Cutscene360::StartIntro();
                        }
                        menu.startGame = true;
                        break;

                    case 1:   // ПРОДОЛЖИТЬ (latest valid slot)
                        Log360::Write("[MENU] Selected: ПРОДОЛЖИТЬ");
                        if (menu.saveSlot > 0 && CordonScene::ContinueFromSave(menu.saveSlot))
                        {
                            LevelManager360::LoadTransitions();
                            LevelManager360::LogMemoryAudit();
                            Log360::Write("[MENU] Loaded save slot %d", menu.saveSlot);
                            menu.startGame = true;
                        }
                        else
                        {
                            Log360::Write("[MENU] Continue failed (slot %d)", menu.saveSlot);
                            menu.saveSlot = CordonScene::FindLatestSaveSlot();
                        }
                        break;

                    case 2:   // НАСТРОЙКИ
                        Log360::Write("[MENU] Selected: НАСТРОЙКИ");
                        menu.settingsOpen = true;
                        menu.settingsSel  = 0;
                        menu.navDir = 0;
                        menu.navT   = 0.0f;
                        Input360::SuppressPressed(XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B);
                        break;

                    case 3:   // ВЫХОД: same path as Back + Start
                    default:
                        Log360::Write("[MENU] Selected: ВЫХОД");
                        Log360::Flush();
                        Renderer360::ReleaseSplashTexture(menu.bgTex);
#if ENGINE_ENABLE_STREAM
                        Stream360::Shutdown();
#endif
                        Input360::Shutdown();   // motors off before leaving the title
                        Renderer360::Shutdown();
                        Audio360::Shutdown();
                        Log360::Write("[EXIT] Main menu exit, returning to dashboard.");
                        Log360::Shutdown();
                        XLaunchNewImage("", 0);
                        break;
                    }
                }
            }

            if (menu.startGame)
            {
                // clean handover: the 2048x1024 backdrop goes away before the world
                Audio360::StopMenuMusic();
                Renderer360::ReleaseSplashTexture(menu.bgTex);
                Input360::SuppressPressed(0xFFFF);   // start with no stale presses
                Log360::Flush();
                gameState = CordonScene::STATE_PLAYING;
                QueryPerformanceCounter(&prevTime);
                menu.startGame = false;
                continue;
            }

            Hud360::MainMenuState ms;
            ms.selected        = menu.sel;
            ms.continueEnabled = (menu.saveSlot > 0);
            ms.settingsOpen    = menu.settingsOpen;
            ms.settingsSel     = menu.settingsSel;
            ms.weatherMode     = CordonScene::GetWeatherMode();
            ms.debugOverlay    = CordonScene::GetDebugOverlay();
            strcpy_s(ms.buildTime, sizeof(ms.buildTime), __DATE__ " " __TIME__);
            Renderer360::RenderMainMenu(menu.bgTex, ms);
            Renderer360::EndFrame(true);
            continue;
        }

        if (gameState == CordonScene::STATE_PLAYING)
        {
            elapsedSec += (DOUBLE)rawDt;
            if (Input360::IsPressed(XINPUT_GAMEPAD_BACK) && !Input360::IsHeld(XINPUT_GAMEPAD_START))
            {
                DebugOverlay360::Toggle();
            }
            if (VideoPlayer360::IsPlaying())
            {
                Viewmodel360::SetVisible(false);
                if (Input360::IsPressed(XINPUT_GAMEPAD_START) || Input360::IsPressed(XINPUT_GAMEPAD_A))
                {
                    VideoPlayer360::Skip();
                }
                if (!VideoPlayer360::Update(dt))
                {
                    Cutscene360::StartIntro();
                }
            }
            else if (Cutscene360::IsActive())
            {
                Viewmodel360::SetVisible(false);
                if ((Input360::IsPressed(XINPUT_GAMEPAD_START) || Input360::IsPressed(XINPUT_GAMEPAD_A)) &&
                    Cutscene360::CanSkip())
                {
                    Cutscene360::SkipIntro();
                    Input360::SuppressPressed(XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_A);
                }
                else
                {
                    Cutscene360::Update(dt);
                }
            }
            else if (Dialogue360::IsOpen())
            {
                Viewmodel360::SetVisible(false);
                if (Input360::IsPressed(XINPUT_GAMEPAD_DPAD_UP))   Dialogue360::MoveSelection(-1);
                if (Input360::IsPressed(XINPUT_GAMEPAD_DPAD_DOWN)) Dialogue360::MoveSelection(1);
                if (Input360::IsPressed(XINPUT_GAMEPAD_A))         Dialogue360::Confirm();
                if (Input360::IsPressed(XINPUT_GAMEPAD_B))         Dialogue360::Close();
            }
            else if (Combat360::IsPlayerDead())
            {
                Viewmodel360::SetVisible(false);
                Input360::SetGameplayLocked(true);
                if (Input360::IsHeld(XINPUT_GAMEPAD_A))
                {
                    Combat360::Respawn();
                    PlayerWeapon360::Teleport(-246.70f, -23.10f, -134.10f, 1.5708f);
                    PlayerWeapon360::SetPitch(0.0f);
                    Input360::SetGameplayLocked(false);
                    Input360::SuppressPressed(XINPUT_GAMEPAD_A);
                }
                Combat360::Update(dt, PlayerWeapon360::GetPos());
            }
            else
            {
                Viewmodel360::SetVisible(true);
                FLOAT msx = 0.0f, msy = 0.0f, lsx = 0.0f, lsy = 0.0f;
                Input360::GetMoveStick(msx, msy);
                Input360::GetLookStick(0.0f, lsx, lsy);
                bool sprinting = Input360::IsHeld(XINPUT_GAMEPAD_LEFT_THUMB);
                Viewmodel360::SetSprinting(sprinting);
                FLOAT moveSpd = sqrtf(msx * msx + msy * msy) * (sprinting ? 7.0f : 4.2f);
                const XMFLOAT3 pPos = PlayerWeapon360::GetPos();
                if (Input360::IsPressed(XINPUT_GAMEPAD_X)) Combat360::StartReload();
                if (Input360::IsFirePressed())
                {
                    const FLOAT yaw   = PlayerWeapon360::GetFinalYaw();
                    const FLOAT pitch = PlayerWeapon360::GetFinalPitch();
                    const FLOAT cp = cosf(pitch);
                    XMFLOAT3 fireDir(sinf(yaw) * cp, sinf(pitch), cosf(yaw) * cp);
                    Combat360::FireShot(pPos, fireDir);
                }
                Combat360::Update(dt, pPos);
                Viewmodel360::Update(dt, moveSpd, lsx, lsy);
                NpcAnim360::Update(0, dt, 5.0f);
            }
        }

        FLOAT telAlpha = 1.0f - expf(-6.0f * rawDt);
        smoothFrameMs  = LerpF(smoothFrameMs, rawDt * 1000.0f, telAlpha);
        smoothFps      = LerpF(smoothFps, 1.0f / rawDt, telAlpha);

        bool wantExit = false;
        LARGE_INTEGER t0, t1;
        QueryPerformanceCounter(&t0);
        CordonScene::Update(dt, (FLOAT)elapsedSec, gameState, wantExit);
        QueryPerformanceCounter(&t1);

        if (wantExit)
        {
            Log360::Write("[EXIT] Back+Start pressed, returning to dashboard.");
#if ENGINE_ENABLE_STREAM
            Stream360::Shutdown();
#endif
            Input360::Shutdown();   // motors off before leaving the title
            Renderer360::Shutdown();
            Audio360::Shutdown();
            Log360::Shutdown();
            XLaunchNewImage("", 0);
        }

        FLOAT updMs = (FLOAT)((t1.QuadPart - t0.QuadPart) * invFreq * 1000.0);
        FLOAT rndMs = 0.0f;
        CordonScene::Render(
            (FLOAT)elapsedSec, gameState,
            smoothFps, smoothFrameMs, smoothUpdMs, smoothRndMs,
            t1, invFreq, rndMs);

        // [PERF] light frame profiler: once a second it reports the average and the
        // WORST frame of that second (hidden 50-66 ms hitches are invisible in an
        // average). Buffered Log360::Write only — no fflush inside the frame loop.
        DWORD perfCalls = 0, perfTris = 0;
        FLOAT perfPresentMs = 0.0f;
        Renderer360::TakeFrameStats(perfCalls, perfTris, perfPresentMs);
        DebugOverlay360::Update(
            rawDt,
            smoothFps,
            smoothFrameMs,
            g_activeGame ? g_activeGame->GetName() : "None",
            PlayerWeapon360::GetPos(),
            PlayerWeapon360::GetFinalYaw(),
            PlayerWeapon360::GetFinalPitch(),
            perfCalls,
            perfTris);
        static FLOAT s_PerfAccum  = 0.0f;
        static FLOAT s_PerfSumMs  = 0.0f;
        static FLOAT s_PerfMaxMs  = 0.0f;
        static FLOAT s_PerfPresMs = 0.0f;
        static int   s_PerfFrames = 0;
        s_PerfAccum  += rawDt;
        s_PerfSumMs  += rawDt * 1000.0f;
        s_PerfPresMs += perfPresentMs;
        if (rawDt * 1000.0f > s_PerfMaxMs) s_PerfMaxMs = rawDt * 1000.0f;
        s_PerfFrames++;
        if (s_PerfAccum >= 1.0f)
        {
            char perfBuf[192];
            sprintf_s(perfBuf, sizeof(perfBuf),
                "[PERF] Avg: %.1f | Max: %.1f | Update: %.2f | Render: %.1f | Present: %.1f | DrawCalls: %lu | Tris: %lu",
                s_PerfSumMs / (FLOAT)s_PerfFrames, s_PerfMaxMs,
                updMs, rndMs, s_PerfPresMs / (FLOAT)s_PerfFrames,
                (unsigned long)(perfCalls / (DWORD)s_PerfFrames),
                (unsigned long)(perfTris / (DWORD)s_PerfFrames));
            Log360::Write("%s", perfBuf);
            if (s_PerfAccum >= 10.0f)
            {
                Log360::Flush();
            }
            s_PerfAccum   = 0.0f;
            s_PerfSumMs   = 0.0f;
            s_PerfMaxMs   = 0.0f;
            s_PerfPresMs  = 0.0f;
            s_PerfFrames  = 0;
        }
        else if (rawDt > 0.050f)
        {
            // a single >50 ms hitch is logged at once (not averaged away)
            char perfBuf[160];
            sprintf_s(perfBuf, sizeof(perfBuf),
                "[PERF] HITCH: %.1f ms | Present: %.1f | Tris: %lu",
                rawDt * 1000.0f, perfPresentMs, (unsigned long)perfTris);
            Log360::Write("%s", perfBuf);
        }

        smoothUpdMs = LerpF(smoothUpdMs, updMs, telAlpha);
        smoothRndMs = LerpF(smoothRndMs, rndMs, telAlpha);
    }
}
