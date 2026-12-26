// ============================================================================
// Input360.cpp — XInput Poll, Radial Deadzones & Trigger Hysteresis
// - Zero heap allocations
// - Matches exact radial curve and Schmitt-trigger hysteresis
// ============================================================================

#include <xtl.h>
#include <math.h>
#include "Engine/Input360.h"

namespace Input360
{
    static XINPUT_STATE g_CurrState;
    static WORD         g_PrevButtons     = 0;
    static WORD         g_CurrButtons     = 0;
    static WORD         g_SuppressButtons = 0;
    static bool         g_Locked          = false;
    static bool         g_FireLocked      = false;
    static bool         g_Connected       = false;
    static bool         g_AimLatched      = false;
    static bool         g_FireLatched     = false;
    static bool         g_PrevFireLatched = false;

    // Rumble: one active pulse (strongest wins), counted in frames at a 60 Hz reference
    static FLOAT        g_RumbleLeft    = 0.0f;
    static FLOAT        g_RumbleRight   = 0.0f;
    static int          g_RumbleFrames  = 0;
    static WORD         g_RumbleLastL   = 0;
    static WORD         g_RumbleLastR   = 0;

    static void ApplyRadialDeadzone(SHORT rawX, SHORT rawY, FLOAT deadzoneRaw, FLOAT& outX, FLOAT& outY)
    {
        FLOAT fx = (FLOAT)rawX;
        FLOAT fy = (FLOAT)rawY;
        FLOAT mag = sqrtf(fx * fx + fy * fy);
        if (mag <= deadzoneRaw || mag < 1.0f)
        {
            outX = 0.0f;
            outY = 0.0f;
            return;
        }
        FLOAT scaled = (mag - deadzoneRaw) / (32767.0f - deadzoneRaw);
        if (scaled < 0.0f) scaled = 0.0f;
        if (scaled > 1.0f) scaled = 1.0f;
        FLOAT curved = scaled * scaled * 0.65f + scaled * 0.35f;
        outX = (fx / mag) * curved;
        outY = (fy / mag) * curved;
    }

    void Init()
    {
        Reset();
    }

    void Reset()
    {
        ZeroMemory(&g_CurrState, sizeof(g_CurrState));
        g_PrevButtons     = 0;
        g_CurrButtons     = 0;
        g_SuppressButtons = 0;
        g_Locked          = false;
        g_FireLocked      = false;
        g_Connected       = false;
        g_AimLatched      = false;
        g_FireLatched     = false;
        g_PrevFireLatched = false;
        g_RumbleLeft      = 0.0f;
        g_RumbleRight     = 0.0f;
        g_RumbleFrames    = 0;
    }

    void TriggerRumble(FLOAT left, FLOAT right, FLOAT durationSec)
    {
        if (left  < 0.0f) left  = 0.0f;
        if (left  > 1.0f) left  = 1.0f;
        if (right < 0.0f) right = 0.0f;
        if (right > 1.0f) right = 1.0f;
        if (durationSec < 0.0f) durationSec = 0.0f;

        int frames = (int)(durationSec * 60.0f + 0.5f);
        // never weaken or shorten a pulse that is already running
        if (left   < g_RumbleLeft)   left   = g_RumbleLeft;
        if (right  < g_RumbleRight)  right  = g_RumbleRight;
        if (frames < g_RumbleFrames) frames = g_RumbleFrames;
        g_RumbleLeft   = left;
        g_RumbleRight  = right;
        g_RumbleFrames = frames;
    }

    void StopRumble()
    {
        g_RumbleLeft   = 0.0f;
        g_RumbleRight  = 0.0f;
        g_RumbleFrames = 0;
        if (g_RumbleLastL != 0 || g_RumbleLastR != 0)
        {
            XINPUT_VIBRATION v;
            ZeroMemory(&v, sizeof(v));
            XInputSetState(0, &v);
            g_RumbleLastL = 0;
            g_RumbleLastR = 0;
        }
    }

    void Shutdown()
    {
        StopRumble();
    }

