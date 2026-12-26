// ============================================================================
// Textures360.cpp — Built-in Photo / Procedural Tiled Mipmapped Textures for Xbox 360 (Xenos)
// - Built-in slots load 512x512 DXT1 photo .t360 from game:\Data\Assets when present;
//   the zero-alloc procedural generators below are the seamless fallback
// - Procedural textures are generated once at startup using static scratch buffers
// - Tiled via XEDK XGTileTextureLevel with XGIsPackedTexture / XGIsBorderTexture
// - Full 2x2 box-filtered mipmap chains to eliminate distant TV shimmering
// ============================================================================

#include <xtl.h>
#include <xgraphics.h>
#include <math.h>
#include "Engine/Textures360.h"
#include "Engine/LevelTypes.h"
#include "Engine/Log360.h"

namespace Textures360
{
    static const UINT TEX_SIZE     = 256;
    static const UINT T360_BUF_MAX = 1536u * 1024u; // 1.5 MB static .t360 scratch buffer (fits 1024x1024 + mips)

    struct CustomTextureSlot
    {
        bool               used;
        char               path[96];
        IDirect3DTexture9* tex;
        UINT               vramBytes;
    };

    static IDirect3DDevice9*  g_Device       = NULL;
    static IDirect3DTexture9* g_Textures[TEX_COUNT];
    static UINT               g_TotalBytes   = 0;

    // Photo .t360 behind each built-in slot (NULL = procedural only). Loaded at Init;
    // when the file is missing the procedural generator below is used instead.
    static const char* const g_PhotoSlotPath[TEX_COUNT] =
    {
        NULL,                                              // TEX_WHITE
        "game:\\Data\\Assets\\ground_mud_leaves.t360",     // TEX_GROUND
        "game:\\Data\\Assets\\concrete_rebar.t360",        // TEX_CONCRETE
        "game:\\Data\\Assets\\metal_rust_04.t360",         // TEX_RUSTY_METAL
        NULL,                                              // TEX_WOOD
        "game:\\Data\\Assets\\brick_broken.t360",          // TEX_BRICK
        "game:\\Data\\Assets\\asphalt_worn.t360",          // TEX_ASPHALT
        "game:\\Data\\Assets\\trail_rocky.t360",           // TEX_TRAIL
        "game:\\Data\\Assets\\planks_black.t360",          // TEX_PLANKS
        "game:\\Data\\Assets\\metal_rust_05.t360",         // TEX_RUST_HEAVY
    };
    static bool g_PhotoSlotLoaded[TEX_COUNT];

    static CustomTextureSlot  g_Custom[MAX_CUSTOM_TEXTURES];
    static int                g_CustomCount  = 0;
    static UINT               g_CustomBytes  = 0;

    // Static scratch buffers for level 0 (256x256), mip downsampling, and .t360 file reads
    static DWORD g_MipSrc[TEX_SIZE * TEX_SIZE];
    static DWORD g_MipDst[(TEX_SIZE / 2) * (TEX_SIZE / 2)];
    static BYTE  g_T360Buf[T360_BUF_MAX];

    static FLOAT Clamp01(FLOAT v)
    {
        return (v < 0.0f) ? 0.0f : ((v > 1.0f) ? 1.0f : v);
    }

    static FLOAT LerpF(FLOAT a, FLOAT b, FLOAT t)
    {
        return a + (b - a) * t;
    }

    static DWORD PackRGB(FLOAT r, FLOAT g, FLOAT b)
    {
        UINT ir = (UINT)(Clamp01(r) * 255.0f + 0.5f);
        UINT ig = (UINT)(Clamp01(g) * 255.0f + 0.5f);
        UINT ib = (UINT)(Clamp01(b) * 255.0f + 0.5f);
        return D3DCOLOR_ARGB(255, ir, ig, ib);
    }

    // Periodic integer hash in [0..1] for seamless wrapped noise
    static FLOAT Hash2i(int x, int y, UINT seed)
    {
        UINT h = (UINT)(x * 374761393u + y * 668265263u + seed * 1442695041u);
        h = (h ^ (h >> 13)) * 1274126177u;
        h = h ^ (h >> 16);
        return (FLOAT)(h & 0xFFFFu) / 65535.0f;
    }

