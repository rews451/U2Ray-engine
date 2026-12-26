// ============================================================================
// Enemies360.cpp — Native Xbox 360 Enemy AI State Machine & Hitboxes
// - Explicit FSM: IDLE / PATROL -> ALERT -> COMBAT -> WOUNDED -> DEAD
// - Staggered 3D Line of Sight (~4.5 Hz/NPC) & FOV cone + obstacle feelers
// - Squad alert & zero heap allocations (static fixed pool of 32 enemies)
// - Split hitboxes: Body (1.0x = 34 dmg) vs Head (2.5x = 85 dmg)
// ============================================================================

#include <xtl.h>
#include <xboxmath.h>
#include <math.h>
#include "Enemies360.h"
#include "Game/PlayerWeapon360.h"
#include "Physics360.h"
#include "Particles360.h"
#include "Audio360.h"
#include "Log360.h"

namespace Enemies360
{
    enum EnemyType
    {
        ENEMY_BANDIT = 0,
        ENEMY_DOG    = 1
    };

    struct EnemyEntity
    {
        bool      active;
        EnemyType type;
        AIState   state;
        XMFLOAT3  pos;
        XMFLOAT3  homePos;
        XMFLOAT3  lastKnownPos;
        FLOAT     yaw;
        FLOAT     radius;
        FLOAT     hp;
        FLOAT     maxHp;
        FLOAT     stateTimer;
        FLOAT     lostSightTimer;
        FLOAT     actionTimer;
        int       burstRemaining;
        FLOAT     patrolDir;
        FLOAT     strafeDir;
        FLOAT     animPhase;
        FLOAT     walkPhase;
        FLOAT     moveSpeedSmooth;
        FLOAT     idleBreathPhase;
        FLOAT     hitFlashTimer;
        FLOAT     hitFlinchTimer;
        FLOAT     hitFlinchDir;
        bool      hitFlinchHead;
        FLOAT     muzzleFlashTimer;
        FLOAT     deathTimer;
        FLOAT     deathRollDir;
        FLOAT     deathFallSign;
        // Smart AI (Mini A-Life) zero-alloc state
        FLOAT     losTimer;
        bool      cachedHasLos;
        XMFLOAT3  patrolPts[3];
        int       patrolCount;
        int       patrolIdx;
        FLOAT     patrolPauseTimer;
        FLOAT     lookoutYawOffset;
        FLOAT     reloadTimer;
        FLOAT     searchTimer;
        FLOAT     retreatStrafeSign;
    };

    static const int MAX_ENEMIES = MAX_LEVEL_ENEMIES;
    static EnemyEntity g_Enemies[MAX_ENEMIES];
    static int         g_EnemyCount     = 0;
    static UINT32      g_AiRng          = 0xCAFEBABEu;
    static FLOAT       g_PlayerBodyDmg  = 34.0f;
    static FLOAT       g_PlayerHeadMult = 2.5f;
    static EnemySpawnDef g_CachedSpawns[MAX_ENEMIES];
    static int         g_CachedCount    = 0;
    static bool        g_AtpProvoked    = false;

    static bool IsAtpHome(const XMFLOAT3& homePos)
    {
        FLOAT dx = homePos.x - 77.0f;
        FLOAT dz = homePos.z - 28.0f;
        return (dx * dx + dz * dz) <= (18.0f * 18.0f);
    }

    static FLOAT ClampF(FLOAT v, FLOAT lo, FLOAT hi)
    {
        return (v < lo) ? lo : ((v > hi) ? hi : v);
    }

    static FLOAT LerpF(FLOAT a, FLOAT b, FLOAT t)
    {
        return a + (b - a) * t;
    }

    static FLOAT ComputeFlinch(FLOAT timer)
    {
        if (timer <= 0.0f) return 0.0f;
        FLOAT u = ClampF(1.0f - (timer / 0.16f), 0.0f, 1.0f);
        if (u < 0.25f)
        {
            FLOAT k = u / 0.25f;
            return k * (2.0f - k);
        }
        FLOAT k = 1.0f - (u - 0.25f) / 0.75f;
        return k * k;
    }

    static FLOAT ComputeDeathFall(FLOAT deathTimer)
    {
        FLOAT t = ClampF(deathTimer / 0.45f, 0.0f, 1.0f);
        if (t < 0.85f)
        {
            FLOAT u = t / 0.85f;
            return u * u;
        }
        FLOAT u = (t - 0.85f) / 0.15f;
        return 1.0f - 0.045f * sinf(u * 3.1415926f);
    }

    static FLOAT NextSpreadSigned()
    {
        g_AiRng = g_AiRng * 1664525u + 1013904223u;
        return ((FLOAT)((g_AiRng >> 8) & 0xFFFFu) / 32767.5f) - 1.0f;
    }

    static FLOAT WrapAngleDelta(FLOAT a)
    {
        while (a >  3.1415926f) a -= 6.2831853f;
        while (a < -3.1415926f) a += 6.2831853f;
        return a;
    }

    // Two short waist-height raycast feelers (+32 / -32 deg) to steer around walls & blocks
    static void SteerWithFeelers(
        const XMFLOAT3& pos,
        FLOAT desX,
        FLOAT desZ,
        FLOAT& outX,
        FLOAT& outZ)
    {
        FLOAT lenSq = desX * desX + desZ * desZ;
        if (lenSq < 1e-6f)
        {
            outX = 0.0f;
            outZ = 0.0f;
            return;
        }
        FLOAT invLen = 1.0f / sqrtf(lenSq);
        FLOAT dx = desX * invLen;
        FLOAT dz = desZ * invLen;

        const FLOAT cos32 = 0.848048f;
        const FLOAT sin32 = 0.529919f;
        const FLOAT feelerLen = 2.2f;

        XMFLOAT3 origin(pos.x, 1.0f, pos.z);
        XMFLOAT3 dirL(dx * cos32 - dz * sin32, 0.0f, dx * sin32 + dz * cos32);
        XMFLOAT3 dirR(dx * cos32 + dz * sin32, 0.0f, -dx * sin32 + dz * cos32);

        FLOAT hitL = feelerLen;
        FLOAT hitR = feelerLen;
        XMFLOAT3 dummyHit(0.0f, 0.0f, 0.0f);
        bool blockedL = Physics360::RaycastWorld(origin, dirL, feelerLen, hitL, dummyHit, NULL);
        bool blockedR = Physics360::RaycastWorld(origin, dirR, feelerLen, hitR, dummyHit, NULL);

        FLOAT sx = dx;
        FLOAT sz = dz;
        if (blockedL && blockedR && hitL < 1.4f && hitR < 1.4f)
        {
            // Both feelers blocked ahead: steer tangentially toward the clearer side
            if (hitL >= hitR)
            {
                sx = -dz;
                sz =  dx;
            }
            else
            {
                sx =  dz;
                sz = -dx;
            }
        }
        else if (blockedL && (!blockedR || hitL < hitR))
        {
            FLOAT push = ClampF((feelerLen - hitL) / feelerLen, 0.0f, 1.0f) * 1.35f;
            sx +=  dz * push;
            sz += -dx * push;
        }
        else if (blockedR && (!blockedL || hitR < hitL))
        {
            FLOAT push = ClampF((feelerLen - hitR) / feelerLen, 0.0f, 1.0f) * 1.35f;
            sx += -dz * push;
            sz +=  dx * push;
        }

        FLOAT outLen = sqrtf(sx * sx + sz * sz);
        if (outLen > 1e-4f)
        {
            outX = sx / outLen;
            outZ = sz / outLen;
        }
        else
        {
            outX = dx;
            outZ = dz;
        }
    }

    static void AlertNearbyAllies(int sourceIdx, const XMFLOAT3& targetPos, FLOAT radius)
    {
        if (sourceIdx < 0 || sourceIdx >= g_EnemyCount) return;
        const EnemyType srcType = g_Enemies[sourceIdx].type;
        if (srcType != ENEMY_BANDIT) return;
        FLOAT rSq = radius * radius;

        for (int j = 0; j < g_EnemyCount; ++j)
        {
            if (j == sourceIdx) continue;
            EnemyEntity& ally = g_Enemies[j];
            if (!ally.active || ally.state == AI_DEAD || ally.type != ENEMY_BANDIT) continue;
            if (ally.state == AI_COMBAT || ally.state == AI_WOUNDED) continue;

            FLOAT dx = ally.pos.x - g_Enemies[sourceIdx].pos.x;
            FLOAT dz = ally.pos.z - g_Enemies[sourceIdx].pos.z;
            if ((dx * dx + dz * dz) <= rSq)
            {
                FLOAT tdx = targetPos.x - ally.pos.x;
                FLOAT tdz = targetPos.z - ally.pos.z;
                FLOAT tDistSq = tdx * tdx + tdz * tdz;
                ally.lastKnownPos   = targetPos;
                ally.lostSightTimer = 0.0f;
                ally.searchTimer    = 6.0f;
                ally.actionTimer    = 0.45f + 0.12f * (FLOAT)(j % 4);
                ally.losTimer       = 0.0f;
                if (IsAtpHome(ally.homePos))
                {
                    g_AtpProvoked = true;
                }
                if (tDistSq <= (30.0f * 30.0f))
                {
                    ally.state          = AI_COMBAT;
                    ally.burstRemaining = 2 + (j % 3);
                    ally.reloadTimer    = 0.0f;
                }
                else
                {
                    ally.state      = AI_ALERT;
                    ally.stateTimer = 0.5f;
                }
            }
        }
    }

