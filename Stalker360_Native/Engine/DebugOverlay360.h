#pragma once
#include <xtl.h>
#include <xboxmath.h>

// ============================================================================
// DebugOverlay360.h — Zero-Alloc Developer Telemetry Overlay (Back button)
// Off by default; refreshes GlobalMemoryStatus once every 0.5 s.
// ============================================================================

namespace DebugOverlay360
{
    struct TelemetrySnapshot
    {
        bool        enabled;
        FLOAT       fps;
        FLOAT       frameMs;
        DWORD       freeRamMB;
        DWORD       totalRamMB;
        const char* gameName;
        XMFLOAT3    camPos;
        FLOAT       camYaw;
        FLOAT       camPitch;
        DWORD       drawCalls;
        DWORD       tris;
    };

    void Init();
    void Toggle();
    bool IsEnabled();
    void SetEnabled(bool on);

    // Updates 0.5 s RAM timer and snapshots current frame telemetry (zero-alloc)
    void Update(
        FLOAT dt,
        FLOAT fps,
        FLOAT frameMs,
        const char* gameName,
        const XMFLOAT3& camPos,
        FLOAT camYaw,
        FLOAT camPitch,
        DWORD drawCalls,
        DWORD tris);

    const TelemetrySnapshot& GetSnapshot();
}
