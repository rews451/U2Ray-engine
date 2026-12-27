// ============================================================================
// QuestFlow360.cpp — First Full Quest State Machine & Reward Hook
// ============================================================================

#include <xtl.h>
#include "Engine/QuestFlow360.h"
#include "Engine/Combat360.h"
#include "Engine/Log360.h"

namespace QuestFlow360
{
    static QuestState g_State          = Q_NONE;
    static int        g_KilledCount    = 0;
    static int        g_CompletedCount = 0;

    void Reset()
    {
        g_State       = Q_NONE;
        g_KilledCount = 0;
    }

    void Accept()
    {
        if (g_State == Q_RETURN)
        {
            TryTurnIn();
            return;
        }
        if (g_State != Q_NONE) return;
        g_State       = Q_ACTIVE;
        g_KilledCount = 0;
        Log360::Write("[QUEST] Accepted: clear_road (0/2)");
    }

    void OnTargetKilled(int targetId)
    {
        (void)targetId;
        if (g_State == Q_DONE || g_State == Q_RETURN) return;
        if (g_KilledCount < TARGET_GOAL)
        {
            g_KilledCount++;
        }
        Log360::Write("[QUEST] Progress: %d/2", g_KilledCount);
        if (g_KilledCount >= TARGET_GOAL)
        {
            g_State = Q_RETURN;
            Log360::Write("[QUEST] Ready to turn in");
        }
    }

    bool TryTurnIn()
    {
        if (g_State != Q_RETURN) return false;
        g_State = Q_DONE;
        g_CompletedCount++;
        Combat360::AddAmmoReserve(60);
        Log360::Write("[QUEST] Completed! Reward granted");
        return true;
    }

    QuestState GetState()
    {
        return g_State;
    }

    int GetKilledCount()
    {
        return g_KilledCount;
    }

    int GetCompletedCount()
    {
        return g_CompletedCount;
    }

    const char* GetObjectiveText()
    {
        if (g_State == Q_NONE)   return "Поговорить с Сидоровичем";
        if (g_State == Q_ACTIVE)
        {
            return (g_KilledCount == 0)
                ? "Устранить цели у дороги (0/2)"
                : "Устранить цели у дороги (1/2)";
        }
        if (g_State == Q_RETURN) return "Вернуться к Сидоровичу";
        return "Задание выполнено";
    }

    void ApplySavedState(int stateVal, int killedCount)
    {
        if (stateVal < (int)Q_NONE || stateVal > (int)Q_DONE) stateVal = (int)Q_NONE;
        if (killedCount < 0) killedCount = 0;
        if (killedCount > TARGET_GOAL) killedCount = TARGET_GOAL;
        g_State       = (QuestState)stateVal;
        g_KilledCount = killedCount;
    }
}
