// ============================================================================
// NpcAnim360.cpp — Smooth NPC Animation FSM, Blend & Look-At (zero-alloc)
// ============================================================================

#include <xtl.h>
#include <math.h>
#include "Engine/NpcAnim360.h"

namespace NpcAnim360
{
    static const FLOAT MAX_LOOK_AT_RAD = 0.78539816f; // +/- 45 deg

    struct SlotData
    {
        AnimState state;
        AnimState prevState;
        FLOAT     blend;      // 0 = prevState, 1 = state
        FLOAT     lookYaw;    // current smoothed look-at offset
        FLOAT     targetYaw;  // target look-at offset
    };

    static SlotData g_Slots[MAX_NPC_SLOTS];

    static FLOAT WrapAngle(FLOAT a)
    {
        const FLOAT pi = 3.14159265f;
        while (a >  pi) a -= 2.0f * pi;
        while (a < -pi) a += 2.0f * pi;
        return a;
    }

    static void SampleState(AnimState st, FLOAT phase, AnimPose360& out)
    {
        if (st == ANIM_TALK)
        {
            out.bobY  = sinf(phase * 3.8f) * 0.014f;
            out.pitch = sinf(phase * 5.2f) * 0.025f;
            out.roll  = cosf(phase * 2.4f) * 0.020f;
            out.yaw   = sinf(phase * 3.1f) * 0.045f;
        }
        else if (st == ANIM_GESTURE)
        {
            out.bobY  = sinf(phase * 4.5f) * 0.022f;
            out.pitch = sinf(phase * 6.0f) * 0.038f;
            out.roll  = sinf(phase * 3.2f) * 0.035f;
            out.yaw   = cosf(phase * 2.8f) * 0.075f;
        }
        else if (st == ANIM_SIT)
        {
            out.bobY  = sinf(phase * 1.6f) * 0.008f;
            out.pitch = sinf(phase * 1.2f) * 0.012f;
            out.roll  = cosf(phase * 0.9f) * 0.010f;
            out.yaw   = sinf(phase * 0.7f) * 0.018f;
        }
        else // ANIM_IDLE
        {
            out.bobY  = sinf(phase * 2.0f) * 0.010f;
            out.pitch = sinf(phase * 1.5f) * 0.010f;
            out.roll  = cosf(phase * 1.1f) * 0.012f;
            out.yaw   = sinf(phase * 0.8f) * 0.020f;
        }
    }

    void Reset()
    {
        for (int i = 0; i < MAX_NPC_SLOTS; ++i)
        {
            g_Slots[i].state     = ANIM_IDLE;
            g_Slots[i].prevState = ANIM_IDLE;
            g_Slots[i].blend     = 1.0f;
            g_Slots[i].lookYaw   = 0.0f;
            g_Slots[i].targetYaw = 0.0f;
        }
    }

    void SetState(int slot, AnimState state)
    {
        if (slot < 0 || slot >= MAX_NPC_SLOTS) return;
        if (g_Slots[slot].state != state)
        {
            g_Slots[slot].prevState = g_Slots[slot].state;
            g_Slots[slot].state     = state;
            g_Slots[slot].blend     = 0.0f;
        }
    }

    AnimState GetState(int slot)
    {
        if (slot < 0 || slot >= MAX_NPC_SLOTS) return ANIM_IDLE;
        return g_Slots[slot].state;
    }

    void Update(int slot, FLOAT dt, FLOAT blendSpeed)
    {
        if (slot < 0 || slot >= MAX_NPC_SLOTS) return;
        SlotData& sd = g_Slots[slot];
        if (sd.blend < 1.0f)
        {
            sd.blend += dt * blendSpeed;
            if (sd.blend > 1.0f) sd.blend = 1.0f;
        }
        FLOAT lerp = dt * 6.0f;
        if (lerp > 1.0f) lerp = 1.0f;
        sd.lookYaw += (sd.targetYaw - sd.lookYaw) * lerp;
    }

    void UpdateLookAt(int slot, const XMFLOAT3& npcPos, const XMFLOAT3& playerPos, FLOAT baseYaw, FLOAT dt, bool inDialogue)
    {
        if (slot < 0 || slot >= MAX_NPC_SLOTS) return;
        const FLOAT dx = playerPos.x - npcPos.x;
        const FLOAT dz = playerPos.z - npcPos.z;
        const FLOAT distSq = dx * dx + dz * dz;
        const FLOAT maxDistSq = inDialogue ? (10.0f * 10.0f) : (6.5f * 6.5f);

        if (distSq > maxDistSq || distSq < 0.01f)
        {
            g_Slots[slot].targetYaw = 0.0f;
        }
        else
        {
            FLOAT desired = atan2f(dx, dz);
            FLOAT delta = WrapAngle(desired - baseYaw);
            if (delta >  MAX_LOOK_AT_RAD) delta =  MAX_LOOK_AT_RAD;
            if (delta < -MAX_LOOK_AT_RAD) delta = -MAX_LOOK_AT_RAD;
            g_Slots[slot].targetYaw = delta * (inDialogue ? 1.0f : 0.65f);
        }
        Update(slot, dt, 5.0f);
    }

    void ComputeSecondaryMotion(
        int slot,
        FLOAT nowSec,
        FLOAT& outBobY,
        FLOAT& outPitch,
        FLOAT& outRoll,
        FLOAT& outYaw)
    {
        if (slot < 0 || slot >= MAX_NPC_SLOTS)
        {
            outBobY = outPitch = outRoll = outYaw = 0.0f;
            return;
        }
        const SlotData& sd = g_Slots[slot];
        const FLOAT phase = nowSec + (FLOAT)slot * 1.73f;

        AnimPose360 p0, p1;
        SampleState(sd.prevState, phase, p0);
        SampleState(sd.state,     phase, p1);
        const FLOAT t = sd.blend;

        outBobY  = p0.bobY  + (p1.bobY  - p0.bobY)  * t;
        outPitch = p0.pitch + (p1.pitch - p0.pitch) * t;
        outRoll  = p0.roll  + (p1.roll  - p0.roll)  * t;
        outYaw   = p0.yaw   + (p1.yaw   - p0.yaw)   * t + sd.lookYaw;
    }
}