    // Seamless periodic bilinear value noise (period P)
    static FLOAT PeriodicNoise(FLOAT u, FLOAT v, int period, UINT seed)
    {
        FLOAT fx = u * (FLOAT)period;
        FLOAT fy = v * (FLOAT)period;
        int ix0 = (int)floorf(fx);
        int iy0 = (int)floorf(fy);
        FLOAT tx = fx - (FLOAT)ix0;
        FLOAT ty = fy - (FLOAT)iy0;

        // Smoothstep curve
        tx = tx * tx * (3.0f - 2.0f * tx);
        ty = ty * ty * (3.0f - 2.0f * ty);

        ix0 = ((ix0 % period) + period) % period;
        iy0 = ((iy0 % period) + period) % period;
        int ix1 = (ix0 + 1) % period;
        int iy1 = (iy0 + 1) % period;

        FLOAT v00 = Hash2i(ix0, iy0, seed);
        FLOAT v10 = Hash2i(ix1, iy0, seed);
        FLOAT v01 = Hash2i(ix0, iy1, seed);
        FLOAT v11 = Hash2i(ix1, iy1, seed);

        FLOAT a = LerpF(v00, v10, tx);
        FLOAT b = LerpF(v01, v11, tx);
        return LerpF(a, b, ty);
    }

    static FLOAT PeriodicFbm(FLOAT u, FLOAT v, int basePeriod, int octaves, UINT seed)
    {
        FLOAT sum = 0.0f;
        FLOAT amp = 0.5f;
        FLOAT norm = 0.0f;
        int period = basePeriod;
        for (int i = 0; i < octaves; ++i)
        {
            sum  += PeriodicNoise(u, v, period, seed + (UINT)(i * 97)) * amp;
            norm += amp;
            amp  *= 0.5f;
            period *= 2;
        }
        return sum / norm;
    }

    static DWORD TileFlagsFromTex(IDirect3DTexture9* pTex)
    {
        DWORD flags = 0;
        if (!XGIsPackedTexture(pTex)) flags |= XGTILE_NONPACKED;
        if (XGIsBorderTexture(pTex))  flags |= XGTILE_BORDER;
        return flags;
    }

    static void Downsample2x2(const DWORD* src, DWORD* dst, UINT srcW, UINT srcH)
    {
        UINT dstW = (srcW > 1) ? (srcW >> 1) : 1;
        UINT dstH = (srcH > 1) ? (srcH >> 1) : 1;

        for (UINT y = 0; y < dstH; ++y)
        {
            UINT sy0 = (srcH > 1) ? (y * 2) : 0;
            UINT sy1 = (srcH > 1) ? (sy0 + 1) : 0;
            for (UINT x = 0; x < dstW; ++x)
            {
                UINT sx0 = (srcW > 1) ? (x * 2) : 0;
                UINT sx1 = (srcW > 1) ? (sx0 + 1) : 0;

                DWORD c00 = src[sy0 * srcW + sx0];
                DWORD c10 = src[sy0 * srcW + sx1];
                DWORD c01 = src[sy1 * srcW + sx0];
                DWORD c11 = src[sy1 * srcW + sx1];

                UINT a = (((c00 >> 24) & 0xFFu) + ((c10 >> 24) & 0xFFu) + ((c01 >> 24) & 0xFFu) + ((c11 >> 24) & 0xFFu) + 2) >> 2;
                UINT r = (((c00 >> 16) & 0xFFu) + ((c10 >> 16) & 0xFFu) + ((c01 >> 16) & 0xFFu) + ((c11 >> 16) & 0xFFu) + 2) >> 2;
                UINT g = (((c00 >>  8) & 0xFFu) + ((c10 >>  8) & 0xFFu) + ((c01 >>  8) & 0xFFu) + ((c11 >>  8) & 0xFFu) + 2) >> 2;
                UINT b = (( c00        & 0xFFu) + ( c10        & 0xFFu) + ( c01        & 0xFFu) + ( c11        & 0xFFu) + 2) >> 2;

                dst[y * dstW + x] = D3DCOLOR_ARGB(a, r, g, b);
            }
        }
    }

