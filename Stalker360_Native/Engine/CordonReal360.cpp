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
#include "Engine/Renderer360.h"   // AddFrameStats for the [PERF] profile log

namespace CordonReal360
{
    static const DWORD HMAP_MAGIC       = 0x484D4150u; // 'HMAP'
    static const DWORD HMAP_VERSION     = 1u;
    static const UINT  HMAP_SIZE        = 256u;
    static const UINT  MAX_READ_BUF     = 1024u * 1024u; // 1 MB static scratch buffer (Init only)
    static const FLOAT MAIN_MAX_DIST    = 135.0f;
    static const FLOAT MAIN_MAX_DIST_SQ = 135.0f * 135.0f;
    static const FLOAT SHADOW_MAX_DIST  = 40.0f;
    static const FLOAT SHADOW_DIST_SQ   = 40.0f * 40.0f;
    static const FLOAT SHADOW_MIN_EXT   = 2.0f;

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

    static bool IsBoxInFrustum(const XMFLOAT3& bmin, const XMFLOAT3& bmax, const FrustumPlane planes[6]);

    static IDirect3DTexture9* s_LastChunkTex = NULL;   // texture switch cache (RenderMain)

    // Heightmap ground mesh — the collision terrain made visible. Built once at
    // Init from the heightmap grid itself, so the visuals and GetTerrainHeight()
    // are aligned by construction (fixes the "invisible hills" outside the chunked
    // village: the collision heightmap is full-size, the chunk meshes are not).
    // Drawn 6 cm below the collision height so the village chunks never z-fight.
    // One draw call, zero frame-loop alloc.
    // 128x128 segments (33k tris): background relief only — every vertex sits
    // exactly on the heightmap, so alignment holds; the 256x256 (130k tris) grid
    // was a straight frame-time loss on Xenos.
    static const UINT TERRAIN_STEPS = 64u;
    static IDirect3DVertexBuffer9* g_pTerrainVB = NULL;
    static IDirect3DIndexBuffer9*  g_pTerrainIB = NULL;
    static UINT                    g_TerrainVerts = 0;   // (TERRAIN_STEPS + 1)^2
    static UINT                    g_TerrainPrims = 0;   // TERRAIN_STEPS^2 * 2
    static XMFLOAT3                g_TerrainMin = XMFLOAT3(0.0f, 0.0f, 0.0f);
    static XMFLOAT3                g_TerrainMax = XMFLOAT3(0.0f, 0.0f, 0.0f);

    // Nearest heightmap node for a terrain-grid vertex (keeps vertices on the map)
    static UINT TerrainHmapIndex(UINT gridIdx)
    {
        const UINT last = HMAP_SIZE - 1u;
        UINT hi = (gridIdx * last + TERRAIN_STEPS / 2u) / TERRAIN_STEPS;
        if (hi > last) hi = last;
        return hi;
    }

