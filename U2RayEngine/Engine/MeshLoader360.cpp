// ============================================================================
// MeshLoader360.cpp — Binary .u2m Mesh Loader (Xbox 360 PowerPC Big-Endian)
// Fixed pool of MAX_MESHES (16). No allocations in frame loop.
// ============================================================================

#include <xtl.h>
#include <string.h>
#include "Engine/MeshLoader360.h"
#include "Engine/Log360.h"

namespace MeshLoader360
{
    static const UINT32 U2M_MAGIC         = 0x55324D31u; // "U2M1" big-endian
    static const UINT32 U2M_VERSION       = 1u;
    static const UINT32 MAX_FILE_BYTES    = 512u * 1024u;
    static const UINT32 MAX_MESH_VERTS    = 16384u;
    static const UINT32 MAX_MESH_INDICES  = 49152u;

    struct U2mHeader
    {
        UINT32 magic;
        UINT32 version;
        UINT32 vertexCount;
        UINT32 indexCount;
        FLOAT  boundsMin[3];
        FLOAT  boundsMax[3];
    };

    static IDirect3DDevice9* g_Device      = NULL;
    static MeshAsset         g_Meshes[MAX_MESHES];
    static BYTE              g_ReadBuf[MAX_FILE_BYTES];

    static int FindByPath(const char* path)
    {
        for (int i = 0; i < MAX_MESHES; ++i)
        {
            if (g_Meshes[i].loaded && _stricmp(g_Meshes[i].path, path) == 0)
            {
                return i;
            }
        }
        return -1;
    }

    static int FindFreeSlot()
    {
        for (int i = 0; i < MAX_MESHES; ++i)
        {
            if (!g_Meshes[i].loaded) return i;
        }
        return -1;
    }

    void Init(IDirect3DDevice9* dev)
    {
        UnloadAll();
        g_Device = dev;
        ZeroMemory(g_Meshes, sizeof(g_Meshes));
    }

    void UnloadAll()
    {
        for (int i = 0; i < MAX_MESHES; ++i)
        {
            if (g_Meshes[i].vb) { g_Meshes[i].vb->Release(); g_Meshes[i].vb = NULL; }
            if (g_Meshes[i].ib) { g_Meshes[i].ib->Release(); g_Meshes[i].ib = NULL; }
            g_Meshes[i].loaded      = false;
            g_Meshes[i].vertexCount = 0;
            g_Meshes[i].indexCount  = 0;
            g_Meshes[i].primCount   = 0;
            g_Meshes[i].path[0]     = '\0';
        }
    }

    void Shutdown()
    {
        UnloadAll();
        g_Device = NULL;
    }

