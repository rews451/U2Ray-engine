// ============================================================================
// DebugOverlay360.cpp — Developer Telemetry State (zero-alloc, Xbox 360)
// ============================================================================

#include <xtl.h>
#include "Engine/DebugOverlay360.h"
#include "Engine/Log360.h"

namespace DebugOverlay360
{
    static TelemetrySnapshot g_Snap;
    static FLOAT             g_RamTimer = 0.0f;

    static void SampleMemory()
    {
        MEMORYSTATUS ms;
        ZeroMemory(&ms, sizeof(ms));
        ms.dwLength = sizeof(ms);
        GlobalMemoryStatus(&ms);
        g_Snap.freeRamMB  = (DWORD)(ms.dwAvailPhys / (1024u * 1024u));
        g_Snap.totalRamMB = (DWORD)(ms.dwTotalPhys / (1024u * 1024u));
    }

    void Init()
    {
        ZeroMemory(&g_Snap, sizeof(g_Snap));
        g_Snap.enabled   = false;
        g_Snap.gameName  = "U2Ray Engine";
        g_Snap.sceneName = "";
        g_RamTimer       = 0.5f;
        SampleMemory();
    }

    void Toggle()
    {
        g_Snap.enabled = !g_Snap.enabled;
        if (g_Snap.enabled) SampleMemory();
        Log360::Write("[DEBUG] Overlay %s", g_Snap.enabled ? "ON" : "OFF");
    }

    bool IsEnabled()
    {
        return g_Snap.enabled;
    }

    void SetEnabled(bool on)
    {
        g_Snap.enabled = on;
        if (on) SampleMemory();
    }

    void Update(
        FLOAT dt,
        FLOAT fps,
        FLOAT frameMs,
        const char* gameName,
        const XMFLOAT3& camPos,
        FLOAT camYaw,
        FLOAT camPitch,
        DWORD drawCalls,
        DWORD tris)
    {
        g_Snap.fps       = fps;
        g_Snap.frameMs   = frameMs;
        g_Snap.gameName  = (gameName && gameName[0]) ? gameName : "Unknown";
        g_Snap.camPos    = camPos;
        g_Snap.camYaw    = camYaw;
        g_Snap.camPitch  = camPitch;
        g_Snap.drawCalls = drawCalls;
        g_Snap.tris      = tris;

        if (!g_Snap.enabled) return;

        g_RamTimer += dt;
        if (g_RamTimer >= 0.5f)
        {
            g_RamTimer = 0.0f;
            SampleMemory();
        }
    }

    void SetFrameDetails(
        FLOAT cpuMs,
        FLOAT gpuMs,
        const char* sceneName,
        int renderedCount,
        int culledCount)
    {
        g_Snap.cpuMs         = cpuMs;
        g_Snap.gpuMs         = gpuMs;
        g_Snap.sceneName     = (sceneName && sceneName[0]) ? sceneName : "";
        g_Snap.renderedCount = renderedCount;
        g_Snap.culledCount   = culledCount;
    }

    const TelemetrySnapshot& GetSnapshot()
    {
        return g_Snap;
    }
}
