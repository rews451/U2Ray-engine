#pragma once
#include <xtl.h>

// ============================================================================
// TextureManager360.h — Zero-Alloc DDS Texture Cache (Direct3D 9 / Xbox 360)
// Loads DXT1/DXT5 textures from game:\Data\Textures\ with a 1x1 white fallback.
// ============================================================================

namespace TextureManager360
{
    enum TexSlot
    {
        TEX_GROUND   = 0,
        TEX_ASPHALT  = 1,
        TEX_CONCRETE = 2,
        TEX_WOOD     = 3,
        TEX_METAL    = 4,
        TEX_PROP     = 5,
        TEX_COUNT    = 6
    };

    void Init(IDirect3DDevice9* dev);
    void Shutdown();
    IDirect3DTexture9* Get(TexSlot slot);
    int GetLoadedCount();
}
