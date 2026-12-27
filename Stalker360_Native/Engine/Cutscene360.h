#pragma once
#include <xtl.h>
#include <xboxmath.h>

namespace Cutscene360
{
    void StartIntro();
    void SkipIntro();
    bool IsActive();
    bool CanSkip();
    int  GetPhase();        // 0 = Truck storm intro, 1 = Bunker wake-up
    FLOAT GetFlashAlpha();  // 0..1 cold blue-white lightning flash overlay

    // Advances intro timeline; returns false when finished/skipped.
    bool Update(FLOAT dt);

    // Evaluates camera pose and fade alpha (0=black, 1=clear).
    void EvaluateCamera(XMFLOAT3& outPos, XMFLOAT3& outTarget, FLOAT& outFadeAlpha);
    const char* GetCurrentSubtitle();
}
