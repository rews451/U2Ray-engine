#pragma once
#include <xtl.h>
#include <xboxmath.h>
#include "Engine/Physics360.h"

namespace Mesh360
{
    static const int MAX_MESH_ASSETS = 64;

    struct MeshAsset
    {
        char                    path[96];
        bool                    valid;
        IDirect3DVertexBuffer9* vb;
        IDirect3DIndexBuffer9*  ib;
        UINT                    vertexCount;
        UINT                    primCount;
        XMFLOAT3                boundsMin;
        XMFLOAT3                boundsMax;
        SurfaceMat              materialTag;
    };

    bool Init(IDirect3DDevice9* dev);
    void Shutdown();

    // Load Big-Endian .m360 into its own dedicated GPU VB/IB (deduplicated by path).
    // Validates all vertex floats and every index (< vertexCount) before GPU upload.
    // Returns asset handle [0..MAX_MESH_ASSETS-1], or -1 on missing/corrupt file.
    int  LoadM360(const char* path);

    const MeshAsset* GetAsset(int handle);
    void BindMesh(IDirect3DDevice9* dev, int handle);

    int  GetLoadedCount();
    UINT GetTotalTriangles();
}
