// ============================================================================
// PlayerWeapon360.cpp — Player Movement, Camera, AK-74 Ballistics & Viewmodel
// - Preserves exact 1-to-1 ADS timing/hysteresis, recoil, sway, reload anim,
//   campfire burn, footsteps, raycasting, tracers, muzzle FX, and zero-alloc
// ============================================================================

#include <xtl.h>
#include <xboxmath.h>
#include <math.h>
#include "Game/PlayerWeapon360.h"
#include "Game/Enemies360.h"
#include "Game/PropsBolts360.h"
#include "Engine/Input360.h"
#include "Engine/Physics360.h"
#include "Engine/CordonReal360.h"
#include "Engine/Particles360.h"
#include "Engine/Audio360.h"
#include "Engine/Renderer360.h"
#include "Engine/Textures360.h"
#include "Engine/Log360.h"

namespace PlayerWeapon360
{
    static XMFLOAT3 g_PlayerPos(0.0f, 1.7f, -10.5f);
    static FLOAT    g_Yaw              = 0.0f;
    static FLOAT    g_Pitch            = 0.0f;
    static FLOAT    g_Health           = 100.0f;
    static FLOAT    g_MaxHealth        = 100.0f;
    static FLOAT    g_Stamina          = 100.0f;
    static FLOAT    g_MaxStamina       = 100.0f;
    static FLOAT    g_StaminaDelay     = 0.0f;

    enum WeaponId
    {
        WEAPON_AK74 = 0,
        WEAPON_BM16 = 1
    };

    static const FLOAT SWITCH_DURATION  = 0.30f;
    static const int   MAX_MEDKITS      = 5;
    static const FLOAT MEDKIT_HEAL_AMT  = 45.0f;
    static const FLOAT MEDKIT_COOLDOWN  = 1.20f;
    static const FLOAT BM16_RPM_DELAY   = 0.36f;
    static const FLOAT BM16_RELOAD_SEC  = 1.95f;
    static const int   BM16_PELLETS     = 6;
    static const FLOAT BM16_PELLET_DMG  = 22.0f;

    static WeaponId g_ActiveWeapon     = WEAPON_AK74;
    static WeaponId g_TargetWeapon     = WEAPON_AK74;
    static FLOAT    g_SwitchTimer      = 0.0f;

    static int      g_AmmoInMag        = 30;
    static int      g_MagSize          = 30;
    static int      g_AmmoReserve      = 120;
    static int      g_BmAmmoInMag      = 2;
    static int      g_BmMagSize        = 2;
    static int      g_BmAmmoReserve    = 16;
    static bool     g_IsReloading      = false;
    static FLOAT    g_ReloadEndTime    = 0.0f;
    static FLOAT    g_ReloadDuration   = 1.8f;
    static FLOAT    g_NextFireTime     = 0.0f;
    static FLOAT    g_MuzzleFlashEnd   = -1.0f;
    static FLOAT    g_DryFireCooldown  = 0.0f;

    static int      g_Rubles           = 600;
    static int      g_MedkitCount      = 2;
    static FLOAT    g_MedkitCooldown   = 0.0f;
    static FLOAT    g_HealFlashAlpha   = 0.0f;
    static bool     g_HasMedusa        = false;
    static bool     g_HasVyvert        = false;

    static FLOAT    g_AdsBlend         = 0.0f;
    // Weapon feel: 0 = no bob / sway / recoil (intro, dialogue, binoculars, pause), 1 = normal.
    // Spread heat grows with every round and with running, eases back; drives the real
    // dispersion and the HUD crosshair gap.
    static FLOAT    g_FeelScale        = 1.0f;
    static FLOAT    g_SpreadHeat       = 0.0f;
    static FLOAT    g_RecoilPitch      = 0.0f;
    static FLOAT    g_RecoilYaw        = 0.0f;
    static FLOAT    g_KickBackZ        = 0.0f;
    static FLOAT    g_BoltBackZ        = 0.0f;
    static FLOAT    g_SprintBlend      = 0.0f;
    static FLOAT    g_SwayX            = 0.0f;
    static FLOAT    g_SwayY            = 0.0f;
    static FLOAT    g_WalkBobTimer     = 0.0f;
    static FLOAT    g_FootstepTimer    = 0.0f;

    // Procedural first-person animation state (zero-alloc)
    static const FLOAT BOLT_ANIM_DURATION = 0.28f;
    static FLOAT    g_MoveSpeedRatio   = 0.0f;
    static FLOAT    g_StrafeRoll       = 0.0f;
    static FLOAT    g_SwayYaw          = 0.0f;
    static FLOAT    g_SwayPitch        = 0.0f;
    static FLOAT    g_VmKickZ          = 0.0f;
    static FLOAT    g_VmKickZVel       = 0.0f;
    static FLOAT    g_VmKickPitch      = 0.0f;
    static FLOAT    g_VmKickPitchVel   = 0.0f;
    static FLOAT    g_VmKickRoll       = 0.0f;
    static FLOAT    g_BoltThrowTimer   = 0.0f;

    // X-Ray style Actor camera feel (all fixed float state, zero-alloc)
    static FLOAT    g_BobReminder      = 0.0f;   // EffectorBobbing fReminderFactor (0..1)
    static FLOAT    g_CamBobY          = 0.0f;
    static FLOAT    g_CamBobLat        = 0.0f;
    static FLOAT    g_CamBobPitch      = 0.0f;
    static FLOAT    g_CamBobRoll       = 0.0f;
    static FLOAT    g_CamStrafeRoll    = 0.0f;   // view roll, up to +-1.5 deg
    static FLOAT    g_JumpZ            = 0.0f;   // eye height above ground (m)
    static FLOAT    g_JumpVel          = 0.0f;
    static FLOAT    g_LandDip          = 0.0f;   // damped spring, metres
    static FLOAT    g_LandDipVel       = 0.0f;
    static FLOAT    g_VmReturnScale    = 1.0f;   // recoil spring stiffness scale (BM-16 returns slower)
    static FLOAT    g_ExtVelX          = 0.0f;   // external anomaly knockback velocity X (m/s)
    static FLOAT    g_ExtVelZ          = 0.0f;   // external anomaly knockback velocity Z (m/s)
    static FLOAT    g_CamShake         = 0.0f;   // procedural anomaly camera shake (0..1)
    static FLOAT    g_CamShakePhase    = 0.0f;

    static bool     g_FlashlightOn     = false;
    static bool     g_IsDead           = false;
    static FLOAT    g_HitMarkerTimer   = 0.0f;
    static bool     g_HitMarkerHeadshot = false;
    static FLOAT    g_DamageFlashAlpha = 0.0f;
    static FLOAT    g_InvulnTimer      = 0.0f;
    static FLOAT    g_TimeSinceDamage  = 10.0f;
    static FLOAT    g_HitSlowmo        = 0.0f;
    static FLOAT    g_MoveVelX         = 0.0f;
    static FLOAT    g_MoveVelZ         = 0.0f;
    static bool     g_PrevAimHeld      = false;
    static int      g_LockedEnemyIdx   = -1;
    static FLOAT    g_LockHeadLift     = 0.0f;
    static FLOAT    g_LockLostLosTimer = 0.0f;
    static FLOAT    g_LockSwitchCd     = 0.0f;
    static UINT32   g_ShotRng          = 0x13579BDFu;

    static FLOAT WrapAngleDelta(FLOAT a)
    {
        while (a >  3.1415926f) a -= 6.2831853f;
        while (a < -3.1415926f) a += 6.2831853f;
        return a;
    }

    static int AcquireLockTarget(int excludeIdx, int sideFilter, const XMFLOAT3& eyePos, FLOAT curYaw, FLOAT curPitch)
    {
        static const FLOAT LOCK_MAX_RANGE = 28.0f;
        FLOAT minCos   = (sideFilter == 0) ? 0.8829f : 0.8290f; // +-28 deg primary, +-34 deg switch
        FLOAT cp       = cosf(curPitch);
        FLOAT fwdX     = sinf(curYaw) * cp;
        FLOAT fwdY     = -sinf(curPitch);
        FLOAT fwdZ     = cosf(curYaw) * cp;
        FLOAT rightX   = cosf(curYaw);
        FLOAT rightZ   = -sinf(curYaw);

        int   bestIdx   = -1;
        FLOAT bestScore = 1e9f;
        int   total     = Enemies360::GetTotalCount();

        for (int i = 0; i < total; ++i)
        {
            if (i == excludeIdx) continue;
            XMFLOAT3 ePos;
            bool isBandit = true;
            if (!Enemies360::GetEnemyInfo(i, ePos, isBandit)) continue;

            FLOAT chestY = isBandit ? 1.12f : 0.48f;
            FLOAT dx     = ePos.x - eyePos.x;
            FLOAT dy     = chestY - eyePos.y;
            FLOAT dz     = ePos.z - eyePos.z;
            FLOAT distSq = dx * dx + dy * dy + dz * dz;
            if (distSq > LOCK_MAX_RANGE * LOCK_MAX_RANGE || distSq < 0.25f) continue;

            FLOAT dist   = sqrtf(distSq);
            FLOAT invD   = 1.0f / dist;
            FLOAT dirX   = dx * invD;
            FLOAT dirY   = dy * invD;
            FLOAT dirZ   = dz * invD;

            FLOAT dotFwd = dirX * fwdX + dirY * fwdY + dirZ * fwdZ;
            if (dotFwd < minCos) continue;

            FLOAT dotRight = dirX * rightX + dirZ * rightZ;
            if (sideFilter != 0 && (dotRight * (FLOAT)sideFilter) <= 0.03f) continue;

            XMFLOAT3 chestTarget(ePos.x, chestY, ePos.z);
            if (!Physics360::HasLineOfSight(eyePos, chestTarget)) continue;

            FLOAT score = (sideFilter == 0)
                ? ((1.0f - dotFwd) * 20.0f + dist * 0.25f)
                : (fabsf(dotRight) * 15.0f + dist * 0.1f);
            if (score < bestScore)
            {
                bestScore = score;
                bestIdx   = i;
            }
        }
        return bestIdx;
    }

