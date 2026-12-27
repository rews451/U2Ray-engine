#pragma once
#include <xtl.h>
#include <xboxmath.h>
#include "Engine/Physics360.h"

// ============================================================================
// Combat360.h — Zero-Alloc Combat Loop, Enemy Return Fire, Player HP & Pickups
// ============================================================================

namespace Combat360
{
    static const int MAX_TARGETS = 16;
    static const int MAX_PICKUPS = 8;

    enum AIState
    {
        AI_IDLE  = 0,
        AI_ALERT = 1,
        AI_DEAD  = 2
    };

    enum PickupType
    {
        PICKUP_MEDKIT = 0,
        PICKUP_AMMO   = 1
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
        FLOAT    fireTimer;
    };

    struct Pickup
    {
        int        id;
        PickupType type;
        bool       active;
        XMFLOAT3   pos;
    };

    void Init();
    void Respawn();
    void Update(FLOAT dt, const XMFLOAT3& playerPos);
    void Render(DrawCubeCallback drawCube, FLOAT nowSec);

    void FireShot(const XMFLOAT3& camPos, const XMFLOAT3& camDir);
    void StartReload();
    void AddAmmoReserve(int amount);

    int   GetPlayerHp();
    int   GetPlayerMaxHp();
    bool  IsPlayerDead();
    FLOAT GetDamageFlashTimer();

    int   GetAmmoInMag();
    int   GetAmmoReserve();
    bool  IsReloading();
    FLOAT GetHitmarkerTimer();
    bool  WasLastHitKill();
    FLOAT GetCameraPitchKick();

    int           GetTargetCount();
    const Target* GetTarget(int index);
    int           GetPickupCount();
    const Pickup* GetPickup(int index);
}
