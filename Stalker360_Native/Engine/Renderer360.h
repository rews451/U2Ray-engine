#pragma once
#include <xtl.h>
#include <xboxmath.h>
#include "Engine/LevelTypes.h"
#include "Engine/Textures360.h"
#include "Engine/Hud360.h"

namespace Renderer360
{
    static const UINT SCREEN_W = 1280;
    static const UINT SCREEN_H = 720;
    static const int  MAX_STATIC_BATCH_BOXES   = MAX_LEVEL_BOXES;
    static const int  MAX_RENDER_MESH_INSTANCES = MAX_LEVEL_MESHES;
    static const int  MAX_STATIC_BATCH_RUNS    = 128;

    struct SceneLights
    {
        XMFLOAT3 camPos;
        XMFLOAT3 camFwd;
        FLOAT    nowSec;
        bool     flashlightOn;
        bool     muzzleFlashOn;
        int      weatherMode;
        XMFLOAT3 bunkerLampPos;
        XMFLOAT3 campfirePos;
        // 0 = outdoor, 1 = deep interior (bunker): damps sun / ambient / fog, lamp leads
        FLOAT    interior;
        const GameConfig* cfg;
    };

    bool Init();
    void Shutdown();

    // Static world geometry batching (called during scene init/rebuild)
    void ClearStaticBoxes();
    void AddStaticBox(const LevelBoxDef& def);
    void BuildStaticBatches();

    // Custom .m360 mesh instances (zero-alloc fixed pool)
    void ClearMeshInstances();
    void AddMeshInstance(int meshHandle, int texSlot, const XMMATRIX& world, const XMFLOAT4& color);

    // Camera matrices helper
    void BuildCameraMatrices(
        const XMFLOAT3& eyePos,
        FLOAT pitch,
        FLOAT yaw,
        FLOAT fovDeg,
        FLOAT nearZ,
        FLOAT farZ,
        XMMATRIX& outCamWorld,
        XMMATRIX& outView,
        XMMATRIX& outProj,
        XMMATRIX& outViewProj,
        XMMATRIX& outSkyViewProj,
        XMFLOAT3& outRight,
        XMFLOAT3& outUp,
        XMFLOAT3& outFwd,
        FLOAT rollRad = 0.0f);

    // Bullet wallmarks: fixed ring buffer (MAX_DECALS), zero-alloc, drawn after the world
    void AddDecal(const XMFLOAT3& pos, const XMFLOAT3& normal, SurfaceMat mat);
    void ClearDecals();

    // Frame rendering passes
    void BeginShadowPass(const SceneLights& lights);
    void DrawShadowCube(const XMMATRIX& world, const XMFLOAT4& color, bool emissive);
    void EndShadowPass();
    void BeginFrame(const XMMATRIX& skyViewProj, const SceneLights& lights);
    // drawTerrain=false inside interiors (bunker / stairs): the heightmap ground
    // would be fully occluded there, its vertices are pure frame-time loss.
    void RenderWorldStatic(const XMMATRIX& viewProj, bool drawTerrain = true);
    void DrawDynamicCube(const XMMATRIX& world, const XMFLOAT4& color, bool emissive);

    // Re-binds the world shaders + unit cube buffers (after a renderer that changed
    // the stream source), so DrawDynamicCube stays valid inside the world pass.
    void BindCubeGeometry();
    void RenderParticles(const XMMATRIX& viewProj, const XMFLOAT3& camRight, const XMFLOAT3& camUp, const XMFLOAT3& camPos);

    void BeginViewmodelPass();
    void DrawViewmodelCube(
        const XMMATRIX& partViewSpace,
        const XMMATRIX& camWorld,
        const XMMATRIX& vmProj,
        const XMFLOAT4& color,
        TextureId tex,
        FLOAT uvX,
        FLOAT uvY,
        bool emissive);

    void RenderHud(const Hud360::HudState& state);
    void EndFrame(bool captureStream);

    // XENRAY splash intro (STATE_SPLASH_INTRO): one big 1280x720 logo inside a pow2
    // .t360 (DXT1, up to 2048x1024). Loaded before the heavy Cordon load, drawn
    // unlit full-screen with an alpha fade, released when the splash is done.
    IDirect3DTexture9* LoadSplashTexture(const char* path);
    void ReleaseSplashTexture(IDirect3DTexture9*& tex);
    void RenderSplash(IDirect3DTexture9* tex, FLOAT alpha);

    // STATE_MAIN_MENU: dark backdrop (menu_bg.t360 through the same .t360 loader,
    // or a smooth built-in dark-gray gradient when the file is absent) + the
    // Hud360 amber-gray text block on top.
    void RenderMainMenu(IDirect3DTexture9* bgTex, const Hud360::MainMenuState& state);

    IDirect3DDevice9* GetDevice();
    int GetStaticBatchCount();

    // [PERF] frame draw statistics for the Main-loop profile log: the renderer
    // counts its own draws (shadow, sky, static world, decals, cubes, viewmodel);
    // external renderers (real Cordon chunks, NPC meshes) report via AddFrameStats.
    // Batched HUD quads are not counted. TakeFrameStats reads and resets.
    void AddFrameStats(int calls, int prims);
    void TakeFrameStats(DWORD& outCalls, DWORD& outTris, FLOAT& outPresentMs);

    // Shadow pass state for external dynamic casters (CordonNpc360)
    bool      IsShadowReady();
    XMMATRIX  GetLightViewProj();

    // Runtime atmosphere preset controls (zero-alloc, applied in BeginFrame)
    int         GetAtmoPreset();        // 0=morning, 1=day, 2=overcast, 3=evening
    const char* GetAtmoPresetName();
    void        SetAtmoPreset(int preset);
    FLOAT       GetFogEnd();
    void        SetFogEnd(FLOAT fogEnd);
}
