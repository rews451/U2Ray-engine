#pragma once
#include <xtl.h>
#include <xboxmath.h>

// ============================================================================
// LevelManager360.h — Generic Zero-Alloc Level Registry (U2Ray Engine)
// ============================================================================

namespace LevelManager360
{
    static const int MAX_REGISTERED_LEVELS = 16;

    struct LevelRegistryEntry
    {
        char id[24];
        char name[48];
        char scenePath[96];
        bool loaded;
    };

    void Init();
    bool RegisterLevel(const char* id, const char* name, const char* scenePath);
    bool RequestLevelChange(const char* targetLevel);
    bool RequestTransition(const char* levelId);
    void Update(FLOAT dt);
    void UnloadCurrent();
    const char* GetCurrentLevelId();
    int         GetLevelCount();
    void        LogMemoryAudit();
}
