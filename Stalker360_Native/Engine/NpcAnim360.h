#pragma once
#include <xtl.h>
#include <xboxmath.h>

namespace NpcAnim360
{
    static const int    MAX_NPC_SLOTS = 16;
    static const DWORD  ANIM360_MAGIC = 0x41333630u; // 'A360' Big-Endian future keyframe clip

    enum AnimState
    {
        ANIM_IDLE    = 0,
        ANIM_TALK    = 1,
        ANIM_GESTURE = 2,
        ANIM_SIT     = 3
    };

    // Lightweight keyframe pose struct prepared for future .a360 clips (PowerPC BE)
    struct AnimPose360
    {
        FLOAT bobY;
        FLOAT pitch;
        FLOAT roll;
        FLOAT yaw;
    };

    void Reset();
    void SetState(int slot, AnimState state);
    AnimState GetState(int slot);

    // Smoothly blends pose transitions and look-at yaw per frame (zero-alloc)
    void Update(int slot, FLOAT dt, FLOAT blendSpeed = 5.0f);

    // Gently turns NPC head/torso toward player, clamped to +/-45 degrees
    void UpdateLookAt(int slot, const XMFLOAT3& npcPos, const XMFLOAT3& playerPos, FLOAT baseYaw, FLOAT dt, bool inDialogue);

    // Procedural secondary motion with smooth state blend + look-at yaw offset
    void ComputeSecondaryMotion(
        int slot,
        FLOAT nowSec,
        FLOAT& outBobY,
        FLOAT& outPitch,
        FLOAT& outRoll,
        FLOAT& outYaw);
}