    // 3D Ray-AABB slab intersection returning distance t >= 0 (or -1 if miss)
    static FLOAT IntersectRayAABB(
        const XMFLOAT3& orig,
        const XMFLOAT3& dir,
        const XMFLOAT3& boxMin,
        const XMFLOAT3& boxMax,
        FLOAT maxRange)
    {
        FLOAT tmin = 0.0f;
        FLOAT tmax = maxRange;

        const FLOAT o[3]    = { orig.x, orig.y, orig.z };
        const FLOAT d[3]    = { dir.x, dir.y, dir.z };
        const FLOAT bmin[3] = { boxMin.x, boxMin.y, boxMin.z };
        const FLOAT bmax[3] = { boxMax.x, boxMax.y, boxMax.z };

        for (int axis = 0; axis < 3; ++axis)
        {
            if (fabsf(d[axis]) < 1e-6f)
            {
                if (o[axis] < bmin[axis] || o[axis] > bmax[axis])
                {
                    return -1.0f;
                }
            }
            else
            {
                FLOAT inv = 1.0f / d[axis];
                FLOAT t1  = (bmin[axis] - o[axis]) * inv;
                FLOAT t2  = (bmax[axis] - o[axis]) * inv;
                if (t1 > t2) { FLOAT tmp = t1; t1 = t2; t2 = tmp; }
                if (t1 > tmin) tmin = t1;
                if (t2 < tmax) tmax = t2;
                if (tmin > tmax) return -1.0f;
            }
        }
        return (tmin <= tmax && tmin >= 0.0f) ? tmin : -1.0f;
    }

    // Check if an enemy bullet ray intersects the player's vertical cylinder [0..1.75m]
    static bool RayHitsPlayerCylinder(
        const XMFLOAT3& rayOrigin,
        const XMFLOAT3& rayDir,
        FLOAT maxDist,
        const XMFLOAT3& playerEyePos)
    {
        const FLOAT pr = 0.42f;
        XMFLOAT3 pMin(playerEyePos.x - pr, 0.0f,  playerEyePos.z - pr);
        XMFLOAT3 pMax(playerEyePos.x + pr, 1.78f, playerEyePos.z + pr);
        FLOAT t = IntersectRayAABB(rayOrigin, rayDir, pMin, pMax, maxDist);
        return (t >= 0.0f && t <= maxDist);
    }

    static void AddEnemy(EnemyType type, AIState initialState, FLOAT x, FLOAT z, FLOAT yaw, FLOAT hp, int idx)
    {
        if (g_EnemyCount >= MAX_ENEMIES)
        {
            return;
        }
        EnemyEntity& e = g_Enemies[g_EnemyCount++];
        ZeroMemory(&e, sizeof(e));
        e.active         = true;
        e.type           = type;
        e.state          = initialState;
        e.pos            = XMFLOAT3(x, 0.0f, z);
        e.homePos        = e.pos;
        e.lastKnownPos   = e.pos;
        e.yaw            = yaw;
        e.radius         = (type == ENEMY_BANDIT) ? 0.45f : 0.36f;
        e.hp             = hp;
        e.maxHp          = hp;
        e.stateTimer     = 0.0f;
        e.lostSightTimer = 0.0f;
        e.actionTimer    = 0.8f + (idx * 0.25f);
        e.burstRemaining = 0;
        e.patrolDir      = ((idx % 2) == 0) ? 1.0f : -1.0f;
        e.strafeDir      = ((idx % 2) == 0) ? 1.0f : -1.0f;
        e.animPhase       = idx * 1.1f;
        e.walkPhase       = idx * 0.7f;
        e.moveSpeedSmooth = 0.0f;
        e.idleBreathPhase = idx * 1.1f;
        e.hitFlinchTimer  = 0.0f;
        e.hitFlinchDir    = 1.0f;
        e.hitFlinchHead   = false;
        e.deathTimer      = 0.0f;
        e.deathRollDir    = ((idx % 2) == 0) ? 1.0f : -1.0f;
        e.deathFallSign   = 1.0f;

        // Smart AI fields (staggered ~4.5 Hz perception + deterministic local patrol waypoints)
        e.losTimer          = 0.05f + (FLOAT)(idx % 6) * 0.043f;
        e.cachedHasLos      = false;
        e.patrolIdx         = 0;
        e.patrolPauseTimer  = 0.8f + (FLOAT)(idx % 3) * 0.6f;
        e.lookoutYawOffset  = 0.0f;
        e.reloadTimer       = 0.0f;
        e.searchTimer       = 0.0f;
        e.retreatStrafeSign = ((idx % 2) == 0) ? 1.0f : -1.0f;

        e.patrolPts[0] = e.homePos;
        bool atpLocal = (type == ENEMY_BANDIT) && IsAtpHome(e.homePos);
        FLOAT baseAng = (FLOAT)idx * 1.37f;
        FLOAT rad1    = atpLocal ? 3.5f : (3.5f + (FLOAT)(idx % 3) * 0.9f);
        FLOAT rad2    = atpLocal ? 4.2f : (4.0f + (FLOAT)((idx + 1) % 3) * 0.75f);
        e.patrolCount = (type == ENEMY_BANDIT) ? 3 : 2;
        for (int wp = 1; wp < e.patrolCount; ++wp)
        {
            FLOAT ang = baseAng + (FLOAT)wp * 2.15f;
            FLOAT rad = (wp == 1) ? rad1 : rad2;
            XMFLOAT3 wpPos = e.homePos;
            Physics360::ResolveCylinderMove(
                wpPos,
                cosf(ang) * rad,
                sinf(ang) * rad,
                e.radius,
                -142.0f, 142.0f, -102.0f, 332.0f);
            e.patrolPts[wp] = wpPos;
        }

        Log360::Write("[ENEMY] Spawned #%d %s state=%d at (%.1f, %.1f, %.1f) HP=%.0f",
            idx,
            (type == ENEMY_BANDIT) ? "Bandit" : "BlindDog",
            (int)initialState,
            e.pos.x, e.pos.y, e.pos.z, e.hp);
    }

    void InitFromData(const EnemySpawnDef* spawns, int count, FLOAT playerBodyDmg, FLOAT playerHeadMult)
    {
        ZeroMemory(g_Enemies, sizeof(g_Enemies));
        g_EnemyCount     = 0;
        g_AiRng          = 0xCAFEBABEu;
        g_AtpProvoked    = false;
        g_PlayerBodyDmg  = (playerBodyDmg > 0.1f) ? playerBodyDmg : 34.0f;
        g_PlayerHeadMult = (playerHeadMult > 0.1f) ? playerHeadMult : 2.5f;

        if (spawns && count > 0)
        {
            g_CachedCount = (count > MAX_ENEMIES) ? MAX_ENEMIES : count;
            for (int i = 0; i < g_CachedCount; ++i)
            {
                g_CachedSpawns[i] = spawns[i];
                const EnemySpawnDef& s = spawns[i];
                EnemyType kind = (s.kind == 1) ? ENEMY_DOG : ENEMY_BANDIT;
                AIState st = s.patrols ? AI_PATROL : AI_IDLE;
                AddEnemy(kind, st, s.x, s.z, s.yaw, s.maxHP, i);
            }
            Log360::Write("[ENEMY] Total active enemies initialized from Data: %d", g_EnemyCount);
            return;
        }

        g_CachedCount = 0;
        Init();
    }

