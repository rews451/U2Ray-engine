// ============================================================================
// Main.cpp — U2Ray Engine Entry Point & Showcase Runtime (Xbox 360)
// Target: PowerPC Xenon, C++98, Direct3D 9, XAudio2, 1280x720, zero-alloc loop
//
// Controls (Xbox 360 Controller via XInput):
//   Left Stick       : Move / Strafe (AABB wall sliding + head bobbing)
//   Left Stick Click : Sprint
//   Right Stick      : Smooth Camera Look
//   A                : Jump (gravity + floor clamp)
//   RT               : Shoot raycast (TargetPool360 damage + sparks + recoil)
//   X                : Toggle smooth day/night sun cycle
//   Y / LB / RB      : Switch .u2s scene live
//   START            : Restart round (targets, score, spawn)
//   BACK             : Toggle DebugOverlay360 (FPS, CPU/GPU ms, RAM, Culling)
//   BACK + START     : Exit cleanly to Dashboard
// ============================================================================

#include <xtl.h>
#include <xboxmath.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "Engine/EngineConfig.h"
#include "Engine/LevelTypes.h"
#include "Engine/Log360.h"
#include "Engine/Input360.h"
#include "Engine/Renderer360.h"
#include "Engine/TextureManager360.h"
#include "Engine/MeshLoader360.h"
#include "Engine/Audio360.h"
#include "Engine/Entity360.h"
#include "Engine/Physics360.h"
#include "Engine/ParticlePool360.h"
#include "Engine/TargetPool360.h"
#include "Engine/SceneLoader360.h"
#include "Engine/LevelManager360.h"
#include "Engine/Hud360.h"
#include "Engine/DebugOverlay360.h"
#include "Engine/IGame360.h"
#include "Game/DemoSandbox360.h"

namespace
{
    inline FLOAT LerpF(FLOAT a, FLOAT b, FLOAT t)
    {
        return a + (b - a) * t;
    }

    inline XMFLOAT3 LerpV3(const XMFLOAT3& a, const XMFLOAT3& b, FLOAT t)
    {
        return XMFLOAT3(
            a.x + (b.x - a.x) * t,
            a.y + (b.y - a.y) * t,
            a.z + (b.z - a.z) * t);
    }

    static bool ShouldLoadSandbox()
    {
        HANDLE hCfg = CreateFileA(
            "game:\\Data\\game_config.txt",
            GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hCfg == INVALID_HANDLE_VALUE) return false;

        char cfgBuf[2048];
        DWORD got = 0;
        bool useSandbox = false;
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
        return useSandbox;
    }

    static const int SCENE_PATH_COUNT = 3;
    static const char* const g_ScenePaths[SCENE_PATH_COUNT] =
    {
        "game:\\Data\\Scenes\\proving_ground.u2s",
        "game:\\Data\\Scenes\\demo_room.u2s",
        "game:\\Data\\Scenes\\demo_arena.u2s"
    };

    struct EngineState
    {
        int        sceneIndex;
        XMFLOAT3   camPos;
        FLOAT      velY;
        FLOAT      yaw;
        FLOAT      pitch;
        FLOAT      pitchKick;
        FLOAT      spreadHeat;
        FLOAT      hitMarkerTimer;
        bool       hitMarkerKill;
        FLOAT      shakeTimer;
        FLOAT      shakeStrength;
        FLOAT      bobPhase;
        FLOAT      bobOffsetY;
        bool       dayNightActive;
        FLOAT      sunCycleAngle;
        FLOAT      time;
        FLOAT      stepTimer;
        FLOAT      promptTimer;
        bool       roundClearLogged;
        char       promptText[96];
        GameConfig cfg;
    };

    static void ResetRoundState(EngineState& s, bool showNote)
    {
        const SceneLoader360::SceneData& sc = SceneLoader360::GetCurrentScene();
        TargetPool360::ResetRound();
        ParticlePool360::Clear();
        s.camPos           = sc.spawnPos;
        s.velY             = 0.0f;
        s.yaw              = 0.0f;
        s.pitch            = -0.04f;
        s.pitchKick        = 0.0f;
        s.spreadHeat       = 0.0f;
        s.hitMarkerTimer   = 0.0f;
        s.hitMarkerKill    = false;
        s.shakeTimer       = 0.0f;
        s.shakeStrength    = 0.0f;
        s.bobOffsetY       = 0.0f;
        s.roundClearLogged = false;
        if (showNote)
        {
            strcpy_s(s.promptText, sizeof(s.promptText), "ROUND RESTARTED");
            s.promptTimer = 1.8f;
            Audio360::Play(Audio360::SFX_NOTIFY);
        }
    }

