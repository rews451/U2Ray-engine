#pragma once

#include <xtl.h>

enum TextureId
{
    TEX_WHITE = 0,
    TEX_GROUND,        // brown_mud_leaves photo (falls back to procedural earth)
    TEX_CONCRETE,      // rebar concrete photo (falls back to procedural slabs)
    TEX_RUSTY_METAL,   // rusty_metal_04 photo (falls back to procedural iron)
    TEX_WOOD,          // procedural pine planks (weapon furniture)
    TEX_BRICK,         // broken brick wall photo (falls back to procedural brick)
    TEX_ASPHALT,       // worn asphalt photo (falls back to procedural concrete)
    TEX_TRAIL,         // rocky trail photo (falls back to procedural earth)
    TEX_PLANKS,        // black painted planks photo (falls back to procedural planks)
    TEX_RUST_HEAVY,    // rusty_metal_05 photo (falls back to procedural iron)
    TEX_COUNT
};

namespace Textures360
{
    static const int MAX_CUSTOM_TEXTURES = 48;

    bool               Init(IDirect3DDevice9* pDevice);
    void               Shutdown();
    IDirect3DTexture9* Get(TextureId id);

    // Unified slot API: slots [0..TEX_COUNT-1] = built-in photo-backed / procedural;
    // slots [TEX_COUNT..TEX_COUNT+MAX_CUSTOM_TEXTURES-1] = loaded .t360 assets.
    // On any missing/invalid .t360 file, logs a warning and returns fallbackSlot.
    int                LoadT360(const char* path, int fallbackSlot);
    IDirect3DTexture9* GetBySlot(int slot);

    UINT               GetTotalMemoryBytes();
    int                GetCustomCount();
    UINT               GetCustomMemoryBytes();
}
