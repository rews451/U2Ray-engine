// ============================================================================
// FriendlyNPC360.cpp — Friendly Rookie Village Stalkers (Mini A-Life)
// - 4 zero-alloc loners: 2 by campfire, 1 street patroller, 1 east sentry
// - Smooth greeting turn toward player within 5m
// - Staggered threat scan (~4 Hz/NPC) against hostiles & gunfire within 35-40m
// - Return fire with direct Line of Sight, tracers, audio & damage
// ============================================================================

#include <xtl.h>
#include <xboxmath.h>
#include <math.h>
#include "FriendlyNPC360.h"
#include "Enemies360.h"
#include "Engine/Physics360.h"
#include "Engine/Particles360.h"
#include "Engine/Audio360.h"
#include "Engine/Log360.h"

namespace FriendlyNPC360
{
    struct FriendlyStalker
    {
        bool          active;
        XMFLOAT3      pos;
        XMFLOAT3      homePos;
        XMFLOAT3      patrolPts[3];
        int           patrolCount;
        int           patrolIdx;
        FLOAT         patrolPauseTimer;
        FLOAT         baseYaw;
        FLOAT         yaw;
        FLOAT         radius;
        FriendlyState state;
        FLOAT         scanTimer;
        FLOAT         fireTimer;
        int           burstLeft;
        FLOAT         alertTimer;
        FLOAT         muzzleFlashTimer;
        FLOAT         walkPhase;
        FLOAT         moveSpeedSmooth;
        FLOAT         breathPhase;
        int           targetEnemyIdx;
        XMFLOAT3      targetPos;
        bool          hasLosToTarget;
    };

    static FriendlyStalker g_Friendlies[MAX_FRIENDLIES];
    static bool            g_Initialized = false;

    static FLOAT ClampF(FLOAT v, FLOAT lo, FLOAT hi)
    {
        return (v < lo) ? lo : ((v > hi) ? hi : v);
    }

    static FLOAT WrapAngleDelta(FLOAT a)
    {
        while (a >  3.1415926f) a -= 6.2831853f;
        while (a < -3.1415926f) a += 6.2831853f;
        return a;
    }

    static void SetupLoner(
        int idx,
        FLOAT hx,
        FLOAT hz,
        FLOAT baseYaw,
        int wpCount,
        FLOAT x1, FLOAT z1,
        FLOAT x2, FLOAT z2,
        bool patrols)
    {
        FriendlyStalker& f = g_Friendlies[idx];
        ZeroMemory(&f, sizeof(f));
        f.active           = true;
        f.pos              = XMFLOAT3(hx, 0.0f, hz);
        f.homePos          = f.pos;
        f.patrolPts[0]     = f.pos;
        f.patrolPts[1]     = XMFLOAT3(x1, 0.0f, z1);
        f.patrolPts[2]     = XMFLOAT3(x2, 0.0f, z2);
        f.patrolCount      = wpCount;
        f.patrolIdx        = 0;
        f.patrolPauseTimer = 1.6f + (FLOAT)idx * 0.5f;
        f.baseYaw          = baseYaw;
        f.yaw              = baseYaw;
        f.radius           = 0.42f;
        f.state            = patrols ? FNPC_PATROL : FNPC_IDLE;
        f.scanTimer        = 0.06f * (FLOAT)idx;
        f.fireTimer        = 0.5f;
        f.burstLeft        = 0;
        f.alertTimer       = 0.0f;
        f.muzzleFlashTimer = 0.0f;
        f.walkPhase        = (FLOAT)idx * 0.9f;
        f.moveSpeedSmooth  = 0.0f;
        f.breathPhase      = (FLOAT)idx * 1.4f;
        f.targetEnemyIdx   = -1;
        f.targetPos        = f.pos;
        f.hasLosToTarget   = false;
    }

