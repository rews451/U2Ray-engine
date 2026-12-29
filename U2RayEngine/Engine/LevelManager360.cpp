// ============================================================================
// LevelManager360.cpp — Generic Zero-Alloc Level Registry (U2Ray Engine)
// ============================================================================

#include <xtl.h>
#include <string.h>
#include "Engine/LevelManager360.h"
#include "Engine/EngineConfig.h"
#include "Engine/Log360.h"

namespace LevelManager360
{
    static LevelRegistryEntry g_Levels[MAX_REGISTERED_LEVELS];
    static int g_LevelCount     = 0;
    static int g_CurrentIndex   = -1;
    static int g_PendingIndex   = -1;

    static int FindIndex(const char* id)
    {
        if (!id || !id[0]) return -1;
        for (int i = 0; i < g_LevelCount; ++i)
        {
            if (strcmp(g_Levels[i].id, id) == 0) return i;
        }
        return -1;
    }

    void Init()
    {
        g_LevelCount   = 0;
        g_CurrentIndex = -1;
        g_PendingIndex = -1;
        ZeroMemory(g_Levels, sizeof(g_Levels));

        RegisterLevel("default_scene", "U2Ray Test Scene", "game:\\Data\\scene.txt");
        RegisterLevel("sandbox",       "U2Ray Sandbox",    "game:\\Data\\sandbox_scene.txt");
        g_CurrentIndex = 0;
        g_Levels[0].loaded = true;
    }

    bool RegisterLevel(const char* id, const char* name, const char* scenePath)
    {
        if (!id || !id[0] || g_LevelCount >= MAX_REGISTERED_LEVELS) return false;
        if (FindIndex(id) >= 0) return false;

        LevelRegistryEntry& e = g_Levels[g_LevelCount++];
        ZeroMemory(&e, sizeof(e));
        strncpy_s(e.id, sizeof(e.id), id, sizeof(e.id) - 1);
        if (name)      strncpy_s(e.name, sizeof(e.name), name, sizeof(e.name) - 1);
        if (scenePath) strncpy_s(e.scenePath, sizeof(e.scenePath), scenePath, sizeof(e.scenePath) - 1);
        return true;
    }

    bool RequestLevelChange(const char* targetLevel)
    {
        return RequestTransition(targetLevel);
    }

    bool RequestTransition(const char* levelId)
    {
        int idx = FindIndex(levelId);
        if (idx < 0)
        {
            Log360::Write("[LEVEL] Unknown level '%s'", levelId ? levelId : "(null)");
            return false;
        }
        g_PendingIndex = idx;
        return true;
    }

    void Update(FLOAT dt)
    {
        (void)dt;
        if (g_PendingIndex >= 0 && g_PendingIndex < g_LevelCount)
        {
            if (g_CurrentIndex >= 0 && g_CurrentIndex < g_LevelCount)
            {
                g_Levels[g_CurrentIndex].loaded = false;
            }
            g_CurrentIndex = g_PendingIndex;
            g_Levels[g_CurrentIndex].loaded = true;
            g_PendingIndex = -1;
            Log360::Write("[LEVEL] Active level: %s", g_Levels[g_CurrentIndex].id);
        }
    }

    void UnloadCurrent()
    {
        if (g_CurrentIndex >= 0 && g_CurrentIndex < g_LevelCount)
        {
            g_Levels[g_CurrentIndex].loaded = false;
        }
        g_CurrentIndex = -1;
    }

    const char* GetCurrentLevelId()
    {
        if (g_CurrentIndex >= 0 && g_CurrentIndex < g_LevelCount)
        {
            return g_Levels[g_CurrentIndex].id;
        }
        return "";
    }

    int GetLevelCount()
    {
        return g_LevelCount;
    }

    void LogMemoryAudit()
    {
        EngineMemoryStats mem;
        QueryEngineMemoryStats(mem);
        Log360::Write("[MEM] Used: %lu MB / %lu MB (free: %lu MB)",
            (unsigned long)mem.usedPhysMB,
            (unsigned long)mem.totalPhysMB,
            (unsigned long)mem.availPhysMB);
    }
}
