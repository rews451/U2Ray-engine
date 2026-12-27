// ============================================================================
// Combat360.cpp — Zero-Alloc Shooting, Enemy Return Fire, Player HP & Pickups
// ============================================================================

#include <xtl.h>
#include <math.h>
#include "Engine/Combat360.h"
#include "Engine/Entity360.h"
#include "Engine/Physics360.h"
#include "Engine/Viewmodel360.h"
#include "Engine/QuestFlow360.h"
#include "Engine/CordonReal360.h"
#include "Engine/Audio360.h"
#include "Engine/Log360.h"

namespace Combat360
{
    static const int   MAG_SIZE         = 30;
    static const int   SHOT_DAMAGE      = 25;
    static const int   ENEMY_DAMAGE     = 12;
    static const int   PLAYER_MAX_HP    = 100;
    static const int   MEDKIT_HEAL      = 40;
    static const int   AMMO_PICKUP_AMT  = 30;
    static const FLOAT ALERT_RADIUS     = 22.0f;
    static const FLOAT FIRE_RADIUS      = 28.0f;
    static const FLOAT PICKUP_RADIUS    = 1.8f;
    static const FLOAT RELOAD_DURATION  = 1.8f;
    static const FLOAT DAMAGE_FLASH_SEC = 0.35f;

    static Target g_Targets[MAX_TARGETS];
    static int    g_TargetCount      = 0;

    static Pickup g_Pickups[MAX_PICKUPS];
    static int    g_PickupCount      = 0;

    static int    g_PlayerHp         = PLAYER_MAX_HP;
    static bool   g_PlayerDead       = false;
    static FLOAT  g_DamageFlashTimer = 0.0f;

    static int    g_AmmoInMag        = MAG_SIZE;
    static int    g_AmmoReserve      = 120;
    static FLOAT  g_ReloadTimer      = 0.0f;
    static FLOAT  g_HitmarkerTimer   = 0.0f;
    static bool   g_LastHitKill      = false;
    static FLOAT  g_PitchKick        = 0.0f;

    static bool          g_Grounded  = false;
    static unsigned int  g_RngState  = 0x2F6E2B1u;

    static FLOAT NextRand01()
    {
        g_RngState = g_RngState * 1664525u + 1013904223u;
        return (FLOAT)((g_RngState >> 8) & 0x00FFFFFFu) / (FLOAT)0x01000000u;
    }

    static FLOAT NextFireInterval()
    {
        return 1.6f + NextRand01() * 0.6f; // 1.6 .. 2.2 s
    }

    static void SpawnTestTarget(const char* name, FLOAT x, FLOAT y, FLOAT z, int hp)
    {
        if (g_TargetCount >= MAX_TARGETS) return;
        const int idx = g_TargetCount++;
        Target& t = g_Targets[idx];
        t.id          = idx;
        t.state       = AI_IDLE;
        t.hp          = hp;
        t.maxHp       = hp;
        t.pos         = XMFLOAT3(x, y, z);
        t.halfExtents = XMFLOAT3(0.45f, 0.90f, 0.45f);
        t.fireTimer   = NextFireInterval();
        t.entityId    = Entity360::CreateEntity(
            name,
            t.pos,
            XMFLOAT3(0.0f, 0.0f, 0.0f),
            XMFLOAT3(t.halfExtents.x * 2.0f, t.halfExtents.y * 2.0f, t.halfExtents.z * 2.0f),
            -1,
            -1,
            Entity360::COLLIDER_AABB);
    }

    static void SpawnPickup(PickupType type, FLOAT x, FLOAT y, FLOAT z)
    {
        if (g_PickupCount >= MAX_PICKUPS) return;
        const int idx = g_PickupCount++;
        Pickup& pk = g_Pickups[idx];
        pk.id     = idx;
        pk.type   = type;
        pk.active = true;
        pk.pos    = XMFLOAT3(x, y, z);
    }

    static int FindTargetByEntityId(int entId)
    {
        if (entId < 0) return -1;
        for (int i = 0; i < g_TargetCount; ++i)
        {
            if (g_Targets[i].entityId == entId) return i;
        }
        return -1;
    }

    static void GroundEntitiesIfReady()
    {
        if (g_Grounded || !CordonReal360::IsActive()) return;
        g_Grounded = true;

        for (int i = 0; i < g_TargetCount; ++i)
        {
            Target& t = g_Targets[i];
            FLOAT gy = CordonReal360::GetTerrainHeight(t.pos.x, t.pos.z);
            t.pos.y = gy + t.halfExtents.y;
            Entity360::EntityRecord* e = Entity360::GetMutableByIndex(t.entityId);
            if (e) e->transform.position = t.pos;
        }

        for (int i = 0; i < g_PickupCount; ++i)
        {
            Pickup& pk = g_Pickups[i];
            FLOAT gy = CordonReal360::GetTerrainHeight(pk.pos.x, pk.pos.z);
            pk.pos.y = gy + 0.22f;
        }
        Entity360::UpdateWorldMatrices();
    }