    void Init()
    {
        ZeroMemory(g_Enemies, sizeof(g_Enemies));
        g_EnemyCount     = 0;
        g_AiRng          = 0xCAFEBABEu;
        g_AtpProvoked    = false;
        g_PlayerBodyDmg  = 34.0f;
        g_PlayerHeadMult = 2.5f;

        // First 3 enemies spawn in front view from (0, 1.7, -10.5)
        AddEnemy(ENEMY_BANDIT, AI_PATROL,  2.6f,  3.0f, 3.14159f, 100.0f, 0); // Road patrol ahead
        AddEnemy(ENEMY_DOG,    AI_PATROL,  7.5f,  4.5f, 2.75f,     60.0f, 1); // Right field near road
        AddEnemy(ENEMY_DOG,    AI_PATROL, -6.8f,  2.5f, 3.45f,     60.0f, 2); // Left-front near ATP
        AddEnemy(ENEMY_BANDIT, AI_IDLE,   -1.2f,  9.5f, 3.14159f, 100.0f, 3); // ATP courtyard guard
        AddEnemy(ENEMY_BANDIT, AI_PATROL,  4.2f, 24.5f, 3.14159f, 100.0f, 4); // KPP checkpoint patrol

        Log360::Write("[ENEMY] Total active enemies initialized: %d", g_EnemyCount);
    }

    void Reset()
    {
        if (g_CachedCount > 0)
        {
            InitFromData(g_CachedSpawns, g_CachedCount, g_PlayerBodyDmg, g_PlayerHeadMult);
        }
        else
        {
            Init();
        }
    }

    // Prevent living enemies from overlapping each other
    static void SeparateLivingEnemies()
    {
        for (int i = 0; i < g_EnemyCount; ++i)
        {
            EnemyEntity& a = g_Enemies[i];
            if (!a.active || a.state == AI_DEAD) continue;

            for (int j = i + 1; j < g_EnemyCount; ++j)
            {
                EnemyEntity& b = g_Enemies[j];
                if (!b.active || b.state == AI_DEAD) continue;

                FLOAT dx = b.pos.x - a.pos.x;
                FLOAT dz = b.pos.z - a.pos.z;
                FLOAT minSep = a.radius + b.radius;
                FLOAT dSq = dx * dx + dz * dz;
                if (dSq < minSep * minSep)
                {
                    FLOAT d = sqrtf(dSq);
                    FLOAT nx = (d > 0.001f) ? (dx / d) : 1.0f;
                    FLOAT nz = (d > 0.001f) ? (dz / d) : 0.0f;
                    FLOAT push = 0.5f * (minSep - d);
                    Physics360::ResolveCylinderMove(a.pos, -nx * push, -nz * push, a.radius, -142.0f, 142.0f, -102.0f, 332.0f);
                    Physics360::ResolveCylinderMove(b.pos,  nx * push,  nz * push, b.radius, -142.0f, 142.0f, -102.0f, 332.0f);
                }
            }
        }
    }

    void ResolvePlayerEnemyCollision(XMFLOAT3& playerPos, FLOAT playerRadius)
    {
        for (int i = 0; i < g_EnemyCount; ++i)
        {
            const EnemyEntity& e = g_Enemies[i];
            if (!e.active || e.state == AI_DEAD) continue;

            FLOAT dx = playerPos.x - e.pos.x;
            FLOAT dz = playerPos.z - e.pos.z;
            FLOAT minSep = playerRadius + e.radius;
            FLOAT dSq = dx * dx + dz * dz;
            if (dSq < minSep * minSep)
            {
                FLOAT d = sqrtf(dSq);
                FLOAT nx = (d > 0.001f) ? (dx / d) : 0.0f;
                FLOAT nz = (d > 0.001f) ? (dz / d) : -1.0f;
                FLOAT push = minSep - d;
                Physics360::ResolveCylinderMove(playerPos, nx * push, nz * push, playerRadius, -145.0f, 145.0f, -105.0f, 335.0f);
            }
        }
    }

    static void FireBanditShot(
        EnemyEntity& e,
        const XMFLOAT3& playerPos,
        FLOAT dist,
        FLOAT spreadXZ,
        FLOAT spreadY,
        FLOAT& outPlayerDamage)
    {
        XMFLOAT3 muzzle(e.pos.x + sinf(e.yaw) * 0.55f, 1.24f, e.pos.z + cosf(e.yaw) * 0.55f);
        FLOAT dx = playerPos.x - muzzle.x;
        FLOAT dy = 1.48f - muzzle.y;
        FLOAT dz = playerPos.z - muzzle.z;
        FLOAT mDist = sqrtf(dx * dx + dy * dy + dz * dz);
        if (mDist <= 0.1f) return;

        FLOAT bx = (dx / mDist) + NextSpreadSigned() * spreadXZ;
        FLOAT by = (dy / mDist) + NextSpreadSigned() * spreadY;
        FLOAT bz = (dz / mDist) + NextSpreadSigned() * spreadXZ;
        FLOAT bLen = sqrtf(bx * bx + by * by + bz * bz);
        XMFLOAT3 shotDir(bx / bLen, by / bLen, bz / bLen);

        FLOAT worldDist = 0.0f;
        XMFLOAT3 worldHit(0.0f, 0.0f, 0.0f);
        SurfaceMat worldMat = MAT_CONCRETE;
        Physics360::RaycastWorld(muzzle, shotDir, 55.0f, worldDist, worldHit, &worldMat);

        e.muzzleFlashTimer = 0.05f;
        Audio360::PlaySound3D(Audio360::SND_AK74_SHOOT, muzzle, 65.0f, 0.72f, 0.91f);

        XMFLOAT3 tracerEnd = worldHit;
        if (RayHitsPlayerCylinder(muzzle, shotDir, worldDist, playerPos))
        {
            outPlayerDamage += 5.0f;
            tracerEnd = XMFLOAT3(playerPos.x, 1.48f, playerPos.z);
        }
        else if (worldDist < 54.0f)
        {
            Particles360::SpawnImpact(worldHit, worldMat);
        }
        Particles360::SpawnTracer(muzzle, tracerEnd, false);
    }