    static bool CreateAndFillTiledMipTexture(
        IDirect3DDevice9* dev,
        UINT baseSize,
        IDirect3DTexture9** outTex,
        UINT& outBytes)
    {
        HRESULT hr = dev->CreateTexture(
            baseSize, baseSize, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, outTex, NULL);
        if (FAILED(hr) || *outTex == NULL)
        {
            Log360::Write("[TEX] CreateTexture(%ux%u) failed: 0x%08X", baseSize, baseSize, hr);
            return false;
        }

        IDirect3DTexture9* tex = *outTex;
        DWORD levelCount = tex->GetLevelCount();
        DWORD tileFlags  = TileFlagsFromTex(tex);
        DWORD gpuFmt     = XGGetGpuFormat(D3DFMT_A8R8G8B8);

        DWORD* curSrc = g_MipSrc;
        DWORD* curDst = g_MipDst;
        UINT   curW   = baseSize;
        UINT   curH   = baseSize;
        outBytes      = 0;

        for (DWORD lvl = 0; lvl < levelCount; ++lvl)
        {
            D3DLOCKED_RECT lr;
            hr = tex->LockRect(lvl, &lr, NULL, 0);
            if (FAILED(hr))
            {
                Log360::Write("[TEX] LockRect(lvl=%lu) failed: 0x%08X", lvl, hr);
                return false;
            }

            if (XGIsTiledFormat(D3DFMT_A8R8G8B8))
            {
                XGTileTextureLevel(
                    baseSize, baseSize, lvl,
                    gpuFmt, tileFlags,
                    lr.pBits, NULL,
                    curSrc, curW * sizeof(DWORD), NULL);
            }
            else
            {
                const BYTE* sRow = (const BYTE*)curSrc;
                BYTE*       dRow = (BYTE*)lr.pBits;
                for (UINT y = 0; y < curH; ++y)
                {
                    memcpy(dRow + y * lr.Pitch, sRow + y * (curW * sizeof(DWORD)), curW * sizeof(DWORD));
                }
            }

            tex->UnlockRect(lvl);
            outBytes += curW * curH * sizeof(DWORD);

            if (lvl + 1 < levelCount)
            {
                Downsample2x2(curSrc, curDst, curW, curH);
                DWORD* tmp = curSrc;
                curSrc = curDst;
                curDst = tmp;
                if (curW > 1) curW >>= 1;
                if (curH > 1) curH >>= 1;
            }
        }
        return true;
    }

    static void SynthWhite(UINT size)
    {
        for (UINT i = 0; i < size * size; ++i)
        {
            g_MipSrc[i] = D3DCOLOR_ARGB(255, 255, 255, 255);
        }
    }

    // 1. Damp olive-brown Zone earth with dry grass patches and gravel speckles
    static void SynthGround()
    {
        for (UINT y = 0; y < TEX_SIZE; ++y)
        {
            FLOAT v = (FLOAT)y / (FLOAT)TEX_SIZE;
            for (UINT x = 0; x < TEX_SIZE; ++x)
            {
                FLOAT u = (FLOAT)x / (FLOAT)TEX_SIZE;
                FLOAT fbm   = PeriodicFbm(u, v, 6, 4, 101u);
                FLOAT fine  = PeriodicNoise(u, v, 48, 202u);
                FLOAT patch = PeriodicFbm(u, v, 3, 2, 303u);

                FLOAT r = LerpF(0.46f, 0.78f, fbm) * LerpF(0.86f, 1.08f, patch);
                FLOAT g = LerpF(0.44f, 0.74f, fbm) * LerpF(0.88f, 1.06f, patch);
                FLOAT b = LerpF(0.32f, 0.52f, fbm);

                if (fine > 0.87f)
                {
                    r += 0.14f; g += 0.13f; b += 0.11f;
                }
                else if (fine < 0.12f)
                {
                    r *= 0.75f; g *= 0.75f; b *= 0.75f;
                }
                g_MipSrc[y * TEX_SIZE + x] = PackRGB(r, g, b);
            }
        }
    }

