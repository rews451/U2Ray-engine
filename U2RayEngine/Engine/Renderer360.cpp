// ============================================================================
// Renderer360.cpp — D3D9 Device, Shaders, Static Batching & Render Passes
// - Zero heap allocations after Init() / BuildStaticBatches()
// - Groups static level geometry by (texture, emissive, tint/grain) into a
//   single pre-transformed VB/IB to minimize draw calls on Xbox 360 Xenos
// ============================================================================

#include <xtl.h>
#include <stdio.h>
#include <xboxmath.h>
#include <xgraphics.h>
#include <math.h>
#include "Engine/EngineConfig.h"
#include "Engine/Renderer360.h"
#include "Engine/Textures360.h"
#include "Engine/TextureManager360.h"
#include "Engine/Mesh360.h"
#include "Engine/MeshLoader360.h"
#include "Engine/Particles360.h"
#include "Engine/Hud360.h"
#include "Engine/Stream360.h"
#include "Engine/Log360.h"
#include "Shaders/CompiledShaders.h"

using namespace Textures360;

namespace Renderer360
{
    struct WorldVertex
    {
        FLOAT x, y, z;
        FLOAT nx, ny, nz;
        FLOAT u, v;
    };

    struct StaticBatchRun
    {
        TextureId tex;
        XMFLOAT4  color;
        bool      emissive;
        UINT      startIndex;
        UINT      primCount;
        UINT      minVertex;
        UINT      numVertices;
    };

    static const int GROUND_GRID        = 24;
    static const int GROUND_VERT_COUNT  = (GROUND_GRID + 1) * (GROUND_GRID + 1);
    static const int GROUND_INDEX_COUNT = GROUND_GRID * GROUND_GRID * 6;
    static const int GROUND_PRIM_COUNT  = GROUND_GRID * GROUND_GRID * 2;

    struct MeshInstance
    {
        int      meshHandle;
        int      texSlot;
        XMMATRIX world;
        XMFLOAT4 color;
    };

    // 512x512 keeps the shadow RT/DS inside the free EDRAM tiles next to the main
    // RT/DS (464 tiles used by 1280x720). 1024x1024 needed 518 more tiles and had
    // to overlap the main surfaces -> costly RT swap + resolve every frame (stutter).
    static const UINT SHADOW_SIZE        = 512;
    static const FLOAT SHADOW_WORLD_SPAN = 90.0f;
    static const int MAX_STATIC_BOXES    = MAX_STATIC_BATCH_BOXES;
    static const int MAX_BATCH_VERTS     = MAX_STATIC_BOXES * 24;
    static const int MAX_BATCH_INDICES   = MAX_STATIC_BOXES * 36;
    static const int MAX_BATCH_RUNS      = MAX_STATIC_BATCH_RUNS;

    static IDirect3D9*                  g_pD3D          = NULL;
    static IDirect3DDevice9*            g_pd3dDevice    = NULL;
    static IDirect3DVertexDeclaration9* g_pWorldDecl    = NULL;
    static IDirect3DVertexDeclaration9* g_pHudDecl      = NULL;
    static IDirect3DVertexDeclaration9* g_pParticleDecl = NULL;
    static IDirect3DVertexShader9*      g_pWorldVS      = NULL;
    static IDirect3DPixelShader9*       g_pWorldPS      = NULL;
    static IDirect3DVertexShader9*      g_pHudVS        = NULL;
    static IDirect3DPixelShader9*       g_pHudPS        = NULL;
    static IDirect3DVertexShader9*      g_pSkyVS        = NULL;
    static IDirect3DPixelShader9*       g_pSkyPS        = NULL;
    static IDirect3DVertexShader9*      g_pParticleVS   = NULL;
    static IDirect3DPixelShader9*       g_pParticlePS   = NULL;
    static IDirect3DVertexShader9*      g_pShadowVS     = NULL;
    static IDirect3DPixelShader9*       g_pShadowPS     = NULL;
    static IDirect3DPixelShader9*       g_pSplashPS     = NULL;
    static IDirect3DSurface9*           g_pMainRT       = NULL;
    static IDirect3DSurface9*           g_pMainDS       = NULL;
    static IDirect3DSurface9*           g_pShadowRT     = NULL;
    static IDirect3DSurface9*           g_pShadowDS     = NULL;
    static IDirect3DTexture9*           g_pShadowTex    = NULL;
    static bool                         g_ShadowReady   = false;
    static bool                         g_SceneActive   = false;
    static XMMATRIX                     g_LightViewProj = XMMatrixIdentity();
    static XMFLOAT3                     g_LastCamPos    = XMFLOAT3(0.0f, 1.7f, 0.0f);
    static IDirect3DVertexBuffer9*      g_pCubeVB       = NULL;
    static IDirect3DIndexBuffer9*       g_pCubeIB       = NULL;
    static IDirect3DVertexBuffer9*      g_pGroundVB     = NULL;
    static IDirect3DIndexBuffer9*       g_pGroundIB     = NULL;
    static IDirect3DVertexBuffer9*      g_pStaticVB     = NULL;
    static IDirect3DIndexBuffer9*       g_pStaticIB     = NULL;

    static WorldVertex    g_GroundVerts[GROUND_VERT_COUNT];
    static WORD           g_GroundIndices[GROUND_INDEX_COUNT];

    static LevelBoxDef    g_StaticBoxes[MAX_STATIC_BOXES];
    static int            g_StaticBoxCount = 0;

    static WorldVertex    g_BatchVerts[MAX_BATCH_VERTS];
    static WORD           g_BatchIndices[MAX_BATCH_INDICES];
    static StaticBatchRun g_BatchRuns[MAX_BATCH_RUNS];
    static int            g_BatchRunCount  = 0;

    static MeshInstance   g_MeshInstances[MAX_LEVEL_MESHES];
    static int            g_MeshInstanceCount = 0;

    static int            g_BoundTex       = -1;
    static XMMATRIX       g_ActiveViewProj = XMMatrixIdentity();
    static bool           g_MuzzleFlashOn  = false;

    static const WorldVertex g_UnitCubeVerts[24] =
    {
        // +Z Front (outward normal 0, 0, +1)
        {  0.5f, -0.5f,  0.5f,  0,  0,  1,  1.0f, 1.0f }, {  0.5f,  0.5f,  0.5f,  0,  0,  1,  1.0f, 0.0f },
        { -0.5f,  0.5f,  0.5f,  0,  0,  1,  0.0f, 0.0f }, { -0.5f, -0.5f,  0.5f,  0,  0,  1,  0.0f, 1.0f },
        // -Z Back (outward normal 0, 0, -1)
        { -0.5f, -0.5f, -0.5f,  0,  0, -1,  1.0f, 1.0f }, { -0.5f,  0.5f, -0.5f,  0,  0, -1,  1.0f, 0.0f },
        {  0.5f,  0.5f, -0.5f,  0,  0, -1,  0.0f, 0.0f }, {  0.5f, -0.5f, -0.5f,  0,  0, -1,  0.0f, 1.0f },
        // +Y Top (outward normal 0, +1, 0)
        { -0.5f,  0.5f, -0.5f,  0,  1,  0,  0.0f, 1.0f }, { -0.5f,  0.5f,  0.5f,  0,  1,  0,  0.0f, 0.0f },
        {  0.5f,  0.5f,  0.5f,  0,  1,  0,  1.0f, 0.0f }, {  0.5f,  0.5f, -0.5f,  0,  1,  0,  1.0f, 1.0f },
        // -Y Bottom (outward normal 0, -1, 0)
        { -0.5f, -0.5f,  0.5f,  0, -1,  0,  0.0f, 1.0f }, { -0.5f, -0.5f, -0.5f,  0, -1,  0,  0.0f, 0.0f },
        {  0.5f, -0.5f, -0.5f,  0, -1,  0,  1.0f, 0.0f }, {  0.5f, -0.5f,  0.5f,  0, -1,  0,  1.0f, 1.0f },
        // +X Right (outward normal +1, 0, 0)
        {  0.5f, -0.5f, -0.5f,  1,  0,  0,  1.0f, 1.0f }, {  0.5f,  0.5f, -0.5f,  1,  0,  0,  1.0f, 0.0f },
        {  0.5f,  0.5f,  0.5f,  1,  0,  0,  0.0f, 0.0f }, {  0.5f, -0.5f,  0.5f,  1,  0,  0,  0.0f, 1.0f },
        // -X Left (outward normal -1, 0, 0)
        { -0.5f, -0.5f,  0.5f, -1,  0,  0,  1.0f, 1.0f }, { -0.5f,  0.5f,  0.5f, -1,  0,  0,  1.0f, 0.0f },
        { -0.5f,  0.5f, -0.5f, -1,  0,  0,  0.0f, 0.0f }, { -0.5f, -0.5f, -0.5f, -1,  0,  0,  0.0f, 1.0f },
    };

    static const WORD g_UnitCubeIndices[36] =
    {
         0,  1,  2,   0,  2,  3,
         4,  5,  6,   4,  6,  7,
         8,  9, 10,   8, 10, 11,
        12, 13, 14,  12, 14, 15,
        16, 17, 18,  16, 18, 19,
        20, 21, 22,  20, 22, 23
    };

    static void BindTextureSlot(int slot)
    {
        if (g_BoundTex != slot)
        {
            g_pd3dDevice->SetTexture(0, Textures360::GetBySlot(slot));
            g_BoundTex = slot;
        }
    }

    static void BindTexture(TextureId tex)
    {
        BindTextureSlot((int)tex);
    }

    // [PERF] per-frame draw statistics (zero-alloc DWORD counters)
    static DWORD g_StatDrawCalls = 0;
    static DWORD g_StatTris      = 0;
    static void CountDraw(int prims)
    {
        g_StatDrawCalls++;
        g_StatTris += (DWORD)prims;
    }
    static FLOAT g_PresentMs = 0.0f;   // [PERF] vsync-blocked Present time of the last frame
    static DOUBLE g_InvFreq  = 0.0;

    static bool AlmostEq(FLOAT a, FLOAT b)
    {
        return fabsf(a - b) < 0.002f;
    }

    static HRESULT InitGroundMesh()
    {
        const FLOAT minX = -160.0f;
        const FLOAT maxX =  160.0f;
        const FLOAT minZ = -120.0f;
        const FLOAT maxZ =  360.0f;
        const FLOAT stepX = (maxX - minX) / (FLOAT)GROUND_GRID;
        const FLOAT stepZ = (maxZ - minZ) / (FLOAT)GROUND_GRID;

        int vIdx = 0;
        for (int iz = 0; iz <= GROUND_GRID; ++iz)
        {
            FLOAT z = minZ + iz * stepZ;
            for (int ix = 0; ix <= GROUND_GRID; ++ix)
            {
                FLOAT x = minX + ix * stepX;
                g_GroundVerts[vIdx].x  = x;
                g_GroundVerts[vIdx].y  = 0.0f;
                g_GroundVerts[vIdx].z  = z;
                g_GroundVerts[vIdx].nx = 0.0f;
                g_GroundVerts[vIdx].ny = 1.0f;
                g_GroundVerts[vIdx].nz = 0.0f;
                g_GroundVerts[vIdx].u  = x * 0.25f;
                g_GroundVerts[vIdx].v  = z * 0.25f;
                vIdx++;
            }
        }

        int iIdx = 0;
        const int stride = GROUND_GRID + 1;
        for (int iz = 0; iz < GROUND_GRID; ++iz)
        {
            for (int ix = 0; ix < GROUND_GRID; ++ix)
            {
                WORD v00 = (WORD)(iz * stride + ix);
                WORD v01 = (WORD)((iz + 1) * stride + ix);
                WORD v11 = (WORD)((iz + 1) * stride + (ix + 1));
                WORD v10 = (WORD)(iz * stride + (ix + 1));

                g_GroundIndices[iIdx++] = v00;
                g_GroundIndices[iIdx++] = v01;
                g_GroundIndices[iIdx++] = v11;

                g_GroundIndices[iIdx++] = v00;
                g_GroundIndices[iIdx++] = v11;
                g_GroundIndices[iIdx++] = v10;
            }
        }

        HRESULT hr = g_pd3dDevice->CreateVertexBuffer(sizeof(g_GroundVerts), 0, 0, D3DPOOL_DEFAULT, &g_pGroundVB, NULL);
        if (FAILED(hr)) return hr;
        VOID* pData = NULL;
        g_pGroundVB->Lock(0, 0, &pData, 0);
        memcpy(pData, g_GroundVerts, sizeof(g_GroundVerts));
        g_pGroundVB->Unlock();

        hr = g_pd3dDevice->CreateIndexBuffer(sizeof(g_GroundIndices), 0, D3DFMT_INDEX16, D3DPOOL_DEFAULT, &g_pGroundIB, NULL);
        if (FAILED(hr)) return hr;
        g_pGroundIB->Lock(0, 0, &pData, 0);
        memcpy(pData, g_GroundIndices, sizeof(g_GroundIndices));
        g_pGroundIB->Unlock();

        return S_OK;
    }

