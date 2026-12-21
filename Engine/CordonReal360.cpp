// ============================================================================
// CordonReal360.cpp — Authentic SoC Rookie Village Loader & Culled Renderer
// - Loads game:\Data\CordonReal\village_manifest.txt, 151 .m360 meshes,
//   151 .t360 DXT1 textures, and 256x256 Big-Endian heightmap ONCE at Init()
// - Zero heap allocations in game loop (static fixed pools up to 256 chunks)
// - 6-plane Frustum Culling + 180m draw distance in RenderMain()
// - Lightweight Shadow Map pass: 55m radius, skips small/thin chunks (< 1.2m)
// ============================================================================

#include <xtl.h>
#include <xgraphics.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "Engine/CordonReal360.h"
#include "Engine/LevelTypes.h"
#include "Engine/Log360.h"

namespace CordonReal360
{
    static const DWORD HMAP_MAGIC       = 0x484D4150u; // 'HMAP'
    static const DWORD HMAP_VERSION     = 1u;
    static const UINT  HMAP_SIZE        = 256u;
    static const UINT  MAX_READ_BUF     = 1024u * 1024u; // 1 MB static scratch buffer (Init only)
    static const FLOAT MAIN_MAX_DIST    = 180.0f;
    static const FLOAT MAIN_MAX_DIST_SQ = 180.0f * 180.0f;
    static const FLOAT SHADOW_MAX_DIST  = 55.0f;
    static const FLOAT SHADOW_DIST_SQ   = 55.0f * 55.0f;
    static const FLOAT SHADOW_MIN_EXT   = 1.2f;

    struct RealVertex
    {
        FLOAT x, y, z;
        FLOAT nx, ny, nz;
        FLOAT u, v;
    };

    struct RealChunk
    {
        bool                    valid;
        IDirect3DVertexBuffer9* vb;
        IDirect3DIndexBuffer9*  ib;
        IDirect3DTexture9*      tex;
        UINT                    vertexCount;
        UINT                    primCount;
        XMFLOAT3                bmin;
        XMFLOAT3                bmax;
        XMFLOAT3                center;
        FLOAT                   maxExtent;
    };

    struct FrustumPlane
    {
        FLOAT a, b, c, d;
    };

    static RealChunk g_Chunks[MAX_REAL_CHUNKS];
    static int       g_ChunkCount      = 0;
    static int       g_LastVisible     = 0;
    static UINT      g_TotalTriangles  = 0;
    static bool      g_Active          = false;
    static bool      g_InitAttempted   = false;

    static FLOAT     g_Heightmap[HMAP_SIZE * HMAP_SIZE]; // 256 KB static BSS
    static bool      g_HasHeightmap    = false;
    static FLOAT     g_MinX            = -305.0f;
    static FLOAT     g_MaxX            = -85.0f;
    static FLOAT     g_MinZ            = -245.0f;
    static FLOAT     g_MaxZ            = -25.0f;

    static BYTE      g_ReadBuf[MAX_READ_BUF];

    static bool IsPow2(UINT v)
    {
        return v > 0u && ((v & (v - 1u)) == 0u);
    }

    static bool IsFiniteBounded(FLOAT val, FLOAT absLimit)
    {
        return (val == val) && (val > -absLimit) && (val < absLimit);
    }

    static DWORD TileFlagsFromTex(IDirect3DTexture9* pTex)
    {
        DWORD flags = 0;
        if (!XGIsPackedTexture(pTex)) flags |= XGTILE_NONPACKED;
        if (XGIsBorderTexture(pTex))  flags |= XGTILE_BORDER;
        return flags;
    }

    static bool ReadWholeFileStatic(const char* path, DWORD& outBytes)
    {
        outBytes = 0;
        HANDLE hFile = CreateFileA(
            path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            return false;
        }
        DWORD fileSize = GetFileSize(hFile, NULL);
        if (fileSize == INVALID_FILE_SIZE || fileSize == 0 || fileSize > MAX_READ_BUF)
        {
            CloseHandle(hFile);
            return false;
        }
        DWORD bytesRead = 0;
        BOOL ok = ReadFile(hFile, g_ReadBuf, fileSize, &bytesRead, NULL);
        CloseHandle(hFile);
        if (!ok || bytesRead != fileSize)
        {
            return false;
        }
        outBytes = bytesRead;
        return true;
    }

