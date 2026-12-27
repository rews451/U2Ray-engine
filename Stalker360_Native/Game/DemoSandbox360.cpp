// ============================================================================
// DemoSandbox360.cpp — Standalone U2Ray Engine Sandbox (zero STALKER deps)
// Controls: LS move, RS look, RT raycast test, Back debug overlay
// ============================================================================

#include <xtl.h>
#include <xboxmath.h>
#include <math.h>
#include <stdio.h>
#include "Game/DemoSandbox360.h"
#include "Engine/SceneFormat360.h"
#include "Engine/Entity360.h"
#include "Engine/Physics360.h"
#include "Engine/Renderer360.h"
#include "Engine/Input360.h"
#include "Engine/Hud360.h"
#include "Engine/DebugOverlay360.h"
#include "Engine/LevelTypes.h"
#include "Engine/Log360.h"

static DemoSandbox360 g_SandboxInstance;

namespace
{
    static SceneFormat360::SceneDesc360 g_Scene;
    static XMFLOAT3   g_CamPos(0.0f, 1.7f, -9.0f);
    static FLOAT      g_CamYaw    = 0.0f;
    static FLOAT      g_CamPitch  = -0.08f;
    static FLOAT      g_Time      = 0.0f;
    static GameConfig g_Cfg;
    static bool       g_HasHit    = false;
    static int        g_LastHitId = -1;
    static FLOAT      g_LastDist  = 0.0f;

    static void LoadFallbackScene()
    {
        SceneFormat360::Reset(g_Scene);
        g_Scene.spawn.valid = true;
        g_Scene.spawn.pos   = XMFLOAT3(0.0f, 1.8f, -10.0f);
        g_Scene.spawn.yaw   = 0.0f;

        g_Scene.boxCount = 4;
        g_Scene.boxes[0].id = 0; g_Scene.boxes[0].pos = XMFLOAT3(-3.0f, 1.0f,  0.0f); g_Scene.boxes[0].scale = XMFLOAT3(1.5f, 2.0f, 1.5f); g_Scene.boxes[0].color = XMFLOAT3(0.85f, 0.25f, 0.22f);
        g_Scene.boxes[1].id = 1; g_Scene.boxes[1].pos = XMFLOAT3( 0.0f, 1.2f,  2.5f); g_Scene.boxes[1].scale = XMFLOAT3(1.6f, 1.6f, 1.6f); g_Scene.boxes[1].color = XMFLOAT3(0.24f, 0.78f, 0.36f);
        g_Scene.boxes[2].id = 2; g_Scene.boxes[2].pos = XMFLOAT3( 3.2f, 1.0f,  0.0f); g_Scene.boxes[2].scale = XMFLOAT3(1.4f, 2.0f, 1.4f); g_Scene.boxes[2].color = XMFLOAT3(0.22f, 0.56f, 0.90f);
        g_Scene.boxes[3].id = 3; g_Scene.boxes[3].pos = XMFLOAT3( 0.0f, 0.6f, -3.5f); g_Scene.boxes[3].scale = XMFLOAT3(1.0f, 1.0f, 1.0f); g_Scene.boxes[3].color = XMFLOAT3(0.92f, 0.76f, 0.22f);

        g_Scene.lightCount = 1;
        g_Scene.lights[0].pos       = XMFLOAT3(0.0f, 6.0f, 0.0f);
        g_Scene.lights[0].color     = XMFLOAT3(0.95f, 0.90f, 0.80f);
        g_Scene.lights[0].intensity = 2.0f;

        g_Scene.pickupCount = 1;
        g_Scene.pickups[0].id  = 10;
        strcpy_s(g_Scene.pickups[0].type, sizeof(g_Scene.pickups[0].type), "beacon");
        g_Scene.pickups[0].pos = XMFLOAT3(0.0f, 1.0f, -1.0f);
    }
}

IGame360* DemoSandbox360::GetInstance()
{
    return &g_SandboxInstance;
}