    static void SetWorldObjectConstantsSlot(
        const XMMATRIX& world,
        const XMMATRIX& viewProj,
        const XMFLOAT4& color,
        int texSlot,
        FLOAT uvX,
        FLOAT uvY,
        bool emissive)
    {
        BindTextureSlot(texSlot);

        XMMATRIX wT   = XMMatrixTranspose(world);
        XMMATRIX wvpT = XMMatrixTranspose(XMMatrixMultiply(world, viewProj));
        XMFLOAT4 uvScale(uvX, uvY, 0.0f, 0.0f);

        g_pd3dDevice->SetVertexShaderConstantF(0,  (const FLOAT*)&wT, 4);
        g_pd3dDevice->SetVertexShaderConstantF(4,  (const FLOAT*)&wvpT, 4);
        g_pd3dDevice->SetVertexShaderConstantF(12, (const FLOAT*)&uvScale, 1);

        g_pd3dDevice->SetPixelShaderConstantF(0, (const FLOAT*)&color, 1);

        FLOAT flashBoost = g_MuzzleFlashOn ? 1.0f : 0.0f;
        XMFLOAT4 flashConst(1.2f * flashBoost, 0.85f * flashBoost, 0.35f * flashBoost, emissive ? 1.0f : 0.0f);
        g_pd3dDevice->SetPixelShaderConstantF(11, (const FLOAT*)&flashConst, 1);
    }

    static void SetWorldObjectConstants(
        const XMMATRIX& world,
        const XMMATRIX& viewProj,
        const XMFLOAT4& color,
        TextureId tex,
        FLOAT uvX,
        FLOAT uvY,
        bool emissive)
    {
        SetWorldObjectConstantsSlot(world, viewProj, color, (int)tex, uvX, uvY, emissive);
    }

    bool Init()
    {
#if ENGINE_PRESENT_TWO
        Log360::Write("[D3D9] Direct3DCreate9 (1280x720, D24S8, Present every 2nd vsync = 30 FPS)...");
#elif ENGINE_PRESENT_IMMEDIATE
        Log360::Write("[D3D9] Direct3DCreate9 (1280x720, D24S8, IMMEDIATE - diagnostic)...");
#else
        Log360::Write("[D3D9] Direct3DCreate9 (1280x720, D24S8, VSync)...");
#endif
        {
            LARGE_INTEGER qf;
            QueryPerformanceFrequency(&qf);
            g_InvFreq = (qf.QuadPart > 0) ? (1.0 / (DOUBLE)qf.QuadPart) : 0.0;
        }
        g_pD3D = Direct3DCreate9(D3D_SDK_VERSION);
        if (!g_pD3D)
        {
            Log360::Write("[ERROR] Direct3DCreate9 failed");
            return false;
        }

        D3DPRESENT_PARAMETERS d3dpp;
        ZeroMemory(&d3dpp, sizeof(d3dpp));
        d3dpp.BackBufferWidth        = SCREEN_W;
        d3dpp.BackBufferHeight       = SCREEN_H;
        d3dpp.BackBufferFormat       = D3DFMT_A8R8G8B8;
        d3dpp.FrontBufferFormat      = D3DFMT_LE_X8R8G8B8;
        d3dpp.BackBufferCount        = 1;
        d3dpp.MultiSampleType        = D3DMULTISAMPLE_NONE;
        d3dpp.SwapEffect             = D3DSWAPEFFECT_DISCARD;
        d3dpp.EnableAutoDepthStencil = TRUE;
        d3dpp.AutoDepthStencilFormat = D3DFMT_D24S8;
#if ENGINE_PRESENT_IMMEDIATE
        d3dpp.PresentationInterval   = D3DPRESENT_INTERVAL_IMMEDIATE;   // diagnostic build
#elif ENGINE_PRESENT_TWO
        d3dpp.PresentationInterval   = D3DPRESENT_INTERVAL_TWO;         // stable 30 FPS lock
#else
        d3dpp.PresentationInterval   = D3DPRESENT_INTERVAL_ONE;         // 60 Hz vsync
#endif

        HRESULT hr = g_pD3D->CreateDevice(
            0, D3DDEVTYPE_HAL, NULL, D3DCREATE_HARDWARE_VERTEXPROCESSING, &d3dpp, &g_pd3dDevice);
        if (FAILED(hr))
        {
            Log360::Write("[ERROR] CreateDevice failed: 0x%08X", hr);
            return false;
        }
        Log360::Write("[D3D9] Device created OK");

        static const D3DVERTEXELEMENT9 worldElems[] =
        {
            { 0, 0,  D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
            { 0, 12, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_NORMAL,   0 },
            { 0, 24, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
            D3DDECL_END()
        };
        hr = g_pd3dDevice->CreateVertexDeclaration(worldElems, &g_pWorldDecl);
        if (FAILED(hr)) return false;

        static const D3DVERTEXELEMENT9 hudElems[] =
        {
            { 0, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
            D3DDECL_END()
        };
        hr = g_pd3dDevice->CreateVertexDeclaration(hudElems, &g_pHudDecl);
        if (FAILED(hr)) return false;

        static const D3DVERTEXELEMENT9 particleElems[] =
        {
            { 0, 0,  D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
            { 0, 12, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
            { 0, 20, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR,    0 },
            D3DDECL_END()
        };
        hr = g_pd3dDevice->CreateVertexDeclaration(particleElems, &g_pParticleDecl);
        if (FAILED(hr)) return false;

        if (FAILED(g_pd3dDevice->CreateVertexShader((const DWORD*)g_vsWorld, &g_pWorldVS))) return false;
        if (FAILED(g_pd3dDevice->CreatePixelShader((const DWORD*)g_psWorld, &g_pWorldPS))) return false;
        if (FAILED(g_pd3dDevice->CreateVertexShader((const DWORD*)g_vsHud, &g_pHudVS))) return false;
        if (FAILED(g_pd3dDevice->CreatePixelShader((const DWORD*)g_psHud, &g_pHudPS))) return false;
        if (FAILED(g_pd3dDevice->CreateVertexShader((const DWORD*)g_vsSky, &g_pSkyVS))) return false;
        if (FAILED(g_pd3dDevice->CreatePixelShader((const DWORD*)g_psSky, &g_pSkyPS))) return false;
        if (FAILED(g_pd3dDevice->CreateVertexShader((const DWORD*)g_vsParticle, &g_pParticleVS))) return false;
        if (FAILED(g_pd3dDevice->CreatePixelShader((const DWORD*)g_psParticle, &g_pParticlePS))) return false;
        if (FAILED(g_pd3dDevice->CreateVertexShader((const DWORD*)g_vsShadow, &g_pShadowVS))) return false;
        if (FAILED(g_pd3dDevice->CreatePixelShader((const DWORD*)g_psShadow, &g_pShadowPS))) return false;
        if (FAILED(g_pd3dDevice->CreatePixelShader((const DWORD*)g_psSplash, &g_pSplashPS))) return false;
        Log360::Write("[SHADER] All 11 precompiled Xenos shaders loaded OK");

        // Create persistent 1024x1024 R32F Shadow Map in EDRAM (zero-alloc in frame loop)
        g_ShadowReady = false;
        g_pd3dDevice->GetRenderTarget(0, &g_pMainRT);
        g_pd3dDevice->GetDepthStencilSurface(&g_pMainDS);
        if (g_pMainRT && g_pMainDS)
        {
            D3DSURFACE_PARAMETERS rtParams;
            ZeroMemory(&rtParams, sizeof(rtParams));
            rtParams.Base = 0;

            D3DSURFACE_PARAMETERS dsParams;
            ZeroMemory(&dsParams, sizeof(dsParams));
            dsParams.Base = XGSurfaceSize(SHADOW_SIZE, SHADOW_SIZE, D3DFMT_R32F, D3DMULTISAMPLE_NONE);
            dsParams.HierarchicalZBase = 0;

            HRESULT hrRT  = g_pd3dDevice->CreateRenderTarget(SHADOW_SIZE, SHADOW_SIZE, D3DFMT_R32F, D3DMULTISAMPLE_NONE, 0, FALSE, &g_pShadowRT, &rtParams);
            HRESULT hrDS  = g_pd3dDevice->CreateDepthStencilSurface(SHADOW_SIZE, SHADOW_SIZE, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, FALSE, &g_pShadowDS, &dsParams);
            HRESULT hrTex = g_pd3dDevice->CreateTexture(SHADOW_SIZE, SHADOW_SIZE, 1, 0, D3DFMT_R32F, D3DPOOL_DEFAULT, &g_pShadowTex, NULL);
            if (SUCCEEDED(hrRT) && SUCCEEDED(hrDS) && SUCCEEDED(hrTex))
            {
                g_ShadowReady = true;
                Log360::Write("[SHADOW] Initialized %ux%u R32F Shadow Map (EDRAM DS base=%lu tiles, total<=2048)",
                    (unsigned)SHADOW_SIZE, (unsigned)SHADOW_SIZE, (unsigned long)dsParams.Base);
            }
            else
            {
                Log360::Write("[WARN] Shadow Map init failed (RT=0x%08X DS=0x%08X TEX=0x%08X) - continuing without shadows",
                    hrRT, hrDS, hrTex);
            }
        }

        if (!Textures360::Init(g_pd3dDevice))
        {
            Log360::Write("[ERROR] Textures360::Init failed");
            return false;
        }

        if (!Mesh360::Init(g_pd3dDevice))
        {
            Log360::Write("[ERROR] Mesh360::Init failed");
            return false;
        }

        hr = g_pd3dDevice->CreateVertexBuffer(sizeof(g_UnitCubeVerts), 0, 0, D3DPOOL_DEFAULT, &g_pCubeVB, NULL);
        if (FAILED(hr)) return false;
        VOID* pData = NULL;
        g_pCubeVB->Lock(0, 0, &pData, 0);
        memcpy(pData, g_UnitCubeVerts, sizeof(g_UnitCubeVerts));
        g_pCubeVB->Unlock();

        hr = g_pd3dDevice->CreateIndexBuffer(sizeof(g_UnitCubeIndices), 0, D3DFMT_INDEX16, D3DPOOL_DEFAULT, &g_pCubeIB, NULL);
        if (FAILED(hr)) return false;
        g_pCubeIB->Lock(0, 0, &pData, 0);
        memcpy(pData, g_UnitCubeIndices, sizeof(g_UnitCubeIndices));
        g_pCubeIB->Unlock();

        hr = g_pd3dDevice->CreateVertexBuffer(sizeof(g_BatchVerts), 0, 0, D3DPOOL_DEFAULT, &g_pStaticVB, NULL);
        if (FAILED(hr)) return false;
        hr = g_pd3dDevice->CreateIndexBuffer(sizeof(g_BatchIndices), 0, D3DFMT_INDEX16, D3DPOOL_DEFAULT, &g_pStaticIB, NULL);
        if (FAILED(hr)) return false;

        if (FAILED(InitGroundMesh()))
        {
            Log360::Write("[ERROR] InitGroundMesh failed");
            return false;
        }

        return true;
    }

    void Shutdown()
    {
        Mesh360::Shutdown();
        Textures360::Shutdown();
        if (g_pStaticIB)     { g_pStaticIB->Release();     g_pStaticIB     = NULL; }
        if (g_pStaticVB)     { g_pStaticVB->Release();     g_pStaticVB     = NULL; }
        if (g_pGroundIB)     { g_pGroundIB->Release();     g_pGroundIB     = NULL; }
        if (g_pGroundVB)     { g_pGroundVB->Release();     g_pGroundVB     = NULL; }
        if (g_pCubeIB)       { g_pCubeIB->Release();       g_pCubeIB       = NULL; }
        if (g_pCubeVB)       { g_pCubeVB->Release();       g_pCubeVB       = NULL; }
        if (g_pShadowTex)    { g_pShadowTex->Release();    g_pShadowTex    = NULL; }
        if (g_pShadowDS)     { g_pShadowDS->Release();     g_pShadowDS     = NULL; }
        if (g_pShadowRT)     { g_pShadowRT->Release();     g_pShadowRT     = NULL; }
        if (g_pMainDS)       { g_pMainDS->Release();       g_pMainDS       = NULL; }
        if (g_pMainRT)       { g_pMainRT->Release();       g_pMainRT       = NULL; }
        if (g_pSplashPS)     { g_pSplashPS->Release();     g_pSplashPS     = NULL; }
        if (g_pShadowPS)     { g_pShadowPS->Release();     g_pShadowPS     = NULL; }
        if (g_pShadowVS)     { g_pShadowVS->Release();     g_pShadowVS     = NULL; }
        if (g_pParticlePS)   { g_pParticlePS->Release();   g_pParticlePS   = NULL; }
        if (g_pParticleVS)   { g_pParticleVS->Release();   g_pParticleVS   = NULL; }
        if (g_pSkyPS)        { g_pSkyPS->Release();        g_pSkyPS        = NULL; }
        if (g_pSkyVS)        { g_pSkyVS->Release();        g_pSkyVS        = NULL; }
        if (g_pHudPS)        { g_pHudPS->Release();        g_pHudPS        = NULL; }
        if (g_pHudVS)        { g_pHudVS->Release();        g_pHudVS        = NULL; }
        if (g_pWorldPS)      { g_pWorldPS->Release();      g_pWorldPS      = NULL; }
        if (g_pWorldVS)      { g_pWorldVS->Release();      g_pWorldVS      = NULL; }
        if (g_pParticleDecl) { g_pParticleDecl->Release(); g_pParticleDecl = NULL; }
        if (g_pHudDecl)      { g_pHudDecl->Release();      g_pHudDecl      = NULL; }
        if (g_pWorldDecl)    { g_pWorldDecl->Release();    g_pWorldDecl    = NULL; }
        if (g_pd3dDevice)    { g_pd3dDevice->Release();    g_pd3dDevice    = NULL; }
        if (g_pD3D)          { g_pD3D->Release();          g_pD3D          = NULL; }
    }

    void ClearStaticBoxes()
    {
        g_StaticBoxCount = 0;
        g_BatchRunCount  = 0;
    }

    void AddStaticBox(const LevelBoxDef& def)
    {
        if (g_StaticBoxCount < MAX_STATIC_BOXES)
        {
            g_StaticBoxes[g_StaticBoxCount++] = def;
        }
    }

    void ClearMeshInstances()
    {
        g_MeshInstanceCount = 0;
    }

    void AddMeshInstance(int meshHandle, int texSlot, const XMMATRIX& world, const XMFLOAT4& color)
    {
        if (meshHandle < 0 || g_MeshInstanceCount >= MAX_LEVEL_MESHES) return;
        MeshInstance& inst = g_MeshInstances[g_MeshInstanceCount++];
        inst.meshHandle = meshHandle;
        inst.texSlot    = texSlot;
        inst.world      = world;
        inst.color      = color;
    }

    void BuildStaticBatches()
    {
        g_BatchRunCount = 0;
        if (!g_pStaticVB || !g_pStaticIB || g_StaticBoxCount <= 0) return;

        bool used[MAX_STATIC_BOXES];
        for (int i = 0; i < g_StaticBoxCount; ++i) used[i] = false;

        int vCursor = 0;
        int iCursor = 0;

        for (int i = 0; i < g_StaticBoxCount; ++i)
        {
            if (used[i] || g_BatchRunCount >= MAX_BATCH_RUNS) continue;

            const LevelBoxDef& seed = g_StaticBoxes[i];
            StaticBatchRun& run = g_BatchRuns[g_BatchRunCount++];
            run.tex         = (TextureId)seed.texId;
            run.color       = XMFLOAT4(seed.r, seed.g, seed.b, seed.grain);
            run.emissive    = seed.isEmissive;
            run.startIndex  = (UINT)iCursor;
            run.minVertex   = (UINT)vCursor;
            run.primCount   = 0;
            run.numVertices = 0;

            for (int j = i; j < g_StaticBoxCount; ++j)
            {
                if (used[j]) continue;
                const LevelBoxDef& b = g_StaticBoxes[j];
                bool sameGroup =
                    (b.texId == seed.texId) &&
                    (b.isEmissive == seed.isEmissive) &&
                    AlmostEq(b.r, seed.r) &&
                    AlmostEq(b.g, seed.g) &&
                    AlmostEq(b.b, seed.b) &&
                    AlmostEq(b.grain, seed.grain);

                if (!sameGroup) continue;
                if (vCursor + 24 > MAX_BATCH_VERTS || iCursor + 36 > MAX_BATCH_INDICES) break;

                used[j] = true;

                XMMATRIX rot = XMMatrixRotationRollPitchYaw(
                    XMConvertToRadians(b.rx),
                    XMConvertToRadians(b.ry),
                    XMConvertToRadians(b.rz));
                XMMATRIX world = XMMatrixScaling(b.sx, b.sy, b.sz) * rot * XMMatrixTranslation(b.cx, b.cy, b.cz);

                for (int v = 0; v < 24; ++v)
                {
                    const WorldVertex& src = g_UnitCubeVerts[v];
                    XMVECTOR pOut = XMVector3TransformCoord(XMVectorSet(src.x, src.y, src.z, 1.0f), world);
                    XMVECTOR nOut = XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(src.nx, src.ny, src.nz, 0.0f), rot));

                    WorldVertex& dst = g_BatchVerts[vCursor + v];
                    XMFLOAT3 p3, n3;
                    XMStoreFloat3(&p3, pOut);
                    XMStoreFloat3(&n3, nOut);
                    dst.x  = p3.x;  dst.y  = p3.y;  dst.z  = p3.z;
                    dst.nx = n3.x;  dst.ny = n3.y;  dst.nz = n3.z;
                    dst.u  = src.u * b.uvX;
                    dst.v  = src.v * b.uvY;
                }

                for (int k = 0; k < 36; ++k)
                {
                    g_BatchIndices[iCursor + k] = (WORD)(vCursor + g_UnitCubeIndices[k]);
                }

                vCursor         += 24;
                iCursor         += 36;
                run.numVertices += 24;
                run.primCount   += 12;
            }
        }

        VOID* pData = NULL;
        g_pStaticVB->Lock(0, 0, &pData, 0);
        memcpy(pData, g_BatchVerts, (size_t)vCursor * sizeof(WorldVertex));
        g_pStaticVB->Unlock();

        g_pStaticIB->Lock(0, 0, &pData, 0);
        memcpy(pData, g_BatchIndices, (size_t)iCursor * sizeof(WORD));
        g_pStaticIB->Unlock();

        Log360::Write("[RENDER] Static geometry batched: %d boxes -> %d draw batches", g_StaticBoxCount, g_BatchRunCount);
    }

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
        FLOAT rollRad)
    {
        // rollRad turns around the view axis (strafe roll / procedural camera sway)
        XMMATRIX camRot  = XMMatrixRotationRollPitchYaw(pitch, yaw, rollRad);
        XMVECTOR eye     = XMVectorSet(eyePos.x, eyePos.y, eyePos.z, 1.0f);
        XMVECTOR zAxis   = XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f), camRot));
        XMVECTOR worldUp = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        XMVECTOR xAxis   = XMVector3Normalize(XMVector3Cross(worldUp, zAxis));
        XMVECTOR yAxis   = XMVector3Cross(zAxis, xAxis);