    static bool LoadHeightmap(const char* path)
    {
        DWORD sz = 0;
        if (!ReadWholeFileStatic(path, sz) || sz < 40u + HMAP_SIZE * HMAP_SIZE * sizeof(FLOAT))
        {
            Log360::Write("[REAL][WARN] Heightmap missing/invalid: %s", path);
            return false;
        }

        const DWORD* hdrD = (const DWORD*)g_ReadBuf;
        const FLOAT* hdrF = (const FLOAT*)(g_ReadBuf + 16);
        if (hdrD[0] != HMAP_MAGIC || hdrD[1] != HMAP_VERSION || hdrD[2] != HMAP_SIZE || hdrD[3] != HMAP_SIZE)
        {
            Log360::Write("[REAL][WARN] Heightmap bad header (0x%08X v%lu %lux%lu)",
                hdrD[0], (unsigned long)hdrD[1], (unsigned long)hdrD[2], (unsigned long)hdrD[3]);
            return false;
        }

        g_MinX = hdrF[0];
        g_MinZ = hdrF[1];
        g_MaxX = hdrF[2];
        g_MaxZ = hdrF[3];
        // Native PowerPC floats match Big-Endian payload directly
        memcpy(g_Heightmap, g_ReadBuf + 40, HMAP_SIZE * HMAP_SIZE * sizeof(FLOAT));
        g_HasHeightmap = true;
        Log360::Write("[REAL] Heightmap loaded: 256x256 X=[%.1f..%.1f] Z=[%.1f..%.1f] Y=[%.2f..%.2f]",
            g_MinX, g_MaxX, g_MinZ, g_MaxZ, hdrF[4], hdrF[5]);
        return true;
    }

    static IDirect3DTexture9* LoadTextureT360(IDirect3DDevice9* dev, const char* path)
    {
        DWORD sz = 0;
        if (!ReadWholeFileStatic(path, sz) || sz < sizeof(Tex360Header))
        {
            return NULL;
        }
        const Tex360Header* hdr = (const Tex360Header*)g_ReadBuf;
        if (hdr->magic != TEX360_MAGIC || hdr->version != TEX360_VERSION)
        {
            return NULL;
        }
        if (!IsPow2(hdr->width) || !IsPow2(hdr->height) || hdr->width > 512 || hdr->height > 512 ||
            hdr->mipLevels == 0 || hdr->format > 2 || (sizeof(Tex360Header) + hdr->dataSize) > sz)
        {
            return NULL;
        }

        D3DFORMAT d3dFmt = D3DFMT_A8R8G8B8;
        if (hdr->format == 1)      d3dFmt = D3DFMT_DXT1;
        else if (hdr->format == 2) d3dFmt = D3DFMT_DXT5;

        IDirect3DTexture9* pTex = NULL;
        if (FAILED(dev->CreateTexture(hdr->width, hdr->height, hdr->mipLevels, 0, d3dFmt, D3DPOOL_DEFAULT, &pTex, NULL)) || !pTex)
        {
            return NULL;
        }

        DWORD tileFlags = TileFlagsFromTex(pTex);
        DWORD gpuFmt    = XGGetGpuFormat(d3dFmt);
        bool  isTiled   = (XGIsTiledFormat(d3dFmt) != FALSE);

        const BYTE* payload = g_ReadBuf + sizeof(Tex360Header);
        DWORD offset = 0;
        UINT curW = hdr->width;
        UINT curH = hdr->height;

        for (DWORD lvl = 0; lvl < hdr->mipLevels; ++lvl)
        {
            UINT rowPitch = 0;
            UINT lvlBytes = 0;
            if (d3dFmt == D3DFMT_A8R8G8B8)
            {
                rowPitch = curW * 4u;
                lvlBytes = rowPitch * curH;
            }
            else
            {
                UINT bx = (curW + 3u) >> 2;
                UINT by = (curH + 3u) >> 2;
                if (bx == 0) bx = 1;
                if (by == 0) by = 1;
                UINT blockBytes = (d3dFmt == D3DFMT_DXT1) ? 8u : 16u;
                rowPitch = bx * blockBytes;
                lvlBytes = rowPitch * by;
            }
            if (offset + lvlBytes > hdr->dataSize)
            {
                pTex->Release();
                return NULL;
            }

            D3DLOCKED_RECT lr;
            if (FAILED(pTex->LockRect(lvl, &lr, NULL, 0)))
            {
                pTex->Release();
                return NULL;
            }
            const BYTE* srcPtr = payload + offset;
            if (isTiled)
            {
                XGTileTextureLevel(hdr->width, hdr->height, lvl, gpuFmt, tileFlags, lr.pBits, NULL, srcPtr, rowPitch, NULL);
            }
            else
            {
                UINT rows = (d3dFmt == D3DFMT_A8R8G8B8) ? curH : ((curH + 3u) >> 2);
                if (rows == 0) rows = 1;
                BYTE* dstPtr = (BYTE*)lr.pBits;
                for (UINT y = 0; y < rows; ++y)
                {
                    memcpy(dstPtr + y * lr.Pitch, srcPtr + y * rowPitch, rowPitch);
                }
            }
            pTex->UnlockRect(lvl);
            offset += lvlBytes;
            if (curW > 1) curW >>= 1;
            if (curH > 1) curH >>= 1;
        }
        return pTex;
    }

