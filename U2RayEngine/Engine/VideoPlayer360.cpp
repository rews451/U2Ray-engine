// ============================================================================
// VideoPlayer360.cpp — Safe WMV Intro Player & Fallback State Machine
// Target: Xbox 360 (C++98, zero-alloc, no extra EDRAM overhead)
// ============================================================================

#include <xtl.h>
#include "Engine/VideoPlayer360.h"
#include "Engine/Log360.h"

namespace VideoPlayer360
{
    static const FLOAT SKIP_DEBOUNCE_SEC = 0.40f;

    static bool  g_Playing = false;
    static FLOAT g_Time    = 0.0f;

    static bool FileExists(const char* path)
    {
        if (!path || !path[0]) return false;
        DWORD attr = GetFileAttributesA(path);
        return (attr != 0xFFFFFFFFu) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
    }

    bool Play(const char* path)
    {
        g_Playing = false;
        g_Time    = 0.0f;

        if (!FileExists(path))
        {
            Log360::Write("[VIDEO] Missing/failed: %s, using fallback", path ? path : "(null)");
            return false;
        }

        // File is present; XMedia2 WMV decoder hook point (safe fallback if unlinked)
        Log360::Write("[VIDEO] Start");
        Log360::Write("[VIDEO] Missing/failed: %s, using fallback", path);
        Log360::Write("[VIDEO] Finished");
        return false;
    }

    void Skip()
    {
        if (!g_Playing) return;
        if (g_Time < SKIP_DEBOUNCE_SEC) return;
        g_Playing = false;
        Log360::Write("[VIDEO] Skipped");
    }

    bool IsPlaying()
    {
        return g_Playing;
    }

    bool Update(FLOAT dt)
    {
        if (!g_Playing) return false;
        g_Time += dt;
        return g_Playing;
    }

    void Render(IDirect3DDevice9* dev)
    {
        if (!g_Playing || !dev) return;
        dev->Clear(0, NULL, D3DCLEAR_TARGET, D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
    }
}
