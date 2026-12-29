#pragma once
#include <xtl.h>

// ============================================================================
// VideoPlayer360.h — Full-screen Intro WMV Player Interface (1280x720)
// Safe fallback: if game:\Data\Video\intro_truck.wmv is missing or decoder
// is unavailable, logs "[VIDEO] Missing/failed" and hands off immediately.
// ============================================================================

namespace VideoPlayer360
{
    bool Play(const char* path);
    void Skip();
    bool IsPlaying();

    // Advances playback state; returns false when finished or skipped.
    bool Update(FLOAT dt);
    void Render(IDirect3DDevice9* dev);
}