    static bool IsEnemyNearCrosshair(const XMFLOAT3& eyePos, FLOAT curYaw, FLOAT curPitch)
    {
        FLOAT cp    = cosf(curPitch);
        FLOAT fwdX  = sinf(curYaw) * cp;
        FLOAT fwdY  = -sinf(curPitch);
        FLOAT fwdZ  = cosf(curYaw) * cp;
        int   total = Enemies360::GetTotalCount();

        for (int i = 0; i < total; ++i)
        {
            XMFLOAT3 ePos;
            bool isBandit = true;
            if (!Enemies360::GetEnemyInfo(i, ePos, isBandit)) continue;
            FLOAT chestY = isBandit ? 1.12f : 0.48f;
            FLOAT dx     = ePos.x - eyePos.x;
            FLOAT dy     = chestY - eyePos.y;
            FLOAT dz     = ePos.z - eyePos.z;
            FLOAT distSq = dx * dx + dy * dy + dz * dz;
            if (distSq > 28.0f * 28.0f || distSq < 0.25f) continue;
            FLOAT invD   = 1.0f / sqrtf(distSq);
            FLOAT dot    = (dx * fwdX + dy * fwdY + dz * fwdZ) * invD;
            if (dot >= 0.990f && Physics360::HasLineOfSight(eyePos, XMFLOAT3(ePos.x, chestY, ePos.z)))
            {
                return true;
            }
        }
        return false;
    }

    static FLOAT ClampF(FLOAT v, FLOAT lo, FLOAT hi)
    {
        return (v < lo) ? lo : ((v > hi) ? hi : v);
    }

    static FLOAT LerpF(FLOAT a, FLOAT b, FLOAT t)
    {
        return a + (b - a) * t;
    }