    void Update(
        FLOAT dt,
        FLOAT nowSec,
        const XMFLOAT3& playerPos,
        bool flashlightOn,
        bool playerJustFired,
        bool playerProtected,
        FLOAT& outPlayerDamage)
    {
        outPlayerDamage = 0.0f;

        const XMFLOAT3 playerTarget(playerPos.x, 1.50f, playerPos.z);
        FLOAT atpDx = playerPos.x - 77.0f;
        FLOAT atpDz = playerPos.z - 28.0f;
        bool playerNearAtp = (atpDx * atpDx + atpDz * atpDz) < (24.0f * 24.0f);

        for (int i = 0; i < g_EnemyCount; ++i)
        {
            EnemyEntity& e = g_Enemies[i];
            if (!e.active) continue;

            if (e.hitFlashTimer > 0.0f)    e.hitFlashTimer    = (e.hitFlashTimer > dt)    ? (e.hitFlashTimer - dt)    : 0.0f;
            if (e.hitFlinchTimer > 0.0f)   e.hitFlinchTimer   = (e.hitFlinchTimer > dt)   ? (e.hitFlinchTimer - dt)   : 0.0f;
            if (e.muzzleFlashTimer > 0.0f) e.muzzleFlashTimer = (e.muzzleFlashTimer > dt) ? (e.muzzleFlashTimer - dt) : 0.0f;
            if (e.reloadTimer > 0.0f)      e.reloadTimer      = (e.reloadTimer > dt)      ? (e.reloadTimer - dt)      : 0.0f;

            if (e.state == AI_DEAD)
            {
                e.deathTimer += dt;
                e.moveSpeedSmooth = 0.0f;
                continue;
            }

            FLOAT prevX = e.pos.x;
            FLOAT prevZ = e.pos.z;

            FLOAT toPlayerX = playerPos.x - e.pos.x;
            FLOAT toPlayerZ = playerPos.z - e.pos.z;
            FLOAT distSq    = toPlayerX * toPlayerX + toPlayerZ * toPlayerZ;
            FLOAT dist      = sqrtf(distSq);

            bool isAtpBandit = (e.type == ENEMY_BANDIT) && IsAtpHome(e.homePos);
            if (!playerProtected && playerJustFired && isAtpBandit && dist < 46.0f)
            {
                g_AtpProvoked = true;
            }

            bool canAggro = !playerProtected && !(isAtpBandit && !g_AtpProvoked && !playerNearAtp);
            if (!canAggro && (e.state == AI_ALERT || e.state == AI_COMBAT || e.state == AI_WOUNDED))
            {
                e.state          = isAtpBandit ? AI_IDLE : AI_PATROL;
                e.lostSightTimer = 0.0f;
                e.burstRemaining = 0;
                e.cachedHasLos   = false;
            }

            // Staggered perception (~4.5 Hz per NPC) with horizontal FOV cone (~106 deg)
            e.losTimer -= dt;
            if (e.losTimer <= 0.0f)
            {
                e.losTimer = 0.22f;
                if (!canAggro)
                {
                    e.cachedHasLos = false;
                }
                else
                {
                    FLOAT sightRange = (e.type == ENEMY_BANDIT)
                        ? (flashlightOn ? 48.0f : 45.0f)
                        : (flashlightOn ? 28.0f : 24.0f);
                    bool inRange = (dist <= sightRange);
                    bool inFov   = true;
                    if (e.state == AI_IDLE || e.state == AI_PATROL || e.state == AI_ALERT)
                    {
                        if (dist > 4.5f)
                        {
                            FLOAT fx = sinf(e.yaw);
                            FLOAT fz = cosf(e.yaw);
                            FLOAT invD = (dist > 0.001f) ? (1.0f / dist) : 1.0f;
                            FLOAT dotFwd = fx * (toPlayerX * invD) + fz * (toPlayerZ * invD);
                            inFov = (dotFwd >= 0.6018f); // cos(53 deg) -> ~106 deg FOV
                        }
                    }

                    if (inRange && inFov)
                    {
                        FLOAT eyeY = (e.type == ENEMY_BANDIT) ? 1.55f : 0.55f;
                        XMFLOAT3 enemyEye(e.pos.x, eyeY, e.pos.z);
                        e.cachedHasLos = Physics360::HasLineOfSight(enemyEye, playerTarget);
                    }
                    else
                    {
                        e.cachedHasLos = false;
                    }
                }
            }

            bool hasLos = e.cachedHasLos;

            // Hearing trigger (gunshots within ~46m) -> AI_ALERT
            if (canAggro && (e.state == AI_IDLE || e.state == AI_PATROL))
            {
                bool heardShot = playerJustFired && (dist < 46.0f);
                if (heardShot)
                {
                    e.state          = AI_ALERT;
                    e.stateTimer     = 0.65f;
                    e.lostSightTimer = 0.0f;
                    e.searchTimer    = 6.5f;
                    e.lastKnownPos   = playerPos;
                    e.burstRemaining = 0;
                    e.actionTimer    = 0.55f;
                }
                else if (hasLos)
                {
                    if (e.type == ENEMY_BANDIT)
                    {
                        e.state          = AI_COMBAT;
                        e.lostSightTimer = 0.0f;
                        e.searchTimer    = 6.0f;
                        e.lastKnownPos   = playerPos;
                        e.burstRemaining = 2 + (i % 3);
                        e.reloadTimer    = 0.0f;
                        e.actionTimer    = 0.45f;
                        AlertNearbyAllies(i, playerPos, 28.0f);
                    }
                    else
                    {
                        e.state          = AI_ALERT;
                        e.stateTimer     = 0.55f;
                        e.lostSightTimer = 0.0f;
                        e.searchTimer    = 5.5f;
                        e.lastKnownPos   = playerPos;
                        e.actionTimer    = 0.45f;
                    }
                }
            }

            if (e.state == AI_IDLE || e.state == AI_PATROL)
            {
                if (e.patrolCount > 1 && (e.state == AI_PATROL || e.type == ENEMY_BANDIT))
                {
                    const XMFLOAT3& wp = e.patrolPts[e.patrolIdx];
                    FLOAT wx = wp.x - e.pos.x;
                    FLOAT wz = wp.z - e.pos.z;
                    FLOAT wDist = sqrtf(wx * wx + wz * wz);
                    if (wDist < 0.65f)
                    {
                        e.patrolPauseTimer -= dt;
                        e.lookoutYawOffset = sinf(e.idleBreathPhase * 0.9f + (FLOAT)i) * 0.65f;
                        FLOAT baseYaw = atan2f(e.patrolPts[(e.patrolIdx + 1) % e.patrolCount].x - e.pos.x,
                                               e.patrolPts[(e.patrolIdx + 1) % e.patrolCount].z - e.pos.z);
                        e.yaw += WrapAngleDelta((baseYaw + e.lookoutYawOffset) - e.yaw) * ClampF(dt * 2.2f, 0.0f, 1.0f);
                        if (e.patrolPauseTimer <= 0.0f)
                        {
                            e.patrolIdx = (e.patrolIdx + 1) % e.patrolCount;
                            e.patrolPauseTimer = 1.8f + (FLOAT)((i + e.patrolIdx) % 3) * 0.7f;
                        }
                        e.animPhase += dt;
                    }
                    else
                    {
                        FLOAT sx = 0.0f, sz = 0.0f;
                        SteerWithFeelers(e.pos, wx, wz, sx, sz);
                        FLOAT spd = (e.type == ENEMY_BANDIT) ? 1.8f : 1.9f;
                        Physics360::ResolveCylinderMove(
                            e.pos, sx * spd * dt, sz * spd * dt,
                            e.radius, -142.0f, 142.0f, -102.0f, 332.0f);
                        FLOAT desiredYaw = atan2f(sx, sz);
                        e.yaw += WrapAngleDelta(desiredYaw - e.yaw) * ClampF(dt * 4.5f, 0.0f, 1.0f);
                        e.animPhase += dt * ((e.type == ENEMY_BANDIT) ? 4.5f : 6.5f);
                    }
                }
                else
                {
                    // Calm lookout slight scan
                    e.yaw += sinf(e.idleBreathPhase * 0.35f) * 0.25f * dt;
                    e.animPhase += dt;
                }
            }
            else if (e.state == AI_ALERT)
            {
                if (hasLos)
                {
                    e.lastKnownPos   = playerPos;
                    e.lostSightTimer = 0.0f;
                    e.searchTimer    = 6.0f;
                    e.state          = AI_COMBAT;
                    e.burstRemaining = (e.type == ENEMY_BANDIT) ? (2 + (i % 3)) : 0;
                    e.reloadTimer    = 0.0f;
                    e.actionTimer    = 0.40f;
                    AlertNearbyAllies(i, playerPos, 28.0f);
                }
                else
                {
                    FLOAT tx = e.lastKnownPos.x - e.pos.x;
                    FLOAT tz = e.lastKnownPos.z - e.pos.z;
                    FLOAT tDist = sqrtf(tx * tx + tz * tz);
                    if (tDist > 1.8f)
                    {
                        FLOAT sx = 0.0f, sz = 0.0f;
                        SteerWithFeelers(e.pos, tx, tz, sx, sz);
                        FLOAT spd = (e.type == ENEMY_BANDIT) ? 2.4f : 3.6f;
                        Physics360::ResolveCylinderMove(
                            e.pos, sx * spd * dt, sz * spd * dt,
                            e.radius, -142.0f, 142.0f, -102.0f, 332.0f);
                        FLOAT desiredYaw = atan2f(sx, sz);
                        e.yaw += WrapAngleDelta(desiredYaw - e.yaw) * ClampF(dt * 6.5f, 0.0f, 1.0f);
                        e.animPhase += dt * 7.0f;
                    }
                    else
                    {
                        // Reached last known position: scan left/right while searching
                        e.lookoutYawOffset = sinf(e.idleBreathPhase * 1.4f) * 0.95f;
                        e.yaw += e.lookoutYawOffset * 0.9f * dt;
                    }

                    e.searchTimer -= dt;
                    if (e.searchTimer <= 0.0f)
                    {
                        e.state          = AI_PATROL;
                        e.lostSightTimer = 0.0f;
                        e.searchTimer    = 0.0f;
                    }
                }
            }
            else if (e.state == AI_COMBAT)
            {
                // Wounded transition (< 35% HP) for bandits
                if (e.type == ENEMY_BANDIT && e.hp > 0.0f && e.hp < e.maxHp * 0.35f)
                {
                    e.state       = AI_WOUNDED;
                    e.actionTimer = 0.6f;
                }
                else
                {
                    bool exitCombat = false;
                    if (hasLos)
                    {
                        e.lastKnownPos   = playerPos;
                        e.lostSightTimer = 0.0f;
                        e.searchTimer    = 6.0f;
                    }
                    else
                    {
                        e.lostSightTimer += dt;
                    }

                    if (e.type == ENEMY_BANDIT)
                    {
                        if (hasLos)
                        {
                            FLOAT desiredYaw = (dist > 0.05f) ? atan2f(toPlayerX, toPlayerZ) : e.yaw;
                            e.yaw += WrapAngleDelta(desiredYaw - e.yaw) * ClampF(dt * 8.0f, 0.0f, 1.0f);

                            FLOAT moveX = 0.0f, moveZ = 0.0f;
                            FLOAT dirX = (dist > 0.01f) ? (toPlayerX / dist) : 0.0f;
                            FLOAT dirZ = (dist > 0.01f) ? (toPlayerZ / dist) : 1.0f;
                            FLOAT rightX =  cosf(e.yaw);
                            FLOAT rightZ = -sinf(e.yaw);

                            // Hold optimal 10-22m engagement band while strafing
                            if (dist > 22.0f)
                            {
                                moveX += dirX * 2.6f;
                                moveZ += dirZ * 2.6f;
                            }
                            else if (dist < 9.5f)
                            {
                                moveX -= dirX * 2.1f;
                                moveZ -= dirZ * 2.1f;
                            }
                            moveX += rightX * e.strafeDir * 1.65f;
                            moveZ += rightZ * e.strafeDir * 1.65f;

                            FLOAT moveLen = sqrtf(moveX * moveX + moveZ * moveZ);
                            if (moveLen > 0.05f)
                            {
                                FLOAT sx = 0.0f, sz = 0.0f;
                                SteerWithFeelers(e.pos, moveX, moveZ, sx, sz);
                                FLOAT spd = ClampF(moveLen, 1.2f, 2.8f);
                                Physics360::ResolveCylinderMove(
                                    e.pos, sx * spd * dt, sz * spd * dt,
                                    e.radius, -142.0f, 142.0f, -102.0f, 332.0f);
                            }
                            e.animPhase += dt * 7.5f;

                            // Burst firing (2-4 rounds, 0.14s spacing) with 1.55-2.0s reload pauses
                            if (e.reloadTimer <= 0.0f)
                            {
                                e.actionTimer -= dt;
                                if (e.actionTimer <= 0.0f && dist < 48.0f)
                                {
                                    if (e.burstRemaining <= 0)
                                    {
                                        e.burstRemaining = 2 + ((i + (int)nowSec) % 3);
                                        e.strafeDir = -e.strafeDir;
                                    }

                                    FireBanditShot(e, playerPos, dist, 0.085f, 0.050f, outPlayerDamage);
                                    e.burstRemaining--;
                                    if (e.burstRemaining > 0)
                                    {
                                        e.actionTimer = 0.14f;
                                    }
                                    else
                                    {
                                        e.reloadTimer = 1.55f + 0.15f * (FLOAT)(i % 4);
                                        e.actionTimer = 0.25f;
                                        e.strafeDir   = -e.strafeDir;
                                    }
                                }
                            }
                        }
                        else
                        {
                            // Target lost behind cover: NEVER shoot through walls, advance to lastKnownPos
                            FLOAT tx = e.lastKnownPos.x - e.pos.x;
                            FLOAT tz = e.lastKnownPos.z - e.pos.z;
                            FLOAT tDist = sqrtf(tx * tx + tz * tz);
                            if (tDist > 1.8f && e.lostSightTimer <= 6.0f)
                            {
                                FLOAT sx = 0.0f, sz = 0.0f;
                                SteerWithFeelers(e.pos, tx, tz, sx, sz);
                                Physics360::ResolveCylinderMove(
                                    e.pos, sx * 2.5f * dt, sz * 2.5f * dt,
                                    e.radius, -142.0f, 142.0f, -102.0f, 332.0f);
                                FLOAT desiredYaw = atan2f(sx, sz);
                                e.yaw += WrapAngleDelta(desiredYaw - e.yaw) * ClampF(dt * 7.0f, 0.0f, 1.0f);
                                e.animPhase += dt * 7.0f;
                            }
                            else
                            {
                                e.state       = AI_ALERT;
                                e.searchTimer = 2.0f;
                                exitCombat    = true;
                            }
                        }
                    }
                    else // ENEMY_DOG
                    {
                        if (!hasLos && e.lostSightTimer > 4.5f)
                        {
                            e.state       = AI_ALERT;
                            e.searchTimer = 3.0f;
                            exitCombat    = true;
                        }
                        if (!exitCombat)
                        {
                            FLOAT targetX = hasLos ? toPlayerX : (e.lastKnownPos.x - e.pos.x);
                            FLOAT targetZ = hasLos ? toPlayerZ : (e.lastKnownPos.z - e.pos.z);
                            FLOAT tDist   = sqrtf(targetX * targetX + targetZ * targetZ);
                            FLOAT desiredYaw = (tDist > 0.05f) ? atan2f(targetX, targetZ) : e.yaw;
                            e.yaw += WrapAngleDelta(desiredYaw - e.yaw) * ClampF(dt * 8.0f, 0.0f, 1.0f);

                            if (tDist > 1.55f)
                            {
                                FLOAT sx = 0.0f, sz = 0.0f;
                                SteerWithFeelers(e.pos, targetX, targetZ, sx, sz);
                                Physics360::ResolveCylinderMove(
                                    e.pos, sx * 3.2f * dt, sz * 3.2f * dt,
                                    e.radius, -142.0f, 142.0f, -102.0f, 332.0f);
                                e.animPhase += dt * 10.0f;
                            }

                            e.actionTimer -= dt;
                            if (e.actionTimer <= 0.0f)
                            {
                                if (dist <= 1.85f)
                                {
                                    outPlayerDamage += 6.0f;
                                    Audio360::PlayDogBark(dist);
                                    e.actionTimer = 1.75f;
                                }
                                else if (dist < 16.0f)
                                {
                                    Audio360::PlayDogBark(dist);
                                    e.actionTimer = 1.85f;
                                }
                                else
                                {
                                    e.actionTimer = 0.55f;
                                }
                            }
                        }
                    }
                }
            }
            else if (e.state == AI_WOUNDED)
            {
                if (hasLos)
                {
                    e.lastKnownPos   = playerPos;
                    e.lostSightTimer = 0.0f;

                    FLOAT desiredYaw = (dist > 0.05f) ? atan2f(toPlayerX, toPlayerZ) : e.yaw;
                    e.yaw += WrapAngleDelta(desiredYaw - e.yaw) * ClampF(dt * 6.0f, 0.0f, 1.0f);

                    // Retreat backward + sideways away from player
                    FLOAT invD = (dist > 0.01f) ? (1.0f / dist) : 1.0f;
                    FLOAT awayX = -toPlayerX * invD;
                    FLOAT awayZ = -toPlayerZ * invD;
                    FLOAT sideX = -awayZ * e.retreatStrafeSign * 0.55f;
                    FLOAT sideZ =  awayX * e.retreatStrafeSign * 0.55f;
                    FLOAT sx = 0.0f, sz = 0.0f;
                    SteerWithFeelers(e.pos, awayX + sideX, awayZ + sideZ, sx, sz);
                    Physics360::ResolveCylinderMove(
                        e.pos, sx * 2.1f * dt, sz * 2.1f * dt,
                        e.radius, -142.0f, 142.0f, -102.0f, 332.0f);
                    e.animPhase += dt * 5.0f;

                    // Single panicked shots with wider spread and slower cadence
                    e.actionTimer -= dt;
                    if (e.actionTimer <= 0.0f && dist < 42.0f)
                    {
                        FireBanditShot(e, playerPos, dist, 0.16f, 0.095f, outPlayerDamage);
                        e.actionTimer = 2.4f + 0.2f * (FLOAT)(i % 4);
                    }
                }
                else
                {
                    e.lostSightTimer += dt;
                    if (e.lostSightTimer > 7.0f)
                    {
                        e.state       = AI_ALERT;
                        e.searchTimer = 4.5f;
                    }
                }
            }

            // Distance-driven walk/run phase & smooth speed tracking
            FLOAT dmx = e.pos.x - prevX;
            FLOAT dmz = e.pos.z - prevZ;
            FLOAT movedDist = sqrtf(dmx * dmx + dmz * dmz);
            e.walkPhase += movedDist * ((e.type == ENEMY_BANDIT) ? 3.2f : 4.8f);
            FLOAT instSpd = (dt > 1e-4f) ? (movedDist / dt) : 0.0f;
            e.moveSpeedSmooth += (instSpd - e.moveSpeedSmooth) * (1.0f - expf(-10.0f * dt));
            e.idleBreathPhase += dt;
        }

        SeparateLivingEnemies();
    }

