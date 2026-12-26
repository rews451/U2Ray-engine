// ============================================================================
// LevelManager360.cpp — Multi-Level Switch, Transitions & Memory Audit
// Target: Xbox 360 (C++98, zero-alloc in game loop, safe fallback)
// ============================================================================

#include <xtl.h>
#include <stdio.h>
#include <string.h>
#include "Engine/LevelManager360.h"
#include "Engine/CordonReal360.h"
#include "Engine/Log360.h"

namespace LevelManager360
{
    static const int MAX_TRIGGERS = 16;

    static const LevelDesc g_Levels[LVL_COUNT] =
    {
        {
            LVL_CORDON,
            "l01_escape",
            "game:\\Data\\CordonReal\\village_manifest.txt",
            "game:\\Data\\CordonReal\\village_heightmap.bin",
            XMFLOAT3(-246.70f, -23.10f, -134.10f),
            1.5708f,
            18.0f, 135.0f, "overcast"
        },
        {
            LVL_BAR,
            "l05_bar",
            "game:\\Data\\BarReal\\bar_manifest.txt",
            "game:\\Data\\BarReal\\bar_heightmap.bin",
            XMFLOAT3(120.0f, 0.0f, -40.0f),
            0.0f,
            15.0f, 110.0f, "overcast"
        },
        {
            LVL_AGROPROM,
            "l03_agroprom",
            "game:\\Data\\AgropromReal\\agroprom_manifest.txt",
            "game:\\Data\\AgropromReal\\agroprom_heightmap.bin",
            XMFLOAT3(-60.0f, 0.0f, 20.0f),
            0.0f,
            20.0f, 150.0f, "day"
        }
    };

    static LevelId           g_CurrentLevel = LVL_CORDON;
    static TransitionTrigger g_Triggers[MAX_TRIGGERS];
    static int               g_TriggerCount = 0;
    static char              g_FileBuf[4096];

    static bool FileExists(const char* path)
    {
        if (!path || !path[0]) return false;
        DWORD attr = GetFileAttributesA(path);
        return (attr != 0xFFFFFFFFu) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
    }

    const LevelDesc& GetLevelDef(LevelId id)
    {
        int idx = (int)id;
        if (idx < 0 || idx >= (int)LVL_COUNT) idx = 0;
        return g_Levels[idx];
    }

    LevelId GetCurrentLevel()
    {
        return g_CurrentLevel;
    }

    bool IsLevelAvailable(LevelId id)
    {
        const LevelDesc& def = GetLevelDef(id);
        return FileExists(def.manifestPath);
    }

    void LoadTransitions()
    {
        g_TriggerCount = 0;
        const char* path = "game:\\Data\\levels.txt";
        HANDLE hFile = CreateFileA(
            path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            return;
        }

        DWORD bytesRead = 0;
        BOOL ok = ReadFile(hFile, g_FileBuf, sizeof(g_FileBuf) - 1, &bytesRead, NULL);
        CloseHandle(hFile);
        if (!ok || bytesRead == 0)
        {
            return;
        }
        g_FileBuf[bytesRead] = '\0';

        char* p = g_FileBuf;
        while (*p && g_TriggerCount < MAX_TRIGGERS)
        {
            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
            if (!*p) break;

            char* lineEnd = p;
            while (*lineEnd && *lineEnd != '\n' && *lineEnd != '\r') ++lineEnd;
            char saved = *lineEnd;
            *lineEnd = '\0';

            if (p[0] != '#' && strncmp(p, "transition ", 11) == 0)
            {
                TransitionTrigger tr;
                ZeroMemory(&tr, sizeof(tr));
                int enabledVal = 0;
                if (sscanf_s(
                        p + 11, "%15s %15s %f %f %f %f enabled=%d",
                        tr.from, (unsigned)sizeof(tr.from),
                        tr.to,   (unsigned)sizeof(tr.to),
                        &tr.x, &tr.y, &tr.z, &tr.radius, &enabledVal) == 7)
                {
                    tr.enabled = (enabledVal != 0);
                    tr.inside  = false;
                    g_Triggers[g_TriggerCount++] = tr;
                }
            }

            if (saved == '\0') break;
            p = lineEnd + 1;
        }
    }