    // The west bunker door leaf is the first island of mtl_mtl_walls2_1.m360: every one of
    // its vertices sits west of this plane (X[-248.30..-248.11]). The second island of the
    // same mesh is the trim of Sidorovich's closed cage door in the east wall and stays.
    static const FLOAT WEST_DOOR_LEAF_X = -248.0f;

    static bool IsWestDoorLeafTri(const RealVertex* verts, const WORD* inds, UINT tri)
    {
        for (UINT k = 0; k < 3u; ++k)
        {
            if (verts[inds[tri + k]].x >= WEST_DOOR_LEAF_X) return false;
        }
        return true;
    }

    static bool LoadMeshM360(IDirect3DDevice9* dev, const char* path, RealChunk& outChunk,
                             bool hideWestDoorLeaf = false)
    {
        DWORD sz = 0;
        if (!ReadWholeFileStatic(path, sz) || sz < sizeof(Mesh360Header))
        {
            return false;
        }

        const Mesh360Header* hdr = (const Mesh360Header*)g_ReadBuf;
        if (hdr->magic != MESH360_MAGIC || hdr->version != MESH360_VERSION)
        {
            return false;
        }
        if (hdr->vertexCount == 0 || hdr->vertexCount > 65535u || hdr->indexCount < 3 || (hdr->indexCount % 3) != 0)
        {
            return false;
        }

        DWORD vbBytes = hdr->vertexCount * (DWORD)sizeof(RealVertex);
        DWORD ibBytes = hdr->indexCount  * (DWORD)sizeof(WORD);
        if ((DWORD)sizeof(Mesh360Header) + vbBytes + ibBytes > sz)
        {
            return false;
        }

        const RealVertex* verts = (const RealVertex*)(g_ReadBuf + sizeof(Mesh360Header));
        const WORD*       inds  = (const WORD*)(g_ReadBuf + sizeof(Mesh360Header) + vbBytes);

        FLOAT minX =  1e9f, minY =  1e9f, minZ =  1e9f;
        FLOAT maxX = -1e9f, maxY = -1e9f, maxZ = -1e9f;
        for (UINT i = 0; i < hdr->vertexCount; ++i)
        {
            const RealVertex& v = verts[i];
            if (!IsFiniteBounded(v.x, 2000.0f) || !IsFiniteBounded(v.y, 2000.0f) || !IsFiniteBounded(v.z, 2000.0f))
            {
                return false;
            }
            if (v.x < minX) minX = v.x;
            if (v.y < minY) minY = v.y;
            if (v.z < minZ) minZ = v.z;
            if (v.x > maxX) maxX = v.x;
            if (v.y > maxY) maxY = v.y;
            if (v.z > maxZ) maxZ = v.z;
        }
        for (UINT i = 0; i < hdr->indexCount; ++i)
        {
            if (inds[i] >= hdr->vertexCount)
            {
                return false;
            }
        }

        // Open west doorway: drop the closed door leaf, keep the rest of the mesh
        UINT primCount = hdr->indexCount / 3u;
        if (hideWestDoorLeaf)
        {
            UINT kept = 0;
            for (UINT t = 0; t < primCount; ++t)
            {
                if (!IsWestDoorLeafTri(verts, inds, t * 3u)) ++kept;
            }
            if (kept == primCount) hideWestDoorLeaf = false;
            primCount = kept;
        }
        if (primCount == 0)
        {
            return false;
        }
        ibBytes = primCount * 3u * (DWORD)sizeof(WORD);

        IDirect3DVertexBuffer9* vb = NULL;
        IDirect3DIndexBuffer9*  ib = NULL;
        if (FAILED(dev->CreateVertexBuffer(vbBytes, 0, 0, D3DPOOL_DEFAULT, &vb, NULL)) || !vb)
        {
            return false;
        }
        if (FAILED(dev->CreateIndexBuffer(ibBytes, 0, D3DFMT_INDEX16, D3DPOOL_DEFAULT, &ib, NULL)) || !ib)
        {
            vb->Release();
            return false;
        }

        VOID* pDst = NULL;
        if (FAILED(vb->Lock(0, 0, &pDst, 0)))
        {
            ib->Release();
            vb->Release();
            return false;
        }
        memcpy(pDst, verts, vbBytes);
        vb->Unlock();

        pDst = NULL;
        if (FAILED(ib->Lock(0, 0, &pDst, 0)))
        {
            ib->Release();
            vb->Release();
            return false;
        }
        if (hideWestDoorLeaf)
        {
            // Init-time only: compact the triangle list in place inside the scratch buffer
            WORD* compact = (WORD*)g_ReadBuf + hdr->indexCount;
            UINT  n       = 0;
            for (UINT t = 0; t < hdr->indexCount / 3u; ++t)
            {
                if (IsWestDoorLeafTri(verts, inds, t * 3u)) continue;
                compact[n++] = inds[t * 3u];
                compact[n++] = inds[t * 3u + 1u];
                compact[n++] = inds[t * 3u + 2u];
            }
            memcpy(pDst, compact, ibBytes);
        }
        else
        {
            memcpy(pDst, inds, ibBytes);
        }
        ib->Unlock();

        outChunk.vb          = vb;
        outChunk.ib          = ib;
        outChunk.vertexCount = hdr->vertexCount;
        outChunk.primCount   = primCount;
        outChunk.bmin        = XMFLOAT3(minX, minY, minZ);
        outChunk.bmax        = XMFLOAT3(maxX, maxY, maxZ);
        outChunk.center      = XMFLOAT3((minX + maxX) * 0.5f, (minY + maxY) * 0.5f, (minZ + maxZ) * 0.5f);
        FLOAT ex = maxX - minX;
        FLOAT ey = maxY - minY;
        FLOAT ez = maxZ - minZ;
        outChunk.maxExtent   = (ex > ey) ? ((ex > ez) ? ex : ez) : ((ey > ez) ? ey : ez);
        return true;
    }