    bool CheckPlayerShot(
        const XMFLOAT3& rayOrigin,
        const XMFLOAT3& rayDir,
        FLOAT maxRange,
        bool& outHeadshot,
        XMFLOAT3& outHitPos,
        FLOAT damageOverride,
        FLOAT falloffStart,
        FLOAT falloffEnd,
        FLOAT minFalloffMult,
        bool playHitAudio)
    {
        outHeadshot = false;
        int   bestIdx      = -1;
        FLOAT bestDist     = maxRange;
        bool  bestHeadshot = false;

        for (int i = 0; i < g_EnemyCount; ++i)
        {
            const EnemyEntity& e = g_Enemies[i];
            if (!e.active || e.state == AI_DEAD) continue;

            if (e.type == ENEMY_BANDIT)
            {
                // Head hitbox (2.5x damage)
                XMFLOAT3 hMin(e.pos.x - 0.24f, 1.45f, e.pos.z - 0.24f);
                XMFLOAT3 hMax(e.pos.x + 0.24f, 1.85f, e.pos.z + 0.24f);
                FLOAT th = IntersectRayAABB(rayOrigin, rayDir, hMin, hMax, bestDist);
                if (th >= 0.0f && th < bestDist)
                {
                    bestDist     = th;
                    bestIdx      = i;
                    bestHeadshot = true;
                }

                // Body hitbox (1.0x damage)
                XMFLOAT3 bMin(e.pos.x - 0.38f, 0.0f, e.pos.z - 0.38f);
                XMFLOAT3 bMax(e.pos.x + 0.38f, 1.45f, e.pos.z + 0.38f);
                FLOAT tb = IntersectRayAABB(rayOrigin, rayDir, bMin, bMax, bestDist);
                if (tb >= 0.0f && tb < bestDist)
                {
                    bestDist     = tb;
                    bestIdx      = i;
                    bestHeadshot = false;
                }
            }
            else // ENEMY_DOG
            {
                FLOAT fx = sinf(e.yaw) * 0.42f;
                FLOAT fz = cosf(e.yaw) * 0.42f;
                XMFLOAT3 hMin(e.pos.x + fx - 0.22f, 0.42f, e.pos.z + fz - 0.22f);
                XMFLOAT3 hMax(e.pos.x + fx + 0.22f, 0.78f, e.pos.z + fz + 0.22f);
                FLOAT th = IntersectRayAABB(rayOrigin, rayDir, hMin, hMax, bestDist);
                if (th >= 0.0f && th < bestDist)
                {
                    bestDist     = th;
                    bestIdx      = i;
                    bestHeadshot = true;
                }

                XMFLOAT3 bMin(e.pos.x - 0.45f, 0.0f, e.pos.z - 0.45f);
                XMFLOAT3 bMax(e.pos.x + 0.45f, 0.68f, e.pos.z + 0.45f);
                FLOAT tb = IntersectRayAABB(rayOrigin, rayDir, bMin, bMax, bestDist);
                if (tb >= 0.0f && tb < bestDist)
                {
                    bestDist     = tb;
                    bestIdx      = i;
                    bestHeadshot = false;
                }
            }
        }

        if (bestIdx >= 0)
        {
            EnemyEntity& hit = g_Enemies[bestIdx];
            const FLOAT baseDmg = (damageOverride > 0.0f) ? damageOverride : g_PlayerBodyDmg;
            FLOAT dmg = bestHeadshot ? (baseDmg * g_PlayerHeadMult) : baseDmg;
            if (falloffEnd > falloffStart && bestDist > falloffStart)
            {
                FLOAT t = ClampF((bestDist - falloffStart) / (falloffEnd - falloffStart), 0.0f, 1.0f);
                dmg *= LerpF(1.0f, minFalloffMult, t);
            }

            hit.hp -= dmg;
            hit.hitFlashTimer  = 0.14f;
            hit.hitFlinchTimer = 0.16f;
            hit.hitFlinchDir   = (NextSpreadSigned() >= 0.0f) ? 1.0f : -1.0f;
            hit.hitFlinchHead  = bestHeadshot;
            if (hit.type == ENEMY_BANDIT && IsAtpHome(hit.homePos))
            {
                g_AtpProvoked = true;
            }
            if (hit.hp > 0.0f)
            {
                hit.lastKnownPos   = rayOrigin;
                hit.lostSightTimer = 0.0f;
                hit.searchTimer    = 6.0f;
                hit.losTimer       = 0.0f;
                AlertNearbyAllies(bestIdx, rayOrigin, 28.0f);
                if (hit.type == ENEMY_BANDIT && hit.hp < hit.maxHp * 0.35f)
                {
                    hit.state       = AI_WOUNDED;
                    hit.actionTimer = 0.55f;
                }
                else if (hit.state != AI_COMBAT && hit.state != AI_WOUNDED && hit.state != AI_DEAD)
                {
                    hit.state          = AI_COMBAT;
                    hit.burstRemaining = (hit.type == ENEMY_BANDIT) ? (2 + (bestIdx % 3)) : 0;
                    hit.reloadTimer    = 0.0f;
                    hit.actionTimer    = 0.55f;
                }
            }

            outHeadshot = bestHeadshot;
            outHitPos   = XMFLOAT3(
                rayOrigin.x + rayDir.x * bestDist,
                rayOrigin.y + rayDir.y * bestDist,
                rayOrigin.z + rayDir.z * bestDist
            );
            Particles360::SpawnImpact(outHitPos, MAT_FLESH);

            if (playHitAudio)
            {
                if (bestHeadshot) Audio360::PlayHeadshot();
                else              Audio360::PlayHitMarker();
                Audio360::PlaySound3D(Audio360::SND_HIT_FLESH, outHitPos, 45.0f, 0.72f, 1.0f);
            }

            if (hit.hp <= 0.0f)
            {
                hit.hp               = 0.0f;
                hit.state            = AI_DEAD;
                hit.muzzleFlashTimer = 0.0f;
                hit.burstRemaining   = 0;
                hit.deathTimer       = 0.0f;
                hit.deathRollDir     = ((bestIdx % 2) == 0) ? 1.0f : -1.0f;
                hit.deathFallSign    = bestHeadshot ? -1.0f : 1.0f;
                if (hit.type == ENEMY_BANDIT)
                {
                    PlayerWeapon360::AddRubles(150);
                    Log360::Write("[COMBAT] Bandit #%d -> AI_DEAD (%s, +150 RUB)",
                        bestIdx, bestHeadshot ? "HEADSHOT 2.5x" : "body");
                }
                else
                {
                    Log360::Write("[COMBAT] BlindDog #%d -> AI_DEAD (%s)",
                        bestIdx, bestHeadshot ? "HEADSHOT 2.5x" : "body");
                }
            }
            return true;
        }
        return false;
    }