    // 2. Weathered Soviet concrete slabs with panel seams, streaks & moss
    static void SynthConcrete()
    {
        for (UINT y = 0; y < TEX_SIZE; ++y)
        {
            FLOAT v = (FLOAT)y / (FLOAT)TEX_SIZE;
            for (UINT x = 0; x < TEX_SIZE; ++x)
            {
                FLOAT u = (FLOAT)x / (FLOAT)TEX_SIZE;
                FLOAT base  = PeriodicFbm(u, v, 6, 4, 404u);
                FLOAT streak = PeriodicFbm(u * 2.0f, v * 0.5f, 8, 2, 505u);
                FLOAT grit  = PeriodicNoise(u, v, 40, 606u);

                FLOAT val = 0.62f + (base - 0.5f) * 0.34f + (grit - 0.5f) * 0.14f - (streak * 0.10f);

                // Slab seam grooves every 128 px
                int gx = (int)(x % 128);
                int gy = (int)(y % 128);
                if (gx < 3 || gy < 3) val *= 0.62f;

                // Hairline crack
                FLOAT crackNoise = PeriodicNoise(u, v, 10, 707u);
                if (fabsf(crackNoise - 0.5f) < 0.018f) val *= 0.72f;

                FLOAT moss = Clamp01((PeriodicFbm(u, v, 4, 2, 808u) - 0.56f) * 3.0f);
                FLOAT r = LerpF(val, val * 0.72f, moss);
                FLOAT g = LerpF(val, val * 0.92f, moss);
                FLOAT b = LerpF(val * 0.98f, val * 0.64f, moss);
                g_MipSrc[y * TEX_SIZE + x] = PackRGB(r, g, b);
            }
        }
    }

    // 3. Corrugated rusty iron with oxidation blotches and peeling paint
    static void SynthRustyMetal()
    {
        for (UINT y = 0; y < TEX_SIZE; ++y)
        {
            FLOAT v = (FLOAT)y / (FLOAT)TEX_SIZE;
            for (UINT x = 0; x < TEX_SIZE; ++x)
            {
                FLOAT u = (FLOAT)x / (FLOAT)TEX_SIZE;
                FLOAT rust   = PeriodicFbm(u, v, 6, 4, 909u);
                FLOAT drip   = PeriodicFbm(u * 2.0f, v * 0.5f, 10, 2, 1010u);
                FLOAT corr   = 0.88f + 0.12f * sinf(u * 6.2831853f * 8.0f);

                FLOAT rustMask = Clamp01((rust + drip * 0.35f - 0.48f) * 2.4f);
                FLOAT paintR = 0.58f * corr, paintG = 0.62f * corr, paintB = 0.60f * corr;
                FLOAT rustR  = 0.66f * corr, rustG  = 0.33f * corr, rustB  = 0.18f * corr;

                FLOAT r = LerpF(paintR, rustR, rustMask);
                FLOAT g = LerpF(paintG, rustG, rustMask);
                FLOAT b = LerpF(paintB, rustB, rustMask);
                if ((y % 128) < 2) { r *= 0.65f; g *= 0.65f; b *= 0.65f; }
                g_MipSrc[y * TEX_SIZE + x] = PackRGB(r, g, b);
            }
        }
    }

    // 4. Aged wooden crate/watchtower planks with dark seams and wood fibers
    static void SynthWood()
    {
        for (UINT y = 0; y < TEX_SIZE; ++y)
        {
            FLOAT v = (FLOAT)y / (FLOAT)TEX_SIZE;
            int plankIdx = (int)(y / 42);
            int plankLocalY = (int)(y % 42);
            for (UINT x = 0; x < TEX_SIZE; ++x)
            {
                FLOAT u = (FLOAT)x / (FLOAT)TEX_SIZE;
                FLOAT grainWave = sinf((v * 24.0f + PeriodicFbm(u, v, 4, 2, 1111u) * 3.5f + plankIdx * 1.7f) * 3.14159f);
                FLOAT micro = PeriodicNoise(u, v, 32, 1212u);
                FLOAT plankTint = 0.88f + 0.22f * Hash2i(plankIdx, 7, 1313u);

                FLOAT val = (0.72f + grainWave * 0.12f + (micro - 0.5f) * 0.08f) * plankTint;
                if (plankLocalY < 2) val *= 0.45f;

                g_MipSrc[y * TEX_SIZE + x] = PackRGB(val * 0.96f, val * 0.78f, val * 0.56f);
            }
        }
    }

