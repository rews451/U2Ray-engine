#pragma once
#include <xtl.h>
#include <xboxmath.h>

namespace Cutscene360
{
    void StartIntro();
    void SkipIntro();
    bool IsActive();

    // Advances intro timeline; returns false when finished/skipped.
    bool Update(FLOAT dt);

    // Evaluates smoothstep-interpolated camera pose, fade alpha (0=black, 1=clear),
    // and current Sidorovich subtitle line (NULL if none).
    void EvaluateCamera(XMFLOAT3& outPos, XMFLOAT3& outTarget, FLOAT& outFadeAlpha);
    const char* GetCurrentSubtitle();
}