bool DemoSandbox360::OnInit()
{
    ZeroMemory(&g_Cfg, sizeof(g_Cfg));
    g_Cfg.sunR = 0.70f; g_Cfg.sunG = 0.74f; g_Cfg.sunB = 0.78f;
    g_Cfg.ambientR = 0.28f; g_Cfg.ambientG = 0.30f; g_Cfg.ambientB = 0.34f;
    g_Cfg.fogR = 0.14f; g_Cfg.fogG = 0.18f; g_Cfg.fogB = 0.22f;
    g_Cfg.fogDensity = 0.008f;
    g_Cfg.flashlightRange = 30.0f;
    g_Cfg.flashlightIntensity = 2.0f;

    if (!SceneFormat360::Load("game:\\Data\\sandbox_scene.txt", g_Scene))
    {
        LoadFallbackScene();
        Log360::Write("[SANDBOX] Using built-in fallback scene (%d boxes)", g_Scene.boxCount);
    }

    g_CamPos    = g_Scene.spawn.valid ? g_Scene.spawn.pos : XMFLOAT3(0.0f, 1.7f, -9.0f);
    g_CamYaw    = g_Scene.spawn.yaw;
    g_CamPitch  = -0.05f;
    g_Time      = 0.0f;
    g_HasHit    = false;
    g_LastHitId = -1;
    g_LastDist  = 0.0f;

    Entity360::Clear();
    for (int i = 0; i < g_Scene.boxCount; ++i)
    {
        const SceneFormat360::BoxDef& b = g_Scene.boxes[i];
        char nm[32];
        sprintf_s(nm, sizeof(nm), "sb_box_%d", b.id);
        Entity360::CreateEntity(
            nm, b.pos, XMFLOAT3(0.0f, 0.0f, 0.0f), b.scale, -1, -1, Entity360::COLLIDER_AABB);
    }
    Entity360::UpdateWorldMatrices();
    Log360::Write("[SANDBOX] Initialized: %d boxes, %d pickups", g_Scene.boxCount, g_Scene.pickupCount);
    return true;
}

void DemoSandbox360::OnUpdate(float dt)
{
    g_Time += dt;

    FLOAT lx = 0.0f, ly = 0.0f;
    Input360::GetLookStick(0.0f, lx, ly);
    g_CamYaw   += lx * dt * 2.1f;
    g_CamPitch += ly * dt * 1.6f;
    if (g_CamPitch >  1.25f) g_CamPitch =  1.25f;
    if (g_CamPitch < -1.25f) g_CamPitch = -1.25f;

    FLOAT mx = 0.0f, my = 0.0f;
    Input360::GetMoveStick(mx, my);
    const FLOAT speed = Input360::IsHeld(XINPUT_GAMEPAD_LEFT_THUMB) ? 10.0f : 5.5f;
    const FLOAT sinY = sinf(g_CamYaw), cosY = cosf(g_CamYaw);
    g_CamPos.x += (cosY * mx + sinY * my) * speed * dt;
    g_CamPos.z += (-sinY * mx + cosY * my) * speed * dt;

    if (Input360::IsFirePressed())
    {
        const FLOAT cp = cosf(g_CamPitch);
        Physics360::Ray360 ray;
        ray.origin = g_CamPos;
        ray.dir    = XMFLOAT3(sinY * cp, sinf(g_CamPitch), cosY * cp);
        Physics360::RayHit360 hit;
        g_HasHit = Physics360::RaycastScene(ray, 100.0f, hit);
        g_LastHitId = g_HasHit ? hit.hitEntityId : -1;
        g_LastDist  = g_HasHit ? hit.distance : 0.0f;
        Log360::Write("[SANDBOX] Raycast hit=%d id=%d dist=%.2f",
            g_HasHit ? 1 : 0, g_LastHitId, g_LastDist);
    }
}