    static XMFLOAT4 ApplyHitTint(const XMFLOAT4& base, FLOAT flashTimer)
    {
        if (flashTimer <= 0.0f) return base;
        return XMFLOAT4(
            ClampF(base.x + 0.55f, 0.0f, 1.0f),
            ClampF(base.y + 0.25f, 0.0f, 1.0f),
            ClampF(base.z + 0.15f, 0.0f, 1.0f),
            base.w
        );
    }

    static void RenderBandit(const EnemyEntity& e, DrawCubeCallback drawCube)
    {
        bool alive = (e.state != AI_DEAD);
        XMMATRIX root;
        FLOAT legSwing    = 0.0f;
        FLOAT torsoLean   = 0.0f;
        FLOAT flinchPitch = 0.0f;
        FLOAT flinchYaw   = 0.0f;
        FLOAT flinchBackZ = 0.0f;
        FLOAT breathY     = 0.0f;
        FLOAT armSwing    = 0.0f;
        FLOAT aimUp       = -0.65f;
        FLOAT gunKickZ    = 0.0f;
        FLOAT fall        = 0.0f;

        if (alive)
        {
            FLOAT strideAmp = ClampF(e.moveSpeedSmooth / 2.2f, 0.0f, 1.25f);
            FLOAT stepBobY  = fabsf(sinf(e.walkPhase)) * 0.055f * strideAmp;
            breathY         = sinf(e.idleBreathPhase * 2.0f) * 0.012f;

            FLOAT flinch = ComputeFlinch(e.hitFlinchTimer);
            flinchPitch  = (e.hitFlinchHead ? -0.42f : -0.28f) * flinch;
            flinchYaw    = 0.18f * e.hitFlinchDir * flinch;
            flinchBackZ  = -0.07f * flinch;

            FLOAT strafeTilt = (e.state == AI_COMBAT || e.state == AI_WOUNDED)
                ? (e.strafeDir * 0.08f + sinf(e.walkPhase) * 0.04f * strideAmp)
                : (sinf(e.walkPhase) * 0.025f * strideAmp);
            torsoLean = (e.state == AI_WOUNDED)
                ? (0.24f + sinf(e.walkPhase) * 0.05f * strideAmp)
                : ((e.state == AI_COMBAT) ? 0.06f : (0.04f * strideAmp));
            root      = XMMatrixRotationZ(strafeTilt) * XMMatrixRotationY(e.yaw) * XMMatrixTranslation(e.pos.x, stepBobY, e.pos.z);
            legSwing  = sinf(e.walkPhase) * ((e.state == AI_WOUNDED) ? 0.32f : 0.45f) * strideAmp;

            if (e.state == AI_COMBAT || e.state == AI_WOUNDED)
            {
                aimUp    = (e.state == AI_WOUNDED ? -0.78f : -0.90f) + sinf(e.walkPhase * 2.0f) * 0.03f * strideAmp;
                gunKickZ = (e.muzzleFlashTimer > 0.0f) ? -0.06f : 0.0f;
            }
            else
            {
                aimUp    = -0.65f;
                armSwing = cosf(e.walkPhase) * 0.16f * strideAmp;
            }
        }
        else
        {
            fall             = ComputeDeathFall(e.deathTimer);
            FLOAT deathPitch = e.deathFallSign * (XM_PIDIV2 - 0.04f) * fall;
            FLOAT deathRoll  = e.deathRollDir * 0.24f * fall;
            root     = XMMatrixRotationZ(deathRoll) * XMMatrixRotationX(deathPitch) * XMMatrixRotationY(e.yaw) * XMMatrixTranslation(e.pos.x, 0.17f * fall, e.pos.z);
            legSwing = 0.12f * fall;
            aimUp    = LerpF(-0.65f, -0.18f, fall);
        }

        const XMFLOAT4 jeans     = ApplyHitTint(XMFLOAT4(0.18f, 0.21f, 0.28f, 0.6f), e.hitFlashTimer);
        const XMFLOAT4 coat      = ApplyHitTint(XMFLOAT4(0.18f, 0.18f, 0.20f, 0.6f), e.hitFlashTimer);
        const XMFLOAT4 vest      = ApplyHitTint(XMFLOAT4(0.42f, 0.44f, 0.32f, 0.5f), e.hitFlashTimer); // Olive-khaki vest stands out in fog
        const XMFLOAT4 pack      = ApplyHitTint(XMFLOAT4(0.26f, 0.24f, 0.19f, 0.5f), e.hitFlashTimer);
        const XMFLOAT4 hood      = ApplyHitTint(XMFLOAT4(0.30f, 0.29f, 0.27f, 0.5f), e.hitFlashTimer);
        const XMFLOAT4 faceSkin  = ApplyHitTint(XMFLOAT4(0.84f, 0.66f, 0.52f, 0.1f), e.hitFlashTimer);
        const XMFLOAT4 gunMetal  = XMFLOAT4(0.15f, 0.16f, 0.17f, 0.3f);
        const XMFLOAT4 gunWood   = XMFLOAT4(0.50f, 0.32f, 0.17f, 0.5f);

        // Two animated legs (0.0 -> 0.78m)
        XMMATRIX legL = XMMatrixTranslation(0, -0.39f, 0) * XMMatrixRotationX( legSwing) * XMMatrixTranslation(-0.12f, 0.78f, 0) * root;
        XMMATRIX legR = XMMatrixTranslation(0, -0.39f, 0) * XMMatrixRotationX(-legSwing) * XMMatrixTranslation( 0.12f, 0.78f, 0) * root;
        drawCube(XMMatrixScaling(0.18f, 0.78f, 0.20f) * legL, jeans, false);
        drawCube(XMMatrixScaling(0.18f, 0.78f, 0.20f) * legR, jeans, false);

        // Trenchcoat + high-contrast tactical vest + backpack
        XMMATRIX upper = XMMatrixRotationX(torsoLean + flinchPitch) * XMMatrixRotationY(flinchYaw) * XMMatrixTranslation(0.0f, 1.12f + breathY, flinchBackZ) * root;
        drawCube(XMMatrixScaling(0.46f, 0.68f, 0.26f) * upper, coat, false);
        drawCube(XMMatrixScaling(0.48f, 0.42f, 0.30f) * XMMatrixTranslation(0, 0.06f, 0.01f) * upper, vest, false);
        drawCube(XMMatrixScaling(0.58f, 0.16f, 0.30f) * XMMatrixTranslation(0, 0.25f, 0.00f) * upper, coat, false);
        drawCube(XMMatrixScaling(0.32f, 0.40f, 0.14f) * XMMatrixTranslation(0, 0.08f, -0.18f) * upper, pack, false);

        // Arms + Bandit AK rifle
        drawCube(XMMatrixScaling(0.14f, 0.48f, 0.15f) * XMMatrixRotationX(aimUp + armSwing) * XMMatrixTranslation(-0.28f, 0.12f, 0.15f) * upper, coat, false);
        drawCube(XMMatrixScaling(0.14f, 0.48f, 0.15f) * XMMatrixRotationX(aimUp - armSwing) * XMMatrixTranslation( 0.28f, 0.12f, 0.15f) * upper, coat, false);
        drawCube(XMMatrixScaling(0.08f, 0.10f, 0.74f) * XMMatrixTranslation(0.10f, 0.08f, 0.42f + gunKickZ) * upper, gunMetal, false);
        drawCube(XMMatrixScaling(0.07f, 0.08f, 0.26f) * XMMatrixTranslation(0.10f, 0.07f, 0.50f + gunKickZ) * upper, gunWood, false);

        // Hooded head + high-contrast face plate & headband
        drawCube(XMMatrixScaling(0.28f, 0.30f, 0.28f) * XMMatrixTranslation(0, 0.48f, 0) * upper, hood, false);
        drawCube(XMMatrixScaling(0.20f, 0.20f, 0.06f) * XMMatrixTranslation(0, 0.47f, 0.13f) * upper, faceSkin, false);

        // Enemy Muzzle Flash
        if (alive && e.muzzleFlashTimer > 0.0f)
        {
            const XMFLOAT4 flashCol(1.0f, 0.80f, 0.26f, 0.0f);
            drawCube(XMMatrixScaling(0.18f, 0.18f, 0.22f) * XMMatrixTranslation(0.10f, 0.09f, 0.86f + gunKickZ) * upper, flashCol, true);
        }

        // Compact floating health bar if injured
        if (alive && e.hp < e.maxHp)
        {
            FLOAT frac = ClampF(e.hp / e.maxHp, 0.05f, 1.0f);
            drawCube(XMMatrixScaling(0.62f * frac, 0.06f, 0.06f) * XMMatrixTranslation(0, 2.02f, 0) * root, XMFLOAT4(0.95f, 0.18f, 0.14f, 0.0f), true);
        }
    }

