#pragma once

#include <xtl.h>
#include <xboxmath.h>
#include "Engine/Physics360.h"
#include "Engine/LevelTypes.h"

namespace Enemies360
{
    enum AIState
    {
        AI_IDLE    = 0,
        AI_PATROL  = 1,
        AI_ALERT   = 2,
        AI_COMBAT  = 3,
        AI_WOUNDED = 4,
        AI_DEAD    = 5
    };

    void Init();
    void InitFromData(const EnemySpawnDef* spawns, int count, FLOAT playerBodyDmg, FLOAT playerHeadMult);
    void Reset();

    void Update(
        FLOAT dt,
        FLOAT nowSec,
        const XMFLOAT3& playerPos,
        bool flashlightOn,
        bool playerJustFired,
        bool playerProtected,
        FLOAT& outPlayerDamage
    );

    void ResolvePlayerEnemyCollision(XMFLOAT3& playerPos, FLOAT playerRadius);

    bool CheckPlayerShot(
        const XMFLOAT3& rayOrigin,
        const XMFLOAT3& rayDir,
        FLOAT maxRange,
        bool& outHeadshot,
        XMFLOAT3& outHitPos,
        FLOAT damageOverride = -1.0f,
        FLOAT falloffStart = 0.0f,
        FLOAT falloffEnd = 0.0f,
        FLOAT minFalloffMult = 1.0f,
        bool playHitAudio = true
    );

    void Render(DrawCubeCallback drawCube);
    int  GetAliveCount();
    int  GetTotalCount();
    bool IsEnemyAlive(int index);
    bool GetEnemyInfo(int index, XMFLOAT3& outPos, bool& outIsBandit);
    int  GetAliveBanditCountNearHome(FLOAT cx, FLOAT cz, FLOAT radius);
    bool FindNearestAliveEnemy(const XMFLOAT3& fromPos, FLOAT maxRange, int& outIdx, XMFLOAT3& outPos);
    bool DamageEnemyFromFriendly(int idx, FLOAT dmg, const XMFLOAT3& attackerPos);
}
