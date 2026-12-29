// ============================================================================
// TextureManager360.cpp — Static DDS Texture Loader & Cache (Xbox 360)
// Zero-alloc after Init(); safe 1x1 white fallback when DDS files are absent.
// ============================================================================

#include <xtl.h>
#include <d3dx9.h>
#include "Engine/TextureManager360.h"
#include "Engine/Log360.h"

namespace TextureManager360
{
    static const char* const g_TexPaths[TEX_COUNT] =
    {
        "game:\\Data\\Textures\\ground.dds",
        "game:\\Data\\Textures\\asphalt.dds",
        "game:\\Data\\Textures\\concrete.dds",
        "game:\\Data\\Textures\\wood.dds",
        "game:\\Data\\Textures\\metal.dds",
        "game:\\Data\\Textures\\prop.dds"
    };

    static IDirect3DTexture9* g_Textures[TEX_COUNT];
    static IDirect3DTexture9* g_FallbackTex = NULL;
    static int g_LoadedCount = 0;

    static void CreateFallbackTexture(IDirect3DDevice9* dev)
    {
        if (g_FallbackTex || !dev) return;
        if (SUCCEEDED(dev->CreateTexture(1, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &g_FallbackTex, NULL)) && g_FallbackTex)
        {
            D3DLOCKED_RECT lr;
            if (SUCCEEDED(g_FallbackTex->LockRect(0, &lr, NULL, 0)) && lr.pBits)
            {
                *(DWORD*)lr.pBits = 0xFFFFFFFFu;
                g_FallbackTex->UnlockRect(0);
            }
        }
    }

    void Init(IDirect3DDevice9* dev)
    {
        Shutdown();
        g_LoadedCount = 0;
        if (!dev) return;
        CreateFallbackTexture(dev);

        for (int i = 0; i < TEX_COUNT; ++i)
        {
            g_Textures[i] = NULL;
            const DWORD attr = GetFileAttributesA(g_TexPaths[i]);
            if (attr == 0xFFFFFFFFu)
            {
                continue;
            }
            IDirect3DTexture9* tex = NULL;
            HRESULT hr = D3DXCreateTextureFromFileExA(
                dev,
                g_TexPaths[i],
                D3DX_DEFAULT_NONPOW2,
                D3DX_DEFAULT_NONPOW2,
                D3DX_DEFAULT,
                0,
                D3DFMT_UNKNOWN,
                D3DPOOL_DEFAULT,
                D3DX_FILTER_LINEAR,
                D3DX_FILTER_LINEAR,
                0,
                NULL,
                NULL,
                &tex);
            if (SUCCEEDED(hr) && tex != NULL)
            {
                g_Textures[i] = tex;
                g_LoadedCount++;
            }
        }
        Log360::Write("[TEXMGR] Loaded %d/%d DDS textures from Data\\Textures\\ (1x1 fallback active)",
            g_LoadedCount, TEX_COUNT);
    }

    void Shutdown()
    {
        for (int i = 0; i < TEX_COUNT; ++i)
        {
            if (g_Textures[i])
            {
                g_Textures[i]->Release();
                g_Textures[i] = NULL;
            }
        }
        if (g_FallbackTex)
        {
            g_FallbackTex->Release();
            g_FallbackTex = NULL;
        }
        g_LoadedCount = 0;
    }

    IDirect3DTexture9* Get(TexSlot slot)
    {
        if (slot >= 0 && slot < TEX_COUNT && g_Textures[slot] != NULL)
        {
            return g_Textures[slot];
        }
        return g_FallbackTex;
    }

    int GetLoadedCount()
    {
        return g_LoadedCount;
    }
}