        outCamWorld = XMMATRIX(
            XMVectorSetW(xAxis, 0.0f),
            XMVectorSetW(yAxis, 0.0f),
            XMVectorSetW(zAxis, 0.0f),
            eye
        );
        outView = XMMatrixLookAtLH(eye, eye + zAxis, worldUp);
        outProj = XMMatrixPerspectiveFovLH(
            XMConvertToRadians(fovDeg), (FLOAT)SCREEN_W / (FLOAT)SCREEN_H, nearZ, farZ);
        outViewProj = XMMatrixMultiply(outView, outProj);

        XMMATRIX skyView = XMMatrixLookAtLH(XMVectorZero(), zAxis, worldUp);
        outSkyViewProj = XMMatrixMultiply(skyView, outProj);

        XMStoreFloat3(&outRight, xAxis);
        XMStoreFloat3(&outUp,    yAxis);
        XMStoreFloat3(&outFwd,   zAxis);
    }

    static XMFLOAT4 GetWeatherSunDir(int weather)
    {
        if (weather == 1) return XMFLOAT4(-0.82f, 0.18f, -0.54f, 0.0f); // Dusk (low sun -> long shadows)
        if (weather == 2) return XMFLOAT4( 0.35f, 0.65f,  0.67f, 0.0f); // Night (moon)
        return XMFLOAT4(-0.55f, 0.42f, -0.72f, 0.0f);                   // Overcast day
    }

    void BeginShadowPass(const SceneLights& lights)
    {
        if (!g_ShadowReady || !g_pd3dDevice)
        {
            return;
        }

        if (!g_SceneActive)
        {
            g_pd3dDevice->BeginScene();
            g_SceneActive = true;
        }

        // Compute texel-snapped 90x90m orthographic Light View-Projection around camera XZ
        XMFLOAT4 sd = GetWeatherSunDir(lights.weatherMode);
        XMVECTOR sunDir = XMVector3Normalize(XMVectorSet(sd.x, sd.y, sd.z, 0.0f));
        XMVECTOR worldUp = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        XMMATRIX lightView = XMMatrixLookAtLH(XMVectorScale(sunDir, 110.0f), XMVectorZero(), worldUp);

        XMVECTOR anchorWorld = XMVectorSet(lights.camPos.x, lights.camPos.y, lights.camPos.z, 1.0f);
        XMVECTOR anchorLS = XMVector3TransformCoord(anchorWorld, lightView);
        FLOAT lx = XMVectorGetX(anchorLS);
        FLOAT ly = XMVectorGetY(anchorLS);
        FLOAT lz = XMVectorGetZ(anchorLS);

        const FLOAT halfSpan = SHADOW_WORLD_SPAN * 0.5f;
        const FLOAT texelWorld = SHADOW_WORLD_SPAN / (FLOAT)SHADOW_SIZE;
        FLOAT snapX = floorf(lx / texelWorld + 0.5f) * texelWorld;
        FLOAT snapY = floorf(ly / texelWorld + 0.5f) * texelWorld;

        XMMATRIX lightProj = XMMatrixOrthographicOffCenterLH(
            snapX - halfSpan, snapX + halfSpan,
            snapY - halfSpan, snapY + halfSpan,
            lz - 120.0f, lz + 120.0f);
        g_LightViewProj = XMMatrixMultiply(lightView, lightProj);

        // Bind shadow RT/DS (unbind s1 before writing/resolving)
        g_pd3dDevice->SetTexture(1, NULL);
        g_pd3dDevice->SetRenderTarget(0, g_pShadowRT);
        g_pd3dDevice->SetDepthStencilSurface(g_pShadowDS);

        D3DVIEWPORT9 vp;
        vp.X      = 0;
        vp.Y      = 0;
        vp.Width  = SHADOW_SIZE;
        vp.Height = SHADOW_SIZE;
        vp.MinZ   = 0.0f;
        vp.MaxZ   = 1.0f;
        g_pd3dDevice->SetViewport(&vp);

        D3DVECTOR4 clearWhite = { 1.0f, 1.0f, 1.0f, 1.0f };
        g_pd3dDevice->ClearF(D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, NULL, &clearWhite, 1.0f, 0);

        g_pd3dDevice->SetRenderState(D3DRS_ZENABLE, TRUE);
        g_pd3dDevice->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        g_pd3dDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_CCW);
        g_pd3dDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        g_pd3dDevice->SetVertexDeclaration(g_pWorldDecl);
        g_pd3dDevice->SetVertexShader(g_pShadowVS);
        g_pd3dDevice->SetPixelShader(g_pShadowPS);

        {
            // Static world batches (skip emissive lamps)
            if (g_BatchRunCount > 0)
            {
                XMMATRIX lvT = XMMatrixTranspose(g_LightViewProj);
                g_pd3dDevice->SetVertexShaderConstantF(4, (const FLOAT*)&lvT, 4);
                g_pd3dDevice->SetIndices(NULL);
                g_pd3dDevice->SetStreamSource(0, g_pStaticVB, 0, sizeof(WorldVertex));
                g_pd3dDevice->SetIndices(g_pStaticIB);
                for (int r = 0; r < g_BatchRunCount; ++r)
                {
                    const StaticBatchRun& run = g_BatchRuns[r];
                    if (run.emissive) continue;
                    g_pd3dDevice->DrawIndexedPrimitive(
                        D3DPT_TRIANGLELIST, 0, run.minVertex, run.numVertices, run.startIndex, run.primCount);
                    CountDraw(run.primCount);
                }
            }

            // Binary .m360 mesh props (houses, pines, truck, fences, poles, campfire)
            if (g_MeshInstanceCount > 0)
            {
                for (int i = 0; i < g_MeshInstanceCount; ++i)
                {
                    const MeshInstance& inst = g_MeshInstances[i];
                    const Mesh360::MeshAsset* asset = Mesh360::GetAsset(inst.meshHandle);
                    if (!asset) continue;

                    g_pd3dDevice->SetIndices(NULL);
                    Mesh360::BindMesh(g_pd3dDevice, inst.meshHandle);
                    XMMATRIX wlvT = XMMatrixTranspose(XMMatrixMultiply(inst.world, g_LightViewProj));
                    g_pd3dDevice->SetVertexShaderConstantF(4, (const FLOAT*)&wlvT, 4);
                    g_pd3dDevice->DrawIndexedPrimitive(
                        D3DPT_TRIANGLELIST, 0, 0, asset->vertexCount, 0, asset->primCount);
                    CountDraw(asset->primCount);
                }
            }
        }

        // Bind unit cube VB/IB for dynamic shadow casters (enemies, Wolf, Sidorovich, props)
        g_pd3dDevice->SetIndices(NULL);
        g_pd3dDevice->SetStreamSource(0, g_pCubeVB, 0, sizeof(WorldVertex));
        g_pd3dDevice->SetIndices(g_pCubeIB);
    }

    void DrawShadowCube(const XMMATRIX& world, const XMFLOAT4& color, bool emissive)
    {
        (void)color;
        if (!g_ShadowReady || emissive || !g_pd3dDevice)
        {
            return;
        }
        XMMATRIX wlvT = XMMatrixTranspose(XMMatrixMultiply(world, g_LightViewProj));
        g_pd3dDevice->SetVertexShaderConstantF(4, (const FLOAT*)&wlvT, 4);
        g_pd3dDevice->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, 24, 0, 12);
        CountDraw(12);
    }

    void EndShadowPass()
    {
        if (!g_ShadowReady || !g_pd3dDevice)
        {
            return;
        }

        g_pd3dDevice->Resolve(D3DRESOLVE_RENDERTARGET0, NULL, g_pShadowTex, NULL, 0, 0, NULL, 1.0f, 0, NULL);
        g_pd3dDevice->SetRenderTarget(0, g_pMainRT);
        g_pd3dDevice->SetDepthStencilSurface(g_pMainDS);

        D3DVIEWPORT9 vp;
        vp.X      = 0;
        vp.Y      = 0;
        vp.Width  = SCREEN_W;
        vp.Height = SCREEN_H;
        vp.MinZ   = 0.0f;
        vp.MaxZ   = 1.0f;
        g_pd3dDevice->SetViewport(&vp);
    }

    // Runtime atmosphere state (loaded once from game_config.txt, changeable via settings)
    static bool   s_AtmoLoaded = false;
    static int    s_AtmoPreset = 2; // 0=morning, 1=day, 2=overcast (default), 3=evening
    static FLOAT  s_FogStart   = 18.0f;
    static FLOAT  s_FogEnd     = 135.0f;
    static FLOAT  s_SkyR = 0.22f, s_SkyG = 0.27f, s_SkyB = 0.24f;

    int GetAtmoPreset()
    {
        return s_AtmoPreset;
    }

    const char* GetAtmoPresetName()
    {
        static const char* kNames[4] = { "morning", "day", "overcast", "evening" };
        int idx = s_AtmoPreset;
        if (idx < 0 || idx > 3) idx = 2;
        return kNames[idx];
    }

    void SetAtmoPreset(int preset)
    {
        s_AtmoLoaded = true;
        if (preset < 0) preset = 0;
        if (preset > 3) preset = 3;
        s_AtmoPreset = preset;
    }

    FLOAT GetFogEnd()
    {
        return s_FogEnd;
    }

    void SetFogEnd(FLOAT fogEnd)
    {
        s_AtmoLoaded = true;
        if (fogEnd < s_FogStart + 10.0f) fogEnd = s_FogStart + 10.0f;
        s_FogEnd = fogEnd;
    }

    void BeginFrame(const XMMATRIX& skyViewProj, const SceneLights& lights)
    {
        g_BoundTex      = -1;
        g_StatDrawCalls = 0;   // [PERF] per-frame statistics window
        g_StatTris      = 0;
        g_MuzzleFlashOn = lights.muzzleFlashOn;
        g_LastCamPos    = lights.camPos;

        const FLOAT nowSec = lights.nowSec;
        const GameConfig* cfg = lights.cfg;
        const int weather = lights.weatherMode; // 0 = Overcast Day, 1 = Dusk, 2 = Zone Night

        // Atmosphere preset loaded once from game_config.txt (zero-alloc in frame loop)
        if (!s_AtmoLoaded)
        {
            s_AtmoLoaded = true;
            s_SkyR = cfg->fogR; s_SkyG = cfg->fogG; s_SkyB = cfg->fogB;
            HANDLE hCfg = CreateFileA(
                "game:\\Data\\game_config.txt",
                GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
            if (hCfg != INVALID_HANDLE_VALUE)
            {
                char buf[2048];
                DWORD got = 0;
                if (ReadFile(hCfg, buf, sizeof(buf) - 1, &got, NULL) && got > 0)
                {
                    buf[got] = '\0';
                    const char* p = strstr(buf, "time_of_day");
                    if (p)
                    {
                        const char* eq = strchr(p, '=');
                        if (eq)
                        {
                            ++eq;
                            while (*eq == ' ' || *eq == '\t') ++eq;
                            if (strncmp(eq, "morning", 7) == 0)       s_AtmoPreset = 0;
                            else if (strncmp(eq, "day", 3) == 0)      s_AtmoPreset = 1;
                            else if (strncmp(eq, "overcast", 8) == 0) s_AtmoPreset = 2;
                            else if (strncmp(eq, "evening", 7) == 0)  s_AtmoPreset = 3;
                        }
                    }
                    p = strstr(buf, "fog_start");
                    if (p) { const char* eq = strchr(p, '='); if (eq) sscanf_s(eq + 1, "%f", &s_FogStart); }
                    p = strstr(buf, "fog_end");
                    if (p) { const char* eq = strchr(p, '='); if (eq) sscanf_s(eq + 1, "%f", &s_FogEnd); }
                    p = strstr(buf, "sky_rgb");
                    if (p) { const char* eq = strchr(p, '='); if (eq) sscanf_s(eq + 1, "%f %f %f", &s_SkyR, &s_SkyG, &s_SkyB); }
                }
                CloseHandle(hCfg);
            }
            if (s_FogEnd < s_FogStart + 10.0f) s_FogEnd = s_FogStart + 10.0f;
            Log360::Write("[ATMO] Preset=%d fog_start=%.1f fog_end=%.1f sky=(%.2f,%.2f,%.2f)",
                s_AtmoPreset, s_FogStart, s_FogEnd, s_SkyR, s_SkyG, s_SkyB);
        }

        DWORD clearCol = D3DCOLOR_XRGB(
            (int)(s_SkyR * 255.0f), (int)(s_SkyG * 255.0f), (int)(s_SkyB * 255.0f));
        XMFLOAT4 cSunDir = GetWeatherSunDir(weather);
        XMFLOAT4 cSunCol(cfg->sunR, cfg->sunG, cfg->sunB, 1.0f);
        XMFLOAT4 cAmbCol(cfg->ambientR, cfg->ambientG, cfg->ambientB, 1.0f);
        if (weather == 0 && lights.interior < 0.01f)
        {
            // Bright readable overcast Cordon morning (flashlight optional)
            if (cAmbCol.x < 0.34f) cAmbCol.x = 0.34f;
            if (cAmbCol.y < 0.38f) cAmbCol.y = 0.38f;
            if (cAmbCol.z < 0.36f) cAmbCol.z = 0.36f;
            if (cSunCol.x < 0.66f) cSunCol.x = 0.66f;
            if (cSunCol.y < 0.70f) cSunCol.y = 0.70f;
            if (cSunCol.z < 0.66f) cSunCol.z = 0.66f;
        }
        FLOAT fogDens = cfg->fogDensity;
        if (weather == 0)
        {
            if (s_AtmoPreset == 0) // morning
            {
                cSunCol = XMFLOAT4(0.68f, 0.56f, 0.44f, 1.0f);
                cAmbCol = XMFLOAT4(0.24f, 0.25f, 0.28f, 1.0f);
                clearCol = D3DCOLOR_XRGB(72, 74, 80);
            }
            else if (s_AtmoPreset == 1) // clear day
            {
                cSunCol = XMFLOAT4(0.76f, 0.74f, 0.68f, 1.0f);
                cAmbCol = XMFLOAT4(0.26f, 0.30f, 0.32f, 1.0f);
                clearCol = D3DCOLOR_XRGB(92, 112, 118);
            }
            else if (s_AtmoPreset == 3) // evening
            {
                cSunCol = XMFLOAT4(0.58f, 0.34f, 0.20f, 1.0f);
                cAmbCol = XMFLOAT4(0.18f, 0.16f, 0.19f, 1.0f);
                clearCol = D3DCOLOR_XRGB(62, 42, 36);
            }
            // Map fog_end into exp2 density so the preset visibly controls horizon distance
            const FLOAT span = s_FogEnd - s_FogStart;
            if (span > 1.0f)
            {
                fogDens = 0.55f / span;
            }
        }
        XMFLOAT4 cFogCol(cfg->fogR, cfg->fogG, cfg->fogB, fogDens);
        FLOAT lampRange = 13.0f;
        FLOAT lampInt   = 2.8f;
        FLOAT fireRange = 21.0f;
        FLOAT fireBase  = 3.85f;
        FLOAT flashRange = cfg->flashlightRange;
        FLOAT flashInt   = cfg->flashlightIntensity;
        FLOAT shadowStrength = 0.82f;
        bool  drawSky    = true;

        if (weather == 1) // СУМЕРКИ (lead-orange dusk, richer lamps/campfire)
        {
            clearCol   = D3DCOLOR_XRGB(56, 36, 28);
            cSunCol    = XMFLOAT4(0.48f, 0.26f, 0.14f, 1.0f);
            cAmbCol    = XMFLOAT4(0.14f, 0.12f, 0.15f, 1.0f);
            cFogCol    = XMFLOAT4(0.185f, 0.160f, 0.180f, 0.0085f); // lead-blue murk, horizon warms to orange toward the sun (PS_Sky)
            lampRange  = 15.0f;
            lampInt    = 4.2f;
            fireRange  = 24.0f;
            fireBase   = 5.40f;
            flashRange = 44.0f;
            flashInt   = 3.2f;
            shadowStrength = 0.88f;
        }
        else if (weather == 2) // НОЧЬ В ЗОНЕ (dark night, flashlight & campfire lead)
        {
            clearCol   = D3DCOLOR_XRGB(4, 6, 10);
            cSunCol    = XMFLOAT4(0.055f, 0.075f, 0.110f, 1.0f);
            cAmbCol    = XMFLOAT4(0.045f, 0.055f, 0.075f, 1.0f);
            cFogCol    = XMFLOAT4(0.022f, 0.032f, 0.048f, 0.022f); // dense dark: ~50% murk at 25 m, flashlight (LB) cuts through
            lampRange  = 16.0f;
            lampInt    = 5.2f;
            fireRange  = 26.0f;
            fireBase   = 6.50f;
            flashRange = 48.0f;
            flashInt   = 4.2f;
            shadowStrength = 0.40f;
            drawSky    = true; // Zone Night sky: dark clouds + moon halo, horizon = night fog (PS_Sky)
        }

        // Interior (bunker / stair corridor): the sun is gone, the ambient collapses to a dark
        // neutral grey (raw concrete, no green / yellow cast) and a single warm halogen pool
        // sits over Sidorovich's table. A weak cold daylight fill leaks in from the west
        // doorway through the campfire slot (the campfire is far away, so it is inert here).
        FLOAT lampR = 1.0f, lampG = 0.66f, lampB = 0.26f;
        FLOAT interiorK = 0.0f;
        if (lights.interior > 0.001f)
        {
            FLOAT k = (lights.interior > 1.0f) ? 1.0f : lights.interior;
            interiorK = k;
            FLOAT sunK   = 1.0f - 0.98f * k;  // sun 0.56 -> 0.011
            FLOAT ambK   = 1.0f - 0.80f * k;  // ambient 0.24 -> 0.048, then neutralised below
            FLOAT fogK   = 1.0f - 0.86f * k;
            cSunCol.x *= sunK;                 cSunCol.y *= sunK;                 cSunCol.z *= sunK;
            cAmbCol.x *= ambK;                 cAmbCol.y *= ambK;                 cAmbCol.z *= ambK;
            cFogCol.w *= fogK;
            cAmbCol.x += (0.22f - cAmbCol.x) * k;   // bright readable bunker/stair ambient
            cAmbCol.y += (0.22f - cAmbCol.y) * k;   // clear without flashlight
            cAmbCol.z += (0.24f - cAmbCol.z) * k;
            lampRange    *= 1.0f - 0.18f * k;  // wide warm lamp pool across bunker & door
            lampInt      *= 1.0f - 0.35f * k;  // clearly visible interior without flashlight
            // Soft living breathing + rare subtle twitch on Sidorovich's bunker lamp (zero-alloc)
            {
                FLOAT breathe = 0.94f + 0.06f * sinf(nowSec * 3.1f);
                FLOAT twitch  = (sinf(nowSec * 29.7f) > 0.965f) ? -0.10f : 0.0f;
                lampInt *= (breathe + twitch);
            }
            lampG        += (0.84f - lampG) * k;   // halogen white-warm, no yellow saturate
            lampB        += (0.64f - lampB) * k;
            fireBase     *= 1.0f - 0.90f * k;
            shadowStrength *= 1.0f - 0.80f * k;
            FLOAT cr = (FLOAT)((clearCol >> 16) & 0xFF) * sunK;
            FLOAT cg = (FLOAT)((clearCol >> 8)  & 0xFF) * sunK;
            FLOAT cb = (FLOAT)( clearCol        & 0xFF) * sunK;
            clearCol = D3DCOLOR_XRGB((int)cr, (int)cg, (int)cb);
        }

        g_pd3dDevice->Clear(0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, clearCol, 1.0f, 0);
        if (!g_SceneActive)
        {
            g_pd3dDevice->BeginScene();
            g_SceneActive = true;
        }

        XMMATRIX lightVpT = XMMatrixTranspose(g_LightViewProj);
        g_pd3dDevice->SetVertexShaderConstantF(8, (const FLOAT*)&lightVpT, 4);

        XMFLOAT4 cShadowParams(1.0f / (FLOAT)SHADOW_SIZE, 0.0022f, shadowStrength, g_ShadowReady ? 1.0f : 0.0f);
        g_pd3dDevice->SetPixelShaderConstantF(12, (const FLOAT*)&cShadowParams, 1);

        if (g_ShadowReady && g_pShadowTex)
        {
            g_pd3dDevice->SetTexture(1, g_pShadowTex);
            g_pd3dDevice->SetSamplerState(1, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
            g_pd3dDevice->SetSamplerState(1, D3DSAMP_MINFILTER, D3DTEXF_POINT);
            g_pd3dDevice->SetSamplerState(1, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
            g_pd3dDevice->SetSamplerState(1, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
            g_pd3dDevice->SetSamplerState(1, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        }

        XMFLOAT4 cCamPos(lights.camPos.x, lights.camPos.y, lights.camPos.z, lights.flashlightOn ? 1.0f : 0.0f);
        XMFLOAT4 cCamFwd(lights.camFwd.x, lights.camFwd.y, lights.camFwd.z, nowSec);

        FLOAT flicker = fireBase + 0.85f * sinf(nowSec * 12.1f) + 0.45f * cosf(nowSec * 25.3f);
        XMFLOAT4 cPt0Pos(lights.bunkerLampPos.x, lights.bunkerLampPos.y, lights.bunkerLampPos.z, 1.0f / lampRange);
        XMFLOAT4 cPt0Col(lampR, lampG, lampB, lampInt);
        XMFLOAT4 cPt1Pos(
            lights.campfirePos.x + 0.08f * sinf(nowSec * 14.7f),
            0.90f + 0.06f * cosf(nowSec * 19.3f),
            lights.campfirePos.z + 0.08f * cosf(nowSec * 11.9f),
            1.0f / fireRange);
        XMFLOAT4 cPt1Col(1.0f, 0.46f, 0.14f, flicker);
        if (interiorK > 0.001f)
        {
            // west doorway of the bunker (x -248.05, z -134.48): weak cold daylight fill,
            // fades in with the interior blend so BUNKER -> STAIRS -> OUTDOOR stays continuous
            const FLOAT doorInvRange = 1.0f / 4.5f;
            cPt1Pos.x += (-248.05f            - cPt1Pos.x) * interiorK;
            cPt1Pos.y += (-23.30f            - cPt1Pos.y) * interiorK;
            cPt1Pos.z += (-134.48f           - cPt1Pos.z) * interiorK;
            cPt1Pos.w += (doorInvRange       - cPt1Pos.w) * interiorK;
            cPt1Col.x += (0.52f              - cPt1Col.x) * interiorK;
            cPt1Col.y += (0.64f              - cPt1Col.y) * interiorK;
            cPt1Col.z += (0.82f              - cPt1Col.z) * interiorK;
            cPt1Col.w += (0.90f              - cPt1Col.w) * interiorK;
            // Warm dim stairwell light when approaching/entering the west staircase
            if (lights.camPos.x < -246.8f)
            {
                FLOAT sw = (-246.8f - lights.camPos.x) / 1.8f;
                if (sw > 1.0f) sw = 1.0f;
                const FLOAT swInvR = 1.0f / 12.0f;
                cPt1Pos.x += (-248.95f - cPt1Pos.x) * sw;
                cPt1Pos.y += (-21.85f  - cPt1Pos.y) * sw;
                cPt1Pos.z += (-134.43f - cPt1Pos.z) * sw;
                cPt1Pos.w += (swInvR   - cPt1Pos.w) * sw;
                cPt1Col.x += (1.00f    - cPt1Col.x) * sw;
                cPt1Col.y += (0.80f    - cPt1Col.y) * sw;
                cPt1Col.z += (0.54f    - cPt1Col.z) * sw;
                cPt1Col.w += (1.85f    - cPt1Col.w) * sw;
            }
        }

        FLOAT invFlashRange = (flashRange > 0.1f) ? (1.0f / flashRange) : (1.0f / 42.0f);
        XMFLOAT4 cFlashParams(invFlashRange, flashInt, 0.0f, 0.0f);

        g_pd3dDevice->SetPixelShaderConstantF(1,  (const FLOAT*)&cCamPos, 1);
        g_pd3dDevice->SetPixelShaderConstantF(2,  (const FLOAT*)&cCamFwd, 1);
        g_pd3dDevice->SetPixelShaderConstantF(3,  (const FLOAT*)&cSunDir, 1);
        g_pd3dDevice->SetPixelShaderConstantF(4,  (const FLOAT*)&cSunCol, 1);
        g_pd3dDevice->SetPixelShaderConstantF(5,  (const FLOAT*)&cAmbCol, 1);
        g_pd3dDevice->SetPixelShaderConstantF(6,  (const FLOAT*)&cFogCol, 1);
        g_pd3dDevice->SetPixelShaderConstantF(7,  (const FLOAT*)&cPt0Pos, 1);
        g_pd3dDevice->SetPixelShaderConstantF(8,  (const FLOAT*)&cPt0Col, 1);
        g_pd3dDevice->SetPixelShaderConstantF(9,  (const FLOAT*)&cPt1Pos, 1);
        g_pd3dDevice->SetPixelShaderConstantF(10, (const FLOAT*)&cPt1Col, 1);
        g_pd3dDevice->SetPixelShaderConstantF(13, (const FLOAT*)&cFlashParams, 1);

        // Pass 0: Procedural Skybox (all weather modes; horizon always equals Zone fog)
        if (drawSky)
        {
            g_pd3dDevice->SetRenderState(D3DRS_ZENABLE, FALSE);
            g_pd3dDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
            g_pd3dDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_CW);
            g_pd3dDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
            g_pd3dDevice->SetVertexDeclaration(g_pWorldDecl);
            g_pd3dDevice->SetVertexShader(g_pSkyVS);
            g_pd3dDevice->SetPixelShader(g_pSkyPS);
            g_pd3dDevice->SetStreamSource(0, g_pCubeVB, 0, sizeof(WorldVertex));
            g_pd3dDevice->SetIndices(g_pCubeIB);
            {
                XMMATRIX skyWvpT = XMMatrixTranspose(skyViewProj);
                g_pd3dDevice->SetVertexShaderConstantF(4, (const FLOAT*)&skyWvpT, 4);
                g_pd3dDevice->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, 24, 0, 12);
                CountDraw(12);
            }
        }
    }

    static void RenderDecals(const XMMATRIX& viewProj);

    void RenderWorldStatic(const XMMATRIX& viewProj, bool drawTerrain)
    {
        g_ActiveViewProj = viewProj;

        g_pd3dDevice->SetRenderState(D3DRS_ZENABLE, TRUE);
        g_pd3dDevice->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        g_pd3dDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_CCW);
        g_pd3dDevice->SetVertexShader(g_pWorldVS);
        g_pd3dDevice->SetPixelShader(g_pWorldPS);

        g_pd3dDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_ANISOTROPIC);
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
        // 2x instead of 8x: 720p + grazing terrain angles hide the difference,
        // while each anisotropic tap is a straight fill-rate cost on Xenos
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_MAXANISOTROPY, 2);
        {
            FLOAT lodBias = -0.5f;
            DWORD lodBiasBits = 0;
            memcpy(&lodBiasBits, &lodBias, sizeof(DWORD));
            g_pd3dDevice->SetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, lodBiasBits);
        }
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);

        g_pd3dDevice->SetVertexDeclaration(g_pWorldDecl);

        {
            // Pass 1A: Textured Ground Grid
            (void)drawTerrain;
            g_pd3dDevice->SetStreamSource(0, g_pGroundVB, 0, sizeof(WorldVertex));
            g_pd3dDevice->SetIndices(g_pGroundIB);
            const XMFLOAT4 groundColor(0.86f, 0.88f, 0.82f, 0.5f);
            SetWorldObjectConstants(XMMatrixIdentity(), viewProj, groundColor, TEX_GROUND, 1.0f, 1.0f, false);
            g_pd3dDevice->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, GROUND_VERT_COUNT, 0, GROUND_PRIM_COUNT);
            CountDraw(GROUND_PRIM_COUNT);

            // Pass 1B: Batched Static Level Geometry
            if (g_BatchRunCount > 0)
            {
                g_pd3dDevice->SetIndices(NULL);
                g_pd3dDevice->SetStreamSource(0, g_pStaticVB, 0, sizeof(WorldVertex));
                g_pd3dDevice->SetIndices(g_pStaticIB);
                const XMMATRIX id = XMMatrixIdentity();
                for (int r = 0; r < g_BatchRunCount; ++r)
                {
                    const StaticBatchRun& run = g_BatchRuns[r];
                    SetWorldObjectConstants(id, viewProj, run.color, run.tex, 1.0f, 1.0f, run.emissive);
                    g_pd3dDevice->DrawIndexedPrimitive(
                        D3DPT_TRIANGLELIST, 0, run.minVertex, run.numVertices, run.startIndex, run.primCount);
                    CountDraw(run.primCount);
                }
            }

            // Pass 1B-2: Binary .m360 3D Mesh Props (dedicated per-mesh VB/IB, stride = 32 bytes)
            if (g_MeshInstanceCount > 0)
            {
                g_pd3dDevice->SetVertexDeclaration(g_pWorldDecl);
                for (int i = 0; i < g_MeshInstanceCount; ++i)
                {
                    const MeshInstance& inst = g_MeshInstances[i];
                    const Mesh360::MeshAsset* asset = Mesh360::GetAsset(inst.meshHandle);
                    if (!asset) continue;

                    g_pd3dDevice->SetIndices(NULL);
                    Mesh360::BindMesh(g_pd3dDevice, inst.meshHandle);
                    SetWorldObjectConstantsSlot(inst.world, viewProj, inst.color, inst.texSlot, 1.0f, 1.0f, false);
                    g_pd3dDevice->DrawIndexedPrimitive(
                        D3DPT_TRIANGLELIST, 0, 0, asset->vertexCount, 0, asset->primCount);
                    CountDraw(asset->primCount);
                }
            }
        }

        // Bind unit cube VB/IB for dynamic props & enemies
        g_pd3dDevice->SetIndices(NULL);
        g_pd3dDevice->SetStreamSource(0, g_pCubeVB, 0, sizeof(WorldVertex));
        g_pd3dDevice->SetIndices(g_pCubeIB);

        // Pass 1C: bullet wallmarks (alpha-blended soft dark holes on static geometry)
        RenderDecals(viewProj);
    }

    // ---------------------------------------------------------------------------
    // Bullet Wallmarks: fixed ring buffer, zero heap allocs (vertex batch is static)
    // ---------------------------------------------------------------------------
    static const int MAX_DECALS = 64;

    struct DecalQuad
    {
        XMFLOAT3 pos;     // impact point pushed 0.015 m along the normal
        XMFLOAT3 normal;
        FLOAT    size;
        bool     active;
    };

    struct DecalVertex
    {
        FLOAT x, y, z;
        FLOAT u, v;
        FLOAT r, g, b, a;
    };

    static DecalQuad   g_Decals[MAX_DECALS];
    static int         g_DecalWrite    = 0;
    static int         g_DecalActive   = 0;
    static DecalVertex g_DecalVerts[MAX_DECALS * 6];
    static bool        g_DecalMemInit  = false;

    void ClearDecals()
    {
        ZeroMemory(g_Decals, sizeof(g_Decals));
        g_DecalWrite  = 0;
        g_DecalActive = 0;
    }

    void AddDecal(const XMFLOAT3& pos, const XMFLOAT3& normal, SurfaceMat mat)
    {
        if (!g_DecalMemInit)
        {
            ClearDecals();
            g_DecalMemInit = true;
        }

        FLOAT size = 0.075f;                       // concrete / brick / metal
        if (mat == MAT_WOOD)   size = 0.10f;
        if (mat == MAT_GROUND) size = 0.16f;

        DecalQuad& d = g_Decals[g_DecalWrite];
        g_DecalWrite = (g_DecalWrite + 1) % MAX_DECALS;
        d.pos.x   = pos.x + normal.x * 0.015f;     // lift off the surface: no z-fighting
        d.pos.y   = pos.y + normal.y * 0.015f;
        d.pos.z   = pos.z + normal.z * 0.015f;
        d.normal  = normal;
        d.size    = size;
        d.active  = true;
        if (g_DecalActive < MAX_DECALS) ++g_DecalActive;
    }

    static void RenderDecals(const XMMATRIX& viewProj)
    {
        if (g_DecalActive <= 0) return;

        int count = 0;
        for (int i = 0; i < MAX_DECALS; ++i)
        {
            const DecalQuad& d = g_Decals[i];
            if (!d.active) continue;

            // Tangent basis around the surface normal
            XMFLOAT3 ref    = (fabsf(d.normal.y) < 0.9f) ? XMFLOAT3(0.0f, 1.0f, 0.0f) : XMFLOAT3(1.0f, 0.0f, 0.0f);
            XMVECTOR n      = XMLoadFloat3(&d.normal);
            XMVECTOR t      = XMVector3Normalize(XMVector3Cross(n, XMLoadFloat3(&ref)));
            XMVECTOR b      = XMVector3Cross(n, t);
            XMFLOAT3 t3, b3;
            XMStoreFloat3(&t3, t);
            XMStoreFloat3(&b3, b);

            // Soft dark bullet hole; ground/wood marks are a touch wider and fainter
            FLOAT alpha = (d.size > 0.12f) ? 0.60f : 0.82f;
            FLOAT r = 0.045f, g = 0.040f, bl = 0.035f;

            // Two triangles, UV 0..1 (PS_Particle radial mask)
            for (int k = 0; k < 6; ++k)
            {
                static const FLOAT cu[6] = { -1.0f, 1.0f, 1.0f, -1.0f, 1.0f, -1.0f };
                static const FLOAT cv[6] = {  1.0f, 1.0f, -1.0f, 1.0f, -1.0f, -1.0f };
                FLOAT su = cu[k] * d.size;
                FLOAT sv = cv[k] * d.size;
                DecalVertex& v = g_DecalVerts[count * 6 + k];
                v.x = d.pos.x + t3.x * su + b3.x * sv;
                v.y = d.pos.y + t3.y * su + b3.y * sv;
                v.z = d.pos.z + t3.z * su + b3.z * sv;
                v.u = 0.5f + 0.5f * cu[k];
                v.v = 0.5f + 0.5f * cv[k];
                v.r = r; v.g = g; v.b = bl; v.a = alpha;
            }
            ++count;
        }
        if (count == 0) return;

        XMMATRIX wvpT = XMMatrixTranspose(viewProj);
        g_pd3dDevice->SetVertexDeclaration(g_pParticleDecl);
        g_pd3dDevice->SetVertexShader(g_pParticleVS);
        g_pd3dDevice->SetPixelShader(g_pParticlePS);
        g_pd3dDevice->SetVertexShaderConstantF(4, (const FLOAT*)&wvpT, 4);

        g_pd3dDevice->SetRenderState(D3DRS_ZENABLE, TRUE);
        g_pd3dDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        g_pd3dDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        g_pd3dDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        g_pd3dDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        g_pd3dDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);

        // Small depth bias on top of the 0.015 m offset (grazing angles / far walls)
        FLOAT depthBias = -0.00035f;
        DWORD depthBiasBits = 0;
        memcpy(&depthBiasBits, &depthBias, sizeof(DWORD));
        g_pd3dDevice->SetRenderState(D3DRS_DEPTHBIAS, depthBiasBits);

        g_pd3dDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, count * 2, g_DecalVerts, sizeof(DecalVertex));
        CountDraw(count * 2);

        DWORD zeroBias = 0;
        g_pd3dDevice->SetRenderState(D3DRS_DEPTHBIAS, zeroBias);
        g_pd3dDevice->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        g_pd3dDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_CCW);
        g_pd3dDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);

        // Restore the world pass shaders/declaration for the dynamic cubes that follow
        g_pd3dDevice->SetVertexDeclaration(g_pWorldDecl);
        g_pd3dDevice->SetVertexShader(g_pWorldVS);
        g_pd3dDevice->SetPixelShader(g_pWorldPS);
        g_BoundTex = -1;
    }

    void DrawDynamicCube(const XMMATRIX& world, const XMFLOAT4& color, bool emissive)
    {
        SetWorldObjectConstants(world, g_ActiveViewProj, color, TEX_WHITE, 1.0f, 1.0f, emissive);
        g_pd3dDevice->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, 24, 0, 12);
        CountDraw(12);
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

    void ExtractFrustumPlanes(const XMMATRIX& viewProj, FrustumPlane outPlanes[6])
    {
        XMFLOAT4X4 m;
        XMStoreFloat4x4(&m, viewProj);

        // Left
        outPlanes[0].a = m._14 + m._11; outPlanes[0].b = m._24 + m._21;
        outPlanes[0].c = m._34 + m._31; outPlanes[0].d = m._44 + m._41;
        // Right
        outPlanes[1].a = m._14 - m._11; outPlanes[1].b = m._24 - m._21;
        outPlanes[1].c = m._34 - m._31; outPlanes[1].d = m._44 - m._41;
        // Bottom
        outPlanes[2].a = m._14 + m._12; outPlanes[2].b = m._24 + m._22;
        outPlanes[2].c = m._34 + m._32; outPlanes[2].d = m._44 + m._42;
        // Top
        outPlanes[3].a = m._14 - m._12; outPlanes[3].b = m._24 - m._22;
        outPlanes[3].c = m._34 - m._32; outPlanes[3].d = m._44 - m._42;
        // Near (D3D 0..1 depth)
        outPlanes[4].a = m._13; outPlanes[4].b = m._23;
        outPlanes[4].c = m._33; outPlanes[4].d = m._43;
        // Far
        outPlanes[5].a = m._14 - m._13; outPlanes[5].b = m._24 - m._23;
        outPlanes[5].c = m._34 - m._33; outPlanes[5].d = m._44 - m._43;

        for (int i = 0; i < 6; ++i) NormalizePlane(outPlanes[i]);
    }

    bool IsAabbInFrustum(const FrustumPlane planes[6], const XMFLOAT3& center, const XMFLOAT3& halfExtents)
    {
        for (int i = 0; i < 6; ++i)
        {
            const FrustumPlane& p = planes[i];
            FLOAT px = center.x + ((p.a >= 0.0f) ? halfExtents.x : -halfExtents.x);
            FLOAT py = center.y + ((p.b >= 0.0f) ? halfExtents.y : -halfExtents.y);
            FLOAT pz = center.z + ((p.c >= 0.0f) ? halfExtents.z : -halfExtents.z);
            if (p.a * px + p.b * py + p.c * pz + p.d < 0.0f)
            {
                return false;
            }
        }
        return true;
    }

    void SetCustomLighting(const XMFLOAT3& sunDir, const XMFLOAT3& sunCol, const XMFLOAT3& ambCol)
    {
        if (!g_pd3dDevice) return;
        FLOAT len = sqrtf(sunDir.x * sunDir.x + sunDir.y * sunDir.y + sunDir.z * sunDir.z);
        FLOAT inv = (len > 1e-4f) ? (1.0f / len) : 1.0f;
        XMFLOAT4 cSunDir(sunDir.x * inv, sunDir.y * inv, sunDir.z * inv, 0.0f);
        XMFLOAT4 cSunCol(sunCol.x, sunCol.y, sunCol.z, 1.0f);
        XMFLOAT4 cAmbCol(ambCol.x, ambCol.y, ambCol.z, 1.0f);
        g_pd3dDevice->SetPixelShaderConstantF(3, (const FLOAT*)&cSunDir, 1);
        g_pd3dDevice->SetPixelShaderConstantF(4, (const FLOAT*)&cSunCol, 1);
        g_pd3dDevice->SetPixelShaderConstantF(5, (const FLOAT*)&cAmbCol, 1);
    }

    void SetFog(const XMFLOAT3& fogColor, FLOAT fogStart, FLOAT fogEnd)
    {
        if (!g_pd3dDevice) return;
        if (fogEnd < fogStart + 1.0f) fogEnd = fogStart + 1.0f;
        s_FogStart = fogStart;
        s_FogEnd   = fogEnd;

        const FLOAT span = fogEnd - fogStart;
        const FLOAT dens = 1.65f / span;
        XMFLOAT4 cFog(fogColor.x, fogColor.y, fogColor.z, dens);
        // Xbox 360 D3D9 uses programmable shaders only (PS_World reads fog RGB + density from c6)
        g_pd3dDevice->SetPixelShaderConstantF(6, (const FLOAT*)&cFog, 1);
    }

    void SetPointLightPair(
        const XMFLOAT3& pos0, FLOAT range0, const XMFLOAT3& col0,
        const XMFLOAT3& pos1, FLOAT range1, const XMFLOAT3& col1)
    {
        if (!g_pd3dDevice) return;
        FLOAT invR0 = (range0 > 0.1f) ? (1.0f / range0) : 0.0f;
        FLOAT invR1 = (range1 > 0.1f) ? (1.0f / range1) : 0.0f;
        XMFLOAT4 cPt0Pos(pos0.x, pos0.y, pos0.z, invR0);
        XMFLOAT4 cPt0Col(col0.x, col0.y, col0.z, 2.4f);
        XMFLOAT4 cPt1Pos(pos1.x, pos1.y, pos1.z, invR1);
        XMFLOAT4 cPt1Col(col1.x, col1.y, col1.z, 2.4f);
        g_pd3dDevice->SetPixelShaderConstantF(7,  (const FLOAT*)&cPt0Pos, 1);
        g_pd3dDevice->SetPixelShaderConstantF(8,  (const FLOAT*)&cPt0Col, 1);
        g_pd3dDevice->SetPixelShaderConstantF(9,  (const FLOAT*)&cPt1Pos, 1);
        g_pd3dDevice->SetPixelShaderConstantF(10, (const FLOAT*)&cPt1Col, 1);
    }

    void DrawMaterialCube(
        const XMMATRIX& world,
        const XMFLOAT4& color,
        int texMgrSlot,
        FLOAT uvX,
        FLOAT uvY,
        bool emissive)
    {
        IDirect3DTexture9* tex = (texMgrSlot >= 0 && texMgrSlot < TextureManager360::TEX_COUNT)
            ? TextureManager360::Get((TextureManager360::TexSlot)texMgrSlot)
            : Textures360::Get(TEX_WHITE);
        if (tex != NULL)
        {
            g_pd3dDevice->SetTexture(0, tex);
            g_BoundTex = -1;
        }
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);

        XMMATRIX wT   = XMMatrixTranspose(world);
        XMMATRIX wvpT = XMMatrixTranspose(XMMatrixMultiply(world, g_ActiveViewProj));
        XMFLOAT4 uvScale(uvX, uvY, 0.0f, 0.0f);
        g_pd3dDevice->SetVertexShaderConstantF(0,  (const FLOAT*)&wT, 4);
        g_pd3dDevice->SetVertexShaderConstantF(4,  (const FLOAT*)&wvpT, 4);
        g_pd3dDevice->SetVertexShaderConstantF(12, (const FLOAT*)&uvScale, 1);
        g_pd3dDevice->SetPixelShaderConstantF(0, (const FLOAT*)&color, 1);

        XMFLOAT4 flashConst(0.0f, 0.0f, 0.0f, emissive ? 1.0f : 0.0f);
        g_pd3dDevice->SetPixelShaderConstantF(11, (const FLOAT*)&flashConst, 1);

        g_pd3dDevice->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, 24, 0, 12);
        CountDraw(12);
    }

    void RenderSkybox(
        const XMMATRIX& skyViewProj,
        const XMFLOAT3& sunDir,
        const XMFLOAT3& sunCol,
        const XMFLOAT3& zenithCol,
        const XMFLOAT3& horizonCol)
    {
        if (!g_pd3dDevice) return;
        FLOAT len = sqrtf(sunDir.x * sunDir.x + sunDir.y * sunDir.y + sunDir.z * sunDir.z);
        FLOAT inv = (len > 1e-4f) ? (1.0f / len) : 1.0f;
        XMFLOAT4 cSunDir(sunDir.x * inv, sunDir.y * inv, sunDir.z * inv, 0.0f);
        XMFLOAT4 cSunCol(sunCol.x, sunCol.y, sunCol.z, 1.0f);
        // PS_Sky derives zenith from c5 (scaled ~0.62..0.80) and horizon from c6
        XMFLOAT4 cSkyZenith(zenithCol.x * 1.45f, zenithCol.y * 1.32f, zenithCol.z * 1.20f, 1.0f);
        XMFLOAT4 cSkyHorizon(horizonCol.x, horizonCol.y, horizonCol.z, 0.005f);

        g_pd3dDevice->SetPixelShaderConstantF(3, (const FLOAT*)&cSunDir, 1);
        g_pd3dDevice->SetPixelShaderConstantF(4, (const FLOAT*)&cSunCol, 1);
        g_pd3dDevice->SetPixelShaderConstantF(5, (const FLOAT*)&cSkyZenith, 1);
        g_pd3dDevice->SetPixelShaderConstantF(6, (const FLOAT*)&cSkyHorizon, 1);

        g_pd3dDevice->SetRenderState(D3DRS_ZENABLE, FALSE);
        g_pd3dDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        g_pd3dDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_CW);
        g_pd3dDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        g_pd3dDevice->SetVertexDeclaration(g_pWorldDecl);
        g_pd3dDevice->SetVertexShader(g_pSkyVS);
        g_pd3dDevice->SetPixelShader(g_pSkyPS);
        g_pd3dDevice->SetStreamSource(0, g_pCubeVB, 0, sizeof(WorldVertex));
        g_pd3dDevice->SetIndices(g_pCubeIB);

        XMMATRIX skyWvpT = XMMatrixTranspose(skyViewProj);
        g_pd3dDevice->SetVertexShaderConstantF(4, (const FLOAT*)&skyWvpT, 4);
        g_pd3dDevice->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, 24, 0, 12);
        CountDraw(12);

        g_pd3dDevice->SetRenderState(D3DRS_ZENABLE, TRUE);
        g_pd3dDevice->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        g_pd3dDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_CCW);
    }

    void DrawMeshAsset(
        const MeshLoader360::MeshAsset& mesh,
        const XMMATRIX& world,
        const XMFLOAT4& color,
        int texMgrSlot,
        FLOAT uvX,
        FLOAT uvY,
        bool emissive)
    {
        if (!g_pd3dDevice || !mesh.vb || !mesh.ib || mesh.primCount == 0) return;

        IDirect3DTexture9* tex = (texMgrSlot >= 0 && texMgrSlot < TextureManager360::TEX_COUNT)
            ? TextureManager360::Get((TextureManager360::TexSlot)texMgrSlot)
            : Textures360::Get(TEX_WHITE);
        if (tex != NULL)
        {
            g_pd3dDevice->SetTexture(0, tex);
            g_BoundTex = -1;
        }
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);

        g_pd3dDevice->SetVertexDeclaration(g_pWorldDecl);
        g_pd3dDevice->SetVertexShader(g_pWorldVS);
        g_pd3dDevice->SetPixelShader(g_pWorldPS);
        g_pd3dDevice->SetStreamSource(0, mesh.vb, 0, sizeof(MeshLoader360::MeshVertex));
        g_pd3dDevice->SetIndices(mesh.ib);

        XMMATRIX wT   = XMMatrixTranspose(world);
        XMMATRIX wvpT = XMMatrixTranspose(XMMatrixMultiply(world, g_ActiveViewProj));
        XMFLOAT4 uvScale(uvX, uvY, 0.0f, 0.0f);
        g_pd3dDevice->SetVertexShaderConstantF(0,  (const FLOAT*)&wT, 4);
        g_pd3dDevice->SetVertexShaderConstantF(4,  (const FLOAT*)&wvpT, 4);
        g_pd3dDevice->SetVertexShaderConstantF(12, (const FLOAT*)&uvScale, 1);
        g_pd3dDevice->SetPixelShaderConstantF(0, (const FLOAT*)&color, 1);

        XMFLOAT4 flashConst(0.0f, 0.0f, 0.0f, emissive ? 1.0f : 0.0f);
        g_pd3dDevice->SetPixelShaderConstantF(11, (const FLOAT*)&flashConst, 1);

        g_pd3dDevice->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, mesh.vertexCount, 0, mesh.primCount);
        CountDraw(mesh.primCount);
    }

    void BindCubeGeometry()
    {
        g_pd3dDevice->SetVertexDeclaration(g_pWorldDecl);
        g_pd3dDevice->SetVertexShader(g_pWorldVS);
        g_pd3dDevice->SetPixelShader(g_pWorldPS);
        g_pd3dDevice->SetStreamSource(0, g_pCubeVB, 0, sizeof(WorldVertex));
        g_pd3dDevice->SetIndices(g_pCubeIB);
        g_BoundTex = -1;
    }

    void RenderParticles(const XMMATRIX& viewProj, const XMFLOAT3& camRight, const XMFLOAT3& camUp, const XMFLOAT3& camPos)
    {
        Particles360::Render(
            g_pd3dDevice, g_pParticleDecl, g_pParticleVS, g_pParticlePS,
            viewProj, camRight, camUp, camPos);
    }

    void BeginViewmodelPass()
    {
        g_pd3dDevice->Clear(0, NULL, D3DCLEAR_ZBUFFER, 0, 1.0f, 0);
        g_pd3dDevice->SetVertexDeclaration(g_pWorldDecl);
        g_pd3dDevice->SetVertexShader(g_pWorldVS);
        g_pd3dDevice->SetPixelShader(g_pWorldPS);
        g_pd3dDevice->SetStreamSource(0, g_pCubeVB, 0, sizeof(WorldVertex));
        g_pd3dDevice->SetIndices(g_pCubeIB);
        // Disable shadow sampling for camera-local weapon viewmodel
        XMFLOAT4 shadowOff(1.0f / (FLOAT)SHADOW_SIZE, 0.0022f, 0.0f, 0.0f);
        g_pd3dDevice->SetPixelShaderConstantF(12, (const FLOAT*)&shadowOff, 1);
        g_BoundTex = -1;
    }

    void DrawViewmodelCube(
        const XMMATRIX& partViewSpace,
        const XMMATRIX& camWorld,
        const XMMATRIX& vmProj,
        const XMFLOAT4& color,
        TextureId tex,
        FLOAT uvX,
        FLOAT uvY,
        bool emissive)
    {
        BindTexture(tex);

        XMMATRIX wT   = XMMatrixTranspose(XMMatrixMultiply(partViewSpace, camWorld));
        XMMATRIX wvpT = XMMatrixTranspose(XMMatrixMultiply(partViewSpace, vmProj));
        XMFLOAT4 uvScale(uvX, uvY, 0.0f, 0.0f);

        g_pd3dDevice->SetVertexShaderConstantF(0,  (const FLOAT*)&wT, 4);
        g_pd3dDevice->SetVertexShaderConstantF(4,  (const FLOAT*)&wvpT, 4);
        g_pd3dDevice->SetVertexShaderConstantF(12, (const FLOAT*)&uvScale, 1);
        g_pd3dDevice->SetPixelShaderConstantF(0, (const FLOAT*)&color, 1);

        FLOAT flashBoost = g_MuzzleFlashOn ? 1.0f : 0.0f;
        XMFLOAT4 flashConst(1.2f * flashBoost, 0.85f * flashBoost, 0.35f * flashBoost, emissive ? 1.0f : 0.0f);
        g_pd3dDevice->SetPixelShaderConstantF(11, (const FLOAT*)&flashConst, 1);

        g_pd3dDevice->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, 24, 0, 12);
        CountDraw(12);
    }

    bool IsShadowReady()
    {
        return g_ShadowReady;
    }

    XMMATRIX GetLightViewProj()
    {
        return g_LightViewProj;
    }

    void RenderHud(const Hud360::HudState& state)
    {
        Hud360::Render(g_pd3dDevice, g_pHudDecl, g_pHudVS, g_pHudPS, SCREEN_W, SCREEN_H, state);
    }

    void EndFrame(bool captureStream)
    {
        if (g_SceneActive)
        {
            g_pd3dDevice->EndScene();
            g_SceneActive = false;
        }
#if ENGINE_ENABLE_STREAM
        if (captureStream)
        {
            Stream360::TickAndCapture(g_pd3dDevice);
        }
#else
        (void)captureStream;
#endif
        // [PERF] Present timing: blocks on vsync, shows whether the GPU misses the
        // 16.7 ms budget (present ~16/33 ms) even when CPU render time looks tiny
        LARGE_INTEGER p0, p1;
        QueryPerformanceCounter(&p0);
        g_pd3dDevice->Present(NULL, NULL, NULL, NULL);
        QueryPerformanceCounter(&p1);
        g_PresentMs = (FLOAT)((p1.QuadPart - p0.QuadPart) * g_InvFreq * 1000.0);
    }

    // ------------------------------------------------------------------ Optional splash screen
    static const UINT SPLASH_MAX_FILE  = 1536u * 1024u;   // 2048x1024 DXT1 + mips = 1398 KB
    static const UINT SPLASH_CONTENT_W = 1280u;           // real logo size inside the pow2 canvas
    static const UINT SPLASH_CONTENT_H = 720u;
    static BYTE       g_SplashFileBuf[SPLASH_MAX_FILE];    // Init-only scratch, never in the frame loop
    static UINT       g_SplashTexW = 0;
    static UINT       g_SplashTexH = 0;

    struct SplashVertex        // matches g_pParticleDecl: Pos(F3) / UV(F2) / Color(F4)
    {
        FLOAT x, y, z;
        FLOAT u, v;
        FLOAT r, g, b, a;
    };

    static bool SplashIsPow2(UINT v)
    {
        return v != 0 && (v & (v - 1)) == 0;
    }

    IDirect3DTexture9* LoadSplashTexture(const char* path)
    {
        if (!g_pd3dDevice || path == NULL) return NULL;

        HANDLE hFile = CreateFileA(
            path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            Log360::Write("[SPLASH] Logo texture missing: %s", path);
            return NULL;
        }
        DWORD fileSize = GetFileSize(hFile, NULL);
        if (fileSize == INVALID_FILE_SIZE || fileSize < sizeof(Tex360Header) || fileSize > SPLASH_MAX_FILE)
        {
            CloseHandle(hFile);
            Log360::Write("[SPLASH] Logo texture bad size: %lu", (unsigned long)fileSize);
            return NULL;
        }
        DWORD bytesRead = 0;
        BOOL ok = ReadFile(hFile, g_SplashFileBuf, fileSize, &bytesRead, NULL);
        CloseHandle(hFile);
        if (!ok || bytesRead != fileSize)
        {
            Log360::Write("[SPLASH] Logo texture read failed");
            return NULL;
        }

        const Tex360Header* hdr = (const Tex360Header*)g_SplashFileBuf;
        if (hdr->magic != TEX360_MAGIC || hdr->version != TEX360_VERSION ||
            !SplashIsPow2(hdr->width) || !SplashIsPow2(hdr->height) ||
            hdr->width > 2048 || hdr->height > 2048 ||
            hdr->mipLevels == 0 || hdr->format > 2 ||
            (sizeof(Tex360Header) + hdr->dataSize) > bytesRead)
        {
            Log360::Write("[SPLASH] Logo texture header rejected");
            return NULL;
        }

        D3DFORMAT d3dFmt = D3DFMT_A8R8G8B8;
        if (hdr->format == 1)      d3dFmt = D3DFMT_DXT1;
        else if (hdr->format == 2) d3dFmt = D3DFMT_DXT5;

        IDirect3DTexture9* pTex = NULL;
        if (FAILED(g_pd3dDevice->CreateTexture(hdr->width, hdr->height, hdr->mipLevels, 0, d3dFmt, D3DPOOL_DEFAULT, &pTex, NULL)) || !pTex)
        {
            Log360::Write("[SPLASH] CreateTexture %ux%u failed", hdr->width, hdr->height);
            return NULL;
        }

        DWORD tileFlags = 0;
        if (!XGIsPackedTexture(pTex)) tileFlags |= XGTILE_NONPACKED;
        if (XGIsBorderTexture(pTex))   tileFlags |= XGTILE_BORDER;
        DWORD gpuFmt  = XGGetGpuFormat(d3dFmt);
        bool  isTiled = (XGIsTiledFormat(d3dFmt) != FALSE);

        const BYTE* payload = g_SplashFileBuf + sizeof(Tex360Header);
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
                Log360::Write("[SPLASH] Logo texture mip data truncated");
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

        g_SplashTexW = hdr->width;
        g_SplashTexH = hdr->height;
        Log360::Write("[SPLASH] Logo texture %ux%u (content %ux%u) loaded",
            hdr->width, hdr->height, SPLASH_CONTENT_W, SPLASH_CONTENT_H);
        return pTex;
    }

    void ReleaseSplashTexture(IDirect3DTexture9*& tex)
    {
        if (tex)
        {
            tex->Release();
            tex = NULL;
        }
    }

    void RenderSplash(IDirect3DTexture9* tex, FLOAT alpha)
    {
        if (!g_pd3dDevice) return;
        if (!(alpha >= 0.0f)) alpha = 0.0f;
        if (alpha > 1.0f)    alpha = 1.0f;

        // pure black frame behind the logo
        g_pd3dDevice->Clear(0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF000000, 1.0f, 0);
        if (!g_SceneActive)
        {
            g_pd3dDevice->BeginScene();
            g_SceneActive = true;
        }
        if (tex == NULL || alpha <= 0.002f) return;

        // the 1280x720 logo lives in the top-left corner of the pow2 canvas
        FLOAT uMax = 1.0f;
        FLOAT vMax = 1.0f;
        if (g_SplashTexW >= SPLASH_CONTENT_W && g_SplashTexH >= SPLASH_CONTENT_H)
        {
            uMax = (FLOAT)SPLASH_CONTENT_W / (FLOAT)g_SplashTexW;
            vMax = (FLOAT)SPLASH_CONTENT_H / (FLOAT)g_SplashTexH;
        }

        // NDC quad (identity WorldViewProj in VS_Particle), fade via vertex alpha
        static SplashVertex quad[6];
        static const FLOAT qx[6] = { -1.0f, 1.0f, 1.0f, -1.0f, 1.0f, -1.0f };
        static const FLOAT qy[6] = {  1.0f, 1.0f, -1.0f, 1.0f, -1.0f, -1.0f };
        static const FLOAT qu[6] = {  0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 0.0f };
        static const FLOAT qv[6] = {  0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f };
        for (int k = 0; k < 6; ++k)
        {
            quad[k].x = qx[k];
            quad[k].y = qy[k];
            quad[k].z = 0.0f;
            quad[k].u = qu[k] * uMax;
            quad[k].v = qv[k] * vMax;
            quad[k].r = 1.0f;
            quad[k].g = 1.0f;
            quad[k].b = 1.0f;
            quad[k].a = alpha;
        }

        static const FLOAT identWvp[16] =
        {
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f
        };

        g_pd3dDevice->SetVertexDeclaration(g_pParticleDecl);
        g_pd3dDevice->SetVertexShader(g_pParticleVS);
        g_pd3dDevice->SetPixelShader(g_pSplashPS);
        g_pd3dDevice->SetVertexShaderConstantF(4, identWvp, 4);

        g_pd3dDevice->SetTexture(0, tex);
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        g_pd3dDevice->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);

        g_pd3dDevice->SetRenderState(D3DRS_ZENABLE, FALSE);
        g_pd3dDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        g_pd3dDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        g_pd3dDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        g_pd3dDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        g_pd3dDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);

        g_pd3dDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, quad, sizeof(SplashVertex));

        // leave the device as the world pipeline expects it (matches the HUD exit states)
        g_pd3dDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        g_pd3dDevice->SetRenderState(D3DRS_ZENABLE, TRUE);
        g_pd3dDevice->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
    }

    // ------------------------------------------------------------------ Main menu (STATE_MAIN_MENU)
    // Backdrop: menu_bg.t360 through the regular .t360 loader, or a smooth
    // dark-gray gradient quad (TEX_WHITE x per-corner vertex color) when the
    // file is absent. The text block itself is Hud360::RenderMainMenu.
    void RenderMainMenu(IDirect3DTexture9* bgTex, const Hud360::MainMenuState& state)
    {
        if (!g_pd3dDevice) return;

        if (bgTex != NULL)
        {
            // full-screen backdrop image (Clear + BeginScene + quad + state restore)
            RenderSplash(bgTex, 1.0f);
        }
        else
        {
            // fallback: one fullscreen quad, bilinear corner colors = vertical gradient
            g_pd3dDevice->Clear(0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF000000, 1.0f, 0);
            if (!g_SceneActive)
            {
                g_pd3dDevice->BeginScene();
                g_SceneActive = true;
            }

            static SplashVertex quad[6];
            static const FLOAT qx[6] = { -1.0f, 1.0f, 1.0f, -1.0f, 1.0f, -1.0f };
            static const FLOAT qy[6] = {  1.0f, 1.0f, -1.0f, 1.0f, -1.0f, -1.0f };
            static const FLOAT qu[6] = {  0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 0.0f };
            static const FLOAT qv[6] = {  0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f };
            for (int k = 0; k < 6; ++k)
            {
                quad[k].x = qx[k];
                quad[k].y = qy[k];
                quad[k].z = 0.0f;
                quad[k].u = qu[k];
                quad[k].v = qv[k];
                quad[k].r = (qy[k] > 0.0f) ? 0.155f : 0.052f;   // top lighter, bottom darker
                quad[k].g = (qy[k] > 0.0f) ? 0.150f : 0.050f;
                quad[k].b = (qy[k] > 0.0f) ? 0.140f : 0.048f;
                quad[k].a = 1.0f;
            }

            static const FLOAT identWvp[16] =
            {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 0.0f, 0.0f, 1.0f
            };

            g_BoundTex = -1;               // force re-bind of the white 1x1 texture
            BindTexture(TEX_WHITE);
            g_pd3dDevice->SetVertexDeclaration(g_pParticleDecl);
            g_pd3dDevice->SetVertexShader(g_pParticleVS);
            g_pd3dDevice->SetPixelShader(g_pSplashPS);
            g_pd3dDevice->SetVertexShaderConstantF(4, identWvp, 4);

            g_pd3dDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
            g_pd3dDevice->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
            g_pd3dDevice->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
            g_pd3dDevice->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
            g_pd3dDevice->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);

            g_pd3dDevice->SetRenderState(D3DRS_ZENABLE, FALSE);
            g_pd3dDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
            g_pd3dDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
            g_pd3dDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);

            g_pd3dDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, quad, sizeof(SplashVertex));

            g_pd3dDevice->SetRenderState(D3DRS_ZENABLE, TRUE);
            g_pd3dDevice->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        }

        Hud360::RenderMainMenu(g_pd3dDevice, g_pHudDecl, g_pHudVS, g_pHudPS, SCREEN_W, SCREEN_H, state);
    }

    IDirect3DDevice9* GetDevice()
    {
        return g_pd3dDevice;
    }

    void AddFrameStats(int calls, int prims)
    {
        g_StatDrawCalls += (DWORD)calls;
        g_StatTris      += (DWORD)prims;
    }

    void TakeFrameStats(DWORD& outCalls, DWORD& outTris, FLOAT& outPresentMs)
    {
        outCalls     = g_StatDrawCalls;
        outTris      = g_StatTris;
        outPresentMs = g_PresentMs;
        g_StatDrawCalls = 0;
        g_StatTris      = 0;
        g_PresentMs     = 0.0f;
    }

    int GetStaticBatchCount()
    {
        return g_BatchRunCount;
    }
}
