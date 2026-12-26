#pragma once
#include <xtl.h>

// Feature flags for Stalker360 mini-engine
#ifndef ENGINE_ENABLE_STREAM
#define ENGINE_ENABLE_STREAM 1
#endif

#ifndef ENGINE_ENABLE_DEBUG_HUD
#define ENGINE_ENABLE_DEBUG_HUD 1
#endif

// Frame pacing: D3DPRESENT_INTERVAL_TWO locks the title at a stable 30 FPS
// (every second vsync). The 60 Hz lock kept missing the 16.7 ms GPU budget and
// produced 30/36 ms jitter; a hard 30 is visibly smoother on the same content.
// Set to 0 to restore the 60 Hz vsync lock (D3DPRESENT_INTERVAL_ONE).
#ifndef ENGINE_PRESENT_TWO
#define ENGINE_PRESENT_TWO 1
#endif

// Diagnostic switch: build with 1 to disable vsync pacing entirely ( tearing,
// unthrottled FPS — temporary profiling aid for GPU-bottleneck hunts only ).
#ifndef ENGINE_PRESENT_IMMEDIATE
#define ENGINE_PRESENT_IMMEDIATE 0
#endif

// Target memory budget out of 512 MB unified Xbox 360 RAM (keeping OS/XEX headroom)
#define ENGINE_RAM_BUDGET_MB 448

struct EngineMemoryStats
{
    DWORD totalPhysMB;
    DWORD availPhysMB;
    DWORD usedPhysMB;
    bool  withinBudget;
};

inline void QueryEngineMemoryStats(EngineMemoryStats& out)
{
    MEMORYSTATUS ms;
    ZeroMemory(&ms, sizeof(ms));
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatus(&ms);

    out.totalPhysMB  = (DWORD)(ms.dwTotalPhys / (1024u * 1024u));
    out.availPhysMB  = (DWORD)(ms.dwAvailPhys / (1024u * 1024u));
    out.usedPhysMB   = (out.totalPhysMB > out.availPhysMB) ? (out.totalPhysMB - out.availPhysMB) : 0u;
    out.withinBudget = (out.usedPhysMB <= ENGINE_RAM_BUDGET_MB);
}
