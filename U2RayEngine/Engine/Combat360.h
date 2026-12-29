#pragma once
#include <xtl.h>
#include <xboxmath.h>
#include "Engine/Physics360.h"

// ============================================================================
// Combat360.h — Generic Zero-Alloc Hitscan & Target Pool (U2Ray Engine)
// ============================================================================

namespace Combat360
{
    static const int MAX_TARGETS = 16;

    enum AIState
    {
        AI_IDLE = 0,
        AI_DEAD = 1
    };

    struct Target
    {
        int      id;
        int      entityId;
        AIState  state;
        int      hp;
        int      maxHp;
        XMFLOAT3 pos;
        XMFLOAT3 halfExtents;
    };

    void Init();
    void Respawn();
    void Update(FLOAT dt, const XMFLOAT3& playerPos);
    void Render(DrawCubeCallback drawCube, FLOAT nowSec);
    bool FireRay(const XMFLOAT3& origin, const XMFLOAT3& dir, FLOAT maxDist, Physics360::RayHit360& outHit);

    int           GetPlayerHp();
    int           GetPlayerMaxHp();
    bool          IsPlayerDead();
    int           GetTargetCount();
    const Target* GetTarget(int index);
}