    int LoadMesh(const char* path)
    {
        if (!g_Device || !path || !path[0]) return -1;

        int existing = FindByPath(path);
        if (existing >= 0) return existing;

        int slot = FindFreeSlot();
        if (slot < 0)
        {
            Log360::Write("[MESH] Pool full (MAX_MESHES=%d), cannot load %s", MAX_MESHES, path);
            return -1;
        }

        HANDLE hFile = CreateFileA(
            path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            Log360::Write("[MESH] Missing .u2m (fallback active): %s", path);
            return -1;
        }

        DWORD fileSize = GetFileSize(hFile, NULL);
        if (fileSize == INVALID_FILE_SIZE || fileSize < sizeof(U2mHeader) || fileSize > MAX_FILE_BYTES)
        {
            CloseHandle(hFile);
            Log360::Write("[MESH] Invalid file size (%lu): %s", (unsigned long)fileSize, path);
            return -1;
        }

        DWORD bytesRead = 0;
        BOOL ok = ReadFile(hFile, g_ReadBuf, fileSize, &bytesRead, NULL);
        CloseHandle(hFile);
        if (!ok || bytesRead < sizeof(U2mHeader))
        {
            Log360::Write("[MESH] Read failed: %s", path);
            return -1;
        }

        // PowerPC Xbox 360 is natively big-endian — matches .u2m big-endian layout directly
        const U2mHeader* hdr = (const U2mHeader*)g_ReadBuf;
        if (hdr->magic != U2M_MAGIC || hdr->version != U2M_VERSION)
        {
            Log360::Write("[MESH] Bad magic/version (0x%08X v%u): %s",
                (unsigned)hdr->magic, (unsigned)hdr->version, path);
            return -1;
        }

        if (hdr->vertexCount == 0 || hdr->indexCount < 3 ||
            hdr->vertexCount > MAX_MESH_VERTS || hdr->indexCount > MAX_MESH_INDICES ||
            (hdr->indexCount % 3u) != 0u)
        {
            Log360::Write("[MESH] Invalid counts (v=%u i=%u): %s",
                (unsigned)hdr->vertexCount, (unsigned)hdr->indexCount, path);
            return -1;
        }

        const UINT32 vbBytes = hdr->vertexCount * sizeof(MeshVertex);
        const UINT32 ibBytes = hdr->indexCount * sizeof(WORD);
        const UINT32 needBytes = sizeof(U2mHeader) + vbBytes + ibBytes;
        if (bytesRead < needBytes)
        {
            Log360::Write("[MESH] Truncated .u2m (got=%lu need=%u): %s",
                (unsigned long)bytesRead, (unsigned)needBytes, path);
            return -1;
        }

        IDirect3DVertexBuffer9* vb = NULL;
        IDirect3DIndexBuffer9*  ib = NULL;
        if (FAILED(g_Device->CreateVertexBuffer(vbBytes, D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &vb, NULL)) || !vb)
        {
            Log360::Write("[MESH] CreateVertexBuffer failed: %s", path);
            return -1;
        }
        if (FAILED(g_Device->CreateIndexBuffer(ibBytes, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_DEFAULT, &ib, NULL)) || !ib)
        {
            vb->Release();
            Log360::Write("[MESH] CreateIndexBuffer failed: %s", path);
            return -1;
        }

        VOID* pDst = NULL;
        if (SUCCEEDED(vb->Lock(0, vbBytes, &pDst, 0)) && pDst)
        {
            memcpy(pDst, g_ReadBuf + sizeof(U2mHeader), vbBytes);
            vb->Unlock();
        }
        if (SUCCEEDED(ib->Lock(0, ibBytes, &pDst, 0)) && pDst)
        {
            memcpy(pDst, g_ReadBuf + sizeof(U2mHeader) + vbBytes, ibBytes);
            ib->Unlock();
        }

        MeshAsset& m  = g_Meshes[slot];
        m.loaded      = true;
        strncpy_s(m.path, sizeof(m.path), path, sizeof(m.path) - 1);
        m.vb          = vb;
        m.ib          = ib;
        m.vertexCount = hdr->vertexCount;
        m.indexCount  = hdr->indexCount;
        m.primCount   = hdr->indexCount / 3u;
        m.boundsMin   = XMFLOAT3(hdr->boundsMin[0], hdr->boundsMin[1], hdr->boundsMin[2]);
        m.boundsMax   = XMFLOAT3(hdr->boundsMax[0], hdr->boundsMax[1], hdr->boundsMax[2]);

        Log360::Write("[MESH] Loaded slot=%d %s (%u verts, %u tris)",
            slot, path, (unsigned)m.vertexCount, (unsigned)m.primCount);
        return slot;
    }

    const MeshAsset* GetMesh(int handle)
    {
        if (handle < 0 || handle >= MAX_MESHES || !g_Meshes[handle].loaded)
        {
            return NULL;
        }
        return &g_Meshes[handle];
    }

    int GetLoadedCount()
    {
        int cnt = 0;
        for (int i = 0; i < MAX_MESHES; ++i)
        {
            if (g_Meshes[i].loaded) cnt++;
        }
        return cnt;
    }
}
