// ============================================================================
// Combat360.cpp — Generic Zero-Alloc Hitscan & Target Pool (U2Ray Engine)
// ============================================================================

#include <xtl.h>
#include <math.h>
#include "Engine/Combat360.h"
#include "Engine/Entity360.h"
#include "Engine/Physics360.h"
#include "Engine/Audio360.h"
#include "Engine/Log360.h"

namespace Combat360
{
    static const int PLAYER_MAX_HP = 100;

    static Target g_Targets[MAX_TARGETS];
    static int    g_TargetCount = 0;
    static int    g_PlayerHp    = PLAYER_MAX_HP;
    static bool   g_PlayerDead  = false;

    void Init()
    {
        g_TargetCount = 0;
        g_PlayerHp    = PLAYER_MAX_HP;
        g_PlayerDead  = false;
    }

    void Respawn()
    {
        g_PlayerHp   = PLAYER_MAX_HP;
        g_PlayerDead = false;
        for (int i = 0; i < g_TargetCount; ++i)
        {
            g_Targets[i].hp    = g_Targets[i].maxHp;
            g_Targets[i].state = AI_IDLE;
        }
    }

    void Update(FLOAT dt, const XMFLOAT3& playerPos)
    {
        (void)dt;
        (void)playerPos;
    }

    void Render(DrawCubeCallback drawCube, FLOAT nowSec)
    {
        if (!drawCube) return;
        (void)nowSec;
        for (int i = 0; i < g_TargetCount; ++i)
        {
            const Target& t = g_Targets[i];
            if (t.state == AI_DEAD) continue;
            XMMATRIX w = XMMatrixScaling(t.halfExtents.x * 2.0f, t.halfExtents.y * 2.0f, t.halfExtents.z * 2.0f) *
                         XMMatrixTranslation(t.pos.x, t.pos.y, t.pos.z);
            drawCube(w, XMFLOAT4(0.82f, 0.34f, 0.24f, 1.0f), false);
        }
    }

    bool FireRay(const XMFLOAT3& origin, const XMFLOAT3& dir, FLOAT maxDist, Physics360::RayHit360& outHit)
    {
        Physics360::Ray360 ray;
        ray.origin = origin;
        ray.dir    = dir;
        Audio360::Play(Audio360::SFX_SHOT);
        bool hit = Physics360::RaycastScene(ray, maxDist, outHit);
        if (hit)
        {
            Audio360::Play(Audio360::SFX_HIT);
            Log360::Write("[COMBAT] Ray hit entity=%d dist=%.2f", outHit.hitEntityId, outHit.distance);
        }
        return hit;
    }

    int GetPlayerHp()       { return g_PlayerHp; }
    int GetPlayerMaxHp()    { return PLAYER_MAX_HP; }
    bool IsPlayerDead()     { return g_PlayerDead; }
    int GetTargetCount()    { return g_TargetCount; }

    const Target* GetTarget(int index)
    {
        if (index < 0 || index >= g_TargetCount) return NULL;
        return &g_Targets[index];
    }
}
