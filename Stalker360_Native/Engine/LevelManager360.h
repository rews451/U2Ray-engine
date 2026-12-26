#pragma once
#include <xtl.h>
#include <xboxmath.h>

namespace LevelManager360
{
    enum LevelId
    {
        LVL_CORDON   = 0,
        LVL_BAR      = 1,
        LVL_AGROPROM = 2,
        LVL_COUNT    = 3
    };

    struct LevelDesc
    {
        LevelId     id;
        const char* name;
        const char* manifestPath;
        const char* heightmapPath;
        XMFLOAT3    spawnPos;
        FLOAT       spawnYaw;
        FLOAT       fogStart;
        FLOAT       fogEnd;
        const char* defaultTimeOfDay;
    };

    typedef LevelDesc LevelDef;

    struct TransitionTrigger
    {
        char  from[16];
        char  to[16];
        FLOAT x, y, z;
        FLOAT radius;
        bool  enabled;
        bool  inside;
    };

    const LevelDesc& GetLevelDef(LevelId id);
    LevelId          GetCurrentLevel();
    bool             IsLevelAvailable(LevelId id);

    // Loads game:\Data\levels.txt into static storage (zero-alloc, silent if missing)
    void LoadTransitions();
    // Checks player position against loaded transition triggers (zero-alloc)
    void CheckTransitionTriggers(const XMFLOAT3& playerPos);

    // Logs memory budget summary once after level load (NOT per-frame)
    void LogMemoryAudit();

    // Safe level change request by level name ("cordon", "bar", "agroprom")
    bool RequestLevelChange(const char* targetLevel);

    // Safe level switch:
    //  - If target manifest file is missing, logs "[LEVEL] Cannot switch to <name>: missing assets"
    //    and leaves the currently loaded level untouched.
    //  - Otherwise unloads current level, loads target, logs [MEM] audit, and outputs spawn pose.
    bool SwitchLevel(
        LevelId target,
        IDirect3DDevice9* dev,
        XMFLOAT3& outSpawnPos,
        FLOAT& outSpawnYaw);
}