    static void NormalizePlane(FrustumPlane& p)
    {
        FLOAT len = sqrtf(p.a * p.a + p.b * p.b + p.c * p.c);
        if (len > 1e-6f)
        {
            FLOAT inv = 1.0f / len;
            p.a *= inv; p.b *= inv; p.c *= inv; p.d *= inv;
        }
    }

    static void ExtractFrustumPlanes(const XMMATRIX& vp, FrustumPlane planes[6])
    {
        XMFLOAT4X4 m;
        XMStoreFloat4x4(&m, vp);

        // Left
        planes[0].a = m._14 + m._11; planes[0].b = m._24 + m._21; planes[0].c = m._34 + m._31; planes[0].d = m._44 + m._41;
        // Right
        planes[1].a = m._14 - m._11; planes[1].b = m._24 - m._21; planes[1].c = m._34 - m._31; planes[1].d = m._44 - m._41;
        // Bottom
        planes[2].a = m._14 + m._12; planes[2].b = m._24 + m._22; planes[2].c = m._34 + m._32; planes[2].d = m._44 + m._42;
        // Top
        planes[3].a = m._14 - m._12; planes[3].b = m._24 - m._22; planes[3].c = m._34 - m._32; planes[3].d = m._44 - m._42;
        // Near (D3D LH: z >= 0)
        planes[4].a = m._13;         planes[4].b = m._23;         planes[4].c = m._33;         planes[4].d = m._43;
        // Far (w - z >= 0)
        planes[5].a = m._14 - m._13; planes[5].b = m._24 - m._23; planes[5].c = m._34 - m._33; planes[5].d = m._44 - m._43;

        for (int i = 0; i < 6; ++i)
        {
            NormalizePlane(planes[i]);
        }
    }

