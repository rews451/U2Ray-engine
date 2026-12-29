#pragma once
#include <xtl.h>

namespace Input360
{
    void  Init();
    void  Reset();
    void  Update();

    bool  IsConnected();
    bool  IsHeld(WORD buttonMask);
    bool  IsPressed(WORD buttonMask);

    // Clears the "just pressed" edge for the given buttons until the next Update()
    // (lets a menu/dialog consume a press before gameplay systems read it).
    void  SuppressPressed(WORD buttonMask);

    // Scripted sequences (intro cutscene / monologue): while locked, IsPressed(),
    // both sticks and the trigger hysteresis read as idle. IsHeld() stays live.
    void  SetGameplayLocked(bool locked);

    // Safe zones (bunker): RT reads as released while movement, look, LT and
    // buttons stay live (binoculars on LT, bolt on RB still work).
    void  SetFireLocked(bool locked);

    // Rumble (zero-alloc): one pulse, the strongest / longest request wins.
    // left / right are 0..1 motor levels, durationSec is the pulse length.
    void  TriggerRumble(FLOAT left, FLOAT right, FLOAT durationSec);
    // Motors off at once (pause, dialogue, leaving the scene).
    void  StopRumble();
    void  Shutdown();

    // Normalized sticks with radial deadzones and curved response ([-1..1])
    void  GetMoveStick(FLOAT& outX, FLOAT& outY);
    void  GetLookStick(FLOAT adsBlend, FLOAT& outX, FLOAT& outY);

    // Hysteresis Schmitt-triggered LT/RT (immune to hardware bounce/noise)
    bool  IsAimHeld();
    bool  IsFireHeld();
    bool  IsFirePressed();
}