    static void BuildTerrainMesh(IDirect3DDevice9* dev)
    {
        if (!g_HasHeightmap || !dev || g_pTerrainVB || g_pTerrainIB)
        {
            return;   // idempotent
        }

        const UINT gridNodes = TERRAIN_STEPS + 1u;                    // 129
        g_TerrainVerts = gridNodes * gridNodes;                       // 16641 (INDEX16-safe)
        g_TerrainPrims = TERRAIN_STEPS * TERRAIN_STEPS * 2u;          // 32768

        const UINT vbBytes = g_TerrainVerts * sizeof(RealVertex);
        if (FAILED(dev->CreateVertexBuffer(vbBytes, 0, 0, D3DPOOL_DEFAULT, &g_pTerrainVB, NULL)) || !g_pTerrainVB)
        {
            g_pTerrainVB = NULL;
            Log360::Write("[REAL][WARN] Terrain VB create failed");
            return;
        }
        RealVertex* verts = NULL;
        if (FAILED(g_pTerrainVB->Lock(0, 0, (VOID**)&verts, 0)) || !verts)
        {
            g_pTerrainVB->Release();
            g_pTerrainVB = NULL;
            return;
        }

        const FLOAT stepX = (g_MaxX - g_MinX) / (FLOAT)(HMAP_SIZE - 1u);
        const FLOAT stepZ = (g_MaxZ - g_MinZ) / (FLOAT)(HMAP_SIZE - 1u);
        const FLOAT dip   = 0.06f;   // terrain underlay: below every village chunk

        FLOAT minY =  1e9f;
        FLOAT maxY = -1e9f;
        for (UINT j = 0; j < gridNodes; ++j)
        {
            const UINT hj = TerrainHmapIndex(j);
            const FLOAT z = g_MinZ + stepZ * (FLOAT)hj;
            for (UINT i = 0; i < gridNodes; ++i)
            {
                const UINT hi = TerrainHmapIndex(i);
                const FLOAT x = g_MinX + stepX * (FLOAT)hi;
                const FLOAT h = g_Heightmap[hj * HMAP_SIZE + hi];
                if (h < minY) minY = h;
                if (h > maxY) maxY = h;

                // central-difference surface normal (clamped at the borders)
                const UINT iL = (hi > 0u) ? (hi - 1u) : hi;
                const UINT iR = (hi < HMAP_SIZE - 1u) ? (hi + 1u) : hi;
                const UINT jD = (hj > 0u) ? (hj - 1u) : hj;
                const UINT jU = (hj < HMAP_SIZE - 1u) ? (hj + 1u) : hj;
                const FLOAT dx = (g_Heightmap[hj * HMAP_SIZE + iR] - g_Heightmap[hj * HMAP_SIZE + iL]) /
                                 ((FLOAT)(iR - iL) * stepX);
                const FLOAT dz = (g_Heightmap[jU * HMAP_SIZE + hi] - g_Heightmap[jD * HMAP_SIZE + hi]) /
                                 ((FLOAT)(jU - jD) * stepZ);
                FLOAT nx = -dx, ny = 1.0f, nz = -dz;
                FLOAT len = sqrtf(nx * nx + ny * ny + nz * nz);
                if (len < 1e-6f) len = 1.0f;

                RealVertex& v = verts[j * gridNodes + i];
                v.x  = x;
                v.y  = h - dip;
                v.z  = z;
                v.nx = nx / len;
                v.ny = ny / len;
                v.nz = nz / len;
                v.u  = (x - g_MinX) / 8.0f;
                v.v  = (z - g_MinZ) / 8.0f;
            }
        }
        g_pTerrainVB->Unlock();

        const UINT ibBytes = TERRAIN_STEPS * TERRAIN_STEPS * 6u * sizeof(WORD);
        if (FAILED(dev->CreateIndexBuffer(ibBytes, 0, D3DFMT_INDEX16, D3DPOOL_DEFAULT, &g_pTerrainIB, NULL)) || !g_pTerrainIB)
        {
            g_pTerrainIB->Release();
            g_pTerrainIB  = NULL;
            g_pTerrainVB->Release();
            g_pTerrainVB  = NULL;
            Log360::Write("[REAL][WARN] Terrain IB create failed");
            return;
        }
        WORD* idx = NULL;
        if (FAILED(g_pTerrainIB->Lock(0, 0, (VOID**)&idx, 0)) || !idx)
        {
            g_pTerrainIB->Release();
            g_pTerrainIB  = NULL;
            g_pTerrainVB->Release();
            g_pTerrainVB  = NULL;
            return;
        }
        // Bunker / staircase footprint (X[-258..-234], Z[-144..-124]) grown by half a
        // terrain cell: neighbouring cells whose centre sits just outside would still
        // poke a corner triangle through the doorway / stairwell opening.
        const FLOAT cutPadX = ((g_MaxX - g_MinX) / (FLOAT)TERRAIN_STEPS) * 0.5f;
        const FLOAT cutPadZ = ((g_MaxZ - g_MinZ) / (FLOAT)TERRAIN_STEPS) * 0.5f;
        const FLOAT cutMinX = -258.0f - cutPadX, cutMaxX = -234.0f + cutPadX;
        const FLOAT cutMinZ = -144.0f - cutPadZ, cutMaxZ = -124.0f + cutPadZ;
        UINT w = 0;
        for (UINT j = 0; j < TERRAIN_STEPS; ++j)
        {
            const FLOAT cz = g_MinZ + stepZ * (FLOAT)TerrainHmapIndex(j) + (stepZ * 0.5f);
            for (UINT i = 0; i < TERRAIN_STEPS; ++i)
            {
                const FLOAT cx = g_MinX + stepX * (FLOAT)TerrainHmapIndex(i) + (stepX * 0.5f);
                // Cut out terrain triangles inside Sidorovich's bunker & west staircase
                // so the ground mesh never pokes through or flickers at the entrance.
                if (cx > cutMinX && cx < cutMaxX && cz > cutMinZ && cz < cutMaxZ)
                {
                    continue;
                }
                const WORD a = (WORD)(j * gridNodes + i);
                const WORD b = (WORD)(j * gridNodes + i + 1u);
                const WORD c = (WORD)((j + 1u) * gridNodes + i);
                const WORD d = (WORD)((j + 1u) * gridNodes + i + 1u);
                idx[w++] = a; idx[w++] = c; idx[w++] = b;
                idx[w++] = b; idx[w++] = c; idx[w++] = d;
            }
        }
        g_pTerrainIB->Unlock();
        g_TerrainPrims = w / 3u;

        g_TerrainMin = XMFLOAT3(g_MinX, minY - dip - 0.5f, g_MinZ);
        g_TerrainMax = XMFLOAT3(g_MaxX, maxY - dip + 0.5f, g_MaxZ);
        Log360::Write("[REAL] Terrain mesh built: %u verts, %u tris, Y[%.2f..%.2f] — collision/visual aligned",
            g_TerrainVerts, g_TerrainPrims, minY, maxY);
    }

