#pragma once
#include <xtl.h>
#include <xboxmath.h>

// ============================================================================
// MeshLoader360.h — Zero-Alloc Binary .u2m Mesh Loader (Xbox 360 / PowerPC)
// Big-endian binary format:
//   Header (40 bytes):
//     char   magic[4]       = "U2M1"
//     UINT32 version        = 1
//     UINT32 vertexCount
//     UINT32 indexCount
//     FLOAT  boundsMin[3]
//     FLOAT  boundsMax[3]
//   Vertices (vertexCount * 32 bytes):
//     FLOAT  pos[3], normal[3], uv[2]
//   Indices (indexCount * 2 bytes):
//     UINT16 indices[indexCount]
// ============================================================================

namespace MeshLoader360
{
    static const int MAX_MESHES = 16;

    struct MeshVertex
    {
        FLOAT x, y, z;
        FLOAT nx, ny, nz;
        FLOAT u, v;
    };

    struct MeshAsset
    {
        bool                    loaded;
        char                    path[96];
        IDirect3DVertexBuffer9* vb;
        IDirect3DIndexBuffer9*  ib;
        UINT32                  vertexCount;
        UINT32                  indexCount;
        UINT32                  primCount;
        XMFLOAT3                boundsMin;
        XMFLOAT3                boundsMax;
    };

    void Init(IDirect3DDevice9* dev);
    void Shutdown();
    void UnloadAll();

    // Loads .u2m (cached by path). Returns handle [0..MAX_MESHES-1], or -1 on error.
    int LoadMesh(const char* path);
    const MeshAsset* GetMesh(int handle);
    int GetLoadedCount();
}