    static void RenderDog(const EnemyEntity& e, DrawCubeCallback drawCube)
    {
        bool alive = (e.state != AI_DEAD);
        XMMATRIX root;
        FLOAT fl = 0.0f, fr = 0.0f, bl = 0.0f, br = 0.0f;
        FLOAT lungeY  = 0.0f;
        FLOAT tailYaw = 0.0f;
        if (alive)
        {
            FLOAT runAmp      = ClampF(e.moveSpeedSmooth / 2.6f, 0.0f, 1.30f);
            FLOAT flinch      = ComputeFlinch(e.hitFlinchTimer);
            FLOAT bounce      = fabsf(sinf(e.walkPhase)) * 0.08f * runAmp + sinf(e.idleBreathPhase * 3.4f) * 0.010f;
            FLOAT bodyPitch   = cosf(e.walkPhase) * 0.14f * runAmp - 0.26f * flinch;
            FLOAT flinchBackZ = -0.07f * flinch;

            root    = XMMatrixTranslation(0.0f, 0.0f, flinchBackZ) * XMMatrixRotationX(bodyPitch) * XMMatrixRotationY(e.yaw) * XMMatrixTranslation(e.pos.x, bounce, e.pos.z);
            lungeY  = ((e.state == AI_COMBAT) ? sinf(e.walkPhase * 2.0f) * 0.09f : sinf(e.idleBreathPhase * 3.0f) * 0.025f) - 0.20f * flinch;
            fl      =  sinf(e.walkPhase) * 0.58f * runAmp;
            fr      =  sinf(e.walkPhase + 0.45f) * 0.58f * runAmp;
            bl      = -sinf(e.walkPhase - 0.30f) * 0.58f * runAmp;
            br      = -sinf(e.walkPhase + 0.15f) * 0.58f * runAmp;
            tailYaw = sinf(e.walkPhase + e.idleBreathPhase * 3.0f) * 0.28f;
        }
        else
        {
            FLOAT fall = ComputeDeathFall(e.deathTimer);
            root = XMMatrixRotationZ(e.deathRollDir * XM_PIDIV2 * fall) * XMMatrixRotationX(0.12f * fall) * XMMatrixRotationY(e.yaw) * XMMatrixTranslation(e.pos.x, 0.16f * fall, e.pos.z);
            fl   =  0.20f * fall;
            fr   = -0.14f * fall;
            bl   = -0.20f * fall;
            br   =  0.14f * fall;
        }

        const XMFLOAT4 furMain  = ApplyHitTint(XMFLOAT4(0.68f, 0.52f, 0.32f, 0.7f), e.hitFlashTimer);
        const XMFLOAT4 furDark  = ApplyHitTint(XMFLOAT4(0.40f, 0.28f, 0.17f, 0.6f), e.hitFlashTimer);
        const XMFLOAT4 spineCol = ApplyHitTint(XMFLOAT4(0.22f, 0.15f, 0.10f, 0.5f), e.hitFlashTimer);
        const XMFLOAT4 snoutCol = ApplyHitTint(XMFLOAT4(0.20f, 0.14f, 0.10f, 0.4f), e.hitFlashTimer);

        // Torso + dark dorsal spine stripe
        drawCube(XMMatrixScaling(0.36f, 0.30f, 0.80f) * XMMatrixTranslation(0, 0.43f, 0) * root, furMain, false);
        drawCube(XMMatrixScaling(0.14f, 0.06f, 0.72f) * XMMatrixTranslation(0, 0.59f, 0) * root, spineCol, false);

        // Head, snout & pointed ears
        XMMATRIX headMat = XMMatrixRotationX(lungeY) * XMMatrixTranslation(0, 0.58f, 0.45f) * root;
        drawCube(XMMatrixScaling(0.25f, 0.24f, 0.28f) * headMat, furMain, false);
        drawCube(XMMatrixScaling(0.14f, 0.12f, 0.22f) * XMMatrixTranslation(0, -0.04f, 0.19f) * headMat, snoutCol, false);
        drawCube(XMMatrixScaling(0.06f, 0.12f, 0.06f) * XMMatrixTranslation(-0.08f, 0.16f, -0.04f) * headMat, furDark, false);
        drawCube(XMMatrixScaling(0.06f, 0.12f, 0.06f) * XMMatrixTranslation( 0.08f, 0.16f, -0.04f) * headMat, furDark, false);

        // 4 animated legs (phase-offset paws)
        drawCube(XMMatrixScaling(0.10f, 0.34f, 0.10f) * XMMatrixTranslation(0, -0.17f, 0) * XMMatrixRotationX(fl) * XMMatrixTranslation(-0.14f, 0.34f,  0.27f) * root, furDark, false);
        drawCube(XMMatrixScaling(0.10f, 0.34f, 0.10f) * XMMatrixTranslation(0, -0.17f, 0) * XMMatrixRotationX(fr) * XMMatrixTranslation( 0.14f, 0.34f,  0.27f) * root, furDark, false);
        drawCube(XMMatrixScaling(0.10f, 0.34f, 0.10f) * XMMatrixTranslation(0, -0.17f, 0) * XMMatrixRotationX(bl) * XMMatrixTranslation(-0.14f, 0.34f, -0.27f) * root, furDark, false);
        drawCube(XMMatrixScaling(0.10f, 0.34f, 0.10f) * XMMatrixTranslation(0, -0.17f, 0) * XMMatrixRotationX(br) * XMMatrixTranslation( 0.14f, 0.34f, -0.27f) * root, furDark, false);

        drawCube(XMMatrixScaling(0.08f, 0.08f, 0.36f) * XMMatrixRotationX(0.45f) * XMMatrixRotationY(tailYaw) * XMMatrixTranslation(0, 0.50f, -0.50f) * root, furDark, false);

        if (alive && e.hp < e.maxHp)
        {
            FLOAT frac = ClampF(e.hp / e.maxHp, 0.05f, 1.0f);
            drawCube(XMMatrixScaling(0.48f * frac, 0.05f, 0.05f) * XMMatrixTranslation(0, 0.96f, 0) * root, XMFLOAT4(0.95f, 0.18f, 0.14f, 0.0f), true);
        }
    }

