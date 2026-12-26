#pragma once
#include <xtl.h>

namespace CordonScene
{
    enum SceneState
    {
        STATE_PLAYING      = 0,
        STATE_PAUSED       = 1,
        STATE_DEAD         = 2,
        STATE_CREDITS      = 3,
        STATE_SPLASH_INTRO = 4,
        STATE_MAIN_MENU    = 5
    };

    bool Init();
    void Reset();

    // STATE_MAIN_MENU support (thin wrappers around existing systems)
    int  FindLatestSaveSlot();       // 1..3 = newest valid slot, 0 = no valid save
    bool ContinueFromSave(int slot); // Init() + apply the validated record (intro not replayed)
    int  GetWeatherMode();           // 0 = overcast day, 1 = dusk, 2 = zone night
    void SetWeatherMode(int mode);   // from the menu: survives the following Init()/Reset()
    bool GetDebugOverlay();          // Back-key telemetry overlay state
    void SetDebugOverlay(bool on);

    void Update(FLOAT dt, FLOAT nowSec, SceneState& inOutState, bool& outWantExit);
    void Render(
        FLOAT nowSec,
        SceneState state,
        FLOAT smoothFps,
        FLOAT smoothFrameMs,
        FLOAT smoothUpdMs,
        FLOAT smoothRndMs,
        LARGE_INTEGER renderStartTick,
        DOUBLE invFreq,
        FLOAT& outRenderMs);
}