    static bool IsBoxInFrustum(const XMFLOAT3& bmin, const XMFLOAT3& bmax, const FrustumPlane planes[6])
    {
        for (int i = 0; i < 6; ++i)
        {
            const FrustumPlane& p = planes[i];
            FLOAT px = (p.a >= 0.0f) ? bmax.x : bmin.x;
            FLOAT py = (p.b >= 0.0f) ? bmax.y : bmin.y;
            FLOAT pz = (p.c >= 0.0f) ? bmax.z : bmin.z;
            if (p.a * px + p.b * py + p.c * pz + p.d < 0.0f)
            {
                return false;
            }
        }
        return true;
    }

    static FLOAT BoxDistSqToPoint(const XMFLOAT3& bmin, const XMFLOAT3& bmax, const XMFLOAT3& pt)
    {
        FLOAT cx = (pt.x < bmin.x) ? bmin.x : ((pt.x > bmax.x) ? bmax.x : pt.x);
        FLOAT cy = (pt.y < bmin.y) ? bmin.y : ((pt.y > bmax.y) ? bmax.y : pt.y);
        FLOAT cz = (pt.z < bmin.z) ? bmin.z : ((pt.z > bmax.z) ? bmax.z : pt.z);
        FLOAT dx = pt.x - cx;
        FLOAT dy = pt.y - cy;
        FLOAT dz = pt.z - cz;
        return dx * dx + dy * dy + dz * dz;
    }

    static void PathToBackslash(char* dst, const char* prefix, const char* rel, int dstCap)
    {
        sprintf_s(dst, dstCap, "%s%s", prefix, rel);
        for (int i = 0; dst[i] != '\0'; ++i)
        {
            if (dst[i] == '/') dst[i] = '\\';
        }
    }