    // ------------------------------------------------------------------------
    // Lightweight alpha-tested grass (1 static VB/IB batch, 0 shadow pass,
    // procedural 128x128 ARGB blade-tuft texture generated once at Init).
    // ------------------------------------------------------------------------
    static const UINT GRASS_MAX_TUFTS = 1400u;
    static const UINT GRASS_TEX_SIZE  = 128u;
    static IDirect3DVertexBuffer9* g_pGrassVB  = NULL;
    static IDirect3DIndexBuffer9*  g_pGrassIB  = NULL;
    static IDirect3DTexture9*      g_pGrassTex = NULL;
    static UINT                    g_GrassTufts = 0;
    static UINT                    g_GrassVerts = 0;
    static UINT                    g_GrassPrims = 0;

    static unsigned int GrassRand(unsigned int& state)
    {
        state = state * 1664525u + 1013904223u;
        return state;
    }

    static FLOAT GrassRand01(unsigned int& state)
    {
        return (FLOAT)(GrassRand(state) & 0x00FFFFFFu) / (FLOAT)0x01000000u;
    }

    static IDirect3DTexture9* BuildGrassTexture(IDirect3DDevice9* dev)
    {
        if (!dev) return NULL;
        IDirect3DTexture9* tex = NULL;
        if (FAILED(dev->CreateTexture(
                GRASS_TEX_SIZE, GRASS_TEX_SIZE, 1, 0,
                D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex, NULL)) || !tex)
        {
            return NULL;
        }

        D3DLOCKED_RECT lr;
        if (FAILED(tex->LockRect(0, &lr, NULL, 0)) || !lr.pBits)
        {
            tex->Release();
            return NULL;
        }

        BYTE* base = (BYTE*)lr.pBits;
        const int sz = (int)GRASS_TEX_SIZE;
        for (int y = 0; y < sz; ++y)
        {
            DWORD* row = (DWORD*)(base + y * lr.Pitch);
            for (int x = 0; x < sz; ++x)
            {
                row[x] = 0x00000000u; // fully transparent
            }
        }

        // Draw 26 overlapping curved, tapered dry-zone grass blades
        unsigned int rng = 0x7A91C3E5u;
        for (int b = 0; b < 26; ++b)
        {
            const FLOAT cx   = 12.0f + ((FLOAT)b / 25.0f) * (FLOAT)(sz - 24) + (GrassRand01(rng) - 0.5f) * 8.0f;
            const FLOAT bend = (GrassRand01(rng) - 0.5f) * 34.0f;
            const FLOAT h    = (FLOAT)sz * (0.48f + GrassRand01(rng) * 0.46f);
            const FLOAT w0   = 2.6f + GrassRand01(rng) * 2.4f;
            const FLOAT shade = 0.72f + GrassRand01(rng) * 0.45f;

            for (int iy = 0; iy < (int)h; ++iy)
            {
                const FLOAT t  = (FLOAT)iy / h;       // 0=root, 1=tip
                const int   py = (sz - 1) - iy;
                if (py < 0 || py >= sz) continue;

                const FLOAT pxCenter = cx + bend * (t * t);
                const FLOAT halfW    = w0 * (1.0f - t * 0.88f);
                const int   x0 = (int)(pxCenter - halfW);
                const int   x1 = (int)(pxCenter + halfW);

                // Dry S.T.A.L.K.E.R. olive-brown root -> pale yellowish-olive tip
                int r = (int)((52.0f + 56.0f * t) * shade);
                int g = (int)((64.0f + 48.0f * t) * shade);
                int bl = (int)((26.0f + 22.0f * t) * shade);
                if (r > 255) r = 255;
                if (g > 255) g = 255;
                if (bl > 255) bl = 255;
                const DWORD col = 0xFF000000u | ((DWORD)r << 16) | ((DWORD)g << 8) | (DWORD)bl;

                DWORD* row = (DWORD*)(base + py * lr.Pitch);
                for (int px = x0; px <= x1; ++px)
                {
                    if (px >= 0 && px < sz)
                    {
                        row[px] = col;
                    }
                }
            }
        }

        tex->UnlockRect(0);
        return tex;
    }

