#pragma once
#include <xtl.h>
#include <xboxmath.h>
#include "Engine/Physics360.h"

// ============================================================================
// TargetPool360.h — Zero-Alloc Interactive Target & Score Pool (U2Ray Engine)
// MAX_TARGETS = 32; supports energy cubes (mode 0) & destructible crates (1).
// ============================================================================

namespace TargetPool360
{
    static const int MAX_TARGETS = 32;

    enum TargetMode
    {
        MODE_ENERGY_CUBE = 0,
        MODE_CRATE       = 1
    };

    struct TargetItem
    {
        bool     active;
        bool     alive;
        int      id;
        int      mode;
        int      hp;
        int      maxHp;
        FLOAT    scale;
        XMFLOAT3 basePos;
        XMFLOAT3 pos;
        FLOAT    hitFlash;
        FLOAT    phase;
    };

    void Init();
    void Clear();
    void ResetRound();

    int AddTarget(FLOAT x, FLOAT y, FLOAT z, FLOAT scale, int hp, int mode = MODE_ENERGY_CUBE);
    void Update(FLOAT dt, FLOAT nowSec);

    bool RaycastAndDamage(
        const Physics360::Ray360& ray,
        FLOAT maxRange,
        int damage,
        bool& outDestroyed,
        XMFLOAT3& outHitPos,
        XMFLOAT3& outHitNormal);

    void Render(DrawCubeCallback drawCube, FLOAT nowSec);

    int   GetTotalCount();
    int   GetAliveCount();
    int   GetScore();
    int   GetCombo();
    FLOAT GetComboTimer();
}