    // 5. Staggered Soviet brick wall with recessed mortar & grime
    static void SynthBrick()
    {
        const int brickW = 64;
        const int brickH = 32;
        for (UINT y = 0; y < TEX_SIZE; ++y)
        {
            FLOAT v = (FLOAT)y / (FLOAT)TEX_SIZE;
            int row = (int)(y / brickH);
            int ry  = (int)(y % brickH);
            int xOffset = (row & 1) ? (brickW / 2) : 0;

            for (UINT x = 0; x < TEX_SIZE; ++x)
            {
                FLOAT u = (FLOAT)x / (FLOAT)TEX_SIZE;
                int sx = (int)((x + xOffset) % TEX_SIZE);
                int col = sx / brickW;
                int rx  = sx % brickW;

                FLOAT noise = PeriodicFbm(u, v, 8, 3, 1414u);
                bool isMortar = (rx < 4 || ry < 4);
                if (isMortar)
                {
                    FLOAT m = 0.58f + (noise - 0.5f) * 0.16f;
                    g_MipSrc[y * TEX_SIZE + x] = PackRGB(m * 0.96f, m * 0.95f, m * 0.88f);
                }
                else
                {
                    FLOAT var = 0.84f + 0.28f * Hash2i(col, row, 1515u);
                    FLOAT wear = 0.86f + noise * 0.28f;
                    g_MipSrc[y * TEX_SIZE + x] = PackRGB(0.86f * var * wear, 0.56f * var * wear, 0.44f * var * wear);
                }
            }
        }
    }

    // Loaded .t360 description (header fields are Big-Endian, these are host values)
    struct T360Info
    {
        UINT width;
        UINT height;
        UINT mipLevels;
        UINT format;
        UINT dataBytes;
    };

    // Defined below; shared by the built-in photo slots (Init) and LoadT360
    static bool CreateTextureFromT360(const char* path, IDirect3DTexture9** outTex, T360Info& info);

    bool Init(IDirect3DDevice9* pDevice)
    {
        if (pDevice == NULL) return false;
        g_Device = pDevice;
        ZeroMemory(g_Textures, sizeof(g_Textures));
        ZeroMemory(g_Custom, sizeof(g_Custom));
        ZeroMemory(g_PhotoSlotLoaded, sizeof(g_PhotoSlotLoaded));
        g_TotalBytes  = 0;
        g_CustomCount = 0;
        g_CustomBytes = 0;

        UINT bytes = 0;
        SynthWhite(16);
        if (!CreateAndFillTiledMipTexture(pDevice, 16, &g_Textures[TEX_WHITE], bytes)) return false;
        g_TotalBytes += bytes;

        // Photo-backed slots: the .t360 is loaded first; the procedural generator
        // below runs only when the file is missing or invalid.
        static const TextureId PHOTO_SLOTS[] =
        {
            TEX_GROUND, TEX_CONCRETE, TEX_RUSTY_METAL, TEX_BRICK,
            TEX_ASPHALT, TEX_TRAIL, TEX_PLANKS, TEX_RUST_HEAVY,
        };
        typedef void (*SynthFn)();
        static const SynthFn PHOTO_FALLBACKS[] =
        {
            SynthGround, SynthConcrete, SynthRustyMetal, SynthBrick,
            SynthConcrete, SynthGround, SynthWood, SynthRustyMetal,
        };
        static const int PHOTO_SLOT_COUNT = (int)(sizeof(PHOTO_SLOTS) / sizeof(PHOTO_SLOTS[0]));
        int photoLoaded = 0;

        for (int i = 0; i < PHOTO_SLOT_COUNT; ++i)
        {
            const TextureId id = PHOTO_SLOTS[i];
            IDirect3DTexture9* pTex = NULL;
            T360Info info;
            if (CreateTextureFromT360(g_PhotoSlotPath[id], &pTex, info))
            {
                g_Textures[id] = pTex;
                g_TotalBytes += info.dataBytes;
                g_PhotoSlotLoaded[id] = true;
                ++photoLoaded;
                Log360::Write("[TEX] Photo .t360 -> built-in slot %d (%ux%u, %u mips, fmt=%u, %lu B): %s",
                    (int)id, info.width, info.height, info.mipLevels,
                    info.format, (unsigned long)info.dataBytes, g_PhotoSlotPath[id]);
                continue;
            }

            Log360::Write("[TEX][WARN] Photo texture missing -> procedural fallback for slot %d", (int)id);
            PHOTO_FALLBACKS[i]();
            if (!CreateAndFillTiledMipTexture(pDevice, TEX_SIZE, &g_Textures[id], bytes)) return false;
            g_TotalBytes += bytes;
        }

        SynthWood();
        if (!CreateAndFillTiledMipTexture(pDevice, TEX_SIZE, &g_Textures[TEX_WOOD], bytes)) return false;
        g_TotalBytes += bytes;

        Log360::Write("[TEX] %d built-in textures ready (%d photo .t360, rest procedural; VRAM = %u bytes / %.2f MB)",
            (int)TEX_COUNT, photoLoaded, g_TotalBytes, (FLOAT)g_TotalBytes / (1024.0f * 1024.0f));
        return true;
    }

