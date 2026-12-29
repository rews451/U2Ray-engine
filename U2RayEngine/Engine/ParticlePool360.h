#pragma once
#include <xtl.h>
#include <xboxmath.h>
#include "Engine/Physics360.h"

// ============================================================================
// ParticlePool360.h — Zero-Alloc Fixed Particle & Spark Pool (U2Ray Engine)
// MAX_PARTICLES = 128; renders via caller's DrawCubeCallback (no new buffers).
// ============================================================================

namespace ParticlePool360
{
    static const int MAX_PARTICLES = 128;

    void Init();
    void Clear();

    // Spawns a bright impact flash + radial spark burst flying along hitNormal
    void SpawnImpactSparks(const XMFLOAT3& hitPos, const XMFLOAT3& hitNormal, int sparkCount = 14);

    void Update(FLOAT dt, FLOAT groundY = 0.0f);
    void Render(DrawCubeCallback drawCube);
    int  GetActiveCount();
}
