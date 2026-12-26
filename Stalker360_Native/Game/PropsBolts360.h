#pragma once

#include <xtl.h>
#include <xboxmath.h>
#include "Engine/Physics360.h"

namespace PropsBolts360
{
    static const int MAX_BOLTS = 8;
    static const int MAX_PROPS = 16;

    void Reset();
    void ThrowBolt(const XMFLOAT3& eyePos, FLOAT yaw, FLOAT pitch);

    // false = no Physics360 world boxes (real Cordon): bolts bounce off the sector
    // volumes of CordonSectors360 (bunker floor / walls, stair corridor) instead.
    void SetWorldRaycast(bool enabled);

    // Bolts only (the real Cordon has none of the procedural barrels / crates).
    void RenderBolts(DrawCubeCallback drawCube);

    // Drops every bolt in flight (save load / level restart).
    void ClearBolts();

    // Audible impacts since the last call (light rumble), then resets.
    int  TakeBounceCount();
    void Update(FLOAT dt, const XMFLOAT3& playerPos, FLOAT playerRadius);
    bool CheckPlayerShot(
        const XMFLOAT3& rayOrigin,
        const XMFLOAT3& rayDir,
        FLOAT maxRange,
        XMFLOAT3& outHitPos,
        SurfaceMat& outMat
    );
    void Render(DrawCubeCallback drawCube);

    int  GetMaxBolts();
    int  GetMaxProps();
    int  GetActivePropCount();
}