    void Shutdown()
    {
        for (int i = 0; i < MAX_CUSTOM_TEXTURES; ++i)
        {
            if (g_Custom[i].tex != NULL)
            {
                g_Custom[i].tex->Release();
                g_Custom[i].tex = NULL;
            }
            g_Custom[i].used = false;
        }
        g_CustomCount = 0;
        g_CustomBytes = 0;

        for (int i = 0; i < TEX_COUNT; ++i)
        {
            if (g_Textures[i] != NULL)
            {
                g_Textures[i]->Release();
                g_Textures[i] = NULL;
            }
        }
        ZeroMemory(g_PhotoSlotLoaded, sizeof(g_PhotoSlotLoaded));
        g_TotalBytes = 0;
        g_Device     = NULL;
    }

    IDirect3DTexture9* Get(TextureId id)
    {
        if (id < 0 || id >= TEX_COUNT) return g_Textures[TEX_WHITE];
        return g_Textures[id];
    }

    IDirect3DTexture9* GetBySlot(int slot)
    {
        if (slot >= 0 && slot < TEX_COUNT)
        {
            return g_Textures[slot];
        }
        int customIdx = slot - TEX_COUNT;
        if (customIdx >= 0 && customIdx < g_CustomCount && g_Custom[customIdx].tex != NULL)
        {
            return g_Custom[customIdx].tex;
        }
        return g_Textures[TEX_WHITE];
    }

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

    static bool IsPow2(UINT v)
    {
        return (v >= 4u) && ((v & (v - 1u)) == 0u);
    }

        // Loads a Big-Endian .t360 from game: into a dedicated tiled Xenos texture using
    // only the static scratch buffer (zero heap allocs). Returns false on any error.
    static bool CreateTextureFromT360(const char* path, IDirect3DTexture9** outTex, T360Info& info)
    {
        *outTex = NULL;
        ZeroMemory(&info, sizeof(info));

        HANDLE hFile = CreateFileA(
            path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            Log360::Write("[TEX][WARN] Missing %s -> fallback", path);
            return false;
        }

        DWORD fileSize = GetFileSize(hFile, NULL);
        if (fileSize < sizeof(Tex360Header) || fileSize > T360_BUF_MAX)
        {
            CloseHandle(hFile);
            Log360::Write("[TEX][WARN] Invalid size (%lu) in %s -> fallback", (unsigned long)fileSize, path);
            return false;
        }

        DWORD bytesRead = 0;
        BOOL ok = ReadFile(hFile, g_T360Buf, fileSize, &bytesRead, NULL);
        CloseHandle(hFile);
        if (!ok || bytesRead != fileSize)
        {
            Log360::Write("[TEX][WARN] ReadFile failed for %s -> fallback", path);
            return false;
        }

        const Tex360Header* hdr = (const Tex360Header*)g_T360Buf;
        if (hdr->magic != TEX360_MAGIC || hdr->version != TEX360_VERSION)
        {
            Log360::Write("[TEX][WARN] Bad magic/version in %s (0x%08X v%lu) -> fallback",
                path, hdr->magic, (unsigned long)hdr->version);
            return false;
        }

        if (!IsPow2(hdr->width) || !IsPow2(hdr->height) || hdr->width > 1024 || hdr->height > 1024 ||
            hdr->mipLevels == 0 || hdr->format > 2 ||
            (sizeof(Tex360Header) + hdr->dataSize) > fileSize)
        {
            Log360::Write("[TEX][WARN] Invalid header dimensions/format in %s -> fallback", path);
            return false;
        }

        D3DFORMAT d3dFmt = D3DFMT_A8R8G8B8;
        if (hdr->format == 1)      d3dFmt = D3DFMT_DXT1;
        else if (hdr->format == 2) d3dFmt = D3DFMT_DXT5;

        IDirect3DTexture9* pTex = NULL;
        HRESULT hr = g_Device->CreateTexture(
            hdr->width, hdr->height, hdr->mipLevels, 0, d3dFmt, D3DPOOL_DEFAULT, &pTex, NULL);
        if (FAILED(hr) || pTex == NULL)
        {
            Log360::Write("[TEX][WARN] CreateTexture failed for %s (0x%08X) -> fallback", path, hr);
            return false;
        }

        DWORD tileFlags = TileFlagsFromTex(pTex);
        DWORD gpuFmt    = XGGetGpuFormat(d3dFmt);
        bool  isTiled   = (XGIsTiledFormat(d3dFmt) != FALSE);

        const BYTE* payload = g_T360Buf + sizeof(Tex360Header);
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
                Log360::Write("[TEX][WARN] Truncated mip %lu in %s -> fallback", lvl, path);
                return false;
            }

