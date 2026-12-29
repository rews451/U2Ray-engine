#pragma once
#include <xtl.h>
#include <xboxmath.h>

// ============================================================================
// Skinning360.h — Skeletal Skinning Foundation (.a360 PowerPC Big-Endian)
// Up to 64 bones per skeleton, 4 bone weights per vertex, CPU palette eval.
// Safely falls back to procedural NpcAnim360 poses when no .a360 file exists.
// ============================================================================

namespace Skinning360
{
    static const int    MAX_BONES   = 64;
    static const DWORD  A360_MAGIC  = 0x41333630u; // 'A360'
    static const DWORD  A360_VER    = 1u;

    #pragma pack(push, 1)
    struct SkinHeader360
    {
        UINT32 magic;       // 'A360'
        UINT32 version;     // A360_VER
        UINT32 boneCount;   // <= MAX_BONES
        UINT32 frameCount;
        FLOAT  fps;
    };

    struct SkinnedVertexWeight360
    {
        UINT8 boneIdx[4];
        FLOAT weight[4];
    };
    #pragma pack(pop)

    struct BoneDef360
    {
        int        parentIndex;   // -1 for root
        XMFLOAT4X4 localBind;
        XMFLOAT4X4 invBindPose;
    };

    struct SkeletonClip360
    {
        bool       loaded;
        int        boneCount;
        int        frameCount;
        FLOAT      fps;
        BoneDef360 bones[MAX_BONES];
        XMFLOAT4X4 palette[MAX_BONES];
    };

    // CPU-safe hierarchical bone palette computation:
    //   global[i] = local[i] * global[parent[i]]
    //   outPalette[i] = invBind[i] * global[i]
    void EvaluateBonePalette(
        const BoneDef360* bones,
        int boneCount,
        const XMFLOAT4X4* localPoses,
        XMFLOAT4X4* outPalette);

    // Validates and loads .a360 header/skeleton if present.
    // Returns false silently (fallback to NpcAnim360) if file is missing.
    bool LoadClipA360(const char* path, SkeletonClip360& outClip);
}