    void Init()
    {
        g_TargetCount      = 0;
        g_PickupCount      = 0;
        g_PlayerHp         = PLAYER_MAX_HP;
        g_PlayerDead       = false;
        g_DamageFlashTimer = 0.0f;
        g_AmmoInMag        = MAG_SIZE;
        g_AmmoReserve      = 120;
        g_ReloadTimer      = 0.0f;
        g_HitmarkerTimer   = 0.0f;
        g_LastHitKill      = false;
        g_PitchKick        = 0.0f;
        g_Grounded         = false;

        // Spawn 2 test targets outside the bunker toward Rookie Village / road
        SpawnTestTarget("test_target_0", -225.0f, -20.5f, -138.0f, 100);
        SpawnTestTarget("test_target_1", -218.0f, -20.2f, -144.0f, 100);

        // Spawn 2 pickups between the bunker exit and the road targets
        SpawnPickup(PICKUP_MEDKIT, -233.5f, -20.5f, -135.5f);
        SpawnPickup(PICKUP_AMMO,   -230.0f, -20.5f, -137.0f);

        Log360::Write("[COMBAT] Spawned %d test targets, %d pickups", g_TargetCount, g_PickupCount);
    }

    void Respawn()
    {
        g_PlayerHp         = PLAYER_MAX_HP;
        g_PlayerDead       = false;
        g_DamageFlashTimer = 0.0f;
        g_AmmoInMag        = MAG_SIZE;
        g_AmmoReserve      = 120;
        g_ReloadTimer      = 0.0f;
        g_HitmarkerTimer   = 0.0f;
        g_LastHitKill      = false;
        g_PitchKick        = 0.0f;

        for (int i = 0; i < g_TargetCount; ++i)
        {
            Target& t = g_Targets[i];
            t.state     = AI_IDLE;
            t.hp        = t.maxHp;
            t.fireTimer = NextFireInterval();
            Entity360::EntityRecord* e = Entity360::GetMutableByIndex(t.entityId);
            if (e) e->active = true;
        }
        for (int i = 0; i < g_PickupCount; ++i)
        {
            g_Pickups[i].active = true;
        }
        QuestFlow360::Reset();
        Log360::Write("[COMBAT] Player respawned (hp=%d)", g_PlayerHp);
    }

    void StartReload()
    {
        if (g_PlayerDead || g_ReloadTimer > 0.0f) return;
        if (g_AmmoInMag >= MAG_SIZE || g_AmmoReserve <= 0) return;
        g_ReloadTimer = RELOAD_DURATION;
        Viewmodel360::TriggerReload(RELOAD_DURATION);
        Audio360::Play(Audio360::SFX_RELOAD);
    }

    static bool HasEnemyLineOfSight(const Target& t, const XMFLOAT3& playerPos)
    {
        FLOAT ox = t.pos.x;
        FLOAT oy = t.pos.y + 0.35f;
        FLOAT oz = t.pos.z;
        FLOAT dx = playerPos.x - ox;
        FLOAT dy = playerPos.y - oy;
        FLOAT dz = playerPos.z - oz;
        FLOAT dist = sqrtf(dx * dx + dy * dy + dz * dz);
        if (dist < 0.5f) return true;

        Physics360::Ray360 ray;
        ray.origin = XMFLOAT3(ox + (dx / dist) * 0.7f, oy, oz + (dz / dist) * 0.7f);
        ray.dir    = XMFLOAT3(dx / dist, dy / dist, dz / dist);
        Physics360::RayHit360 hit;
        if (Physics360::RaycastScene(ray, dist - 1.0f, hit))
        {
            if (hit.hitEntityId != t.entityId) return false;
        }
        return true;
    }