    static void SwitchToScene(EngineState& s, int newIdx)
    {
        s.sceneIndex = (newIdx + SCENE_PATH_COUNT) % SCENE_PATH_COUNT;
        ParticlePool360::Clear();
        SceneLoader360::LoadScene(g_ScenePaths[s.sceneIndex], s.sceneIndex);
        ResetRoundState(s, false);
        const SceneLoader360::SceneData& sc = SceneLoader360::GetCurrentScene();
        sprintf_s(s.promptText, sizeof(s.promptText), "SCENE: %s", sc.name);
        s.promptTimer = 2.5f;
        Audio360::Play(Audio360::SFX_NOTIFY);
    }

    static void EvalDayNightAtmosphere(
        FLOAT angle,
        XMFLOAT3& outSunDir,
        XMFLOAT3& outSunCol,
        XMFLOAT3& outAmbCol,
        XMFLOAT3& outZenith,
        XMFLOAT3& outHorizon,
        XMFLOAT3& outFog)
    {
        FLOAT elev = sinf(angle);
        outSunDir = XMFLOAT3(cosf(angle) * 0.80f, (elev > -0.15f ? elev : -0.15f) + 0.18f, 0.42f);

        FLOAT dayT = (elev + 0.25f) / 1.05f;
        if (dayT < 0.0f) dayT = 0.0f;
        if (dayT > 1.0f) dayT = 1.0f;

        FLOAT duskT = 1.0f - fabsf(elev) * 2.4f;
        if (duskT < 0.0f) duskT = 0.0f;
        if (duskT > 1.0f) duskT = 1.0f;

        XMFLOAT3 nightSun(0.16f, 0.22f, 0.36f);
        XMFLOAT3 daySun(0.98f, 0.90f, 0.78f);
        XMFLOAT3 duskSun(1.00f, 0.56f, 0.26f);

        XMFLOAT3 nightAmb(0.10f, 0.12f, 0.18f);
        XMFLOAT3 dayAmb(0.28f, 0.32f, 0.38f);

        XMFLOAT3 nightZen(0.03f, 0.05f, 0.12f);
        XMFLOAT3 dayZen(0.14f, 0.30f, 0.62f);

        XMFLOAT3 nightHor(0.08f, 0.11f, 0.18f);
        XMFLOAT3 dayHor(0.58f, 0.66f, 0.78f);
        XMFLOAT3 duskHor(0.76f, 0.40f, 0.24f);

        outSunCol  = LerpV3(LerpV3(nightSun, daySun, dayT), duskSun, duskT * 0.75f);
        outAmbCol  = LerpV3(nightAmb, dayAmb, dayT);
        outZenith  = LerpV3(nightZen, dayZen, dayT);
        outHorizon = LerpV3(LerpV3(nightHor, dayHor, dayT), duskHor, duskT * 0.80f);
        outFog     = outHorizon;
    }
}

