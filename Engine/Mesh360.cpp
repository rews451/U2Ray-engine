// ============================================================================
// Mesh360.cpp — Dedicated Per-Asset Big-Endian .m360 Loader & Validator (D3D9)
// - Each .m360 owns an exact-sized VB/IB locked with Offset=0, Size=0
// - Validates finite vertex coords/normals/UVs and index < vertexCount on CPU
// - Strictly zero heap allocations; missing/corrupt files return -1 fallback
// ============================================================================

#include <xtl.h>
#include <math.h>
#include "Engine/Mesh360.h"
#include "Engine/LevelTypes.h"
#include "Engine/Log360.h"

namespace Mesh360
{
    struct MeshVertex
    {
        FLOAT x, y, z;
        FLOAT nx, ny, nz;
        FLOAT u, v;
    };

    static const UINT MAX_MESH_VERTS   = 65535u;
    static const UINT MAX_MESH_INDICES = 196608u;
    static const UINT READ_BUF_BYTES   = 2u * 1024u * 1024u; // 2 MB static read buffer

    static IDirect3DDevice9* g_Device     = NULL;
    static MeshAsset         g_Assets[MAX_MESH_ASSETS];
    static int               g_AssetCount = 0;
    static BYTE              g_ReadBuf[READ_BUF_BYTES];