    void Render(DrawCubeCallback drawCube)
    {
        if (drawCube == NULL) return;
        for (int i = 0; i < g_EnemyCount; ++i)
        {
            const EnemyEntity& e = g_Enemies[i];
            if (!e.active) continue;

            if (e.type == ENEMY_BANDIT)
            {
                RenderBandit(e, drawCube);
            }
            else
            {
                RenderDog(e, drawCube);
            }
        }
    }

    int GetAliveCount()
    {
        int alive = 0;
        for (int i = 0; i < g_EnemyCount; ++i)
        {
            if (g_Enemies[i].active && g_Enemies[i].state != AI_DEAD) alive++;
        }
        return alive;
    }

    int GetTotalCount()
    {
        return g_EnemyCount;
    }

    bool IsEnemyAlive(int index)
    {
        if (index < 0 || index >= g_EnemyCount) return false;
        return g_Enemies[index].active && g_Enemies[index].state != AI_DEAD;
    }

    bool GetEnemyInfo(int index, XMFLOAT3& outPos, bool& outIsBandit)
    {
        if (index < 0 || index >= g_EnemyCount) return false;
        const EnemyEntity& e = g_Enemies[index];
        if (!e.active || e.state == AI_DEAD) return false;
        outPos      = e.pos;
        outIsBandit = (e.type == ENEMY_BANDIT);
        return true;
    }

    int GetAliveBanditCountNearHome(FLOAT cx, FLOAT cz, FLOAT radius)
    {
        int count = 0;
        FLOAT rSq = radius * radius;
        for (int i = 0; i < g_EnemyCount; ++i)
        {
            const EnemyEntity& e = g_Enemies[i];
            if (!e.active || e.state == AI_DEAD) continue;
            if (e.type != ENEMY_BANDIT) continue;
            FLOAT dx = e.homePos.x - cx;
            FLOAT dz = e.homePos.z - cz;
            if ((dx * dx + dz * dz) <= rSq)
            {
                count++;
            }
        }
        return count;
    }

    bool FindNearestAliveEnemy(const XMFLOAT3& fromPos, FLOAT maxRange, int& outIdx, XMFLOAT3& outPos)
    {
        outIdx = -1;
        FLOAT bestDistSq = maxRange * maxRange;
        for (int i = 0; i < g_EnemyCount; ++i)
        {
            const EnemyEntity& e = g_Enemies[i];
            if (!e.active || e.state == AI_DEAD) continue;
            FLOAT dx = e.pos.x - fromPos.x;
            FLOAT dz = e.pos.z - fromPos.z;
            FLOAT dSq = dx * dx + dz * dz;
            if (dSq < bestDistSq)
            {
                bestDistSq = dSq;
                outIdx     = i;
                outPos     = XMFLOAT3(e.pos.x, (e.type == ENEMY_BANDIT) ? 1.25f : 0.45f, e.pos.z);
            }
        }
        return (outIdx >= 0);
    }

    bool DamageEnemyFromFriendly(int idx, FLOAT dmg, const XMFLOAT3& attackerPos)
    {
        if (idx < 0 || idx >= g_EnemyCount) return false;
        EnemyEntity& hit = g_Enemies[idx];
        if (!hit.active || hit.state == AI_DEAD) return false;

        hit.hp            -= dmg;
        hit.hitFlashTimer  = 0.12f;
        hit.hitFlinchTimer = 0.14f;
        hit.hitFlinchDir   = (NextSpreadSigned() >= 0.0f) ? 1.0f : -1.0f;
        hit.hitFlinchHead  = false;

        XMFLOAT3 impactPos(hit.pos.x, (hit.type == ENEMY_BANDIT) ? 1.20f : 0.45f, hit.pos.z);
        Particles360::SpawnImpact(impactPos, MAT_FLESH);

        if (hit.hp <= 0.0f)
        {
            hit.hp               = 0.0f;
            hit.state            = AI_DEAD;
            hit.muzzleFlashTimer = 0.0f;
            hit.burstRemaining   = 0;
            hit.deathTimer       = 0.0f;
            hit.deathRollDir     = ((idx % 2) == 0) ? 1.0f : -1.0f;
            hit.deathFallSign    = 1.0f;
            Log360::Write("[ALIFE] Enemy #%d killed by Rookie Village stalker", idx);
        }
        else
        {
            hit.lastKnownPos   = attackerPos;
            hit.lostSightTimer = 0.0f;
            hit.searchTimer    = 5.5f;
            if (hit.type == ENEMY_BANDIT && hit.hp < hit.maxHp * 0.35f)
            {
                hit.state = AI_WOUNDED;
            }
            else if (hit.state == AI_IDLE || hit.state == AI_PATROL)
            {
                hit.state          = AI_ALERT;
                hit.stateTimer     = 0.5f;
                hit.actionTimer    = 0.5f;
            }
        }
        return true;
    }
}
