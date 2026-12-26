#pragma once
#include <xtl.h>
#include <xboxmath.h>

namespace Viewmodel360
{
    enum WeaponSlot
    {
        VM_NONE  = 0,  // empty hands / bolt
        VM_PM    = 1,  // PM pistol
        VM_AK    = 2,  // AK-74 / shotgun
        VM_COUNT = 3
    };

    void Init();
    void Shutdown();

    void SetSlot(WeaponSlot slot);
    void CycleSlot();
    WeaponSlot GetSlot();

    void TriggerRecoil(FLOAT strength = 1.0f);
    void TriggerReload(FLOAT durationSec = 1.8f);
    void TriggerLand(FLOAT impactSpeed = 1.0f);
    bool IsReloading();

    void SetVisible(bool visible);
    void SetSprinting(bool sprinting);

    // Zero-alloc procedural update (idle, figure-8 bob, sway, sprint tilt, reload, land kick)
    void Update(FLOAT dt, FLOAT moveSpeed, FLOAT lookDeltaX, FLOAT lookDeltaY);

    // First-person camera head-bob helper (zero-alloc)
    FLOAT ComputeHeadBobY(FLOAT nowSec, FLOAT moveSpeed, bool active);

    // Anti-wall-clipping depth-range helper (MinZ=0.0, MaxZ=0.1) + short projection
    void BuildViewmodelProjection(FLOAT aspect, XMMATRIX& outProj);
    void GetViewmodelViewport(UINT screenW, UINT screenH, D3DVIEWPORT9& outVp);

    // Computes current local offset for weapon/hands prototype
    void GetLocalOffset(FLOAT& outX, FLOAT& outY, FLOAT& outZ, FLOAT& outPitch, FLOAT& outYaw);
}
