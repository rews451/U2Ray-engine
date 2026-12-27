#pragma once
#include <xtl.h>

// ============================================================================
// QuestFlow360.h — First Full Story Quest State Machine (zero-alloc)
// Quest: QUEST_SIDOROVICH_CLEAR (Talk -> Eliminate 2 road targets -> Return)
// (Named QuestFlow360 to avoid colliding with legacy Game/Quest360.)
// ============================================================================

namespace QuestFlow360
{
    static const int TARGET_GOAL = 2;

    enum QuestState
    {
        Q_NONE   = 0,
        Q_ACTIVE = 1,
        Q_RETURN = 2,
        Q_DONE   = 3
    };

    void Reset();
    void Accept();
    void OnTargetKilled(int targetId);
    bool TryTurnIn();

    QuestState  GetState();
    int         GetKilledCount();
    int         GetCompletedCount();
    const char* GetObjectiveText();
    void        ApplySavedState(int stateVal, int killedCount);
}
