#pragma once
#include <xtl.h>
#include <xboxmath.h>
#include "Engine/LevelTypes.h"
#include "Engine/Hud360.h"

namespace PlayerWeapon360
{
    void Reset(const LevelData& lvl, const GameConfig& cfg);
    void Update(FLOAT dt, FLOAT nowSec, const LevelData& lvl, const GameConfig& cfg, bool& outFiredThisFrame);
    void ApplyEnemyDamage(FLOAT dmg);
    void ApplyExternalPush(FLOAT dx, FLOAT dz, const GameConfig& cfg);
    void ApplyExternalImpulse(FLOAT vx, FLOAT vy, FLOAT vz);
    void AddCameraShake(FLOAT intensity);
    void RenderViewmodel(const XMMATRIX& camWorld, const XMMATRIX& vmProj, FLOAT nowSec);

    const XMFLOAT3& GetPos();

    // Sector / portal support (CordonSectors360): hard relocation with zeroed velocity
    void  Teleport(FLOAT x, FLOAT y, FLOAT z, FLOAT yaw);
    // Writable access for post-Update fixes (interior floor clamp); x/z drive the next move
    XMFLOAT3& GetMutablePos();
    FLOAT GetFinalPitch();
    FLOAT GetFinalYaw();
    FLOAT GetFovDeg();
    // Procedural camera feel: head bob / landing dip (metres) + strafe roll (radians)
    void  GetCameraOffsets(FLOAT& outY, FLOAT& outLateral, FLOAT& outPitch, FLOAT& outRoll);
    bool  IsDead();
    bool  IsFlashlightOn();
    bool  IsMuzzleFlashActive(FLOAT nowSec);
    bool  AddMedkit();
    bool  CanAddMedkit();
    int   GetMedkitCount();
    void  SetArtifactMedusa(bool owned);
    void  SetArtifactVyvert(bool owned);
    bool  HasArtifactMedusa();
    bool  HasArtifactVyvert();
    int   GetRubles();
    void  AddRubles(int amount);
    bool  SpendRubles(int amount);
    void  AddAkAmmo(int count);
    void  AddBmAmmo(int count);
    int   GetActiveWeaponId();

    // Save / load: one flat snapshot of the actor's persistent stats
    struct SaveStats
    {
        FLOAT health, stamina;
        int   weapon;                       // 0 = AK-74, 1 = BM-16
        int   akAmmoInMag, akAmmoReserve;
        int   bmAmmoInMag, bmAmmoReserve;
        int   medkits, rubles;
        bool  flashlight, medusa, vyvert;
    };
    void  GetSaveStats(SaveStats& out);
    void  SetSaveStats(const SaveStats& in);
    void  SetPitch(FLOAT pitch);           // look restore right after Teleport()
    void  SetDead(bool dead);              // save load: revive the actor without a level reset

    // Weapon feel gate, 0..1: scales camera / viewmodel bobbing, sway and recoil.
    // 0 during the intro, a dialogue, full binocular zoom and the pause menu.
    void  SetFeelScale(FLOAT scale);
    void  FillHud(Hud360::HudState& hs);
}