    void Reset()
    {
        ZeroMemory(g_Friendlies, sizeof(g_Friendlies));

        // #0 Campfire East Guard (faces campfire at -60.0, -24.5)
        SetupLoner(0, -57.2f, -24.2f, -1.68f, 1, -57.2f, -24.2f, -57.2f, -24.2f, false);

        // #1 Campfire South Loner (faces campfire at -60.0, -24.5)
        SetupLoner(1, -60.0f, -27.2f,  0.00f, 1, -60.0f, -27.2f, -60.0f, -27.2f, false);

        // #2 Village Street Patroller (Z = -32.0 main street)
        SetupLoner(2, -66.0f, -32.0f,  1.57f, 3, -48.0f, -32.0f, -34.0f, -32.0f, true);

        // #3 East Village Sentry (watches east road exit near PAZ bus)
        SetupLoner(3, -29.5f, -28.0f,  1.57f, 2, -29.5f, -35.5f, -29.5f, -28.0f, true);

        g_Initialized = true;
        Log360::Write("[ALIFE] Initialized %d friendly Rookie Village stalkers.", MAX_FRIENDLIES);
    }

    void Update(
        FLOAT dt,
        FLOAT nowSec,
        const XMFLOAT3& playerPos,
        bool playerJustFired)
    {
        (void)nowSec;
        if (!g_Initialized)
        {
            Reset();
        }

        for (int i = 0; i < MAX_FRIENDLIES; ++i)
        {
            FriendlyStalker& f = g_Friendlies[i];
            if (!f.active) continue;

            FLOAT prevX = f.pos.x;
            FLOAT prevZ = f.pos.z;

            if (f.muzzleFlashTimer > 0.0f)
            {
                f.muzzleFlashTimer = (f.muzzleFlashTimer > dt) ? (f.muzzleFlashTimer - dt) : 0.0f;
            }

            // Staggered threat scan (~4 Hz per NPC)
            f.scanTimer -= dt;
            if (f.scanTimer <= 0.0f)
            {
                f.scanTimer = 0.25f;
                int enemyIdx = -1;
                XMFLOAT3 enemyPos(0.0f, 0.0f, 0.0f);
                if (Enemies360::FindNearestAliveEnemy(f.pos, 35.0f, enemyIdx, enemyPos))
                {
                    XMFLOAT3 fEye(f.pos.x, 1.55f, f.pos.z);
                    bool los = Physics360::HasLineOfSight(fEye, enemyPos);
                    f.targetEnemyIdx = enemyIdx;
                    f.targetPos      = enemyPos;
                    f.hasLosToTarget = los;
                    if (los)
                    {
                        f.state      = FNPC_COMBAT;
                        f.alertTimer = 5.0f;
                    }
                    else if (f.state != FNPC_COMBAT)
                    {
                        f.state      = FNPC_ALERT;
                        f.alertTimer = 4.0f;
                    }
                }
                else
                {
                    f.targetEnemyIdx = -1;
                    f.hasLosToTarget = false;
                }
            }

            // React to nearby gunfire (player shooting near village)
            if (playerJustFired && f.targetEnemyIdx < 0)
            {
                FLOAT gdx = playerPos.x - f.pos.x;
                FLOAT gdz = playerPos.z - f.pos.z;
                if ((gdx * gdx + gdz * gdz) <= (40.0f * 40.0f))
                {
                    f.state      = FNPC_ALERT;
                    f.alertTimer = 4.5f;
                    f.targetPos  = playerPos;
                }
            }

            // Distance to player for friendly greeting look
            FLOAT pdx = playerPos.x - f.pos.x;
            FLOAT pdz = playerPos.z - f.pos.z;
            FLOAT pDistSq = pdx * pdx + pdz * pdz;
            FLOAT pDist   = sqrtf(pDistSq);

            if (f.state == FNPC_COMBAT)
            {
                if (f.targetEnemyIdx < 0 || !Enemies360::IsEnemyAlive(f.targetEnemyIdx))
                {
                    f.targetEnemyIdx = -1;
                    f.hasLosToTarget = false;
                    f.state          = FNPC_ALERT;
                    f.alertTimer     = 2.0f;
                }
                else
                {
                    FLOAT tx = f.targetPos.x - f.pos.x;
                    FLOAT tz = f.targetPos.z - f.pos.z;
                    FLOAT tDist = sqrtf(tx * tx + tz * tz);
                    FLOAT desiredYaw = (tDist > 0.05f) ? atan2f(tx, tz) : f.yaw;
                    f.yaw += WrapAngleDelta(desiredYaw - f.yaw) * ClampF(dt * 8.0f, 0.0f, 1.0f);

                    if (f.hasLosToTarget)
                    {
                        f.alertTimer = 5.0f;
                        f.fireTimer -= dt;
                        if (f.fireTimer <= 0.0f)
                        {
                            if (f.burstLeft <= 0)
                            {
                                f.burstLeft = 2;
                            }
                            XMFLOAT3 muzzle(f.pos.x + sinf(f.yaw) * 0.55f, 1.24f, f.pos.z + cosf(f.yaw) * 0.55f);
                            Particles360::SpawnTracer(muzzle, f.targetPos, false);
                            Audio360::PlaySound3D(Audio360::SND_AK74_SHOOT, muzzle, 65.0f, 0.68f, 0.97f);
                            Enemies360::DamageEnemyFromFriendly(f.targetEnemyIdx, 18.0f, f.pos);
                            f.muzzleFlashTimer = 0.06f;

                            f.burstLeft--;
                            if (f.burstLeft > 0)
                            {
                                f.fireTimer = 0.16f;
                            }
                            else
                            {
                                f.fireTimer = 1.35f + (FLOAT)(i % 3) * 0.22f;
                            }
                        }
                    }
                    else
                    {
                        f.alertTimer -= dt;
                        if (f.alertTimer <= 0.0f)
                        {
                            f.state = (f.patrolCount > 1) ? FNPC_PATROL : FNPC_IDLE;
                        }
                    }
                }
            }
            else if (f.state == FNPC_ALERT)
            {
                FLOAT tx = f.targetPos.x - f.pos.x;
                FLOAT tz = f.targetPos.z - f.pos.z;
                FLOAT tDist = sqrtf(tx * tx + tz * tz);
                FLOAT desiredYaw = (tDist > 0.05f) ? atan2f(tx, tz) : f.yaw;
                f.yaw += WrapAngleDelta(desiredYaw - f.yaw) * ClampF(dt * 6.0f, 0.0f, 1.0f);

                f.alertTimer -= dt;
                if (f.alertTimer <= 0.0f)
                {
                    f.state = (f.patrolCount > 1) ? FNPC_PATROL : FNPC_IDLE;
                }
            }
            else // FNPC_IDLE or FNPC_PATROL
            {
                if (pDist < 5.0f)
                {
                    // Calm friendly turn toward player when nearby
                    FLOAT desiredYaw = (pDist > 0.05f) ? atan2f(pdx, pdz) : f.yaw;
                    f.yaw += WrapAngleDelta(desiredYaw - f.yaw) * ClampF(dt * 4.5f, 0.0f, 1.0f);
                }
                else if (f.state == FNPC_PATROL && f.patrolCount > 1)
                {
                    const XMFLOAT3& wp = f.patrolPts[f.patrolIdx];
                    FLOAT wx = wp.x - f.pos.x;
                    FLOAT wz = wp.z - f.pos.z;
                    FLOAT wDist = sqrtf(wx * wx + wz * wz);
                    if (wDist < 0.60f)
                    {
                        f.patrolPauseTimer -= dt;
                        FLOAT lookout = sinf(f.breathPhase * 0.7f + (FLOAT)i) * 0.45f;
                        f.yaw += WrapAngleDelta((f.baseYaw + lookout) - f.yaw) * ClampF(dt * 2.0f, 0.0f, 1.0f);
                        if (f.patrolPauseTimer <= 0.0f)
                        {
                            f.patrolIdx = (f.patrolIdx + 1) % f.patrolCount;
                            f.patrolPauseTimer = 2.2f;
                        }
                    }
                    else
                    {
                        FLOAT invD = 1.0f / wDist;
                        FLOAT dirX = wx * invD;
                        FLOAT dirZ = wz * invD;
                        Physics360::ResolveCylinderMove(
                            f.pos, dirX * 1.6f * dt, dirZ * 1.6f * dt,
                            f.radius, -142.0f, 142.0f, -102.0f, 332.0f);
                        FLOAT desiredYaw = atan2f(dirX, dirZ);
                        f.yaw += WrapAngleDelta(desiredYaw - f.yaw) * ClampF(dt * 4.0f, 0.0f, 1.0f);
                    }
                }
                else
                {
                    FLOAT idleLook = sinf(f.breathPhase * 0.4f + (FLOAT)i * 1.3f) * 0.22f;
                    f.yaw += WrapAngleDelta((f.baseYaw + idleLook) - f.yaw) * ClampF(dt * 2.0f, 0.0f, 1.0f);
                }
            }

            FLOAT dmx = f.pos.x - prevX;
            FLOAT dmz = f.pos.z - prevZ;
            FLOAT moved = sqrtf(dmx * dmx + dmz * dmz);
            f.walkPhase += moved * 3.2f;
            FLOAT instSpd = (dt > 1e-4f) ? (moved / dt) : 0.0f;
            f.moveSpeedSmooth += (instSpd - f.moveSpeedSmooth) * (1.0f - expf(-10.0f * dt));
            f.breathPhase += dt;
        }
    }