    static void BuildGrassMesh(IDirect3DDevice9* dev)
    {
        if (!g_HasHeightmap || !dev || g_pGrassVB || g_pGrassIB)
        {
            return;
        }

        g_pGrassTex = BuildGrassTexture(dev);
        if (!g_pGrassTex)
        {
            Log360::Write("[REAL][WARN] Grass texture create failed");
            return;
        }

        const FLOAT spanX = g_MaxX - g_MinX;
        const FLOAT spanZ = g_MaxZ - g_MinZ;
        const FLOAT stepX = spanX / (FLOAT)(HMAP_SIZE - 1u);
        const FLOAT stepZ = spanZ / (FLOAT)(HMAP_SIZE - 1u);

        // Allocate worst-case static VB/IB once at Init (1800 tufts * 8 verts / 12 indices)
        const UINT maxVerts = GRASS_MAX_TUFTS * 8u;
        const UINT maxIdx   = GRASS_MAX_TUFTS * 12u;

        if (FAILED(dev->CreateVertexBuffer(
                maxVerts * sizeof(RealVertex), 0, 0, D3DPOOL_DEFAULT, &g_pGrassVB, NULL)) || !g_pGrassVB)
        {
            g_pGrassVB = NULL;
            g_pGrassTex->Release();
            g_pGrassTex = NULL;
            return;
        }
        if (FAILED(dev->CreateIndexBuffer(
                maxIdx * sizeof(WORD), 0, D3DFMT_INDEX16, D3DPOOL_DEFAULT, &g_pGrassIB, NULL)) || !g_pGrassIB)
        {
            g_pGrassIB = NULL;
            g_pGrassVB->Release();
            g_pGrassVB = NULL;
            g_pGrassTex->Release();
            g_pGrassTex = NULL;
            return;
        }

        RealVertex* verts = NULL;
        WORD* idx = NULL;
        if (FAILED(g_pGrassVB->Lock(0, 0, (VOID**)&verts, 0)) || !verts)
        {
            g_pGrassIB->Release(); g_pGrassIB = NULL;
            g_pGrassVB->Release(); g_pGrassVB = NULL;
            g_pGrassTex->Release(); g_pGrassTex = NULL;
            return;
        }
        if (FAILED(g_pGrassIB->Lock(0, 0, (VOID**)&idx, 0)) || !idx)
        {
            g_pGrassVB->Unlock();
            g_pGrassIB->Release(); g_pGrassIB = NULL;
            g_pGrassVB->Release(); g_pGrassVB = NULL;
            g_pGrassTex->Release(); g_pGrassTex = NULL;
            return;
        }

        unsigned int rng = 0x51A1C360u;
        UINT tufts = 0;
        const UINT maxAttempts = GRASS_MAX_TUFTS * 8u;

        for (UINT attempt = 0; attempt < maxAttempts && tufts < GRASS_MAX_TUFTS; ++attempt)
        {
            // Focus tufts within the village bounds (leaving a 10m margin from edges)
            const FLOAT x = (g_MinX + 10.0f) + GrassRand01(rng) * (spanX - 20.0f);
            const FLOAT z = (g_MinZ + 10.0f) + GrassRand01(rng) * (spanZ - 20.0f);

            // Exclude Sidorovich bunker & west staircase footprint
            if (x > -258.0f && x < -234.0f && z > -144.0f && z < -124.0f)
            {
                continue;
            }

            // Sample slope from heightmap to keep grass on gentle ground only
            const FLOAT hC = GetTerrainHeight(x, z);
            const FLOAT hX = GetTerrainHeight(x + stepX, z);
            const FLOAT hZ = GetTerrainHeight(x, z + stepZ);
            const FLOAT dx = fabsf(hX - hC) / (stepX > 0.01f ? stepX : 1.0f);
            const FLOAT dz = fabsf(hZ - hC) / (stepZ > 0.01f ? stepZ : 1.0f);
            if (dx > 0.42f || dz > 0.42f)
            {
                continue;
            }

            const FLOAT yaw  = GrassRand01(rng) * 3.14159265f;
            const FLOAT halfW = 0.40f + GrassRand01(rng) * 0.28f;
            const FLOAT height = 0.48f + GrassRand01(rng) * 0.48f;
            const FLOAT baseY = hC - 0.04f; // slight embed so tufts never float

            const WORD vBase = (WORD)(tufts * 8u);
            const UINT iBase = tufts * 12u;

            // Two crossed vertical quads at yaw and yaw + 90 deg
            for (int q = 0; q < 2; ++q)
            {
                const FLOAT a = yaw + (q ? 1.57079633f : 0.0f);
                const FLOAT cx = cosf(a) * halfW;
                const FLOAT sz = sinf(a) * halfW;
                const UINT vo = (UINT)vBase + (UINT)(q * 4);

                verts[vo + 0].x = x - cx; verts[vo + 0].y = baseY;          verts[vo + 0].z = z - sz;
                verts[vo + 0].nx = 0.0f;  verts[vo + 0].ny = 1.0f;          verts[vo + 0].nz = 0.0f;
                verts[vo + 0].u = 0.0f;   verts[vo + 0].v = 1.0f;

                verts[vo + 1].x = x + cx; verts[vo + 1].y = baseY;          verts[vo + 1].z = z + sz;
                verts[vo + 1].nx = 0.0f;  verts[vo + 1].ny = 1.0f;          verts[vo + 1].nz = 0.0f;
                verts[vo + 1].u = 1.0f;   verts[vo + 1].v = 1.0f;

                verts[vo + 2].x = x - cx; verts[vo + 2].y = baseY + height; verts[vo + 2].z = z - sz;
                verts[vo + 2].nx = 0.0f;  verts[vo + 2].ny = 1.0f;          verts[vo + 2].nz = 0.0f;
                verts[vo + 2].u = 0.0f;   verts[vo + 2].v = 0.0f;

                verts[vo + 3].x = x + cx; verts[vo + 3].y = baseY + height; verts[vo + 3].z = z + sz;
                verts[vo + 3].nx = 0.0f;  verts[vo + 3].ny = 1.0f;          verts[vo + 3].nz = 0.0f;
                verts[vo + 3].u = 1.0f;   verts[vo + 3].v = 0.0f;

                const UINT io = iBase + (UINT)(q * 6);
                const WORD qBase = (WORD)vo;
                idx[io + 0] = qBase + 0; idx[io + 1] = qBase + 2; idx[io + 2] = qBase + 1;
                idx[io + 3] = qBase + 1; idx[io + 4] = qBase + 2; idx[io + 5] = qBase + 3;
            }

            ++tufts;
        }

        g_pGrassIB->Unlock();
        g_pGrassVB->Unlock();

        g_GrassTufts = tufts;
        g_GrassVerts = tufts * 8u;
        g_GrassPrims = tufts * 4u;
        Log360::Write("[REAL] Grass built: %u tufts, %u tris, 1 draw calls", g_GrassTufts, g_GrassPrims);
    }

