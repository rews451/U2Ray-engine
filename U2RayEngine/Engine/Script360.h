#pragma once
#include <xtl.h>

// ============================================================================
// Script360.h — Lightweight Data-Driven Event/Trigger Script Layer (zero-alloc)
// Ready to adapt Lua 5.1 later; parses game:\Data\scripts.txt today.
// Format:
//   on_enter_zone <id> -> log <msg>
//   on_enter_zone <id> -> set_flag <name>
//   on_enter_zone <id> -> open_dialogue <node>
//   on_enter_zone <id> -> request_level <name>
// ============================================================================

namespace Script360
{
    static const int MAX_RULES = 32;

    enum ActionType
    {
        ACT_LOG           = 0,
        ACT_SET_FLAG      = 1,
        ACT_OPEN_DIALOGUE = 2,
        ACT_REQUEST_LEVEL = 3
    };

    struct Rule
    {
        char       eventName[24];
        char       eventArg[24];
        ActionType action;
        char       actionArg[64];
    };

    void Clear();
    void Load(const char* path = "game:\\Data\\scripts.txt");
    int  GetRuleCount();

    // Fires all matching rules without heap allocations
    void FireEvent(const char* eventName, const char* arg = NULL);
}
