// ============================================================================
// Viewmodel360.cpp — First-Person Viewmodel Controller (zero-alloc, no EDRAM cost)
// ============================================================================

#include <xtl.h>
#include <math.h>
#include "Engine/Viewmodel360.h"
#include "Engine/Log360.h"

namespace Viewmodel360
{
    static const char* VM_PATH_PM = "game:\\Data\\Assets\\Viewmodels\\pm.m360";
    static const char* VM_PATH_AK = "game:\\Data\\Assets\\Viewmodels\\ak.m360";

    static WeaponSlot g_Slot       = VM_AK;
    static bool       g_MeshMode   = false;
    static bool       g_Visible    = true;
    static bool       g_Sprinting  = false;

    static FLOAT g_Time        = 0.0f;
    static FLOAT g_BobPhase    = 0.0f;
    static FLOAT g_EquipBlend  = 1.0f; // 0 = lowered, 1 = raised
    static FLOAT g_SprintBlend = 0.0f;
    static FLOAT g_SwayX       = 0.0f;
    static FLOAT g_SwayY       = 0.0f;
    static FLOAT g_RecoilZ     = 0.0f;
    static FLOAT g_RecoilPitch = 0.0f;
    static FLOAT g_ReloadTimer = 0.0f;
    static FLOAT g_ReloadDur   = 1.8f;
    static FLOAT g_LandKickY   = 0.0f;

    static bool FileExists(const char* path)
    {
        if (!path || !path[0]) return false;
        DWORD attr = GetFileAttributesA(path);
        return (attr != 0xFFFFFFFFu) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
    }

    static const char* SlotName(WeaponSlot s)
    {
        if (s == VM_NONE) return "none";
        if (s == VM_PM)   return "pm";
        return "ak";
    }

    void Init()
    {
        bool hasPm = FileExists(VM_PATH_PM);
        bool hasAk = FileExists(VM_PATH_AK);
        g_MeshMode    = (hasPm || hasAk);
        g_Slot        = VM_AK;
        g_Visible     = true;
        g_Sprinting   = false;
        g_EquipBlend  = 1.0f;
        g_SprintBlend = 0.0f;
        g_SwayX       = 0.0f;
        g_SwayY       = 0.0f;
        g_RecoilZ     = 0.0f;
        g_RecoilPitch = 0.0f;
        g_ReloadTimer = 0.0f;
        g_LandKickY   = 0.0f;

        Log360::Write("[VM] Initialized (mode=%s, slot=%s)",
            g_MeshMode ? "mesh" : "procedural",
            SlotName(g_Slot));
    }

    void Shutdown()
    {
        g_Visible = false;
    }

    void SetSlot(WeaponSlot slot)
    {
        if ((int)slot < 0 || slot >= VM_COUNT) return;
        if (g_Slot != slot)
        {
            g_Slot = slot;
            g_EquipBlend = 0.0f;
            g_ReloadTimer = 0.0f;
        }
    }

    void CycleSlot()
    {
        int next = ((int)g_Slot + 1) % (int)VM_COUNT;
        SetSlot((WeaponSlot)next);
    }

    WeaponSlot GetSlot()
    {
        return g_Slot;
    }

    void TriggerRecoil(FLOAT strength)
    {
        if (g_ReloadTimer > 0.0f) return; // block firing kick during reload
        g_RecoilZ     += 0.045f * strength;
        g_RecoilPitch += 0.055f * strength;
        if (g_RecoilZ > 0.12f) g_RecoilZ = 0.12f;
        if (g_RecoilPitch > 0.18f) g_RecoilPitch = 0.18f;
    }

    void TriggerReload(FLOAT durationSec)
    {
        if (g_Slot == VM_NONE || g_ReloadTimer > 0.0f) return;
        if (durationSec < 0.5f) durationSec = 0.5f;
        g_ReloadDur   = durationSec;
        g_ReloadTimer = durationSec;
    }

    void TriggerLand(FLOAT impactSpeed)
    {
        if (impactSpeed < 0.1f) impactSpeed = 0.1f;
        if (impactSpeed > 2.5f) impactSpeed = 2.5f;
        g_LandKickY = -0.055f * impactSpeed;
    }

    bool IsReloading()
    {
        return (g_ReloadTimer > 0.0f);
    }

    void SetVisible(bool visible)
    {
        g_Visible = visible;
    }

    void SetSprinting(bool sprinting)
    {
        g_Sprinting = sprinting;
    }