void DemoSandbox360::OnRender3D()
{
    XMMATRIX camWorld, view, proj, viewProj, skyVP;
    XMFLOAT3 right, up, fwd;
    Renderer360::BuildCameraMatrices(
        g_CamPos, g_CamPitch, g_CamYaw, 70.0f, 0.1f, 250.0f,
        camWorld, view, proj, viewProj, skyVP, right, up, fwd);

    Renderer360::SceneLights lights;
    ZeroMemory(&lights, sizeof(lights));
    lights.camPos      = g_CamPos;
    lights.camFwd      = fwd;
    lights.nowSec      = g_Time;
    lights.weatherMode = 0;
    lights.interior    = 0.0f;
    lights.cfg         = &g_Cfg;
    if (g_Scene.lightCount > 0)
    {
        lights.bunkerLampPos = g_Scene.lights[0].pos;
    }

    Renderer360::BeginFrame(skyVP, lights);
    Renderer360::BindCubeGeometry();

    // Tiled floor slab
    for (int gz = -2; gz <= 2; ++gz)
    {
        for (int gx = -2; gx <= 2; ++gx)
        {
            const bool even = ((gx + gz) & 1) == 0;
            XMFLOAT4 col = even
                ? XMFLOAT4(0.24f, 0.27f, 0.30f, 1.0f)
                : XMFLOAT4(0.18f, 0.20f, 0.23f, 1.0f);
            XMMATRIX tile = XMMatrixScaling(4.0f, 0.2f, 4.0f) *
                            XMMatrixTranslation((FLOAT)gx * 4.0f, -0.1f, (FLOAT)gz * 4.0f);
            Renderer360::DrawDynamicCube(tile, col, false);
        }
    }

    // Scene boxes (box 1 spins smoothly to prove live update loop)
    for (int i = 0; i < g_Scene.boxCount; ++i)
    {
        const SceneFormat360::BoxDef& b = g_Scene.boxes[i];
        XMMATRIX rot = (i == 1)
            ? XMMatrixRotationY(g_Time * 1.1f) * XMMatrixRotationX(g_Time * 0.6f)
            : XMMatrixIdentity();
        XMMATRIX world = XMMatrixScaling(b.scale.x, b.scale.y, b.scale.z) *
                         rot *
                         XMMatrixTranslation(b.pos.x, b.pos.y, b.pos.z);
        Renderer360::DrawDynamicCube(world, XMFLOAT4(b.color.x, b.color.y, b.color.z, 1.0f), false);
    }

    // Scene pickups (bobbing emissive cubes)
    for (int i = 0; i < g_Scene.pickupCount; ++i)
    {
        const SceneFormat360::PickupDef& pk = g_Scene.pickups[i];
        FLOAT bob = sinf(g_Time * 2.8f + (FLOAT)i) * 0.12f;
        XMMATRIX world = XMMatrixScaling(0.45f, 0.45f, 0.45f) *
                         XMMatrixRotationY(g_Time * 2.0f) *
                         XMMatrixTranslation(pk.pos.x, pk.pos.y + bob, pk.pos.z);
        Renderer360::DrawDynamicCube(world, XMFLOAT4(0.95f, 0.80f, 0.25f, 1.0f), true);
    }
}

void DemoSandbox360::OnRenderHUD()
{
    Hud360::HudState hs;
    ZeroMemory(&hs, sizeof(hs));
    hs.health    = 100.0f;
    hs.maxHealth = 100.0f;
    hs.stamina   = 100.0f;
    hs.maxStamina = 100.0f;
    strcpy_s(hs.locationName, sizeof(hs.locationName), "U2Ray Sandbox  [LS] Move [RS] Look [RT] Ray [BACK] DBG");
    hs.locationTimer = 1.0f;
    Renderer360::RenderHud(hs);
}

void DemoSandbox360::OnShutdown()
{
    Log360::Write("[SANDBOX] Shutdown");
}

const char* DemoSandbox360::GetName() const
{
    return "U2Ray Sandbox";
}

void DemoSandbox360::GetCameraState(float& outX, float& outY, float& outZ, float& outYaw, float& outPitch)
{
    outX     = g_CamPos.x;
    outY     = g_CamPos.y;
    outZ     = g_CamPos.z;
    outYaw   = g_CamYaw;
    outPitch = g_CamPitch;
}