    void Update(FLOAT dt, const XMFLOAT3& playerPos)
    {
        GroundEntitiesIfReady();

        if (g_HitmarkerTimer > 0.0f)
        {
            g_HitmarkerTimer -= dt;
            if (g_HitmarkerTimer < 0.0f) g_HitmarkerTimer = 0.0f;
        }

        if (g_DamageFlashTimer > 0.0f)
        {
            g_DamageFlashTimer -= dt;
            if (g_DamageFlashTimer < 0.0f) g_DamageFlashTimer = 0.0f;
        }

        FLOAT kickDecay = dt * 10.0f;
        if (kickDecay > 1.0f) kickDecay = 1.0f;
        g_PitchKick *= (1.0f - kickDecay);

        if (g_PlayerDead) return;

        if (g_ReloadTimer > 0.0f)
        {
            g_ReloadTimer -= dt;
            if (g_ReloadTimer <= 0.0f)
            {
                g_ReloadTimer = 0.0f;
                int need = MAG_SIZE - g_AmmoInMag;
                int take = (g_AmmoReserve < need) ? g_AmmoReserve : need;
                g_AmmoInMag   += take;
                g_AmmoReserve -= take;
            }
        }

        // Auto-collect pickups within 1.8m horizontally
        const FLOAT pickSq = PICKUP_RADIUS * PICKUP_RADIUS;
        for (int i = 0; i < g_PickupCount; ++i)
        {
            Pickup& pk = g_Pickups[i];
            if (!pk.active) continue;
            FLOAT dx = playerPos.x - pk.pos.x;
            FLOAT dz = playerPos.z - pk.pos.z;
            if (dx * dx + dz * dz <= pickSq)
            {
                pk.active = false;
                if (pk.type == PICKUP_MEDKIT)
                {
                    g_PlayerHp += MEDKIT_HEAL;
                    if (g_PlayerHp > PLAYER_MAX_HP) g_PlayerHp = PLAYER_MAX_HP;
                    Audio360::Play(Audio360::SFX_PICKUP);
                    Log360::Write("[PICKUP] Collected type=medkit");
                }
                else
                {
                    AddAmmoReserve(AMMO_PICKUP_AMT);
                    Audio360::Play(Audio360::SFX_PICKUP);
                    Log360::Write("[PICKUP] Collected type=ammo");
                }
            }
        }

        // Enemy AI state & return fire
        const FLOAT alertSq = ALERT_RADIUS * ALERT_RADIUS;
        const FLOAT fireSq  = FIRE_RADIUS  * FIRE_RADIUS;
        for (int i = 0; i < g_TargetCount; ++i)
        {
            Target& t = g_Targets[i];
            if (t.state == AI_DEAD) continue;

            FLOAT dx = playerPos.x - t.pos.x;
            FLOAT dz = playerPos.z - t.pos.z;
            FLOAT distSq = dx * dx + dz * dz;

            if (t.state == AI_IDLE && distSq <= alertSq)
            {
                t.state     = AI_ALERT;
                t.fireTimer = NextFireInterval();
            }

            if (t.state == AI_ALERT && distSq <= fireSq)
            {
                t.fireTimer -= dt;
                if (t.fireTimer <= 0.0f)
                {
                    t.fireTimer = NextFireInterval();
                    if (HasEnemyLineOfSight(t, playerPos))
                    {
                        // Distance-weighted hit chance (closer -> higher chance)
                        FLOAT dist = sqrtf(distSq);
                        FLOAT hitProb = 0.72f - (dist / FIRE_RADIUS) * 0.35f;
                        if (NextRand01() < hitProb)
                        {
                            g_PlayerHp -= ENEMY_DAMAGE;
                            if (g_PlayerHp < 0) g_PlayerHp = 0;
                            g_DamageFlashTimer = DAMAGE_FLASH_SEC;
                            Audio360::Play(Audio360::SFX_HIT);
                            Log360::Write("[COMBAT] Player hit! hp=%d", g_PlayerHp);
                            if (g_PlayerHp <= 0)
                            {
                                g_PlayerDead = true;
                                Log360::Write("[COMBAT] Player died!");
                                break;
                            }
                        }
                    }
                }
            }
        }
    }

    void Render(DrawCubeCallback drawCube, FLOAT nowSec)
    {
        if (!drawCube) return;

        // Render alive targets as readable procedural mannequin silhouettes
        for (int i = 0; i < g_TargetCount; ++i)
        {
            const Target& t = g_Targets[i];
            if (t.state == AI_DEAD) continue;

            const bool alert = (t.state == AI_ALERT);
            const FLOAT hpFrac = (t.maxHp > 0) ? ((FLOAT)t.hp / (FLOAT)t.maxHp) : 0.0f;
            XMFLOAT4 bodyCol = alert
                ? XMFLOAT4(0.72f, 0.20f + 0.12f * hpFrac, 0.16f, 1.0f)
                : XMFLOAT4(0.32f, 0.36f, 0.28f + 0.10f * hpFrac, 1.0f);
            XMFLOAT4 headCol = alert
                ? XMFLOAT4(0.92f, 0.62f, 0.44f, 1.0f)
                : XMFLOAT4(0.78f, 0.68f, 0.56f, 1.0f);

            // Torso
            XMMATRIX torso = XMMatrixScaling(0.68f, 1.25f, 0.38f) *
                             XMMatrixTranslation(t.pos.x, t.pos.y - 0.18f, t.pos.z);
            drawCube(torso, bodyCol, false);

            // Head
            XMMATRIX head = XMMatrixScaling(0.36f, 0.38f, 0.36f) *
                            XMMatrixTranslation(t.pos.x, t.pos.y + 0.68f, t.pos.z);
            drawCube(head, headCol, false);
        }

        // Render active pickups (white/red medkit, dark-green/yellow ammo crate)
        const FLOAT bob = sinf(nowSec * 3.0f) * 0.05f;
        for (int i = 0; i < g_PickupCount; ++i)
        {
            const Pickup& pk = g_Pickups[i];
            if (!pk.active) continue;

            const FLOAT py = pk.pos.y + bob;
            if (pk.type == PICKUP_MEDKIT)
            {
                drawCube(
                    XMMatrixScaling(0.46f, 0.22f, 0.36f) * XMMatrixTranslation(pk.pos.x, py, pk.pos.z),
                    XMFLOAT4(0.92f, 0.92f, 0.90f, 1.0f), false);
                drawCube(
                    XMMatrixScaling(0.22f, 0.24f, 0.08f) * XMMatrixTranslation(pk.pos.x, py, pk.pos.z),
                    XMFLOAT4(0.88f, 0.14f, 0.14f, 1.0f), true);
            }
            else
            {
                drawCube(
                    XMMatrixScaling(0.44f, 0.24f, 0.30f) * XMMatrixTranslation(pk.pos.x, py, pk.pos.z),
                    XMFLOAT4(0.18f, 0.30f, 0.16f, 1.0f), false);
                drawCube(
                    XMMatrixScaling(0.46f, 0.05f, 0.32f) * XMMatrixTranslation(pk.pos.x, py + 0.08f, pk.pos.z),
                    XMFLOAT4(0.92f, 0.78f, 0.22f, 1.0f), true);
            }
        }
    }

