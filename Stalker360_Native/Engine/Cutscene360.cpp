// ============================================================================
// Cutscene360.cpp — Two-Phase Intro: Death Truck Storm -> Sidorovich Bunker
// Zero-alloc, real-time D3D9, no video file dependencies.
// ============================================================================

#include <xtl.h>
#include <math.h>
#include "Engine/Cutscene360.h"
#include "Engine/NpcAnim360.h"
#include "Engine/Audio360.h"
#include "Engine/Log360.h"

namespace Cutscene360
{
    static const FLOAT PHASE0_END        = 10.5f;
    static const FLOAT INTRO_DURATION    = 20.0f;
    static const FLOAT FADE_IN_SEC       = 1.5f;
    static const FLOAT SKIP_DEBOUNCE_SEC = 0.40f;

    static bool  g_Active = false;
    static int   g_Phase  = 0;
    static FLOAT g_Time   = 0.0f;
    static FLOAT g_Flash  = 0.0f;
    static int   g_ThunderMask = 0;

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

    static FLOAT EvalLightningPulse(FLOAT t, FLOAT peakTime, FLOAT decayRate, FLOAT strength)
    {
        FLOAT dt = t - peakTime;
        if (dt < -0.05f || dt > 0.65f) return 0.0f;
        if (dt < 0.0f)
        {
            return ((dt + 0.05f) / 0.05f) * strength;
        }
        return expf(-dt * decayRate) * strength;
    }

    void StartIntro()
    {
        g_Active = true;
        g_Phase  = 0;
        g_Time   = 0.0f;
        g_Flash  = 0.0f;
        g_ThunderMask = 0;
        NpcAnim360::SetState(0, NpcAnim360::ANIM_IDLE);
        Log360::Write("[CUTSCENE] Phase 0: Truck intro");
    }

    bool CanSkip()
    {
        return g_Active && (g_Time >= SKIP_DEBOUNCE_SEC);
    }

    void SkipIntro()
    {
        if (!CanSkip()) return;
        g_Active = false;
        g_Flash  = 0.0f;
        NpcAnim360::SetState(0, NpcAnim360::ANIM_IDLE);
        Log360::Write("[CUTSCENE] Skipped");
    }

    bool IsActive()
    {
        return g_Active;
    }

    int GetPhase()
    {
        return g_Phase;
    }

    FLOAT GetFlashAlpha()
    {
        return g_Flash;
    }

    bool Update(FLOAT dt)
    {
        if (!g_Active) return false;
        g_Time += dt;

        // Lightning flashes during Phase 0
        if (g_Time < PHASE0_END)
        {
            FLOAT f1 = EvalLightningPulse(g_Time, 3.20f, 8.5f, 0.72f);
            FLOAT f2 = EvalLightningPulse(g_Time, 6.40f, 7.5f, 0.80f);
            FLOAT f3 = EvalLightningPulse(g_Time, 9.20f, 5.0f, 1.00f);
            FLOAT best = (f1 > f2) ? f1 : f2;
            if (f3 > best) best = f3;
            g_Flash = (best > 1.0f) ? 1.0f : best;

            if (g_Time >= 3.18f && (g_ThunderMask & 1) == 0) { g_ThunderMask |= 1; Audio360::Play(Audio360::SFX_THUNDER); }
            if (g_Time >= 6.38f && (g_ThunderMask & 2) == 0) { g_ThunderMask |= 2; Audio360::Play(Audio360::SFX_THUNDER); }
            if (g_Time >= 9.18f && (g_ThunderMask & 4) == 0) { g_ThunderMask |= 4; Audio360::Play(Audio360::SFX_THUNDER); }
        }
        else
        {
            g_Flash = 0.0f;
            if (g_Phase == 0)
            {
                g_Phase = 1;
                NpcAnim360::SetState(0, NpcAnim360::ANIM_TALK);
                Log360::Write("[CUTSCENE] Phase 1: Bunker wake-up");
            }
            if (g_Time >= 15.2f)
            {
                NpcAnim360::SetState(0, NpcAnim360::ANIM_GESTURE);
            }
        }

        if (g_Time >= INTRO_DURATION)
        {
            g_Active = false;
            g_Flash  = 0.0f;
            NpcAnim360::SetState(0, NpcAnim360::ANIM_IDLE);
            Log360::Write("[CUTSCENE] Finished");
            return false;
        }
        return true;
    }

    void EvaluateCamera(XMFLOAT3& outPos, XMFLOAT3& outTarget, FLOAT& outFadeAlpha)
    {
        if (g_Time < PHASE0_END)
        {
            // Phase 0: procedural night truck bed sway + road vibration
            const FLOAT swayX  = sinf(g_Time * 2.1f) * 0.09f + sinf(g_Time * 11.3f) * 0.015f;
            const FLOAT bounceY = cosf(g_Time * 3.7f) * 0.06f + sinf(g_Time * 17.5f) * 0.018f;
            outPos.x = -246.70f + swayX;
            outPos.y = -22.90f + bounceY;
            outPos.z = -134.10f;
            outTarget.x = -244.20f + swayX * 0.5f;
            outTarget.y = -23.10f;
            outTarget.z = -134.10f;

            // Keep stormy night dark; hard blackout after climax lightning (9.7..10.5s)
            if (g_Time < 1.0f)
                outFadeAlpha = SmoothStep(g_Time / 1.0f) * 0.22f;
            else if (g_Time > 9.7f)
                outFadeAlpha = 0.0f;
            else
                outFadeAlpha = 0.22f;
        }
        else
        {
            // Phase 1: bunker wake-up smooth push-in toward Sidorovich's desk
            const FLOAT localT = g_Time - PHASE0_END;
            const FLOAT dur1   = INTRO_DURATION - PHASE0_END;
            const FLOAT t = SmoothStep(localT / dur1);
            outPos.x = LerpF(-247.35f, -245.95f, t);
            outPos.y = LerpF(-23.00f,  -23.22f,  t);
            outPos.z = LerpF(-134.45f, -134.10f, t);

            outTarget.x = -244.20f;
            outTarget.y = -23.35f;
            outTarget.z = -134.10f;

            if (localT < FADE_IN_SEC)
                outFadeAlpha = SmoothStep(localT / FADE_IN_SEC);
            else
                outFadeAlpha = 1.0f;
        }
    }

    const char* GetCurrentSubtitle()
    {
        if (!g_Active) return NULL;
        if (g_Time < PHASE0_END)
        {
            if (g_Time >= 0.5f && g_Time <= 3.5f) return "Зона, 2012 год...";
            if (g_Time >= 4.0f && g_Time <= 7.0f) return "Грузовик смерти попал в грозу.";
            if (g_Time >= 7.5f && g_Time <= 9.8f) return "Удар молнии...";
            return NULL;
        }
        if (g_Time < 15.2f)
            return "Ну, здорово, Меченый! Я тебя спас и в благородство играть не буду...";
        return "Выполнишь для меня пару заданий - и мы в расчете.";
    }
}