    static FLOAT SmoothStep01(FLOAT t)
    {
        t = ClampF(t, 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    static FLOAT simDtSafe(FLOAT dt)
    {
        return ClampF(dt, 0.0001f, 0.025f);
    }

    static FLOAT NextPlayerSpread()
    {
        g_ShotRng = g_ShotRng * 1664525u + 1013904223u;
        return ((FLOAT)((g_ShotRng >> 8) & 0xFFFFu) / 32767.5f) - 1.0f;
    }

    void Reset(const LevelData& lvl, const GameConfig& cfg)
    {
        if (CordonReal360::IsActive())
        {
            g_PlayerPos = CordonReal360::GetSafeSpawnPos(cfg.eyeY);
            g_Yaw       = 1.5708f; // Facing east along Rookie Village street
        }
        else
        {
            g_PlayerPos = XMFLOAT3(lvl.playerSpawnX, cfg.eyeY, lvl.playerSpawnZ);
            g_Yaw       = 0.0f;
        }
        g_Pitch             = 0.0f;
        g_MaxHealth         = cfg.playerHP;
        g_Health            = cfg.playerHP;
        g_MaxStamina        = cfg.playerStamina;
        g_Stamina           = cfg.playerStamina;
        g_StaminaDelay      = 0.0f;
        g_ActiveWeapon      = WEAPON_AK74;
        g_TargetWeapon      = WEAPON_AK74;
        g_SwitchTimer       = 0.0f;
        g_MagSize           = cfg.akMagSize;
        g_AmmoInMag         = cfg.akMagSize;
        g_AmmoReserve       = cfg.akReserve;
        g_BmMagSize         = 2;
        g_BmAmmoInMag       = 2;
        g_BmAmmoReserve     = 16;
        g_Rubles            = 600;
        g_MedkitCount       = 2;
        g_MedkitCooldown    = 0.0f;
        g_HealFlashAlpha    = 0.0f;
        g_HasMedusa         = false;
        g_HasVyvert         = false;
        g_IsReloading       = false;
        g_ReloadDuration    = cfg.akReloadSec;
        g_ReloadEndTime     = 0.0f;
        g_NextFireTime      = 0.0f;
        g_MuzzleFlashEnd    = -1.0f;
        g_DryFireCooldown   = 0.0f;
        g_AdsBlend          = 0.0f;
        g_RecoilPitch       = 0.0f;
        g_RecoilYaw         = 0.0f;
        g_KickBackZ         = 0.0f;
        g_BoltBackZ         = 0.0f;
        g_SprintBlend       = 0.0f;
        g_SwayX             = 0.0f;
        g_SwayY             = 0.0f;
        g_WalkBobTimer      = 0.0f;
        g_FootstepTimer     = 0.0f;
        g_MoveSpeedRatio    = 0.0f;
        g_StrafeRoll        = 0.0f;
        g_SwayYaw           = 0.0f;
        g_SwayPitch         = 0.0f;
        g_VmKickZ           = 0.0f;
        g_VmKickZVel        = 0.0f;
        g_VmKickPitch       = 0.0f;
        g_VmKickPitchVel    = 0.0f;
        g_VmKickRoll        = 0.0f;
        g_BoltThrowTimer    = 0.0f;
        g_FlashlightOn      = false;
        g_IsDead            = false;
        g_HitMarkerTimer    = 0.0f;
        g_HitMarkerHeadshot = false;
        g_DamageFlashAlpha  = 0.0f;
        g_InvulnTimer       = 0.0f;
        g_TimeSinceDamage   = 10.0f;
        g_HitSlowmo         = 0.0f;
        g_MoveVelX          = 0.0f;
        g_MoveVelZ          = 0.0f;
        g_PrevAimHeld       = false;
        g_LockedEnemyIdx    = -1;
        g_LockHeadLift      = 0.0f;
        g_LockLostLosTimer  = 0.0f;
        g_LockSwitchCd      = 0.0f;
        g_ShotRng           = 0x13579BDFu;
        g_BobReminder       = 0.0f;
        g_CamBobY           = 0.0f;
        g_CamBobLat         = 0.0f;
        g_CamBobPitch       = 0.0f;
        g_CamBobRoll        = 0.0f;
        g_CamStrafeRoll     = 0.0f;
        g_JumpZ             = 0.0f;
        g_JumpVel           = 0.0f;
        g_LandDip           = 0.0f;
        g_LandDipVel        = 0.0f;
        g_VmReturnScale     = 1.0f;
        g_ExtVelX           = 0.0f;
        g_ExtVelZ           = 0.0f;
        g_CamShake          = 0.0f;
        g_CamShakePhase     = 0.0f;
    }

    void Update(FLOAT dt, FLOAT nowSec, const LevelData& lvl, const GameConfig& cfg, bool& outFiredThisFrame)
    {
        outFiredThisFrame = false;

        if (g_HitMarkerTimer > 0.0f)   g_HitMarkerTimer   = (g_HitMarkerTimer > dt)   ? (g_HitMarkerTimer - dt)   : 0.0f;
        if (g_DryFireCooldown > 0.0f)  g_DryFireCooldown  = (g_DryFireCooldown > dt)  ? (g_DryFireCooldown - dt)  : 0.0f;
        if (g_DamageFlashAlpha > 0.0f) g_DamageFlashAlpha = ClampF(g_DamageFlashAlpha - dt * 3.8f, 0.0f, 1.0f);
        if (g_HealFlashAlpha > 0.0f)   g_HealFlashAlpha   = ClampF(g_HealFlashAlpha - dt * 2.4f, 0.0f, 1.0f);
        if (g_MedkitCooldown > 0.0f)   g_MedkitCooldown   = (g_MedkitCooldown > dt)   ? (g_MedkitCooldown - dt)   : 0.0f;
        if (g_InvulnTimer > 0.0f)      g_InvulnTimer      = (g_InvulnTimer > dt)      ? (g_InvulnTimer - dt)      : 0.0f;
        if (g_HitSlowmo > 0.0f)        g_HitSlowmo        = ClampF(g_HitSlowmo - dt * 1.2f, 0.0f, 0.5f);
        if (g_BoltThrowTimer > 0.0f)   g_BoltThrowTimer   = (g_BoltThrowTimer > dt) ? (g_BoltThrowTimer - dt) : 0.0f;
        if (g_CamShake > 0.0f)
        {
            g_CamShake = ClampF(g_CamShake - dt * 2.2f, 0.0f, 1.0f);
            g_CamShakePhase += dt * 34.0f;
        }
        if (g_SwitchTimer > 0.0f)
        {
            g_SwitchTimer = (g_SwitchTimer > dt) ? (g_SwitchTimer - dt) : 0.0f;
            if (g_SwitchTimer <= SWITCH_DURATION * 0.5f && g_ActiveWeapon != g_TargetWeapon)
            {
                g_ActiveWeapon = g_TargetWeapon;
            }
        }
        g_TimeSinceDamage += dt;

        if (g_IsDead) return;

        // Passive Medusa artifact regeneration (+1.5 HP/s always when owned)
        if (g_HasMedusa && g_Health < g_MaxHealth)
        {
            g_Health = ClampF(g_Health + 1.5f * dt, 0.0f, g_MaxHealth);
        }

        // Slow out-of-combat health regeneration
        if (g_TimeSinceDamage >= 4.5f && g_Health < g_MaxHealth)
        {
            g_Health = ClampF(g_Health + 6.0f * dt, 0.0f, g_MaxHealth);
        }

        // D-Pad Up: Use Medkit (+45 HP, 1.2s cooldown)
        if (Input360::IsPressed(XINPUT_GAMEPAD_DPAD_UP))
        {
            if (g_MedkitCount > 0 && g_MedkitCooldown <= 0.0f && g_Health < g_MaxHealth - 0.5f)
            {
                g_Health         = ClampF(g_Health + MEDKIT_HEAL_AMT, 0.0f, g_MaxHealth);
                g_MedkitCount--;
                g_MedkitCooldown = MEDKIT_COOLDOWN;
                g_HealFlashAlpha = 1.0f;
                Audio360::PlayFlashlightClick();
                Audio360::PlayHitMarker();
                Log360::Write("[SURVIVAL] Used Medkit (+%.0f HP -> %.0f/%.0f, left=%d)",
                    MEDKIT_HEAL_AMT, g_Health, g_MaxHealth, g_MedkitCount);
            }
        }

        // D-Pad Left / Right: Switch AK-74 <-> BM-16 Sawed-Off Shotgun
        if (Input360::IsPressed(XINPUT_GAMEPAD_DPAD_LEFT) && g_TargetWeapon != WEAPON_AK74)
        {
            g_TargetWeapon = WEAPON_AK74;
            g_SwitchTimer  = SWITCH_DURATION;
            g_IsReloading  = false;
            Audio360::PlayFlashlightClick();
        }
        else if (Input360::IsPressed(XINPUT_GAMEPAD_DPAD_RIGHT) && g_TargetWeapon != WEAPON_BM16)
        {
            g_TargetWeapon = WEAPON_BM16;
            g_SwitchTimer  = SWITCH_DURATION;
            g_IsReloading  = false;
            Audio360::PlayFlashlightClick();
        }

        // LB toggles flashlight + tactile click
        if (Input360::IsPressed(XINPUT_GAMEPAD_LEFT_SHOULDER))
        {
            g_FlashlightOn = !g_FlashlightOn;
            Audio360::PlayFlashlightClick();
        }

        // RB throws S.T.A.L.K.E.R. bolt to discharge anomalies
        if (Input360::IsPressed(XINPUT_GAMEPAD_RIGHT_SHOULDER))
        {
            PropsBolts360::ThrowBolt(g_PlayerPos, GetFinalYaw(), GetFinalPitch());
            g_BoltThrowTimer = BOLT_ANIM_DURATION;
        }

        // Y reloads active weapon from its reserve
        int& curMag     = (g_ActiveWeapon == WEAPON_BM16) ? g_BmAmmoInMag   : g_AmmoInMag;
        int  curMagSize = (g_ActiveWeapon == WEAPON_BM16) ? g_BmMagSize     : g_MagSize;
        int& curReserve = (g_ActiveWeapon == WEAPON_BM16) ? g_BmAmmoReserve : g_AmmoReserve;
        FLOAT curRelSec = (g_ActiveWeapon == WEAPON_BM16) ? BM16_RELOAD_SEC : cfg.akReloadSec;

        if (Input360::IsPressed(XINPUT_GAMEPAD_Y) && !g_IsReloading && g_SwitchTimer <= 0.0f && curMag < curMagSize && curReserve > 0)
        {
            g_IsReloading    = true;
            g_ReloadDuration = curRelSec;
            g_ReloadEndTime  = nowSec + g_ReloadDuration;
            Audio360::PlayReload();
        }

        if (g_IsReloading)
        {
            if (nowSec >= g_ReloadEndTime)
            {
                g_IsReloading = false;
                int need = curMagSize - curMag;
                int take = (need < curReserve) ? need : curReserve;
                curMag     += take;
                curReserve -= take;
            }
        }

        // Smooth exponential ADS transition
        bool aimHeld    = Input360::IsAimHeld();
        FLOAT targetAds = (aimHeld && !g_IsReloading && g_BoltThrowTimer <= 0.0f && g_SwitchTimer <= 0.0f) ? 1.0f : 0.0f;
        FLOAT adsAlpha  = 1.0f - expf(-14.0f * dt);
        g_AdsBlend = LerpF(g_AdsBlend, targetAds, adsAlpha);
        if (g_AdsBlend < 0.001f) g_AdsBlend = 0.0f;
        if (g_AdsBlend > 0.999f) g_AdsBlend = 1.0f;

        // Camera Look + GTA 5 Aim Lock-On & Aim Friction (LT)
        FLOAT lookX = 0.0f, lookY = 0.0f;
        Input360::GetLookStick(g_AdsBlend, lookX, lookY);
        FLOAT yawBeforeLook   = g_Yaw;      // angular velocity feeds the weapon inertial sway
        FLOAT pitchBeforeLook = g_Pitch;
        if (g_LockSwitchCd > 0.0f) g_LockSwitchCd = (g_LockSwitchCd > dt) ? (g_LockSwitchCd - dt) : 0.0f;

        if (!aimHeld)
        {
            g_LockedEnemyIdx   = -1;
            g_LockHeadLift     = 0.0f;
            g_LockLostLosTimer = 0.0f;
        }
        else
        {
            if (!g_PrevAimHeld)
            {
                int found = AcquireLockTarget(-1, 0, g_PlayerPos, g_Yaw, g_Pitch);
                if (found >= 0)
                {
                    g_LockedEnemyIdx   = found;
                    g_LockHeadLift     = 0.0f;
                    g_LockLostLosTimer = 0.0f;
                }
            }
            else if (g_LockedEnemyIdx >= 0 && fabsf(lookX) > 0.72f && g_LockSwitchCd <= 0.0f)
            {
                int switched = AcquireLockTarget(g_LockedEnemyIdx, (lookX > 0.0f) ? 1 : -1, g_PlayerPos, g_Yaw, g_Pitch);
                if (switched >= 0)
                {
                    g_LockedEnemyIdx   = switched;
                    g_LockHeadLift     = 0.0f;
                    g_LockLostLosTimer = 0.0f;
                    g_LockSwitchCd     = 0.30f;
                }
            }
        }
        g_PrevAimHeld = aimHeld;

        bool trackedThisFrame = false;
        if (aimHeld && g_LockedEnemyIdx >= 0)
        {
            XMFLOAT3 tgtPos;
            bool isBandit = true;
            if (!Enemies360::GetEnemyInfo(g_LockedEnemyIdx, tgtPos, isBandit))
            {
                g_LockedEnemyIdx = -1;
            }
            else
            {
                FLOAT chestY = isBandit ? 1.12f : 0.48f;
                FLOAT dx     = tgtPos.x - g_PlayerPos.x;
                FLOAT dz     = tgtPos.z - g_PlayerPos.z;
                FLOAT hDist  = sqrtf(dx * dx + dz * dz);
                bool  hasLos = (hDist <= 30.0f) && Physics360::HasLineOfSight(g_PlayerPos, XMFLOAT3(tgtPos.x, chestY, tgtPos.z));

                if (!hasLos)
                {
                    g_LockLostLosTimer += dt;
                    if (g_LockLostLosTimer > 0.42f || hDist > 30.0f)
                    {
                        g_LockedEnemyIdx = -1;
                    }
                }
                else
                {
                    g_LockLostLosTimer = 0.0f;
                }

                if (g_LockedEnemyIdx >= 0)
                {
                    // World-space vertical offset (meters): 0.0m = chest, +0.55m = Bandit head (1.12 -> 1.67m)
                    FLOAT maxLiftY = isBandit ? 0.55f : 0.22f;
                    g_LockHeadLift = ClampF(g_LockHeadLift + lookY * 1.40f * dt, -0.15f, maxLiftY);

                    FLOAT targetYaw   = atan2f(dx, dz);
                    FLOAT aimY        = chestY + g_LockHeadLift;
                    FLOAT targetPitch = ClampF(-atan2f(aimY - g_PlayerPos.y, (hDist > 0.1f) ? hDist : 0.1f), -1.35f, 1.35f);
                    FLOAT lockAlpha   = 1.0f - expf(-16.0f * dt);

                    g_Yaw   += WrapAngleDelta(targetYaw - g_Yaw) * lockAlpha;
                    g_Pitch  = LerpF(g_Pitch, targetPitch, lockAlpha);
                    trackedThisFrame = true;
                }
            }
        }

        if (!trackedThisFrame)
        {
            FLOAT adsLookMult  = LerpF(1.0f, 0.55f, g_AdsBlend);
            FLOAT frictionMult = IsEnemyNearCrosshair(g_PlayerPos, g_Yaw, g_Pitch) ? 0.48f : 1.0f;
            FLOAT dYaw   = lookX * 2.35f * adsLookMult * frictionMult * dt;
            FLOAT dPitch = -lookY * 1.85f * adsLookMult * frictionMult * dt;
            g_Yaw   += dYaw;
            g_Pitch  = ClampF(g_Pitch + dPitch, -1.35f, 1.35f);
        }

        // Weapon inertial sway (player_hud.update_inertion): the viewmodel lags behind the real
        // angular velocity of the view (stick or lock-on tracking) and eases back to centre.
        FLOAT hipFactor = (1.0f - g_AdsBlend) * (1.0f - g_AdsBlend);
        FLOAT invDt     = (dt > 1e-4f) ? (1.0f / dt) : 0.0f;
        FLOAT yawRate   = WrapAngleDelta(g_Yaw - yawBeforeLook) * invDt;
        FLOAT pitchRate = (g_Pitch - pitchBeforeLook) * invDt;
        FLOAT swayAlpha = 1.0f - expf(-9.0f * dt);
        g_SwayX     = LerpF(g_SwayX,     ClampF(-yawRate   * 0.0065f, -0.022f, 0.022f) * hipFactor, swayAlpha);
        g_SwayY     = LerpF(g_SwayY,     ClampF( pitchRate * 0.0050f, -0.016f, 0.016f) * hipFactor, swayAlpha);
        g_SwayYaw   = LerpF(g_SwayYaw,   ClampF(-yawRate   * 0.0190f, -0.060f, 0.060f) * hipFactor, swayAlpha);
        g_SwayPitch = LerpF(g_SwayPitch, ClampF(-pitchRate * 0.0140f, -0.045f, 0.045f) * hipFactor, swayAlpha);

        // Move & Sprint / Stamina
        FLOAT moveX = 0.0f, moveY = 0.0f;
        Input360::GetMoveStick(moveX, moveY);
        bool wantSprint  = Input360::IsHeld(XINPUT_GAMEPAD_LEFT_THUMB);
        bool isSprinting = wantSprint && moveY > 0.25f && g_AdsBlend < 0.2f && g_Stamina > 2.0f;
        if (isSprinting)
        {
            g_Stamina = ClampF(g_Stamina - cfg.staminaDrain * dt, 0.0f, g_MaxStamina);
            g_StaminaDelay = cfg.staminaDelay;
        }
        else
        {
            if (g_StaminaDelay > 0.0f) g_StaminaDelay -= dt;
            else g_Stamina = ClampF(g_Stamina + cfg.staminaRegen * dt, 0.0f, g_MaxStamina);
        }

        g_SprintBlend = LerpF(g_SprintBlend, isSprinting ? 1.0f : 0.0f, ClampF(dt * 7.0f, 0.0f, 1.0f));

        // Walk / Strafe with smooth inertia, hit slowmo (Actor.cpp ref), and AABB wall sliding
        FLOAT speed = isSprinting ? cfg.sprintSpeed : (cfg.walkSpeed * LerpF(1.0f, cfg.adsSpeedMult, g_AdsBlend));
        speed *= (1.0f - g_HitSlowmo);
        FLOAT sinY = sinf(g_Yaw);
        FLOAT cosY = cosf(g_Yaw);
        FLOAT fwdX = sinY, fwdZ = cosY;
        FLOAT rgtX = cosY, rgtZ = -sinY;

        FLOAT targetVelX = (fwdX * moveY + rgtX * moveX) * speed;
        FLOAT targetVelZ = (fwdZ * moveY + rgtZ * moveX) * speed;
        FLOAT moveBlend  = 1.0f - expf(-16.0f * dt);
        g_MoveVelX = LerpF(g_MoveVelX, targetVelX, moveBlend);
        g_MoveVelZ = LerpF(g_MoveVelZ, targetVelZ, moveBlend);

        // External horizontal knockback decay (slower in air so anomalies fling cleanly)
        FLOAT extDrag = (g_JumpZ > 0.01f) ? expf(-4.0f * dt) : expf(-10.0f * dt);
        g_ExtVelX *= extDrag;
        g_ExtVelZ *= extDrag;
        if (fabsf(g_ExtVelX) < 0.01f) g_ExtVelX = 0.0f;
        if (fabsf(g_ExtVelZ) < 0.01f) g_ExtVelZ = 0.0f;

        FLOAT prevX = g_PlayerPos.x;
        FLOAT prevZ = g_PlayerPos.z;
        FLOAT stepDX = (g_MoveVelX + g_ExtVelX) * dt;
        FLOAT stepDZ = (g_MoveVelZ + g_ExtVelZ) * dt;
        const bool useReal = CordonReal360::IsActive();
        const FLOAT bMinX = useReal ? -300.0f : -145.0f;
        const FLOAT bMaxX = useReal ?  -90.0f :  145.0f;
        const FLOAT bMinZ = useReal ? -240.0f : -105.0f;
        const FLOAT bMaxZ = useReal ?  -30.0f :  335.0f;
        Physics360::ResolveCylinderMove(g_PlayerPos, stepDX, stepDZ, cfg.radius, bMinX, bMaxX, bMinZ, bMaxZ);
        if (!useReal)
        {
            Enemies360::ResolvePlayerEnemyCollision(g_PlayerPos, cfg.radius);
        }

        // Jump (A): vertical arc lives only in the eye height; horizontal collision is unchanged.
        // Touching the ground again kicks the landing-dip spring (camera + viewmodel).
        if (Input360::IsPressed(XINPUT_GAMEPAD_A) && g_JumpZ <= 0.0f && g_JumpVel <= 0.0f && !g_IsReloading)
        {
            g_JumpZ   = 0.001f;
            g_JumpVel = 4.60f;
            Audio360::PlayFootstep(false);
        }
        if (g_JumpZ > 0.0f || g_JumpVel != 0.0f)
        {
            g_JumpVel -= 20.0f * dt;
            g_JumpZ   += g_JumpVel * dt;
            if (g_JumpZ <= 0.0f)
            {
                FLOAT impact   = ClampF(-g_JumpVel, 0.0f, 12.0f);  // downward speed at touch-down (m/s)
                g_JumpZ        = 0.0f;
                g_JumpVel      = 0.0f;
                g_LandDipVel  -= impact * 0.115f;
                g_VmKickZVel  -= impact * 0.070f * LerpF(1.0f, 0.5f, g_AdsBlend);
                g_VmKickPitchVel -= impact * 0.050f * LerpF(1.0f, 0.5f, g_AdsBlend);
                Audio360::PlayFootstep(false);
            }
        }
        FLOAT groundY = useReal ? CordonReal360::GetTerrainHeight(g_PlayerPos.x, g_PlayerPos.z) : 0.0f;
        g_PlayerPos.y = groundY + cfg.eyeY + g_JumpZ;

        // Campfire thermal burn damage (legacy scene only; CordonReal uses exported village)
        if (!useReal)
        {
            FLOAT fireDx = g_PlayerPos.x - lvl.campfireX;
            FLOAT fireDz = g_PlayerPos.z - lvl.campfireZ;
            if ((fireDx * fireDx + fireDz * fireDz) < 1.15f)
            {
                FLOAT burnMult = g_HasVyvert ? 0.80f : 1.0f;
                g_Health -= 24.0f * burnMult * dt;
                g_DamageFlashAlpha = LerpF(g_DamageFlashAlpha, 0.85f, ClampF(dt * 8.0f, 0.0f, 1.0f));
            }
        }

        // Footsteps, speed-scaled bob ratio & strafe roll from g_MoveVelX/Z
        FLOAT walkRef    = (cfg.walkSpeed > 0.1f) ? cfg.walkSpeed : 4.5f;
        FLOAT horizSpeed = sqrtf(g_MoveVelX * g_MoveVelX + g_MoveVelZ * g_MoveVelZ);
        FLOAT targetRatio = ClampF(horizSpeed / walkRef, 0.0f, 1.6f);
        FLOAT moveAnimAlpha = 1.0f - expf(-10.0f * dt);
        g_MoveSpeedRatio = LerpF(g_MoveSpeedRatio, targetRatio, moveAnimAlpha);

        FLOAT strafeVel  = g_MoveVelX * rgtX + g_MoveVelZ * rgtZ;
        FLOAT targetRoll = ClampF(-(strafeVel / walkRef) * 0.065f, -0.085f, 0.085f) * LerpF(1.0f, 0.18f, g_AdsBlend);
        g_StrafeRoll = LerpF(g_StrafeRoll, targetRoll, moveAnimAlpha);

        FLOAT movedX = g_PlayerPos.x - prevX;
        FLOAT movedZ = g_PlayerPos.z - prevZ;
        FLOAT actualSpeed = (dt > 1e-4f) ? (sqrtf(movedX * movedX + movedZ * movedZ) / dt) : 0.0f;
        if (actualSpeed > 0.35f && g_JumpZ <= 0.0f)
        {
            g_WalkBobTimer += dt * (4.2f + actualSpeed * 1.15f);
            g_FootstepTimer -= dt;
            if (g_FootstepTimer <= 0.0f)
            {
                Audio360::PlayFootstep(isSprinting);
                g_FootstepTimer = isSprinting ? 0.30f : 0.42f;
            }
        }
        else
        {
            g_FootstepTimer = 0.14f;
        }

        // --- X-Ray Actor camera feel ---------------------------------------------------------
        // Head bob (CEffectorBobbing): ramps in at 5/s while walking on the ground and eases back
        // to 0 when stopped / airborne. Vertical = |sin|, lateral + small pitch/roll = cos/sin.
        bool  onGroundMove   = (actualSpeed > 0.35f) && (g_JumpZ <= 0.0f);
        FLOAT camFeelAds     = LerpF(1.0f, 0.28f, g_AdsBlend) * g_FeelScale;   // nearly still when aiming
        if (onGroundMove) g_BobReminder = ClampF(g_BobReminder + 5.0f * dt, 0.0f, 1.0f);
        else              g_BobReminder = ClampF(g_BobReminder - 5.0f * dt, 0.0f, 1.0f);

        FLOAT speedK   = ClampF(actualSpeed / walkRef, 0.7f, 1.6f);
        FLOAT bobAmp   = ((isSprinting || actualSpeed > walkRef * 1.15f) ? 0.040f : 0.027f) * g_BobReminder * camFeelAds * (0.6f + 0.4f * speedK);
        FLOAT bobPhase = g_WalkBobTimer;
        g_CamBobY     = fabsf(sinf(bobPhase)) * bobAmp;
        g_CamBobLat   = cosf(bobPhase) * bobAmp * 0.55f;
        g_CamBobPitch = cosf(bobPhase) * bobAmp * 0.16f;                // radians, ~0.35 deg walk
        g_CamBobRoll  = sinf(bobPhase) * bobAmp * 0.10f;

        // Strafe roll: view tilts up to +-1.5 deg with lateral velocity (the weapon already tilts)
        FLOAT camRollTarget  = ClampF(-(strafeVel / walkRef) * 0.022f, -0.0262f, 0.0262f) * LerpF(1.0f, 0.30f, g_AdsBlend);
        FLOAT camRollAlpha   = 1.0f - expf(-9.0f * dt);
        g_CamStrafeRoll      = LerpF(g_CamStrafeRoll, camRollTarget, camRollAlpha);

        // Landing dip: damped spring that pulls the camera down and eases back
        FLOAT landAcc = -110.0f * g_LandDip - 13.0f * g_LandDipVel;
        g_LandDipVel += landAcc * simDtSafe(dt);
        g_LandDip     = ClampF(g_LandDip + g_LandDipVel * simDtSafe(dt), -0.20f, 0.06f);

        // Active Weapon Firing (RT): AK-74 or BM-16 Sawed-Off Shotgun
        bool wantFire = Input360::IsFireHeld();
        if (wantFire && !g_IsReloading && g_SwitchTimer <= 0.0f)
        {
            if (curMag == 0)
            {
                if (g_DryFireCooldown <= 0.0f)
                {
                    Audio360::PlayDryFire();
                    g_DryFireCooldown = 0.35f;
                }
            }
            else if (nowSec >= g_NextFireTime)
            {
                outFiredThisFrame = true;
                curMag--;

                FLOAT shotPitch = ClampF(g_Pitch - g_RecoilPitch, -1.4f, 1.4f);
                FLOAT shotYaw   = g_Yaw + g_RecoilYaw;
                FLOAT cp = cosf(shotPitch);
                FLOAT fwdVecX = sinf(shotYaw) * cp;
                FLOAT fwdVecY = -sinf(shotPitch);
                FLOAT fwdVecZ = cosf(shotYaw) * cp;

                XMFLOAT3 rgtVec(cosf(shotYaw), 0.0f, -sinf(shotYaw));
                XMFLOAT3 upVec(-sinf(shotYaw) * sinf(shotPitch), cp, -cosf(shotYaw) * sinf(shotPitch));
                FLOAT offX = LerpF(0.18f, 0.0f, g_AdsBlend);
                FLOAT offY = LerpF(-0.14f, -0.055f, g_AdsBlend);
                FLOAT muzzleFwd = (g_ActiveWeapon == WEAPON_BM16) ? 0.62f : 0.78f;
                XMFLOAT3 muzzleTip(
                    g_PlayerPos.x + rgtVec.x * offX + upVec.x * offY + fwdVecX * muzzleFwd,
                    g_PlayerPos.y + rgtVec.y * offX + upVec.y * offY + fwdVecY * muzzleFwd,
                    g_PlayerPos.z + rgtVec.z * offX + upVec.z * offY + fwdVecZ * muzzleFwd
                );

                FLOAT adsRecoilMult = LerpF(1.0f, 0.45f, g_AdsBlend);
                FLOAT adsVmMult     = LerpF(1.0f, 0.48f, g_AdsBlend);

                if (g_ActiveWeapon == WEAPON_BM16)
                {
                    g_NextFireTime   = nowSec + BM16_RPM_DELAY;
                    g_MuzzleFlashEnd = nowSec + 0.060f;
                    Audio360::PlayShotgunShot();
                    g_VmReturnScale  = 0.55f;   // heavy kick, slow return

                    FLOAT spreadMag  = LerpF(0.088f, 0.055f, g_AdsBlend) * (1.0f + 0.35f * g_SpreadHeat);
                    bool anyHitEnemy = false;
                    bool anyHeadshot = false;
                    for (int pi = 0; pi < BM16_PELLETS; ++pi)
                    {
                        FLOAT rx = fwdVecX + NextPlayerSpread() * spreadMag;
                        FLOAT ry = fwdVecY + NextPlayerSpread() * spreadMag * 0.75f;
                        FLOAT rz = fwdVecZ + NextPlayerSpread() * spreadMag;
                        FLOAT rLen = sqrtf(rx * rx + ry * ry + rz * rz);
                        XMFLOAT3 rayDir(rx / rLen, ry / rLen, rz / rLen);

                        FLOAT worldDist = 42.0f;
                        XMFLOAT3 worldHit(0.0f, 0.0f, 0.0f);
                        SurfaceMat hitMat = MAT_CONCRETE;
                        XMFLOAT3 worldNrm(0.0f, 1.0f, 0.0f);
                        bool hitWorld = Physics360::RaycastWorldNormal(g_PlayerPos, rayDir, 42.0f, worldDist, worldHit, worldNrm, &hitMat);

                        bool headshot = false;
                        XMFLOAT3 enemyHit(0.0f, 0.0f, 0.0f);
                        bool hitEnemy = Enemies360::CheckPlayerShot(
                            g_PlayerPos, rayDir, worldDist, headshot, enemyHit,
                            BM16_PELLET_DMG, 6.0f, 24.0f, 0.20f, false);

                        bool hitProp = false;
                        XMFLOAT3 propHit(0.0f, 0.0f, 0.0f);
                        SurfaceMat propMat = MAT_WOOD;
                        if (hitEnemy)
                        {
                            anyHitEnemy = true;
                            if (headshot) anyHeadshot = true;
                        }
                        else
                        {
                            hitProp = PropsBolts360::CheckPlayerShot(g_PlayerPos, rayDir, worldDist, propHit, propMat);
                            if (!hitProp && hitWorld)
                            {
                                Particles360::SpawnImpact(worldHit, hitMat);
                                Renderer360::AddDecal(worldHit, worldNrm, hitMat);
                            }
                        }

                        XMFLOAT3 tracerEnd = hitEnemy ? enemyHit : (hitProp ? propHit : worldHit);
                        Particles360::SpawnTracer(muzzleTip, tracerEnd, true);
                    }
                    Particles360::SpawnMuzzleSmoke(muzzleTip, XMFLOAT3(fwdVecX, fwdVecY, fwdVecZ));

                    if (anyHitEnemy)
                    {
                        g_HitMarkerTimer    = 0.18f;
                        g_HitMarkerHeadshot = anyHeadshot;
                        if (anyHeadshot) Audio360::PlayHeadshot();
                        else             Audio360::PlayHitMarker();
                    }

                    // BM-16: powerful kick up + random side drift, deep kick-back
                    g_RecoilPitch    += 0.095f * adsRecoilMult * g_FeelScale;
                    g_RecoilYaw      += NextPlayerSpread() * 0.035f * adsRecoilMult * g_FeelScale;
                    g_VmKickZ         = ClampF(g_VmKickZ - 0.110f * adsVmMult, -0.13f, 0.02f);
                    g_VmKickZVel     -= 3.00f * adsVmMult;
                    g_VmKickPitchVel += 7.00f * adsVmMult;
                    g_VmKickRoll     += NextPlayerSpread() * 0.070f * adsVmMult;
                    g_SpreadHeat      = ClampF(g_SpreadHeat + 0.90f, 0.0f, 1.0f);   // one heavy round
                }
                else
                {
                    g_NextFireTime   = nowSec + cfg.akRpmDelay;
                    g_MuzzleFlashEnd = nowSec + 0.050f;
                    Audio360::PlayGunshot();
                    g_VmReturnScale  = 1.0f;

                    FLOAT spreadMag = LerpF(cfg.akHipSpread, cfg.akAdsSpread, g_AdsBlend) *
                                     (1.0f + 0.50f * g_SpreadHeat * (1.0f - g_AdsBlend));
                    FLOAT rx = fwdVecX + NextPlayerSpread() * spreadMag;
                    FLOAT ry = fwdVecY + NextPlayerSpread() * spreadMag;
                    FLOAT rz = fwdVecZ + NextPlayerSpread() * spreadMag;
                    FLOAT rLen = sqrtf(rx * rx + ry * ry + rz * rz);
                    XMFLOAT3 rayDir(rx / rLen, ry / rLen, rz / rLen);

                    FLOAT worldDist = 100.0f;
                    XMFLOAT3 worldHit(0.0f, 0.0f, 0.0f);
                    SurfaceMat hitMat = MAT_CONCRETE;
                    XMFLOAT3 worldNrm(0.0f, 1.0f, 0.0f);
                    bool hitWorld = Physics360::RaycastWorldNormal(g_PlayerPos, rayDir, 100.0f, worldDist, worldHit, worldNrm, &hitMat);

                    bool headshot = false;
                    XMFLOAT3 enemyHit(0.0f, 0.0f, 0.0f);
                    bool hitEnemy = Enemies360::CheckPlayerShot(g_PlayerPos, rayDir, worldDist, headshot, enemyHit);
                    bool hitProp = false;
                    XMFLOAT3 propHit(0.0f, 0.0f, 0.0f);
                    SurfaceMat propMat = MAT_WOOD;
                    if (hitEnemy)
                    {
                        g_HitMarkerTimer    = 0.16f;
                        g_HitMarkerHeadshot = headshot;
                    }
                    else
                    {
                        hitProp = PropsBolts360::CheckPlayerShot(g_PlayerPos, rayDir, worldDist, propHit, propMat);
                        if (!hitProp && hitWorld)
                        {
                            Particles360::SpawnImpact(worldHit, hitMat);
                            Renderer360::AddDecal(worldHit, worldNrm, hitMat);
                        }
                    }

                    XMFLOAT3 tracerEnd = hitEnemy ? enemyHit : (hitProp ? propHit : worldHit);
                    Particles360::SpawnTracer(muzzleTip, tracerEnd, true);
                    Particles360::SpawnMuzzleSmoke(muzzleTip, XMFLOAT3(fwdVecX, fwdVecY, fwdVecZ));

                    // AK-74: sharp muzzle rise + small random left/right drift, kick-back, smooth return
                    g_RecoilPitch    += 0.030f * adsRecoilMult * g_FeelScale;
                    g_RecoilYaw      += NextPlayerSpread() * 0.011f * adsRecoilMult * g_FeelScale;
                    g_VmKickZ         = ClampF(g_VmKickZ - 0.050f * adsVmMult, -0.105f, 0.015f);
                    g_VmKickZVel     -= 1.60f * adsVmMult;
                    g_VmKickPitchVel += 3.40f * adsVmMult;
                    g_VmKickRoll     += NextPlayerSpread() * 0.034f * adsVmMult;
                    g_BoltBackZ       = -0.095f;
                    g_SpreadHeat      = ClampF(g_SpreadHeat + 0.16f, 0.0f, 1.0f);   // short bursts stay tight
                }

                if (curMag == 0 && curReserve > 0)
                {
                    g_IsReloading    = true;
                    g_ReloadDuration = curRelSec;
                    g_ReloadEndTime  = nowSec + g_ReloadDuration;
                    Audio360::PlayReload();
                }
            }
        }

        // Smooth camera recoil (BM-16 relaxes slower, like cam_relax_speed), bolt recovery &
        // viewmodel damped spring (g_VmReturnScale lowers stiffness + damping together = slower return)
        FLOAT recLerp = ClampF(dt * 11.0f * LerpF(0.55f, 1.0f, g_VmReturnScale), 0.0f, 1.0f);
        g_SpreadHeat  = ClampF(g_SpreadHeat - (1.8f + 0.9f * g_AdsBlend) * dt, 0.0f, 1.0f);
        g_RecoilPitch = LerpF(g_RecoilPitch, 0.0f, recLerp);
        g_RecoilYaw   = LerpF(g_RecoilYaw,   0.0f, recLerp);
        g_BoltBackZ   = LerpF(g_BoltBackZ,   0.0f, ClampF(dt * 22.0f, 0.0f, 1.0f));

        FLOAT simDt = ClampF(dt, 0.0001f, 0.025f);
        FLOAT accZ  = g_VmReturnScale * (-180.0f * g_VmKickZ - 20.0f * g_VmKickZVel);
        g_VmKickZVel += accZ * simDt;
        g_VmKickZ     = ClampF(g_VmKickZ + g_VmKickZVel * simDt, -0.11f, 0.02f);

        FLOAT accP  = g_VmReturnScale * (-160.0f * g_VmKickPitch - 19.0f * g_VmKickPitchVel);
        g_VmKickPitchVel += accP * simDt;
        g_VmKickPitch     = ClampF(g_VmKickPitch + g_VmKickPitchVel * simDt, -0.04f, 0.24f);

        g_VmKickRoll *= expf(-14.0f * g_VmReturnScale * simDt);
        g_KickBackZ   = g_VmKickZ;

        if (g_Health <= 0.0f)
        {
            g_Health = 0.0f;
            g_IsDead = true;
            Log360::Write("[COMBAT] Player killed — Death Screen active (A or Start to restart).");
        }
    }

    void ApplyEnemyDamage(FLOAT dmg)
    {
        if (dmg <= 0.0f || g_IsDead || g_InvulnTimer > 0.0f) return;
        if (g_HasVyvert) dmg *= 0.80f;
        g_Health -= dmg;
        g_InvulnTimer     = 0.65f;
        g_TimeSinceDamage = 0.0f;
        g_HitSlowmo       = 0.30f;
        g_DamageFlashAlpha = 1.0f;
        if (g_Health <= 0.0f)
        {
            g_Health = 0.0f;
            g_IsDead = true;
            Log360::Write("[COMBAT] Player killed — Death Screen active (A or Start to restart).");
        }
    }

    void ApplyExternalPush(FLOAT dx, FLOAT dz, const GameConfig& cfg)
    {
        if (g_IsDead) return;
        if (fabsf(dx) < 1e-5f && fabsf(dz) < 1e-5f) return;
        const bool useReal = CordonReal360::IsActive();
        Physics360::ResolveCylinderMove(
            g_PlayerPos, dx, dz, cfg.radius,
            useReal ? -300.0f : -145.0f,
            useReal ?  -90.0f :  145.0f,
            useReal ? -240.0f : -105.0f,
            useReal ?  -30.0f :  335.0f);
        FLOAT groundY = useReal ? CordonReal360::GetTerrainHeight(g_PlayerPos.x, g_PlayerPos.z) : 0.0f;
        g_PlayerPos.y = groundY + cfg.eyeY + g_JumpZ;
    }

    void ApplyExternalImpulse(FLOAT vx, FLOAT vy, FLOAT vz)
    {
        if (g_IsDead) return;
        g_ExtVelX = ClampF(g_ExtVelX + vx, -18.0f, 18.0f);
        g_ExtVelZ = ClampF(g_ExtVelZ + vz, -18.0f, 18.0f);
        if (vy > 0.0f)
        {
            FLOAT targetVy = (g_JumpVel > vy) ? g_JumpVel : vy;
            g_JumpVel = ClampF(targetVy, 0.0f, 16.0f);
            if (g_JumpZ < 0.02f) g_JumpZ = 0.02f;
        }
    }

    void AddCameraShake(FLOAT intensity)
    {
        if (intensity <= 0.0f) return;
        g_CamShake = ClampF(g_CamShake + intensity, 0.0f, 1.0f);
    }

    void RenderViewmodel(const XMMATRIX& camWorld, const XMMATRIX& vmProj, FLOAT nowSec)
    {
        // Figure-8 walk bob scaled by horizontal velocity & damped in ADS
        FLOAT bobAmp  = g_MoveSpeedRatio * LerpF(1.0f, 0.12f, g_AdsBlend) * g_FeelScale;
        FLOAT bobX    = sinf(g_WalkBobTimer) * 0.014f * bobAmp;
        FLOAT bobY    = (sinf(g_WalkBobTimer * 2.0f) * 0.0085f - fabsf(sinf(g_WalkBobTimer)) * 0.0045f) * bobAmp;
        FLOAT breathY = sinf(nowSec * 1.6f) * 0.003f * LerpF(1.0f, 0.25f, g_AdsBlend);

        // Reload animation (smoothstep tilt, mag pull/seat, bolt rack & settle click)
        FLOAT reloadDipX = 0.0f, reloadDipY = 0.0f, reloadPitch = 0.0f, reloadYaw = 0.0f, reloadRoll = 0.0f;
        FLOAT magDropY = 0.0f, reloadBoltZ = 0.0f;
        if (g_IsReloading)
        {
            FLOAT t = ClampF(1.0f - (g_ReloadEndTime - nowSec) / g_ReloadDuration, 0.0f, 1.0f);
            FLOAT blendEnvelope = (t < 0.18f)
                ? SmoothStep01(t / 0.18f)
                : ((t > 0.84f) ? SmoothStep01((1.0f - t) / 0.16f) : 1.0f);

            reloadDipX  = -0.065f * blendEnvelope;
            reloadDipY  = -0.155f * blendEnvelope;
            reloadPitch =  0.36f  * blendEnvelope;
            reloadYaw   = -0.18f  * blendEnvelope;
            reloadRoll  =  0.52f  * blendEnvelope;

            if (t >= 0.18f && t <= 0.64f)
            {
                FLOAT mPhase = (t - 0.18f) / 0.46f;
                magDropY = -0.25f * sinf(mPhase * 3.1415926f);
            }
            if (t >= 0.60f && t <= 0.68f)
            {
                FLOAT seatPhase = (t - 0.60f) / 0.08f;
                reloadDipY += 0.016f * sinf(seatPhase * 3.1415926f);
            }
            if (t >= 0.68f && t <= 0.84f)
            {
                FLOAT rPhase = (t - 0.68f) / 0.16f;
                FLOAT rack = sinf(rPhase * 3.1415926f);
                reloadDipY  += 0.020f * rack;
                reloadBoltZ  = -0.095f * rack;
            }
            if (t >= 0.84f)
            {
                FLOAT endSnap = sinf(((t - 0.84f) / 0.16f) * 3.1415926f);
                reloadPitch -= 0.055f * endSnap;
                reloadDipY  += 0.012f * endSnap;
            }
        }

        // Bolt throw gesture (RB, 0.28s)
        FLOAT boltOffX = 0.0f, boltOffY = 0.0f, boltOffZ = 0.0f;
        FLOAT boltPitch = 0.0f, boltYaw = 0.0f, boltRoll = 0.0f;
        if (g_BoltThrowTimer > 0.0f)
        {
            FLOAT u     = ClampF(1.0f - (g_BoltThrowTimer / BOLT_ANIM_DURATION), 0.0f, 1.0f);
            FLOAT dip   = sinf(u * 3.1415926f);
            FLOAT flick = sinf(ClampF((u - 0.22f) / 0.56f, 0.0f, 1.0f) * 3.1415926f);
            boltOffX  =  0.085f * dip - 0.045f * flick;
            boltOffY  = -0.140f * dip;
            boltOffZ  = -0.050f * dip + 0.060f * flick;
            boltPitch =  0.28f  * dip - 0.16f  * flick;
            boltYaw   =  0.22f  * dip;
            boltRoll  = -0.36f  * dip;
        }

        // Weapon switch dip animation (D-Pad Left/Right, 0.30s)
        FLOAT switchOffY  = 0.0f;
        FLOAT switchPitch = 0.0f;
        FLOAT switchRoll  = 0.0f;
        if (g_SwitchTimer > 0.0f)
        {
            FLOAT swU = ClampF(1.0f - (g_SwitchTimer / SWITCH_DURATION), 0.0f, 1.0f);
            FLOAT dip = sinf(swU * 3.1415926f);
            switchOffY  = -0.26f * dip;
            switchPitch =  0.44f * dip;
            switchRoll  = -0.22f * dip;
        }

        FLOAT ax = LerpF(0.22f, 0.00f, g_AdsBlend) + g_SwayX + bobX - 0.04f * g_SprintBlend + reloadDipX + boltOffX;
        FLOAT ay = LerpF(-0.21f, -0.070f, g_AdsBlend) + g_SwayY + bobY + breathY + reloadDipY - 0.05f * g_SprintBlend + boltOffY + switchOffY;
        FLOAT az = LerpF(0.45f, 0.35f, g_AdsBlend) + g_VmKickZ + boltOffZ;

        XMMATRIX viewRoot = XMMatrixRotationRollPitchYaw(
            -g_RecoilPitch * 1.35f - g_VmKickPitch + g_SwayPitch + 0.22f * g_SprintBlend + reloadPitch + boltPitch + switchPitch,
            LerpF(-0.025f, 0.0f, g_AdsBlend) + g_SwayYaw - 0.38f * g_SprintBlend + reloadYaw + boltYaw,
            LerpF(0.025f, 0.0f, g_AdsBlend) + g_StrafeRoll + g_VmKickRoll + reloadRoll + boltRoll + switchRoll
        ) * XMMatrixTranslation(ax, ay, az);

        const XMFLOAT4 steel(0.24f, 0.25f, 0.27f, 0.3f);
        const XMFLOAT4 sightSteel(0.25f, 0.26f, 0.28f, 0.0f);
        const XMFLOAT4 darkMetal(0.12f, 0.13f, 0.14f, 0.2f);
        const XMFLOAT4 wood(0.76f, 0.64f, 0.50f, 0.4f);
        const XMFLOAT4 bakelite(0.54f, 0.24f, 0.12f, 0.3f);
        const XMFLOAT4 brass(0.86f, 0.70f, 0.28f, 0.2f);
        const XMFLOAT4 shellRed(0.68f, 0.14f, 0.12f, 0.2f);
        const XMFLOAT4 flashCol(1.0f, 0.85f, 0.32f, 0.0f);

        if (g_ActiveWeapon == WEAPON_BM16)
        {
            FLOAT breakEnv = 0.0f;
            if (g_IsReloading)
            {
                FLOAT rt = ClampF(1.0f - (g_ReloadEndTime - nowSec) / g_ReloadDuration, 0.0f, 1.0f);
                breakEnv = (rt < 0.20f)
                    ? SmoothStep01(rt / 0.20f)
                    : ((rt > 0.82f) ? SmoothStep01((1.0f - rt) / 0.18f) : 1.0f);
            }

            // Sawed-off wooden grip stock & steel receiver breech
            Renderer360::DrawViewmodelCube(XMMatrixScaling(0.052f, 0.068f, 0.22f) * XMMatrixRotationX(-0.36f) * XMMatrixTranslation(0.0f, -0.056f, -0.155f) * viewRoot, camWorld, vmProj, wood, TEX_WOOD, 1.0f, 1.0f, false);
            Renderer360::DrawViewmodelCube(XMMatrixScaling(0.072f, 0.066f, 0.15f) * XMMatrixTranslation(0.0f, 0.008f, -0.02f) * viewRoot, camWorld, vmProj, steel, TEX_WHITE, 1.0f, 1.0f, false);
            // Dual external hammers + top locking lever
            Renderer360::DrawViewmodelCube(XMMatrixScaling(0.012f, 0.032f, 0.020f) * XMMatrixRotationX(-0.45f) * XMMatrixTranslation(-0.020f, 0.048f, -0.065f) * viewRoot, camWorld, vmProj, darkMetal, TEX_WHITE, 1.0f, 1.0f, false);
            Renderer360::DrawViewmodelCube(XMMatrixScaling(0.012f, 0.032f, 0.020f) * XMMatrixRotationX(-0.45f) * XMMatrixTranslation( 0.020f, 0.048f, -0.065f) * viewRoot, camWorld, vmProj, darkMetal, TEX_WHITE, 1.0f, 1.0f, false);
            Renderer360::DrawViewmodelCube(XMMatrixScaling(0.014f, 0.012f, 0.055f) * XMMatrixTranslation(0.0f, 0.046f, -0.035f) * viewRoot, camWorld, vmProj, darkMetal, TEX_WHITE, 1.0f, 1.0f, false);

            // Hinged twin side-by-side sawed-off barrels + wooden forend
            XMMATRIX barrelPivot = XMMatrixRotationX(0.55f * breakEnv) * XMMatrixTranslation(0.0f, 0.014f, 0.055f) * viewRoot;
            Renderer360::DrawViewmodelCube(XMMatrixScaling(0.032f, 0.034f, 0.36f) * XMMatrixTranslation(-0.021f, 0.010f, 0.18f) * barrelPivot, camWorld, vmProj, darkMetal, TEX_WHITE, 1.0f, 1.0f, false);
            Renderer360::DrawViewmodelCube(XMMatrixScaling(0.032f, 0.034f, 0.36f) * XMMatrixTranslation( 0.021f, 0.010f, 0.18f) * barrelPivot, camWorld, vmProj, darkMetal, TEX_WHITE, 1.0f, 1.0f, false);
            // Sighting rib & brass front bead
            Renderer360::DrawViewmodelCube(XMMatrixScaling(0.018f, 0.008f, 0.35f) * XMMatrixTranslation(0.0f, 0.028f, 0.175f) * barrelPivot, camWorld, vmProj, steel, TEX_WHITE, 1.0f, 1.0f, false);
            Renderer360::DrawViewmodelCube(XMMatrixScaling(0.008f, 0.010f, 0.008f) * XMMatrixTranslation(0.0f, 0.036f, 0.345f) * barrelPivot, camWorld, vmProj, brass, TEX_WHITE, 1.0f, 1.0f, false);
            // Wooden forend
            Renderer360::DrawViewmodelCube(XMMatrixScaling(0.068f, 0.038f, 0.19f) * XMMatrixTranslation(0.0f, -0.018f, 0.11f) * barrelPivot, camWorld, vmProj, wood, TEX_WOOD, 1.0f, 1.0f, false);

            // Visible 12-gauge shells when breech is broken open
            if (breakEnv > 0.25f)
            {
                Renderer360::DrawViewmodelCube(XMMatrixScaling(0.022f, 0.022f, 0.075f) * XMMatrixTranslation(-0.021f, 0.010f, 0.02f) * barrelPivot, camWorld, vmProj, shellRed, TEX_WHITE, 1.0f, 1.0f, false);
                Renderer360::DrawViewmodelCube(XMMatrixScaling(0.022f, 0.022f, 0.075f) * XMMatrixTranslation( 0.021f, 0.010f, 0.02f) * barrelPivot, camWorld, vmProj, shellRed, TEX_WHITE, 1.0f, 1.0f, false);
                Renderer360::DrawViewmodelCube(XMMatrixScaling(0.023f, 0.023f, 0.018f) * XMMatrixTranslation(-0.021f, 0.010f, -0.020f) * barrelPivot, camWorld, vmProj, brass, TEX_WHITE, 1.0f, 1.0f, false);
                Renderer360::DrawViewmodelCube(XMMatrixScaling(0.023f, 0.023f, 0.018f) * XMMatrixTranslation( 0.021f, 0.010f, -0.020f) * barrelPivot, camWorld, vmProj, brass, TEX_WHITE, 1.0f, 1.0f, false);
            }

            if (nowSec <= g_MuzzleFlashEnd)
            {
                XMMATRIX flashMat = XMMatrixRotationZ(nowSec * 41.0f) * XMMatrixTranslation(0.0f, 0.012f, 0.42f) * barrelPivot;
                Renderer360::DrawViewmodelCube(XMMatrixScaling(0.38f, 0.055f, 0.14f) * flashMat, camWorld, vmProj, flashCol, TEX_WHITE, 1.0f, 1.0f, true);
                Renderer360::DrawViewmodelCube(XMMatrixScaling(0.055f, 0.34f, 0.14f) * flashMat, camWorld, vmProj, flashCol, TEX_WHITE, 1.0f, 1.0f, true);
            }
            return;
        }

        XMMATRIX akViewRoot = viewRoot;

        FLOAT totalBoltZ = g_BoltBackZ + reloadBoltZ;

        // Receiver + dust cover + textured wooden buttstock stub
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.056f, 0.072f, 0.28f) * akViewRoot, camWorld, vmProj, steel, TEX_WHITE, 1.0f, 1.0f, false);
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.050f, 0.022f, 0.25f) * XMMatrixTranslation(0, 0.044f, -0.01f) * akViewRoot, camWorld, vmProj, darkMetal, TEX_WHITE, 1.0f, 1.0f, false);
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.042f, 0.088f, 0.16f) * XMMatrixTranslation(0, -0.018f, -0.20f) * akViewRoot, camWorld, vmProj, wood, TEX_WOOD, 1.0f, 1.0f, false);

        // Reciprocating Bolt Carrier + Charging Handle
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.014f, 0.024f, 0.11f) * XMMatrixTranslation(0.026f, 0.022f, 0.03f + totalBoltZ) * akViewRoot, camWorld, vmProj, darkMetal, TEX_WHITE, 1.0f, 1.0f, false);
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.034f, 0.014f, 0.016f) * XMMatrixTranslation(0.045f, 0.022f, 0.06f + totalBoltZ) * akViewRoot, camWorld, vmProj, steel, TEX_WHITE, 1.0f, 1.0f, false);

        // Rear iron sight block + posts
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.036f, 0.024f, 0.055f) * XMMatrixTranslation(0, 0.056f, 0.115f) * akViewRoot, camWorld, vmProj, darkMetal, TEX_WHITE, 1.0f, 1.0f, false);
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.008f, 0.012f, 0.020f) * XMMatrixTranslation(-0.012f, 0.072f, 0.105f) * akViewRoot, camWorld, vmProj, sightSteel, TEX_WHITE, 1.0f, 1.0f, false);
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.008f, 0.012f, 0.020f) * XMMatrixTranslation( 0.012f, 0.072f, 0.105f) * akViewRoot, camWorld, vmProj, sightSteel, TEX_WHITE, 1.0f, 1.0f, false);

        // Pistol grip + animated curved 30-rd bakelite magazine
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.036f, 0.115f, 0.044f) * XMMatrixRotationX(-0.38f) * XMMatrixTranslation(0, -0.082f, -0.085f) * akViewRoot, camWorld, vmProj, bakelite, TEX_WHITE, 1.0f, 1.0f, false);
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.034f, 0.125f, 0.066f) * XMMatrixRotationX(0.24f) * XMMatrixTranslation(0, -0.10f + magDropY, 0.075f) * akViewRoot, camWorld, vmProj, bakelite, TEX_WHITE, 1.0f, 1.0f, false);
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.033f, 0.110f, 0.064f) * XMMatrixRotationX(0.48f) * XMMatrixTranslation(0, -0.19f + magDropY, 0.112f) * akViewRoot, camWorld, vmProj, bakelite, TEX_WHITE, 1.0f, 1.0f, false);

        // Textured wooden handguard (lower + upper)
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.052f, 0.048f, 0.185f) * XMMatrixTranslation(0, -0.004f, 0.225f) * akViewRoot, camWorld, vmProj, wood, TEX_WOOD, 1.0f, 1.0f, false);
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.044f, 0.032f, 0.155f) * XMMatrixTranslation(0,  0.034f, 0.215f) * akViewRoot, camWorld, vmProj, wood, TEX_WOOD, 1.0f, 1.0f, false);

        // Gas tube, barrel, hooded front sight & DTK muzzle brake
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.020f, 0.020f, 0.22f) * XMMatrixTranslation(0, 0.038f, 0.28f) * akViewRoot, camWorld, vmProj, darkMetal, TEX_WHITE, 1.0f, 1.0f, false);
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.020f, 0.020f, 0.38f) * XMMatrixTranslation(0, 0.010f, 0.36f) * akViewRoot, camWorld, vmProj, darkMetal, TEX_WHITE, 1.0f, 1.0f, false);
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.024f, 0.040f, 0.028f) * XMMatrixTranslation(0, 0.032f, 0.485f) * akViewRoot, camWorld, vmProj, darkMetal, TEX_WHITE, 1.0f, 1.0f, false);
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.004f, 0.026f, 0.014f) * XMMatrixTranslation(-0.011f, 0.062f, 0.485f) * akViewRoot, camWorld, vmProj, sightSteel, TEX_WHITE, 1.0f, 1.0f, false);
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.004f, 0.026f, 0.014f) * XMMatrixTranslation( 0.011f, 0.062f, 0.485f) * akViewRoot, camWorld, vmProj, sightSteel, TEX_WHITE, 1.0f, 1.0f, false);
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.004f, 0.022f, 0.004f) * XMMatrixTranslation( 0.000f, 0.059f, 0.485f) * akViewRoot, camWorld, vmProj, sightSteel, TEX_WHITE, 1.0f, 1.0f, false);
        Renderer360::DrawViewmodelCube(XMMatrixScaling(0.027f, 0.027f, 0.084f) * XMMatrixTranslation(0, 0.010f, 0.56f) * akViewRoot, camWorld, vmProj, steel, TEX_WHITE, 1.0f, 1.0f, false);

        if (nowSec <= g_MuzzleFlashEnd)
        {
            XMMATRIX flashMat = XMMatrixRotationZ(nowSec * 37.0f) * XMMatrixTranslation(0.0f, 0.010f, 0.64f) * akViewRoot;
            Renderer360::DrawViewmodelCube(XMMatrixScaling(0.24f, 0.030f, 0.08f) * flashMat, camWorld, vmProj, flashCol, TEX_WHITE, 1.0f, 1.0f, true);
            Renderer360::DrawViewmodelCube(XMMatrixScaling(0.030f, 0.24f, 0.08f) * flashMat, camWorld, vmProj, flashCol, TEX_WHITE, 1.0f, 1.0f, true);
        }
    }

    const XMFLOAT3& GetPos() { return g_PlayerPos; }

    void Teleport(FLOAT x, FLOAT y, FLOAT z, FLOAT yaw)
    {
        g_PlayerPos = XMFLOAT3(x, y, z);
        g_Yaw       = yaw;
        g_Pitch     = 0.0f;
        g_MoveVelX  = 0.0f;
        g_MoveVelZ  = 0.0f;
        g_ExtVelX   = 0.0f;
        g_ExtVelZ   = 0.0f;
        g_JumpZ     = 0.0f;
        g_JumpVel   = 0.0f;
    }

    XMFLOAT3& GetMutablePos() { return g_PlayerPos; }
    FLOAT GetFinalPitch() { return ClampF(g_Pitch - g_RecoilPitch * g_FeelScale, -1.4f, 1.4f); }
    FLOAT GetFinalYaw()   { return g_Yaw + g_RecoilYaw * g_FeelScale; }
    FLOAT GetFovDeg()     { return LerpF(65.0f, 48.0f, g_AdsBlend); }

    void GetCameraOffsets(FLOAT& outY, FLOAT& outLateral, FLOAT& outPitch, FLOAT& outRoll)
    {
        FLOAT shakeAmt   = g_CamShake * g_CamShake;
        FLOAT shakeY     = sinf(g_CamShakePhase) * 0.075f * shakeAmt;
        FLOAT shakeLat   = cosf(g_CamShakePhase * 1.37f) * 0.085f * shakeAmt;
        FLOAT shakePitch = sinf(g_CamShakePhase * 1.19f) * 0.045f * shakeAmt;
        FLOAT shakeRoll  = cosf(g_CamShakePhase * 1.53f) * 0.065f * shakeAmt;

        outY       = (g_CamBobY + g_LandDip) * g_FeelScale + shakeY;
        outLateral = g_CamBobLat * g_FeelScale + shakeLat;
        outPitch   = g_CamBobPitch * g_FeelScale + shakePitch;
        outRoll    = (g_CamStrafeRoll + g_CamBobRoll) * g_FeelScale + shakeRoll;
    }

    // Weapon feel gate (0..1): see g_FeelScale
    void SetFeelScale(FLOAT scale)
    {
        g_FeelScale = ClampF(scale, 0.0f, 1.0f);
    }
    bool  IsDead()        { return g_IsDead; }
    bool  IsFlashlightOn(){ return g_FlashlightOn; }
    bool  IsMuzzleFlashActive(FLOAT nowSec) { return (nowSec <= g_MuzzleFlashEnd); }

    bool  AddMedkit()
    {
        if (g_MedkitCount >= MAX_MEDKITS) return false;
        g_MedkitCount++;
        return true;
    }
    bool  CanAddMedkit()         { return (g_MedkitCount < MAX_MEDKITS); }
    int   GetMedkitCount()       { return g_MedkitCount; }
    void  SetArtifactMedusa(bool owned) { g_HasMedusa = owned; }
    void  SetArtifactVyvert(bool owned) { g_HasVyvert = owned; }
    bool  HasArtifactMedusa()           { return g_HasMedusa; }
    bool  HasArtifactVyvert()           { return g_HasVyvert; }
    int   GetRubles()                   { return g_Rubles; }
    void  AddRubles(int amount)         { if (amount > 0) g_Rubles += amount; }
    bool  SpendRubles(int amount)
    {
        if (amount <= 0 || g_Rubles < amount) return false;
        g_Rubles -= amount;
        return true;
    }
    void  AddAkAmmo(int count)          { if (count > 0) g_AmmoReserve += count; }
    void  AddBmAmmo(int count)          { if (count > 0) g_BmAmmoReserve += count; }
    int   GetActiveWeaponId()           { return (int)g_ActiveWeapon; }

    // --- Save / load (flat stat snapshot; Teleport + SetPitch restore the placement) ---
    void GetSaveStats(SaveStats& out)
    {
        out.health         = g_Health;
        out.stamina        = g_Stamina;
        out.weapon         = (int)g_ActiveWeapon;
        out.akAmmoInMag    = g_AmmoInMag;
        out.akAmmoReserve  = g_AmmoReserve;
        out.bmAmmoInMag    = g_BmAmmoInMag;
        out.bmAmmoReserve  = g_BmAmmoReserve;
        out.medkits        = g_MedkitCount;
        out.rubles         = g_Rubles;
        out.flashlight     = g_FlashlightOn;
        out.medusa         = g_HasMedusa;
        out.vyvert         = g_HasVyvert;
    }

    void SetSaveStats(const SaveStats& in)
    {
        WeaponId w  = (in.weapon == WEAPON_BM16) ? WEAPON_BM16 : WEAPON_AK74;
        g_Health        = ClampF(in.health, 1.0f, g_MaxHealth);
        g_Stamina       = ClampF(in.stamina, 0.0f, g_MaxStamina);
        g_ActiveWeapon  = w;
        g_TargetWeapon  = w;
        g_SwitchTimer   = 0.0f;
        g_IsReloading   = false;
        g_AdsBlend      = 0.0f;
        g_AmmoInMag     = (in.akAmmoInMag  < 0) ? 0 : ((in.akAmmoInMag  > g_MagSize)   ? g_MagSize   : in.akAmmoInMag);
        g_AmmoReserve   = (in.akAmmoReserve < 0) ? 0 : in.akAmmoReserve;
        g_BmAmmoInMag   = (in.bmAmmoInMag  < 0) ? 0 : ((in.bmAmmoInMag  > g_BmMagSize) ? g_BmMagSize : in.bmAmmoInMag);
        g_BmAmmoReserve = (in.bmAmmoReserve < 0) ? 0 : in.bmAmmoReserve;
        g_MedkitCount   = (in.medkits < 0) ? 0 : ((in.medkits > MAX_MEDKITS) ? MAX_MEDKITS : in.medkits);
        g_Rubles        = (in.rubles < 0) ? 0 : in.rubles;
        g_FlashlightOn  = in.flashlight;
        g_HasMedusa     = in.medusa;
        g_HasVyvert     = in.vyvert;
    }

    void SetPitch(FLOAT pitch) { g_Pitch = ClampF(pitch, -1.4f, 1.4f); }
    void SetDead(bool dead) { g_IsDead = dead; }

    void FillHud(Hud360::HudState& hs)
    {
        hs.health            = g_Health;
        hs.maxHealth         = g_MaxHealth;
        hs.stamina           = g_Stamina;
        hs.maxStamina        = g_MaxStamina;
        hs.rubles            = g_Rubles;
        hs.weaponId          = (int)g_ActiveWeapon;
        hs.ammoInMag         = (g_ActiveWeapon == WEAPON_BM16) ? g_BmAmmoInMag   : g_AmmoInMag;
        hs.magSize           = (g_ActiveWeapon == WEAPON_BM16) ? g_BmMagSize     : g_MagSize;
        hs.ammoReserve       = (g_ActiveWeapon == WEAPON_BM16) ? g_BmAmmoReserve : g_AmmoReserve;
        hs.medkitCount       = g_MedkitCount;
        hs.medkitMax         = MAX_MEDKITS;
        hs.healFlashAlpha    = g_HealFlashAlpha;
        hs.hasMedusa         = g_HasMedusa;
        hs.hasVyvert         = g_HasVyvert;
        hs.isReloading       = g_IsReloading;
        hs.flashlightOn      = g_FlashlightOn;
        hs.isDead            = g_IsDead;
        hs.adsBlend          = g_AdsBlend;
        hs.sprintBlend       = g_SprintBlend;
        hs.kickBackZ         = g_KickBackZ;
        hs.hitMarkerTimer    = g_HitMarkerTimer;
        hs.hitMarkerHeadshot = g_HitMarkerHeadshot;
        hs.damageFlashAlpha  = g_DamageFlashAlpha;
        hs.playerPos         = g_PlayerPos;
        // crosshair spread: spread heat + running (from the hip)
        hs.spreadHeat        = ClampF(g_SpreadHeat + 0.35f * g_MoveSpeedRatio * (1.0f - g_AdsBlend), 0.0f, 1.5f);
        hs.playerYaw         = g_Yaw;
        hs.lockActive        = (g_LockedEnemyIdx >= 0);
    }
}