    bool Init(IDirect3DDevice9* dev)
    {
        if (g_InitAttempted)
        {
            return g_Active;
        }
        g_InitAttempted = true;
        g_Active        = false;
        g_ChunkCount    = 0;
        g_TotalTriangles = 0;
        g_HasHeightmap  = false;
        ZeroMemory(g_Chunks, sizeof(g_Chunks));

        if (!dev)
        {
            return false;
        }

        // Load manifest into temporary local copy on stack/static
        static char s_ManifestBuf[65536];
        DWORD manSz = 0;
        if (!ReadWholeFileStatic("game:\\Data\\CordonReal\\village_manifest.txt", manSz) || manSz == 0 || manSz >= sizeof(s_ManifestBuf))
        {
            Log360::Write("[REAL] No village_manifest.txt found — falling back to legacy cordon_level.txt");
            return false;
        }
        memcpy(s_ManifestBuf, g_ReadBuf, manSz);
        s_ManifestBuf[manSz] = '\0';

        // Load heightmap first
        LoadHeightmap("game:\\Data\\CordonReal\\village_heightmap.bin");

        // Parse lines without dynamic allocation
        static char s_MeshRel[192];
        static char s_TexRel[192];
        static char s_FullPath[256];

        char* p = s_ManifestBuf;
        while (*p != '\0' && g_ChunkCount < MAX_REAL_CHUNKS)
        {
            char* lineEnd = p;
            while (*lineEnd != '\0' && *lineEnd != '\n' && *lineEnd != '\r') ++lineEnd;
            char saved = *lineEnd;
            *lineEnd = '\0';

            if (strncmp(p, "sector_bounds ", 14) == 0)
            {
                FLOAT x0 = 0.0f, x1 = 0.0f, z0 = 0.0f, z1 = 0.0f;
                if (sscanf_s(p + 14, "%f %f %f %f", &x0, &x1, &z0, &z1) == 4 && !g_HasHeightmap)
                {
                    g_MinX = x0; g_MaxX = x1; g_MinZ = z0; g_MaxZ = z1;
                }
            }
            else if (strncmp(p, "mesh ", 5) == 0)
            {
                s_MeshRel[0] = '\0';
                s_TexRel[0]  = '\0';
                if (sscanf_s(p + 5, "%191s %191s", s_MeshRel, (unsigned)sizeof(s_MeshRel), s_TexRel, (unsigned)sizeof(s_TexRel)) == 2)
                {
                    // Real west exit: the bunker doorway (Z[-135.04..-133.82]) must stand open
                    // onto the 3-flight staircase, so only the door leaf of this mesh is hidden
                    const bool westDoor = (strstr(s_MeshRel, "mtl_mtl_walls2_1.m360") != NULL);
                    if (westDoor)
                    {
                        Log360::Write("[REAL] Hiding west bunker door leaf (x < %.1f), east cage door trim kept: %s",
                            WEST_DOOR_LEAF_X, s_MeshRel);
                    }

                    RealChunk& chunk = g_Chunks[g_ChunkCount];
                    ZeroMemory(&chunk, sizeof(chunk));

                    PathToBackslash(s_FullPath, "game:\\Data\\CordonReal\\", s_MeshRel, sizeof(s_FullPath));
                    if (LoadMeshM360(dev, s_FullPath, chunk, westDoor))
                    {
                        if (_stricmp(s_TexRel, "NONE") != 0)
                        {
                            PathToBackslash(s_FullPath, "game:\\Data\\CordonReal\\", s_TexRel, sizeof(s_FullPath));
                            chunk.tex = LoadTextureT360(dev, s_FullPath);
                        }
                        chunk.valid = true;
                        g_TotalTriangles += chunk.primCount;
                        g_ChunkCount++;
                    }
                }
            }

            if (saved == '\0') break;
            p = lineEnd + 1;
            while (*p == '\n' || *p == '\r') ++p;
        }

        g_Active = (g_ChunkCount > 0 && g_HasHeightmap);
        if (!g_Active)
        {
            Shutdown();
            Log360::Write("[REAL][WARN] CordonReal incomplete — falling back to legacy cordon_level.txt");
            return false;
        }

        Log360::Write("[REAL] Authentic Rookie Village loaded: %d chunks, %u tris, heightmap=%s",
            g_ChunkCount, g_TotalTriangles, g_HasHeightmap ? "OK" : "MISSING");
        Log360::Flush();
        return true;
    }

    void Shutdown()
    {
        for (int i = 0; i < MAX_REAL_CHUNKS; ++i)
        {
            if (g_Chunks[i].ib)  { g_Chunks[i].ib->Release();  g_Chunks[i].ib = NULL; }
            if (g_Chunks[i].vb)  { g_Chunks[i].vb->Release();  g_Chunks[i].vb = NULL; }
            if (g_Chunks[i].tex) { g_Chunks[i].tex->Release(); g_Chunks[i].tex = NULL; }
            g_Chunks[i].valid = false;
        }
        g_ChunkCount     = 0;
        g_TotalTriangles = 0;
        g_Active         = false;
        g_InitAttempted  = false;
    }

    bool IsActive()
    {
        return g_Active;
    }