            D3DLOCKED_RECT lr;
            hr = pTex->LockRect(lvl, &lr, NULL, 0);
            if (FAILED(hr))
            {
                pTex->Release();
                Log360::Write("[TEX][WARN] LockRect mip %lu failed for %s -> fallback", lvl, path);
                return false;
            }

            const BYTE* srcPtr = payload + offset;
            if (isTiled)
            {
                XGTileTextureLevel(
                    hdr->width, hdr->height, lvl,
                    gpuFmt, tileFlags,
                    lr.pBits, NULL,
                    srcPtr, rowPitch, NULL);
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

        *outTex          = pTex;
        info.width       = hdr->width;
        info.height      = hdr->height;
        info.mipLevels   = hdr->mipLevels;
        info.format      = hdr->format;
        info.dataBytes   = hdr->dataSize;
        return true;
    }

    int LoadT360(const char* path, int fallbackSlot)
    {
        if (g_Device == NULL || path == NULL || path[0] == '\0')
        {
            return fallbackSlot;
        }

        // Built-in photo slots that were loaded from the same file are shared (no duplicate VRAM)
        for (int i = 0; i < TEX_COUNT; ++i)
        {
            if (g_PhotoSlotLoaded[i] && g_PhotoSlotPath[i] != NULL && StrEqNoCaseLocal(g_PhotoSlotPath[i], path))
            {
                return i;
            }
        }

        for (int i = 0; i < g_CustomCount; ++i)
        {
            if (g_Custom[i].used && StrEqNoCaseLocal(g_Custom[i].path, path))
            {
                return (int)TEX_COUNT + i;
            }
        }

        if (g_CustomCount >= MAX_CUSTOM_TEXTURES)
        {
            Log360::Write("[TEX][WARN] Custom texture pool full (%d), fallback for %s", MAX_CUSTOM_TEXTURES, path);
            return fallbackSlot;
        }

        IDirect3DTexture9* pTex = NULL;
        T360Info info;
        if (!CreateTextureFromT360(path, &pTex, info))
        {
            return fallbackSlot;
        }

        int slotIdx = g_CustomCount++;
        CustomTextureSlot& slot = g_Custom[slotIdx];
        slot.used      = true;
        slot.tex       = pTex;
        slot.vramBytes = info.dataBytes;
        strncpy_s(slot.path, sizeof(slot.path), path, _TRUNCATE);
        g_CustomBytes += info.dataBytes;

        Log360::Write("[TEX] Loaded .t360 slot=%d (%ux%u, %u mips, fmt=%u, %lu B): %s",
            (int)TEX_COUNT + slotIdx, info.width, info.height, info.mipLevels,
            info.format, (unsigned long)info.dataBytes, path);
        return (int)TEX_COUNT + slotIdx;
    }

UINT GetTotalMemoryBytes()
    {
        return g_TotalBytes + g_CustomBytes;
    }

    int GetCustomCount()
    {
        return g_CustomCount;
    }

    UINT GetCustomMemoryBytes()
    {
        return g_CustomBytes;
    }
}
