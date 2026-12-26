// ============================================================================
// Cutscene360.cpp — Real-Time Sidorovich Bunker Intro Cutscene (zero-alloc)
// ============================================================================

#include <xtl.h>
#include "Engine/Cutscene360.h"
#include "Engine/NpcAnim360.h"
#include "Engine/Log360.h"

namespace Cutscene360
{
    static const FLOAT INTRO_DURATION = 9.0f;
    static const FLOAT FADE_IN_SEC    = 1.8f;

    static bool  g_Active = false;
    static FLOAT g_Time   = 0.0f;

    static FLOAT SmoothStep(FLOAT t)
    {
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        return t * t * (3.0f - 2.0f * t);
    }

    static FLOAT LerpF(FLOAT a, FLOAT b, FLOAT t)
    {
        return a + (b - a) * t;
    }

    void StartIntro()
    {
        g_Active = true;
        g_Time   = 0.0f;
        NpcAnim360::SetState(0, NpcAnim360::ANIM_TALK);
        Log360::Write("[CUTSCENE] Intro started");
    }

    void SkipIntro()
    {
        if (!g_Active) return;
        g_Active = false;
        NpcAnim360::SetState(0, NpcAnim360::ANIM_IDLE);
        Log360::Write("[CUTSCENE] Intro skipped");
    }

    bool IsActive()
    {
        return g_Active;
    }

    bool Update(FLOAT dt)
    {
        if (!g_Active) return false;
        g_Time += dt;

        // Switch Sidorovich animation along the monologue timeline
        if (g_Time < 4.5f)
            NpcAnim360::SetState(0, NpcAnim360::ANIM_TALK);
        else
            NpcAnim360::SetState(0, NpcAnim360::ANIM_GESTURE);

        if (g_Time >= INTRO_DURATION)
        {
            g_Active = false;
            NpcAnim360::SetState(0, NpcAnim360::ANIM_IDLE);
            Log360::Write("[CUTSCENE] Intro finished");
            return false;
        }
        return true;
    }

    void EvaluateCamera(XMFLOAT3& outPos, XMFLOAT3& outTarget, FLOAT& outFadeAlpha)
    {
        const FLOAT t = SmoothStep(g_Time / INTRO_DURATION);
        // Slow cinematic push-in inside Sidorovich's bunker toward his desk
        outPos.x = LerpF(-247.35f, -245.95f, t);
        outPos.y = LerpF(-23.00f,  -23.22f,  t);
        outPos.z = LerpF(-134.45f, -134.10f, t);

        outTarget.x = -244.20f;
        outTarget.y = -23.35f;
        outTarget.z = -134.10f;

        if (g_Time < FADE_IN_SEC)
            outFadeAlpha = SmoothStep(g_Time / FADE_IN_SEC);
        else
            outFadeAlpha = 1.0f;
    }

    const char* GetCurrentSubtitle()
    {
        if (!g_Active) return NULL;
        if (g_Time < 4.5f)
            return "Ну, что, Меченый? Я тебя спас и в благородство играть не буду...";
        return "Выполнишь для меня пару заданий - и мы в расчете.";
    }
}