void __cdecl main()
{
    Log360::Init("game:\\u2ray_log.txt");
    Log360::Write("[BOOT] U2Ray Engine starting...");

    if (!Renderer360::Init())
    {
        Log360::Write("[FATAL] Renderer360::Init failed, exiting.");
        Log360::Shutdown();
        return;
    }

    Input360::Init();
    TextureManager360::Init(Renderer360::GetDevice());
    MeshLoader360::Init(Renderer360::GetDevice());
    ParticlePool360::Init();
    TargetPool360::Init();
    DebugOverlay360::Init();
    LevelManager360::Init();
    LevelManager360::LogMemoryAudit();

    if (!Audio360::Init())
    {
        Log360::Write("[WARN] Continuing without XAudio2 sound.");
    }

    const bool useSandbox = ShouldLoadSandbox();
    IGame360* activeGame = useSandbox ? DemoSandbox360::GetInstance() : NULL;
    EngineState state;
    ZeroMemory(&state, sizeof(state));
    state.sunCycleAngle = 0.85f;
    state.cfg.sunR = 0.78f; state.cfg.sunG = 0.82f; state.cfg.sunB = 0.86f;
    state.cfg.ambientR = 0.28f; state.cfg.ambientG = 0.30f; state.cfg.ambientB = 0.34f;
    state.cfg.fogR = 0.14f; state.cfg.fogG = 0.17f; state.cfg.fogB = 0.22f;
    state.cfg.fogDensity = 0.005f;
    state.cfg.flashlightRange = 32.0f;
    state.cfg.flashlightIntensity = 1.8f;

    if (activeGame)
    {
        activeGame->OnInit();
        Log360::Write("[ENGINE] Active app: %s", activeGame->GetName());
    }
    else
    {
        SwitchToScene(state, 0); // proving_ground.u2s by default
        Log360::Write("[ENGINE] Active app: U2Ray Engine (.u2s showcase)");
    }

    LARGE_INTEGER freq, prevTime, currTime;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&prevTime);
    const DOUBLE invFreq = 1.0 / (DOUBLE)freq.QuadPart;

    FLOAT smoothDt      = 1.0f / 60.0f;
    FLOAT smoothFps     = 60.0f;
    FLOAT smoothFrameMs = 16.7f;
    FLOAT smoothCpuMs   = 0.0f;
    FLOAT smoothGpuMs   = 0.0f;

    Log360::Write("[BOOT] Entering main loop.");
    Log360::Flush();

    for (;;)
    {
        QueryPerformanceCounter(&currTime);
        FLOAT rawDt = (FLOAT)((currTime.QuadPart - prevTime.QuadPart) * invFreq);
        prevTime = currTime;

        if (rawDt < 0.0001f) rawDt = 0.0001f;
        if (rawDt > 0.05f)   rawDt = 0.05f;
        smoothDt = LerpF(smoothDt, rawDt, 0.35f);
        FLOAT dt = smoothDt;

        LARGE_INTEGER cpuT0, cpuT1;
        QueryPerformanceCounter(&cpuT0);

        Input360::Update();
        if (Input360::IsHeld(XINPUT_GAMEPAD_BACK) && Input360::IsHeld(XINPUT_GAMEPAD_START))
        {
            if (activeGame) activeGame->OnShutdown();
            MeshLoader360::Shutdown();
            TextureManager360::Shutdown();
            Input360::Shutdown();
            Renderer360::Shutdown();
            Audio360::Shutdown();
            Log360::Write("[EXIT] Returning to dashboard.");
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

        if (activeGame)
        {
            activeGame->OnUpdate(dt);
            activeGame->OnRender3D();
            activeGame->OnRenderHUD();
            Renderer360::EndFrame(true);

            DWORD sbCalls = 0, sbTris = 0;
            FLOAT sbPresent = 0.0f;
            Renderer360::TakeFrameStats(sbCalls, sbTris, sbPresent);
            float cx = 0.0f, cy = 0.0f, cz = 0.0f, cyaw = 0.0f, cpitch = 0.0f;
            DemoSandbox360::GetCameraState(cx, cy, cz, cyaw, cpitch);
            DebugOverlay360::Update(
                rawDt, smoothFps, smoothFrameMs, activeGame->GetName(),
                XMFLOAT3(cx, cy, cz), cyaw, cpitch, sbCalls, sbTris);
            continue;
        }

        // Live .u2s scene switch on Y / LB / RB
        if (Input360::IsPressed(XINPUT_GAMEPAD_Y) || Input360::IsPressed(XINPUT_GAMEPAD_RIGHT_SHOULDER))
        {
            SwitchToScene(state, state.sceneIndex + 1);
        }
        else if (Input360::IsPressed(XINPUT_GAMEPAD_LEFT_SHOULDER))
        {
            SwitchToScene(state, state.sceneIndex - 1);
        }

        // Toggle smooth day/night sun cycle on X
        if (Input360::IsPressed(XINPUT_GAMEPAD_X))
        {
            state.dayNightActive = !state.dayNightActive;
            strcpy_s(state.promptText, sizeof(state.promptText),
                state.dayNightActive ? "DAY/NIGHT CYCLE: ON" : "DAY/NIGHT CYCLE: OFF");
            state.promptTimer = 2.0f;
            Audio360::Play(Audio360::SFX_UI_BEEP);
        }

        // Quick round restart on START (when BACK is not held)
        if (Input360::IsPressed(XINPUT_GAMEPAD_START) && !Input360::IsHeld(XINPUT_GAMEPAD_BACK))
        {
            ResetRoundState(state, true);
        }

        state.time += dt;
        if (state.dayNightActive)
        {
            state.sunCycleAngle += dt * 0.14f;
        }
        LevelManager360::Update(dt);

        FLOAT lx = 0.0f, ly = 0.0f;
        Input360::GetLookStick(0.0f, lx, ly);
        state.yaw   += lx * dt * 2.1f;
        state.pitch += ly * dt * 1.6f;
        if (state.pitch >  1.25f) state.pitch =  1.25f;
        if (state.pitch < -1.25f) state.pitch = -1.25f;

        FLOAT mx = 0.0f, my = 0.0f;
        Input360::GetMoveStick(mx, my);
        const bool sprinting = Input360::IsHeld(XINPUT_GAMEPAD_LEFT_THUMB);
        const FLOAT speed = sprinting ? 10.0f : 5.5f;
        const FLOAT sinY = sinf(state.yaw);
        const FLOAT cosY = cosf(state.yaw);
        const FLOAT dx = (cosY * mx + sinY * my) * speed * dt;
        const FLOAT dz = (-sinY * mx + cosY * my) * speed * dt;

        // Gravity, jump (A) & AABB wall sliding
        static const FLOAT EYE_GROUND_Y = 1.7f;
        const bool grounded = (state.camPos.y <= EYE_GROUND_Y + 0.02f) && (fabsf(state.velY) < 0.05f);
        if (grounded && Input360::IsPressed(XINPUT_GAMEPAD_A))
        {
            state.velY = 6.8f;
            Audio360::Play(Audio360::SFX_STEP);
        }
        Physics360::ResolveCharacterCapsule(state.camPos, state.velY, dx, dz, dt, 0.45f, EYE_GROUND_Y);

        // Head bobbing tied to grounded movement speed
        const FLOAT moveMag = sqrtf(mx * mx + my * my);
        const FLOAT clampedMag = (moveMag > 1.0f) ? 1.0f : moveMag;
        if (grounded && moveMag > 0.15f)
        {
            state.bobPhase += dt * (sprinting ? 12.0f : 8.2f) * clampedMag;
            FLOAT targetBob = sinf(state.bobPhase) * (sprinting ? 0.075f : 0.045f) * clampedMag;
            state.bobOffsetY = LerpF(state.bobOffsetY, targetBob, 1.0f - expf(-14.0f * dt));
        }
        else
        {
            state.bobOffsetY *= expf(-10.0f * dt);
        }

        // Smooth decay for recoil, crosshair spread, hitmarker & screen shake
        state.pitchKick *= expf(-12.0f * dt);
        if (state.pitchKick < 0.0005f) state.pitchKick = 0.0f;
        state.spreadHeat *= expf(-6.5f * dt);
        if (state.spreadHeat < 0.001f) state.spreadHeat = 0.0f;
        if (state.hitMarkerTimer > 0.0f)
        {
            state.hitMarkerTimer -= dt;
            if (state.hitMarkerTimer < 0.0f) state.hitMarkerTimer = 0.0f;
        }
        if (state.shakeTimer > 0.0f)
        {
            state.shakeTimer -= dt;
            if (state.shakeTimer < 0.0f)
            {
                state.shakeTimer    = 0.0f;
                state.shakeStrength = 0.0f;
            }
        }

        // Footsteps synced to ground speed
        if (grounded && moveMag > 0.25f)
        {
            const FLOAT baseInterval = sprinting ? 0.30f : 0.48f;
            state.stepTimer -= dt * clampedMag;
            if (state.stepTimer <= 0.0f)
            {
                state.stepTimer = baseInterval;
                Audio360::Play(Audio360::SFX_STEP);
            }
        }
        else
        {
            state.stepTimer = 0.08f;
        }

        if (state.promptTimer > 0.0f)
        {
            state.promptTimer -= dt;
            if (state.promptTimer < 0.0f) state.promptTimer = 0.0f;
        }

        const FLOAT shakeEnv = (state.shakeTimer > 0.0f) ? (state.shakeTimer * state.shakeStrength) : 0.0f;
        const FLOAT shakeYaw   = sinf(state.time * 58.0f) * shakeEnv * 0.16f;
        const FLOAT shakePitch = cosf(state.time * 73.0f) * shakeEnv * 0.14f;
        const FLOAT shakeRoll  = sinf(state.time * 47.0f) * shakeEnv * 0.18f;

        const XMFLOAT3 eyePos(state.camPos.x, state.camPos.y + state.bobOffsetY, state.camPos.z);
        FLOAT renderPitch = state.pitch + state.pitchKick + shakePitch;
        if (renderPitch >  1.35f) renderPitch =  1.35f;
        if (renderPitch < -1.35f) renderPitch = -1.35f;
        const FLOAT renderYaw = state.yaw + shakeYaw;

        if (Input360::IsFirePressed())
        {
            const FLOAT cp = cosf(renderPitch);
            Physics360::Ray360 ray;
            ray.origin = eyePos;
            ray.dir    = XMFLOAT3(sinf(renderYaw) * cp, sinf(renderPitch), cosf(renderYaw) * cp);

            Audio360::Play(Audio360::SFX_SHOT);
            state.pitchKick += 0.042f;
            if (state.pitchKick > 0.15f) state.pitchKick = 0.15f;
            state.spreadHeat += 0.52f;
            if (state.spreadHeat > 1.0f) state.spreadHeat = 1.0f;

            bool destroyed = false;
            XMFLOAT3 hitPos, hitNorm;
            if (TargetPool360::RaycastAndDamage(ray, 120.0f, 35, destroyed, hitPos, hitNorm))
            {
                state.hitMarkerTimer = destroyed ? 0.28f : 0.16f;
                state.hitMarkerKill  = destroyed;
                if (destroyed)
                {
                    ParticlePool360::SpawnImpactSparks(hitPos, hitNorm, 24);
                    state.shakeTimer    = 0.24f;
                    state.shakeStrength = 0.28f;
                    Audio360::Play(Audio360::SFX_THUNDER);
                    Audio360::Play(Audio360::SFX_PICKUP);
                }
                else
                {
                    ParticlePool360::SpawnImpactSparks(hitPos, hitNorm, 12);
                    state.shakeTimer    = 0.10f;
                    state.shakeStrength = 0.12f;
                    Audio360::Play(Audio360::SFX_HIT);
                }
            }
            else
            {
                Physics360::RayHit360 hit;
                if (Physics360::RaycastScene(ray, 120.0f, hit))
                {
                    ParticlePool360::SpawnImpactSparks(hit.hitPoint, hit.normal, 12);
                    Audio360::Play(Audio360::SFX_HIT);
                }
            }
        }

        TargetPool360::Update(dt, state.time);
        ParticlePool360::Update(dt, 0.0f);

        const int targetsLeft  = TargetPool360::GetAliveCount();
        const int targetsTotal = TargetPool360::GetTotalCount();
        if (targetsTotal > 0 && targetsLeft == 0 && !state.roundClearLogged)
        {
            state.roundClearLogged = true;
            sprintf_s(state.promptText, sizeof(state.promptText),
                "ALL TARGETS CLEARED! SCORE %d  [START] RESTART", TargetPool360::GetScore());
            state.promptTimer = 8.0f;
            Audio360::Play(Audio360::SFX_NOTIFY);
        }

        const SceneLoader360::SceneData& sc = SceneLoader360::GetCurrentScene();
        XMFLOAT3 sunDir   = sc.sunDir;
        XMFLOAT3 sunCol   = sc.sunColor;
        XMFLOAT3 ambCol   = sc.ambient;
        XMFLOAT3 skyZen   = sc.skyZenith;
        XMFLOAT3 skyHor   = sc.skyHorizon;
        XMFLOAT3 fogCol   = sc.fogColor;
        if (state.dayNightActive)
        {
            EvalDayNightAtmosphere(state.sunCycleAngle, sunDir, sunCol, ambCol, skyZen, skyHor, fogCol);
        }

        Audio360::SetListener(state.camPos, state.yaw);
        Audio360::SetOutdoorAmbient(state.sceneIndex != 1);

        // Build camera + frustum planes
        XMMATRIX camWorld, view, proj, viewProj, skyVP;
        XMFLOAT3 right, up, fwd;
        Renderer360::BuildCameraMatrices(
            eyePos, renderPitch, renderYaw, 70.0f, 0.1f, 250.0f,
            camWorld, view, proj, viewProj, skyVP, right, up, fwd, shakeRoll);

        Renderer360::FrustumPlane frustum[6];
        Renderer360::ExtractFrustumPlanes(viewProj, frustum);

        Renderer360::SceneLights lights;
        ZeroMemory(&lights, sizeof(lights));
        lights.camPos      = eyePos;
        lights.camFwd      = fwd;
        lights.nowSec      = state.time;
        lights.weatherMode = 0;
        lights.interior    = 0.0f;
        lights.cfg         = &state.cfg;
        if (sc.lightCount > 0)
        {
            lights.bunkerLampPos = sc.lights[0].pos;
        }

        Renderer360::BeginFrame(skyVP, lights);
        Renderer360::RenderSkybox(skyVP, sunDir, sunCol, skyZen, skyHor);
        Renderer360::SetCustomLighting(sunDir, sunCol, ambCol);
        Renderer360::SetFog(fogCol, sc.fogStart, sc.fogEnd);
        Renderer360::BindCubeGeometry();

        // Render scene boxes (frustum culled + UV-tiled DDS materials + 2 nearest lights)
        int renderedCount = 0;
        int culledCount   = 0;
        for (int i = 0; i < sc.boxCount; ++i)
        {
            const SceneLoader360::BoxDef& bx = sc.boxes[i];
            XMFLOAT3 halfExt(bx.scale.x * 0.5f, bx.scale.y * 0.5f, bx.scale.z * 0.5f);
            if (!Renderer360::IsAabbInFrustum(frustum, bx.pos, halfExt))
            {
                culledCount++;
                continue;
            }
            XMFLOAT3 lp0, lp1, lc0, lc1;
            FLOAT lr0 = 1.0f, lr1 = 1.0f;
            SceneLoader360::SelectTwoNearestLights(bx.pos, lp0, lr0, lc0, lp1, lr1, lc1);
            Renderer360::SetPointLightPair(lp0, lr0, lc0, lp1, lr1, lc1);

            XMMATRIX world = XMMatrixScaling(bx.scale.x, bx.scale.y, bx.scale.z) *
                             XMMatrixTranslation(bx.pos.x, bx.pos.y, bx.pos.z);
            Renderer360::DrawMaterialCube(
                world, XMFLOAT4(bx.color.x, bx.color.y, bx.color.z, 1.0f),
                bx.textureId, bx.uvX, bx.uvY, false);
            renderedCount++;
        }

        // Render .u2m binary meshes (frustum culled + 2 nearest lights + fallback cube)
        for (int i = 0; i < sc.meshCount; ++i)
        {
            const SceneLoader360::MeshDef& md = sc.meshes[i];
            const MeshLoader360::MeshAsset* asset = MeshLoader360::GetMesh(md.meshHandle);
            XMFLOAT3 center = md.pos;
            XMFLOAT3 halfExt(md.scale.x * 0.5f, md.scale.y * 0.5f, md.scale.z * 0.5f);
            if (asset)
            {
                halfExt.x = (asset->boundsMax.x - asset->boundsMin.x) * 0.5f * md.scale.x;
                halfExt.y = (asset->boundsMax.y - asset->boundsMin.y) * 0.5f * md.scale.y;
                halfExt.z = (asset->boundsMax.z - asset->boundsMin.z) * 0.5f * md.scale.z;
                center.x += (asset->boundsMax.x + asset->boundsMin.x) * 0.5f * md.scale.x;
                center.y += (asset->boundsMax.y + asset->boundsMin.y) * 0.5f * md.scale.y;
                center.z += (asset->boundsMax.z + asset->boundsMin.z) * 0.5f * md.scale.z;
            }
            if (!Renderer360::IsAabbInFrustum(frustum, center, halfExt))
            {
                culledCount++;
                continue;
            }
            XMFLOAT3 lp0, lp1, lc0, lc1;
            FLOAT lr0 = 1.0f, lr1 = 1.0f;
            SceneLoader360::SelectTwoNearestLights(center, lp0, lr0, lc0, lp1, lr1, lc1);
            Renderer360::SetPointLightPair(lp0, lr0, lc0, lp1, lr1, lc1);

            XMMATRIX mw = XMMatrixScaling(md.scale.x, md.scale.y, md.scale.z) *
                          XMMatrixRotationY(md.rotY) *
                          XMMatrixTranslation(md.pos.x, md.pos.y, md.pos.z);
            if (asset)
            {
                Renderer360::DrawMeshAsset(
                    *asset, mw, XMFLOAT4(md.color.x, md.color.y, md.color.z, 1.0f),
                    md.textureId, 1.0f, 1.0f, false);
            }
            else
            {
                Renderer360::BindCubeGeometry();
                Renderer360::DrawMaterialCube(
                    mw, XMFLOAT4(md.color.x, md.color.y, md.color.z, 1.0f),
                    md.textureId, 1.0f, 1.0f, false);
            }
            renderedCount++;
        }

        // Re-bind unit cube geometry for lights, interactive targets & spark particles
        Renderer360::BindCubeGeometry();
        for (int i = 0; i < sc.lightCount; ++i)
        {
            const SceneLoader360::PointLightDef& pl = sc.lights[i];
            if (!Renderer360::IsAabbInFrustum(frustum, pl.pos, XMFLOAT3(0.3f, 0.3f, 0.3f)))
            {
                culledCount++;
                continue;
            }
            FLOAT pulse = 0.90f + 0.10f * sinf(state.time * 2.5f + (FLOAT)i);
            XMMATRIX lw = XMMatrixScaling(0.36f, 0.36f, 0.36f) *
                          XMMatrixTranslation(pl.pos.x, pl.pos.y, pl.pos.z);
            Renderer360::DrawMaterialCube(
                lw, XMFLOAT4(pl.color.x * pulse, pl.color.y * pulse, pl.color.z * pulse, 1.0f),
                -1, 1.0f, 1.0f, true);
            renderedCount++;
        }

        TargetPool360::Render(Renderer360::DrawDynamicCube, state.time);
        ParticlePool360::Render(Renderer360::DrawDynamicCube);

        QueryPerformanceCounter(&cpuT1);
        FLOAT cpuMs = (FLOAT)((cpuT1.QuadPart - cpuT0.QuadPart) * invFreq * 1000.0);

        Hud360::HudState hs;
        ZeroMemory(&hs, sizeof(hs));
        hs.fps               = smoothFps;
        hs.frameMs           = smoothFrameMs;
        hs.playerPos         = state.camPos;
        hs.health            = 100.0f;
        hs.maxHealth         = 100.0f;
        hs.spreadHeat        = state.spreadHeat + clampedMag * 0.14f;
        hs.hitMarkerTimer    = state.hitMarkerTimer;
        hs.hitMarkerHeadshot = state.hitMarkerKill;
        hs.showGameHud       = (targetsTotal > 0);
        hs.score             = TargetPool360::GetScore();
        hs.combo             = TargetPool360::GetCombo();
        hs.targetsLeft       = targetsLeft;
        hs.targetsTotal      = targetsTotal;
        strcpy_s(hs.locationName, sizeof(hs.locationName), "U2RAY  [RT] FIRE [A] JUMP [X] SKY [Y] SCENE [BACK] DBG");
        hs.locationTimer = 1.0f;
        if (state.promptTimer > 0.0f)
        {
            hs.showPrompt = true;
            strcpy_s(hs.promptText, sizeof(hs.promptText), state.promptText);
        }
        Renderer360::RenderHud(hs);
        Renderer360::EndFrame(true);

        DWORD calls = 0, tris = 0;
        FLOAT presentMs = 0.0f;
        Renderer360::TakeFrameStats(calls, tris, presentMs);

        smoothCpuMs = LerpF(smoothCpuMs, cpuMs, telA);
        smoothGpuMs = LerpF(smoothGpuMs, presentMs, telA);

        DebugOverlay360::Update(
            rawDt, smoothFps, smoothFrameMs, "U2Ray Engine",
            state.camPos, state.yaw, state.pitch, calls, tris);
        DebugOverlay360::SetFrameDetails(
            smoothCpuMs, smoothGpuMs, sc.name, renderedCount, culledCount);
    }
}