    static bool StrEqNoCaseLocal(const char* a, const char* b)
    {
        while (*a && *b)
        {
            char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + ('a' - 'A')) : *a;
            char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + ('a' - 'A')) : *b;
            if (ca != cb) return false;
            ++a;
            ++b;
        }
        return (*a == '\0' && *b == '\0');
    }

    static bool IsFiniteBounded(FLOAT val, FLOAT absLimit)
    {
        return (val == val) && (val > -absLimit) && (val < absLimit);
    }

    bool Init(IDirect3DDevice9* dev)
    {
        if (!dev) return false;
        g_Device     = dev;
        g_AssetCount = 0;
        ZeroMemory(g_Assets, sizeof(g_Assets));
        return true;
    }

    void Shutdown()
    {
        for (int i = 0; i < MAX_MESH_ASSETS; ++i)
        {
            if (g_Assets[i].ib) { g_Assets[i].ib->Release(); g_Assets[i].ib = NULL; }
            if (g_Assets[i].vb) { g_Assets[i].vb->Release(); g_Assets[i].vb = NULL; }
            g_Assets[i].valid = false;
        }
        g_Device     = NULL;
        g_AssetCount = 0;
    }

    int LoadM360(const char* path)
    {
        if (!g_Device || !path || !path[0])
        {
            return -1;
        }

        for (int i = 0; i < g_AssetCount; ++i)
        {
            if (g_Assets[i].valid && StrEqNoCaseLocal(g_Assets[i].path, path))
            {
                return i;
            }
        }

        if (g_AssetCount >= MAX_MESH_ASSETS)
        {
            Log360::Write("[MESH][WARN] Mesh table full (%d), cannot load %s", MAX_MESH_ASSETS, path);
            return -1;
        }

        HANDLE hFile = CreateFileA(
            path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            Log360::Write("[MESH][WARN] Missing %s -> using proxy box fallback", path);
            return -1;
        }

        DWORD fileSize = GetFileSize(hFile, NULL);
        if (fileSize < sizeof(Mesh360Header) || fileSize > READ_BUF_BYTES)
        {
            CloseHandle(hFile);
            Log360::Write("[MESH][WARN] Invalid file size (%lu) in %s -> fallback", (unsigned long)fileSize, path);
            return -1;
        }

        DWORD bytesRead = 0;
        BOOL ok = ReadFile(hFile, g_ReadBuf, fileSize, &bytesRead, NULL);
        CloseHandle(hFile);
        if (!ok || bytesRead != fileSize)
        {
            Log360::Write("[MESH][WARN] ReadFile failed for %s -> fallback", path);
            return -1;
        }

        const Mesh360Header* hdr = (const Mesh360Header*)g_ReadBuf;
        if (hdr->magic != MESH360_MAGIC || hdr->version != MESH360_VERSION)
        {
            Log360::Write("[MESH][WARN] Bad magic/version in %s (0x%08X v%lu) -> fallback",
                path, hdr->magic, (unsigned long)hdr->version);
            return -1;
        }

        if (hdr->vertexCount == 0 || hdr->vertexCount > MAX_MESH_VERTS ||
            hdr->indexCount < 3 || hdr->indexCount > MAX_MESH_INDICES || (hdr->indexCount % 3) != 0)
        {
            Log360::Write("[MESH][WARN] Invalid vertex/index count in %s -> fallback", path);
            return -1;
        }

        DWORD vbBytes = hdr->vertexCount * (DWORD)sizeof(MeshVertex);
        DWORD ibBytes = hdr->indexCount  * (DWORD)sizeof(WORD);
        DWORD expectedSize = (DWORD)sizeof(Mesh360Header) + vbBytes + ibBytes;
        if (expectedSize > fileSize)
        {
            Log360::Write("[MESH][WARN] Truncated mesh payload in %s -> fallback", path);
            return -1;
        }

        const MeshVertex* verts = (const MeshVertex*)(g_ReadBuf + sizeof(Mesh360Header));
        const WORD*       idxs  = (const WORD*)(g_ReadBuf + sizeof(Mesh360Header) + vbBytes);

        // Strict CPU verification of every vertex and index before allocating GPU buffers
        FLOAT minX = 1e6f, minY = 1e6f, minZ = 1e6f;
        FLOAT maxX = -1e6f, maxY = -1e6f, maxZ = -1e6f;
        for (DWORD vi = 0; vi < hdr->vertexCount; ++vi)
        {
            const MeshVertex& v = verts[vi];
            if (!IsFiniteBounded(v.x, 500.0f) || !IsFiniteBounded(v.y, 500.0f) || !IsFiniteBounded(v.z, 500.0f) ||
                !IsFiniteBounded(v.nx, 1e3f)  || !IsFiniteBounded(v.ny, 1e3f)  || !IsFiniteBounded(v.nz, 1e3f) ||
                !IsFiniteBounded(v.u, 1e3f)   || !IsFiniteBounded(v.v, 1e3f))
            {
                Log360::Write("[MESH][WARN] Corrupt vertex[%lu] in %s -> fallback", (unsigned long)vi, path);
                return -1;
            }
            if (v.x < minX) minX = v.x;
            if (v.y < minY) minY = v.y;
            if (v.z < minZ) minZ = v.z;
            if (v.x > maxX) maxX = v.x;
            if (v.y > maxY) maxY = v.y;
            if (v.z > maxZ) maxZ = v.z;
        }

        WORD maxIdx = 0;
        for (DWORD ii = 0; ii < hdr->indexCount; ++ii)
        {
            WORD idx = idxs[ii];
            if ((DWORD)idx >= hdr->vertexCount)
            {
                Log360::Write("[MESH][WARN] Out-of-bounds index[%lu]=%u (verts=%lu) in %s -> fallback",
                    (unsigned long)ii, (UINT)idx, (unsigned long)hdr->vertexCount, path);
                return -1;
            }
            if (idx > maxIdx) maxIdx = idx;
        }

        IDirect3DVertexBuffer9* vb = NULL;
        IDirect3DIndexBuffer9*  ib = NULL;
        HRESULT hr = g_Device->CreateVertexBuffer(vbBytes, 0, 0, D3DPOOL_DEFAULT, &vb, NULL);
        if (FAILED(hr) || !vb)
        {
            Log360::Write("[MESH][WARN] CreateVertexBuffer failed for %s (0x%08X) -> fallback", path, hr);
            return -1;
        }

        hr = g_Device->CreateIndexBuffer(ibBytes, 0, D3DFMT_INDEX16, D3DPOOL_DEFAULT, &ib, NULL);
        if (FAILED(hr) || !ib)
        {
            vb->Release();
            Log360::Write("[MESH][WARN] CreateIndexBuffer failed for %s (0x%08X) -> fallback", path, hr);
            return -1;
        }

        VOID* pVbDst = NULL;
        vb->Lock(0, 0, &pVbDst, 0);
        memcpy(pVbDst, verts, vbBytes);
        vb->Unlock();

        VOID* pIbDst = NULL;
        ib->Lock(0, 0, &pIbDst, 0);
        memcpy(pIbDst, idxs, ibBytes);
        ib->Unlock();

        int handle = g_AssetCount++;
        MeshAsset& asset  = g_Assets[handle];
        strncpy_s(asset.path, sizeof(asset.path), path, _TRUNCATE);
        asset.valid       = true;
        asset.vb          = vb;
        asset.ib          = ib;
        asset.vertexCount = hdr->vertexCount;
        asset.primCount   = hdr->indexCount / 3u;
        asset.boundsMin   = XMFLOAT3(minX, minY, minZ);
        asset.boundsMax   = XMFLOAT3(maxX, maxY, maxZ);
        asset.materialTag = (hdr->materialTag <= (DWORD)MAT_FLESH) ? (SurfaceMat)hdr->materialTag : MAT_METAL;

        Log360::Write(
            "[MESH] Verified .m360 #%d (%u verts, %u tris, pos=[%.2f..%.2f, %.2f..%.2f, %.2f..%.2f], maxIdx=%u/%u): %s",
            handle, asset.vertexCount, asset.primCount,
            minX, maxX, minY, maxY, minZ, maxZ,
            (UINT)maxIdx, (UINT)(asset.vertexCount - 1u), path);
        return handle;
    }

    const MeshAsset* GetAsset(int handle)
    {
        if (handle < 0 || handle >= g_AssetCount || !g_Assets[handle].valid)
        {
            return NULL;
        }
        return &g_Assets[handle];
    }

    void BindMesh(IDirect3DDevice9* dev, int handle)
    {
        const MeshAsset* asset = GetAsset(handle);
        if (!dev || !asset || !asset->vb || !asset->ib) return;
        dev->SetStreamSource(0, asset->vb, 0, sizeof(MeshVertex));
        dev->SetIndices(asset->ib);
    }

    int GetLoadedCount()
    {
        return g_AssetCount;
    }

    UINT GetTotalTriangles()
    {
        UINT sum = 0;
        for (int i = 0; i < g_AssetCount; ++i)
        {
            if (g_Assets[i].valid) sum += g_Assets[i].primCount;
        }
        return sum;
    }
}