    FLOAT GetTerrainHeight(FLOAT x, FLOAT z)
    {
        if (!g_HasHeightmap) return 0.0f;

        FLOAT spanX = g_MaxX - g_MinX;
        FLOAT spanZ = g_MaxZ - g_MinZ;
        if (spanX <= 0.1f || spanZ <= 0.1f) return 0.0f;

        FLOAT cx = (x < g_MinX) ? g_MinX : ((x > g_MaxX) ? g_MaxX : x);
        FLOAT cz = (z < g_MinZ) ? g_MinZ : ((z > g_MaxZ) ? g_MaxZ : z);

        FLOAT fx = ((cx - g_MinX) / spanX) * (FLOAT)(HMAP_SIZE - 1u);
        FLOAT fz = ((cz - g_MinZ) / spanZ) * (FLOAT)(HMAP_SIZE - 1u);
        int x0 = (int)fx;
        int z0 = (int)fz;
        if (x0 < 0) x0 = 0;
        if (z0 < 0) z0 = 0;
        if (x0 >= (int)HMAP_SIZE - 1) x0 = (int)HMAP_SIZE - 2;
        if (z0 >= (int)HMAP_SIZE - 1) z0 = (int)HMAP_SIZE - 2;
        int x1 = x0 + 1;
        int z1 = z0 + 1;

        FLOAT tx = fx - (FLOAT)x0;
        FLOAT tz = fz - (FLOAT)z0;

        FLOAT h00 = g_Heightmap[z0 * HMAP_SIZE + x0];
        FLOAT h10 = g_Heightmap[z0 * HMAP_SIZE + x1];
        FLOAT h01 = g_Heightmap[z1 * HMAP_SIZE + x0];
        FLOAT h11 = g_Heightmap[z1 * HMAP_SIZE + x1];

        FLOAT hx0 = h00 + (h10 - h00) * tx;
        FLOAT hx1 = h01 + (h11 - h01) * tx;
        return hx0 + (hx1 - hx0) * tz;
    }

    void GetBounds(FLOAT& outMinX, FLOAT& outMaxX, FLOAT& outMinZ, FLOAT& outMaxZ)
    {
        outMinX = g_MinX;
        outMaxX = g_MaxX;
        outMinZ = g_MinZ;
        outMaxZ = g_MaxZ;
    }

    XMFLOAT3 GetSafeSpawnPos(FLOAT eyeY)
    {
        // Open Rookie Village campfire / street area (above ground, clear of underground bunker roof)
        const FLOAT sx = -210.0f;
        const FLOAT sz = -140.0f;
        FLOAT gy = GetTerrainHeight(sx, sz);
        return XMFLOAT3(sx, gy + eyeY, sz);
    }