    static void RenderGrass(IDirect3DDevice9* dev)
    {
        if (!g_pGrassVB || !g_pGrassIB || !g_pGrassTex || g_GrassPrims == 0u || !dev)
        {
            return;
        }

        DWORD oldAlphaTest = 0, oldAlphaRef = 0, oldAlphaFunc = 0, oldCull = 0;
        dev->GetRenderState(D3DRS_ALPHATESTENABLE, &oldAlphaTest);
        dev->GetRenderState(D3DRS_ALPHAREF,        &oldAlphaRef);
        dev->GetRenderState(D3DRS_ALPHAFUNC,       &oldAlphaFunc);
        dev->GetRenderState(D3DRS_CULLMODE,        &oldCull);

        dev->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE);
        dev->SetRenderState(D3DRS_ALPHAREF,        110);
        dev->SetRenderState(D3DRS_ALPHAFUNC,       D3DCMP_GREATER);
        dev->SetRenderState(D3DRS_CULLMODE,        D3DCULL_NONE);

        dev->SetTexture(0, g_pGrassTex);
        dev->SetStreamSource(0, g_pGrassVB, 0, sizeof(RealVertex));
        dev->SetIndices(g_pGrassIB);
        dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, g_GrassVerts, 0, g_GrassPrims);
        Renderer360::AddFrameStats(1, g_GrassPrims);

        dev->SetRenderState(D3DRS_CULLMODE,        oldCull);
        dev->SetRenderState(D3DRS_ALPHAFUNC,       oldAlphaFunc);
        dev->SetRenderState(D3DRS_ALPHAREF,        oldAlphaRef);
        dev->SetRenderState(D3DRS_ALPHATESTENABLE, oldAlphaTest);
    }

    static void RenderTerrain(IDirect3DDevice9* dev, const FrustumPlane planes[6])
    {
        if (!g_pTerrainVB || !g_pTerrainIB || !dev)
        {
            return;
        }
        if (!IsBoxInFrustum(g_TerrainMin, g_TerrainMax, planes))
        {
            return;
        }
        IDirect3DTexture9* groundTex = Textures360::Get(TEX_GROUND);
        if (groundTex) dev->SetTexture(0, groundTex);
        dev->SetIndices(NULL);
        dev->SetStreamSource(0, g_pTerrainVB, 0, sizeof(RealVertex));
        dev->SetIndices(g_pTerrainIB);
        dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, g_TerrainVerts, 0, g_TerrainPrims);
        Renderer360::AddFrameStats(1, g_TerrainPrims);
    }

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
        BuildTerrainMesh(dev);   // collision terrain made visible (invisible-hills fix)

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

        BuildGrassMesh(dev);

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
        if (g_pTerrainIB)  { g_pTerrainIB->Release();  g_pTerrainIB  = NULL; }
        if (g_pTerrainVB)  { g_pTerrainVB->Release();  g_pTerrainVB  = NULL; }
        if (g_pGrassIB)    { g_pGrassIB->Release();    g_pGrassIB    = NULL; }
        if (g_pGrassVB)    { g_pGrassVB->Release();    g_pGrassVB    = NULL; }
        if (g_pGrassTex)   { g_pGrassTex->Release();   g_pGrassTex   = NULL; }
        g_GrassTufts = 0;
        g_GrassVerts = 0;
        g_GrassPrims = 0;
        g_TerrainVerts = 0;
        g_TerrainPrims = 0;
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
            Renderer360::AddFrameStats(1, c.primCount);
        }
    }

    void RenderMain(
        IDirect3DDevice9* dev,
        const XMMATRIX& viewProj,
        const XMMATRIX& lightViewProj,
        const XMFLOAT3& camPos,
        IDirect3DTexture9* fallbackTex,
        bool drawTerrain)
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

        // Heightmap ground first (one draw call): outside the village there are no
        // chunk meshes at all, so this IS the visible ground; inside the village the
        // chunk geometry overdraws the 6 cm lower underlay with no z-fighting.
        // drawTerrain=false skips it entirely (bunker / stairs interior: the chunk
        // ceiling occludes everything, the 33k tris were pure vertex waste there).
        if (drawTerrain)
        {
            RenderTerrain(dev, planes);
            RenderGrass(dev);
        }

        int visible = 0;
        for (int i = 0; i < g_ChunkCount; ++i)
        {
            const RealChunk& c = g_Chunks[i];
            if (!c.valid) continue;
            if (BoxDistSqToPoint(c.bmin, c.bmax, camPos) > MAIN_MAX_DIST_SQ) continue;
            if (!IsBoxInFrustum(c.bmin, c.bmax, planes)) continue;

            IDirect3DTexture9* tex = c.tex ? c.tex : fallbackTex;
            if (tex != s_LastChunkTex)
            {
                dev->SetTexture(0, tex);
                s_LastChunkTex = tex;
            }

            dev->SetStreamSource(0, c.vb, 0, sizeof(RealVertex));
            dev->SetIndices(c.ib);
            dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, c.vertexCount, 0, c.primCount);
            visible++;
            Renderer360::AddFrameStats(1, c.primCount);
        }
        s_LastChunkTex = NULL;   // reset per-frame cache (device state changes outside)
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

        DWORD oldCull = 0;
        dev->GetRenderState(D3DRS_CULLMODE, &oldCull);
        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);

        int wallsDrawn = 0;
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
                wallsDrawn++;
                continue;
            }

            IDirect3DTexture9* tex = c.tex ? c.tex : fallbackTex;
            if (tex) dev->SetTexture(0, tex);

            dev->SetIndices(NULL);
            dev->SetStreamSource(0, c.vb, 0, sizeof(RealVertex));
            dev->SetIndices(c.ib);
            dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, c.vertexCount, 0, c.primCount);
            Renderer360::AddFrameStats(1, c.primCount);
            wallsDrawn++;
        }

        dev->SetRenderState(D3DRS_CULLMODE, oldCull);

        static bool s_LoggedBunker = false;
        if (!s_LoggedBunker)
        {
            s_LoggedBunker = true;
            Log360::Write("[BUNKER] Walls drawn=%d, CullMode=%d", wallsDrawn, (int)D3DCULL_NONE);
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
