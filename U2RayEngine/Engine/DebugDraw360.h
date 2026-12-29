#pragma once
#include <xtl.h>
#include <xboxmath.h>

// ============================================================================
// DebugDraw360.h — Lightweight Wireframe Colliders & Local Axes (zero-alloc)
// Controlled by debug_colliders = 0/1 in game:\Data\game_config.txt
// ============================================================================

namespace DebugDraw360
{
    void Init();
    bool IsEnabled();
    void SetEnabled(bool enabled);

    // Draws wireframe AABBs/Spheres for Entity360 entities and local axes.
    // Zero-alloc line list; completely skipped when disabled.
    void RenderColliders(IDirect3DDevice9* dev, const XMMATRIX& viewProj);
}
