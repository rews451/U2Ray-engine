#pragma once
#include <xtl.h>
#include <xboxmath.h>

// ============================================================================
// SceneLoader360.h — Zero-Alloc .u2s Scene Format Loader (U2Ray Engine)
// Supported directives:
//   ambient r g b
//   sun dirX dirY dirZ r g b
//   sky zenithR zenithG zenithB horizonR horizonG horizonB
//   fog r g b start end
//   point_light x y z range r g b
//   box x y z sx sy sz r g b [texture_id]
//   mesh x y z sx sy sz rotY r g b path.u2m [texture_id]
//   target x y z scale hp [mode]
//   spawn x y z
// ============================================================================

namespace SceneLoader360
{
    static const int MAX_SCENE_BOXES  = 64;
    static const int MAX_SCENE_LIGHTS = 8;
    static const int MAX_SCENE_MESHES = 32;

    struct PointLightDef
    {
        XMFLOAT3 pos;
        FLOAT    range;
        XMFLOAT3 color;
    };

    struct BoxDef
    {
        XMFLOAT3 pos;
        XMFLOAT3 scale;
        XMFLOAT3 color;
        int      textureId; // -1 = untextured (1x1 fallback), 0..5 = TextureManager360::TexSlot
        FLOAT    uvX;
        FLOAT    uvY;
    };

    struct MeshDef
    {
        XMFLOAT3 pos;
        XMFLOAT3 scale;
        FLOAT    rotY;
        XMFLOAT3 color;
        char     path[96];
        int      meshHandle; // handle from MeshLoader360 (-1 -> fallback box)
        int      textureId;
    };

    struct SceneData
    {
        char          name[48];
        XMFLOAT3      ambient;
        XMFLOAT3      sunDir;
        XMFLOAT3      sunColor;
        XMFLOAT3      skyZenith;
        XMFLOAT3      skyHorizon;
        XMFLOAT3      fogColor;
        FLOAT         fogStart;
        FLOAT         fogEnd;
        XMFLOAT3      spawnPos;
        int           lightCount;
        PointLightDef lights[MAX_SCENE_LIGHTS];
        int           boxCount;
        BoxDef        boxes[MAX_SCENE_BOXES];
        int           meshCount;
        MeshDef       meshes[MAX_SCENE_MESHES];
    };

    bool LoadScene(const char* path, int fallbackPresetId);
    const SceneData& GetCurrentScene();
    const char* GetCurrentSceneName();
    void SelectTwoNearestLights(
        const XMFLOAT3& targetPos,
        XMFLOAT3& outPos0, FLOAT& outRange0, XMFLOAT3& outCol0,
        XMFLOAT3& outPos1, FLOAT& outRange1, XMFLOAT3& outCol1);
}