    void RenderShadow(IDirect3DDevice9* dev, const XMMATRIX& lightViewProj, const XMFLOAT3& camPos)
    {
        if (!g_Active || !dev) return;

        XMMATRIX lvT = XMMatrixTranspose(lightViewProj);
        dev->SetVertexShaderConstantF(4, (const FLOAT*)&lvT, 4);

        for (int i = 0; i < g_ChunkCount; ++i)
        {
            const RealChunk& c = g_Chunks[i];
            if (!c.valid || c.maxExtent < SHADOW_MIN_EXT) continue;
            if (BoxDistSqToPoint(c.bmin, c.bmax, camPos) > SHADOW_DIST_SQ) continue;

            dev->SetIndices(NULL);
            dev->SetStreamSource(0, c.vb, 0, sizeof(RealVertex));
            dev->SetIndices(c.ib);
            dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, c.vertexCount, 0, c.primCount);
        }
    }

    void RenderMain(
        IDirect3DDevice9* dev,
        const XMMATRIX& viewProj,
        const XMMATRIX& lightViewProj,
        const XMFLOAT3& camPos,
        IDirect3DTexture9* fallbackTex)
    {
        if (!g_Active || !dev)
        {
            g_LastVisible = 0;
            return;
        }

        FrustumPlane planes[6];
        ExtractFrustumPlanes(viewProj, planes);

        XMMATRIX idT   = XMMatrixTranspose(XMMatrixIdentity());
        XMMATRIX vpT   = XMMatrixTranspose(viewProj);
        XMMATRIX lvpT  = XMMatrixTranspose(lightViewProj);
        XMFLOAT4 uvOne(1.0f, 1.0f, 0.0f, 0.0f);
        XMFLOAT4 objCol(0.96f, 0.96f, 0.96f, 0.0f); // grain=0 for authentic SoC textures
        XMFLOAT4 flashZero(0.0f, 0.0f, 0.0f, 0.0f);

        dev->SetVertexShaderConstantF(0,  (const FLOAT*)&idT, 4);
        dev->SetVertexShaderConstantF(4,  (const FLOAT*)&vpT, 4);
        dev->SetVertexShaderConstantF(8,  (const FLOAT*)&lvpT, 4);
        dev->SetVertexShaderConstantF(12, (const FLOAT*)&uvOne, 1);
        dev->SetPixelShaderConstantF(0,   (const FLOAT*)&objCol, 1);
        dev->SetPixelShaderConstantF(11,  (const FLOAT*)&flashZero, 1);

        int visible = 0;
        for (int i = 0; i < g_ChunkCount; ++i)
        {
            const RealChunk& c = g_Chunks[i];
            if (!c.valid) continue;
            if (BoxDistSqToPoint(c.bmin, c.bmax, camPos) > MAIN_MAX_DIST_SQ) continue;
            if (!IsBoxInFrustum(c.bmin, c.bmax, planes)) continue;

            IDirect3DTexture9* tex = c.tex ? c.tex : fallbackTex;
            if (tex) dev->SetTexture(0, tex);

            dev->SetIndices(NULL);
            dev->SetStreamSource(0, c.vb, 0, sizeof(RealVertex));
            dev->SetIndices(c.ib);
            dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, c.vertexCount, 0, c.primCount);
            visible++;
        }
        g_LastVisible = visible;
    }

    void RenderInterior(
        IDirect3DDevice9* dev,
        const XMMATRIX& viewProj,
        const XMMATRIX& lightViewProj,
        const XMFLOAT3& camPos,
        IDirect3DTexture9* fallbackTex,
        const XMFLOAT3& boxMin,
        const XMFLOAT3& boxMax)
    {
        if (!g_Active || !dev) return;

        FrustumPlane planes[6];
        ExtractFrustumPlanes(viewProj, planes);

        XMMATRIX idT  = XMMatrixTranspose(XMMatrixIdentity());
        XMMATRIX vpT  = XMMatrixTranspose(viewProj);
        XMMATRIX lvpT = XMMatrixTranspose(lightViewProj);
        XMFLOAT4 uvOne(1.0f, 1.0f, 0.0f, 0.0f);
        XMFLOAT4 objCol(0.96f, 0.96f, 0.96f, 0.0f);
        XMFLOAT4 flashZero(0.0f, 0.0f, 0.0f, 0.0f);

        dev->SetVertexShaderConstantF(0,  (const FLOAT*)&idT, 4);
        dev->SetVertexShaderConstantF(4,  (const FLOAT*)&vpT, 4);
        dev->SetVertexShaderConstantF(8,  (const FLOAT*)&lvpT, 4);
        dev->SetVertexShaderConstantF(12, (const FLOAT*)&uvOne, 1);
        dev->SetPixelShaderConstantF(0,   (const FLOAT*)&objCol, 1);
        dev->SetPixelShaderConstantF(11,  (const FLOAT*)&flashZero, 1);

        for (int i = 0; i < g_ChunkCount; ++i)
        {
            const RealChunk& c = g_Chunks[i];
            if (!c.valid) continue;

            // AABB overlap with the interior box
            if (c.bmax.x < boxMin.x || c.bmin.x > boxMax.x) continue;
            if (c.bmax.y < boxMin.y || c.bmin.y > boxMax.y) continue;
            if (c.bmax.z < boxMin.z || c.bmin.z > boxMax.z) continue;

            // Already submitted by RenderMain -> nothing to rescue
            if (BoxDistSqToPoint(c.bmin, c.bmax, camPos) <= MAIN_MAX_DIST_SQ &&
                IsBoxInFrustum(c.bmin, c.bmax, planes))
            {
                continue;
            }

            IDirect3DTexture9* tex = c.tex ? c.tex : fallbackTex;
            if (tex) dev->SetTexture(0, tex);

            dev->SetIndices(NULL);
            dev->SetStreamSource(0, c.vb, 0, sizeof(RealVertex));
            dev->SetIndices(c.ib);
            dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, c.vertexCount, 0, c.primCount);
        }
    }

    int GetChunkCount()
    {
        return g_ChunkCount;
    }

    int GetLastVisibleChunks()
    {
        return g_LastVisible;
    }

    UINT GetTotalTriangles()
    {
        return g_TotalTriangles;
    }
}
