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

#include "Engine/EngineConfig.h"
#include "Engine/Log360.h"
#include "Engine/Input360.h"
#include "Engine/Renderer360.h"
#include "Engine/Audio360.h"
#include "Engine/Stream360.h"
#include "Game/CordonScene.h"

namespace
{
    inline FLOAT LerpF(FLOAT a, FLOAT b, FLOAT t)
    {
        return a + (b - a) * t;
    }
}

void __cdecl main()
{
    Log360::Init("game:\\stalker_log.txt");
    Log360::Write("[BOOT] Stalker360_Native Modular Engine starting...");

    if (!Renderer360::Init())
    {
        Log360::Write("[FATAL] Renderer360::Init failed, exiting.");
        Log360::Shutdown();
        return;
    }

    Input360::Init();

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
    IDirect3DTexture9* splashTex = Renderer360::LoadSplashTexture("game:\\Data\\Splash\\xenray_logo.t360");
    Audio360::PlaySplash();
    CordonScene::SceneState gameState = CordonScene::STATE_SPLASH_INTRO;
    FLOAT splashTime = 0.0f;
    static const FLOAT SPLASH_DURATION  = 3.5f;
    static const FLOAT SPLASH_FADE_IN   = 0.8f;
    static const FLOAT SPLASH_FADE_OUT  = 0.8f;
    static const FLOAT SPLASH_SKIP_WAIT = 0.15f;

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

            if (skip || done)
            {
                Audio360::StopSplash();
                Renderer360::ReleaseSplashTexture(splashTex);
                if (skip)
                {
                    Input360::SuppressPressed(XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START);
                    Log360::Write("[SPLASH] Skipped at %.2fs", splashTime);
                }
                else
                {
                    Log360::Write("[SPLASH] Finished");
                }
                Log360::Flush();
                CordonScene::Init();
                gameState = CordonScene::STATE_PLAYING;
                QueryPerformanceCounter(&prevTime);
            }
            continue;
        }

        if (gameState == CordonScene::STATE_PLAYING)
        {
            elapsedSec += (DOUBLE)rawDt;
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

        smoothUpdMs = LerpF(smoothUpdMs, updMs, telAlpha);
        smoothRndMs = LerpF(smoothRndMs, rndMs, telAlpha);
    }
}