    // Pushes the current pulse to the motors (only when the value changes)
    static void ApplyRumble()
    {
        WORD l = 0, r = 0;
        if (g_Connected && g_RumbleFrames > 0)
        {
            g_RumbleFrames--;
            l = (WORD)(g_RumbleLeft  * 65535.0f + 0.5f);
            r = (WORD)(g_RumbleRight * 65535.0f + 0.5f);
        }
        else if (!g_Connected)
        {
            g_RumbleFrames = 0;
        }
        if (l == g_RumbleLastL && r == g_RumbleLastR) return;

        XINPUT_VIBRATION v;
        ZeroMemory(&v, sizeof(v));
        v.wLeftMotorSpeed  = l;
        v.wRightMotorSpeed = r;
        XInputSetState(0, &v);
        g_RumbleLastL = l;
        g_RumbleLastR = r;
    }

    void Update()
    {
        g_PrevButtons     = g_CurrButtons;
        g_PrevFireLatched = g_FireLatched;
        g_SuppressButtons = 0;

        XINPUT_STATE st;
        ZeroMemory(&st, sizeof(st));
        if (XInputGetState(0, &st) == ERROR_SUCCESS)
        {
            g_CurrState   = st;
            g_CurrButtons = st.Gamepad.wButtons;
            g_Connected   = true;

            // Trigger hysteresis (Schmitt trigger): eliminates mechanical jitter
            BYTE lt = st.Gamepad.bLeftTrigger;
            if (!g_AimLatched && lt > 90)      g_AimLatched = true;
            else if (g_AimLatched && lt < 35)  g_AimLatched = false;

            BYTE rt = st.Gamepad.bRightTrigger;
            if (!g_FireLatched && rt > 90)     g_FireLatched = true;
            else if (g_FireLatched && rt < 35) g_FireLatched = false;
        }
        else
        {
            ZeroMemory(&g_CurrState, sizeof(g_CurrState));
            g_CurrButtons = 0;
            g_Connected   = false;
            g_AimLatched  = false;
            g_FireLatched = false;
        }
        ApplyRumble();
    }

    bool IsConnected()
    {
        return g_Connected;
    }

    bool IsHeld(WORD buttonMask)
    {
        return (g_CurrButtons & buttonMask) != 0;
    }

    bool IsPressed(WORD buttonMask)
    {
        if (g_Locked) return false;
        return ((g_CurrButtons & buttonMask) != 0) && ((g_PrevButtons & buttonMask) == 0) &&
               ((g_SuppressButtons & buttonMask) == 0);
    }

    void SetGameplayLocked(bool locked)
    {
        g_Locked = locked;
    }

    void SetFireLocked(bool locked)
    {
        g_FireLocked = locked;
    }

    void SuppressPressed(WORD buttonMask)
    {
        g_SuppressButtons = (WORD)(g_SuppressButtons | buttonMask);
    }

    void GetMoveStick(FLOAT& outX, FLOAT& outY)
    {
        if (!g_Connected || g_Locked)
        {
            outX = 0.0f;
            outY = 0.0f;
            return;
        }
        ApplyRadialDeadzone(
            g_CurrState.Gamepad.sThumbLX,
            g_CurrState.Gamepad.sThumbLY,
            (FLOAT)XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE,
            outX, outY);
    }

    void GetLookStick(FLOAT adsBlend, FLOAT& outX, FLOAT& outY)
    {
        if (!g_Connected)
        {
            outX = 0.0f;
            outY = 0.0f;
            return;
        }
        if (g_Locked)
        {
            outX = 0.0f;
            outY = 0.0f;
            return;
        }
        FLOAT t = adsBlend;
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        FLOAT rightDz = (FLOAT)XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE * (1.0f - t) + 9600.0f * t;
        ApplyRadialDeadzone(
            g_CurrState.Gamepad.sThumbRX,
            g_CurrState.Gamepad.sThumbRY,
            rightDz,
            outX, outY);
    }

    bool IsAimHeld()
    {
        return g_AimLatched && !g_Locked;
    }

    bool IsFireHeld()
    {
        return g_FireLatched && !g_Locked && !g_FireLocked;
    }

    bool IsFirePressed()
    {
        return g_FireLatched && !g_PrevFireLatched && !g_Locked && !g_FireLocked;
    }
}