    void Render(FLOAT nowSec, DrawCubeCallback drawCube)
    {
        (void)nowSec;
        if (drawCube == NULL || !g_Initialized) return;

        // Loner Sunrise suit palette (distinct olive/khaki from dark bandit coats)
        const XMFLOAT4 boots    = XMFLOAT4(0.16f, 0.14f, 0.12f, 0.6f);
        const XMFLOAT4 pants    = XMFLOAT4(0.32f, 0.34f, 0.24f, 0.6f);
        const XMFLOAT4 jacket   = XMFLOAT4(0.46f, 0.44f, 0.28f, 0.55f);
        const XMFLOAT4 vest     = XMFLOAT4(0.28f, 0.30f, 0.22f, 0.5f);
        const XMFLOAT4 pack     = XMFLOAT4(0.34f, 0.29f, 0.20f, 0.5f);
        const XMFLOAT4 hood     = XMFLOAT4(0.38f, 0.36f, 0.25f, 0.55f);
        const XMFLOAT4 mask     = XMFLOAT4(0.14f, 0.15f, 0.16f, 0.35f);
        const XMFLOAT4 visor    = XMFLOAT4(0.24f, 0.32f, 0.28f, 0.15f);
        const XMFLOAT4 gunMetal = XMFLOAT4(0.15f, 0.16f, 0.17f, 0.3f);
        const XMFLOAT4 gunWood  = XMFLOAT4(0.50f, 0.32f, 0.17f, 0.5f);

        for (int i = 0; i < MAX_FRIENDLIES; ++i)
        {
            const FriendlyStalker& f = g_Friendlies[i];
            if (!f.active) continue;

            FLOAT strideAmp = ClampF(f.moveSpeedSmooth / 2.0f, 0.0f, 1.15f);
            FLOAT stepBobY  = fabsf(sinf(f.walkPhase)) * 0.048f * strideAmp;
            FLOAT breathY   = sinf(f.breathPhase * 2.1f) * 0.012f;
            FLOAT legSwing  = sinf(f.walkPhase) * 0.42f * strideAmp;
            bool  engaged   = (f.state == FNPC_ALERT || f.state == FNPC_COMBAT);
            FLOAT aimUp     = engaged ? -0.90f : -0.62f;
            FLOAT armSwing  = engaged ? 0.0f : (cosf(f.walkPhase) * 0.14f * strideAmp);
            FLOAT torsoLean = engaged ? 0.06f : (0.03f * strideAmp);
            FLOAT gunKickZ  = (f.muzzleFlashTimer > 0.0f) ? -0.06f : 0.0f;

            XMMATRIX root = XMMatrixRotationY(f.yaw) * XMMatrixTranslation(f.pos.x, stepBobY, f.pos.z);

            // Legs + boots
            XMMATRIX legL = XMMatrixTranslation(0, -0.39f, 0) * XMMatrixRotationX( legSwing) * XMMatrixTranslation(-0.12f, 0.78f, 0) * root;
            XMMATRIX legR = XMMatrixTranslation(0, -0.39f, 0) * XMMatrixRotationX(-legSwing) * XMMatrixTranslation( 0.12f, 0.78f, 0) * root;
            drawCube(XMMatrixScaling(0.18f, 0.78f, 0.20f) * legL, pants, false);
            drawCube(XMMatrixScaling(0.18f, 0.78f, 0.20f) * legR, pants, false);
            drawCube(XMMatrixScaling(0.19f, 0.16f, 0.24f) * XMMatrixTranslation(0, -0.31f, 0.02f) * legL, boots, false);
            drawCube(XMMatrixScaling(0.19f, 0.16f, 0.24f) * XMMatrixTranslation(0, -0.31f, 0.02f) * legR, boots, false);

            // Torso, vest & backpack
            XMMATRIX upper = XMMatrixRotationX(torsoLean) * XMMatrixTranslation(0.0f, 1.12f + breathY, 0.0f) * root;
            drawCube(XMMatrixScaling(0.46f, 0.68f, 0.26f) * upper, jacket, false);
            drawCube(XMMatrixScaling(0.48f, 0.42f, 0.30f) * XMMatrixTranslation(0, 0.06f, 0.01f) * upper, vest, false);
            drawCube(XMMatrixScaling(0.56f, 0.16f, 0.28f) * XMMatrixTranslation(0, 0.25f, 0.00f) * upper, jacket, false);
            drawCube(XMMatrixScaling(0.32f, 0.42f, 0.16f) * XMMatrixTranslation(0, 0.07f, -0.19f) * upper, pack, false);

            // Arms & AK-74
            drawCube(XMMatrixScaling(0.14f, 0.48f, 0.15f) * XMMatrixRotationX(aimUp + armSwing) * XMMatrixTranslation(-0.28f, 0.12f, 0.15f) * upper, jacket, false);
            drawCube(XMMatrixScaling(0.14f, 0.48f, 0.15f) * XMMatrixRotationX(aimUp - armSwing) * XMMatrixTranslation( 0.28f, 0.12f, 0.15f) * upper, jacket, false);
            drawCube(XMMatrixScaling(0.08f, 0.10f, 0.74f) * XMMatrixTranslation(0.10f, 0.08f, 0.42f + gunKickZ) * upper, gunMetal, false);
            drawCube(XMMatrixScaling(0.07f, 0.08f, 0.26f) * XMMatrixTranslation(0.10f, 0.07f, 0.50f + gunKickZ) * upper, gunWood, false);

            // Hood + gas mask / visor
            drawCube(XMMatrixScaling(0.28f, 0.30f, 0.28f) * XMMatrixTranslation(0, 0.48f, 0) * upper, hood, false);
            drawCube(XMMatrixScaling(0.20f, 0.20f, 0.06f) * XMMatrixTranslation(0, 0.47f, 0.13f) * upper, mask, false);
            drawCube(XMMatrixScaling(0.18f, 0.06f, 0.03f) * XMMatrixTranslation(0, 0.51f, 0.16f) * upper, visor, false);

            if (f.muzzleFlashTimer > 0.0f)
            {
                const XMFLOAT4 flashCol(1.0f, 0.80f, 0.26f, 0.0f);
                drawCube(XMMatrixScaling(0.18f, 0.18f, 0.22f) * XMMatrixTranslation(0.10f, 0.09f, 0.86f + gunKickZ) * upper, flashCol, true);
            }
        }
    }

    int GetCount()
    {
        return g_Initialized ? MAX_FRIENDLIES : 0;
    }
}