    void Update(FLOAT dt, FLOAT moveSpeed, FLOAT lookDeltaX, FLOAT lookDeltaY)
    {
        g_Time += dt;

        // Smooth equip/holster transition
        const FLOAT target = g_Visible ? 1.0f : 0.0f;
        FLOAT step = dt * 6.5f;
        if (step > 1.0f) step = 1.0f;
        g_EquipBlend += (target - g_EquipBlend) * step;

        // Sprint blend (lowers & tilts weapon slightly)
        const FLOAT sprTarget = (g_Sprinting && moveSpeed > 1.5f) ? 1.0f : 0.0f;
        FLOAT sprStep = dt * 7.0f;
        if (sprStep > 1.0f) sprStep = 1.0f;
        g_SprintBlend += (sprTarget - g_SprintBlend) * sprStep;

        // Walk bobbing phase proportional to horizontal speed
        if (moveSpeed > 0.2f)
        {
            g_BobPhase += dt * (4.2f + moveSpeed * 0.9f);
        }

        // Weapon sway from camera rotation delta
        FLOAT tx = -lookDeltaX * 0.018f;
        FLOAT ty = -lookDeltaY * 0.014f;
        if (tx >  0.05f) tx =  0.05f;
        if (tx < -0.05f) tx = -0.05f;
        if (ty >  0.04f) ty =  0.04f;
        if (ty < -0.04f) ty = -0.04f;
        FLOAT swayLerp = dt * 10.0f;
        if (swayLerp > 1.0f) swayLerp = 1.0f;
        g_SwayX += (tx - g_SwayX) * swayLerp;
        g_SwayY += (ty - g_SwayY) * swayLerp;

        // Recoil & land kick recovery
        FLOAT recDecay = dt * 12.0f;
        if (recDecay > 1.0f) recDecay = 1.0f;
        g_RecoilZ     *= (1.0f - recDecay);
        g_RecoilPitch *= (1.0f - recDecay);

        FLOAT landDecay = dt * 8.5f;
        if (landDecay > 1.0f) landDecay = 1.0f;
        g_LandKickY   *= (1.0f - landDecay);

        // Reload timer
        if (g_ReloadTimer > 0.0f)
        {
            g_ReloadTimer -= dt;
            if (g_ReloadTimer < 0.0f) g_ReloadTimer = 0.0f;
        }
    }

    FLOAT ComputeHeadBobY(FLOAT nowSec, FLOAT moveSpeed, bool active)
    {
        if (!active || moveSpeed < 0.2f) return 0.0f;
        FLOAT amp = 0.025f * (moveSpeed / 4.2f);
        if (amp > 0.045f) amp = 0.045f;
        return sinf(nowSec * (6.5f + moveSpeed * 0.8f)) * amp;
    }

    void BuildViewmodelProjection(FLOAT aspect, XMMATRIX& outProj)
    {
        outProj = XMMatrixPerspectiveFovLH(XMConvertToRadians(60.0f), aspect, 0.03f, 2.5f);
    }

    void GetViewmodelViewport(UINT screenW, UINT screenH, D3DVIEWPORT9& outVp)
    {
        outVp.X      = 0;
        outVp.Y      = 0;
        outVp.Width  = screenW;
        outVp.Height = screenH;
        outVp.MinZ   = 0.0f;
        outVp.MaxZ   = 0.1f;
    }

    void GetLocalOffset(FLOAT& outX, FLOAT& outY, FLOAT& outZ, FLOAT& outPitch, FLOAT& outYaw)
    {
        const FLOAT idleX = sinf(g_Time * 1.3f) * 0.004f;
        const FLOAT idleY = cosf(g_Time * 2.1f) * 0.005f;
        // Figure-8 walk bob (horizontal 1x, vertical 2x frequency)
        const FLOAT bobX  = sinf(g_BobPhase) * 0.014f;
        const FLOAT bobY  = sinf(g_BobPhase * 2.0f) * 0.010f;
        const FLOAT dropY = (1.0f - g_EquipBlend) * -0.22f;

        // Reload dip & roll curve
        FLOAT reloadDip = 0.0f;
        FLOAT reloadYaw = 0.0f;
        if (g_ReloadTimer > 0.0f && g_ReloadDur > 0.01f)
        {
            const FLOAT phase = sinf((g_ReloadTimer / g_ReloadDur) * 3.14159265f);
            reloadDip = -0.14f * phase;
            reloadYaw = -0.28f * phase;
        }

        outX     = idleX + bobX + g_SwayX - 0.06f * g_SprintBlend;
        outY     = idleY + bobY + g_SwayY + dropY + reloadDip + g_LandKickY - 0.045f * g_SprintBlend;
        outZ     = -g_RecoilZ;
        outPitch = g_RecoilPitch - 0.18f * g_SprintBlend;
        outYaw   = g_SwayX * 0.6f + reloadYaw + 0.24f * g_SprintBlend;
    }
}