    void CheckTransitionTriggers(const XMFLOAT3& playerPos)
    {
        for (int i = 0; i < g_TriggerCount; ++i)
        {
            TransitionTrigger& tr = g_Triggers[i];
            FLOAT dx = playerPos.x - tr.x;
            FLOAT dz = playerPos.z - tr.z;
            FLOAT distSq = dx * dx + dz * dz;
            bool nowInside = (distSq <= tr.radius * tr.radius);

            if (nowInside && !tr.inside)
            {
                if (!tr.enabled)
                {
                    Log360::Write("[LEVEL] Transition trigger: %s -> %s (disabled)", tr.from, tr.to);
                }
                else
                {
                    Log360::Write("[LEVEL] Transition trigger: %s -> %s (enabled)", tr.from, tr.to);
                }
            }
            tr.inside = nowInside;
        }
    }

    void LogMemoryAudit()
    {
        const int  chunks = CordonReal360::GetChunkCount();
        const UINT tris   = CordonReal360::GetTotalTriangles();
        // Estimate: ~32B/vert (avg ~1.33 verts/tri) + 6B/tri index + ~174 KB per 512x512 DXT1 texture
        const FLOAT estVbIbMB = ((FLOAT)tris * (32.0f * 1.33f + 6.0f)) / (1024.0f * 1024.0f);
        const FLOAT estTexMB  = ((FLOAT)chunks * 174796.0f) / (1024.0f * 1024.0f);
        const FLOAT totalMB   = estVbIbMB + estTexMB;

        Log360::Write("[MEM] Chunks=%d Tris=%u | EstVB/IB=%.2f MB | EstTex=%.2f MB | Total=%.2f MB",
            chunks, tris, estVbIbMB, estTexMB, totalMB);
        if (totalMB > 256.0f)
        {
            Log360::Write("[WARN] Memory budget high: %.2f MB (> 256 MB)", totalMB);
        }
    }

    bool RequestLevelChange(const char* targetLevel)
    {
        if (!targetLevel || !targetLevel[0])
        {
            Log360::Write("[LEVEL] Cannot switch to (null): missing assets");
            return false;
        }
        LevelId id = LVL_CORDON;
        bool found = false;
        if (strcmp(targetLevel, "cordon") == 0 || strcmp(targetLevel, "l01_escape") == 0)
        {
            id = LVL_CORDON; found = true;
        }
        else if (strcmp(targetLevel, "bar") == 0 || strcmp(targetLevel, "l05_bar") == 0)
        {
            id = LVL_BAR; found = true;
        }
        else if (strcmp(targetLevel, "agroprom") == 0 || strcmp(targetLevel, "l03_agroprom") == 0)
        {
            id = LVL_AGROPROM; found = true;
        }
        if (!found)
        {
            Log360::Write("[LEVEL] Cannot switch to %s: missing assets", targetLevel);
            return false;
        }
        const LevelDesc& def = GetLevelDef(id);
        if (!FileExists(def.manifestPath))
        {
            Log360::Write("[LEVEL] Cannot switch to %s: missing assets", targetLevel);
            return false;
        }
        return true;
    }

    static void UnloadCurrent()
    {
        CordonReal360::Shutdown();
    }

    static bool LoadLevel(IDirect3DDevice9* dev)
    {
        return CordonReal360::Init(dev);
    }

    bool SwitchLevel(
        LevelId target,
        IDirect3DDevice9* dev,
        XMFLOAT3& outSpawnPos,
        FLOAT& outSpawnYaw)
    {
        const LevelDesc& def = GetLevelDef(target);
        if (!FileExists(def.manifestPath))
        {
            Log360::Write("[LEVEL] Cannot switch to %s: missing assets", def.name);
            return false;
        }

        if (!dev)
        {
            Log360::Write("[LEVEL] SwitchLevel aborted: null device for %s", def.name);
            return false;
        }

        UnloadCurrent();
        if (!LoadLevel(dev))
        {
            Log360::Write("[LEVEL] Failed to initialize %s", def.name);
            return false;
        }

        g_CurrentLevel = def.id;
        outSpawnPos    = def.spawnPos;
        outSpawnYaw    = def.spawnYaw;

        Log360::Write("[LEVEL] Switched to %s: %d chunks, %u tris",
            def.name,
            CordonReal360::GetChunkCount(),
            CordonReal360::GetTotalTriangles());
        LogMemoryAudit();
        Log360::Flush();
        return true;
    }
}