    void FireShot(const XMFLOAT3& camPos, const XMFLOAT3& camDir)
    {
        if (g_PlayerDead || g_ReloadTimer > 0.0f || Viewmodel360::IsReloading()) return;
        if (g_AmmoInMag <= 0)
        {
            StartReload();
            return;
        }

        g_AmmoInMag--;
        g_PitchKick += 0.018f;
        if (g_PitchKick > 0.06f) g_PitchKick = 0.06f;
        Viewmodel360::TriggerRecoil(1.0f);
        Audio360::Play(Audio360::SFX_SHOT);

        Physics360::Ray360 ray;
        ray.origin = camPos;
        ray.dir    = camDir;

        Physics360::RayHit360 hit;
        if (Physics360::RaycastScene(ray, 120.0f, hit))
        {
            int ti = FindTargetByEntityId(hit.hitEntityId);
            if (ti >= 0 && g_Targets[ti].state != AI_DEAD)
            {
                Target& t = g_Targets[ti];
                t.hp -= SHOT_DAMAGE;
                if (t.hp < 0) t.hp = 0;
                g_HitmarkerTimer = 0.15f;
                g_LastHitKill    = (t.hp <= 0);
                if (t.hp <= 0)
                {
                    t.state = AI_DEAD;
                    Entity360::EntityRecord* e = Entity360::GetMutableByIndex(t.entityId);
                    if (e) e->active = false;
                    QuestFlow360::OnTargetKilled(t.id);
                }
                else
                {
                    t.state = AI_ALERT;
                }
                Log360::Write("[COMBAT] Hit target id=%d, dmg=%d, hp=%d", t.id, SHOT_DAMAGE, t.hp);
                Audio360::Play(Audio360::SFX_HIT);
            }
            else
            {
                Log360::Write("[FIRE] Hit static at (%.2f, %.2f, %.2f), dist=%.2f",
                    hit.hitPoint.x, hit.hitPoint.y, hit.hitPoint.z, hit.distance);
            }
        }
    }

    void AddAmmoReserve(int amount)
    {
        if (amount > 0) g_AmmoReserve += amount;
    }

    int   GetPlayerHp()          { return g_PlayerHp; }
    int   GetPlayerMaxHp()       { return PLAYER_MAX_HP; }
    bool  IsPlayerDead()         { return g_PlayerDead; }
    FLOAT GetDamageFlashTimer()  { return g_DamageFlashTimer; }

    int   GetAmmoInMag()         { return g_AmmoInMag; }
    int   GetAmmoReserve()       { return g_AmmoReserve; }
    bool  IsReloading()          { return (g_ReloadTimer > 0.0f); }
    FLOAT GetHitmarkerTimer()    { return g_HitmarkerTimer; }
    bool  WasLastHitKill()       { return g_LastHitKill; }
    FLOAT GetCameraPitchKick()   { return g_PitchKick; }

    int GetTargetCount()         { return g_TargetCount; }
    const Target* GetTarget(int index)
    {
        if (index < 0 || index >= g_TargetCount) return NULL;
        return &g_Targets[index];
    }

    int GetPickupCount()         { return g_PickupCount; }
    const Pickup* GetPickup(int index)
    {
        if (index < 0 || index >= g_PickupCount) return NULL;
        return &g_Pickups[index];
    }
}
