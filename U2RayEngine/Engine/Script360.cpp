// ============================================================================
// Script360.cpp — Zero-Alloc Data-Driven Event/Trigger Interpreter
// ============================================================================

#include <xtl.h>
#include <stdio.h>
#include <string.h>
#include "Engine/Script360.h"
#include "Engine/LevelManager360.h"
#include "Engine/Log360.h"

namespace Script360
{
    static const int MAX_FLAGS = 16;
    static Rule g_Rules[MAX_RULES];
    static int  g_RuleCount = 0;
    static char g_Flags[MAX_FLAGS][24];
    static int  g_FlagCount = 0;
    static char g_FileBuf[4096];

    static void TrimLeft(const char*& p)
    {
        while (*p == ' ' || *p == '\t') ++p;
    }

    static void CopyTrimmed(char* dst, size_t cap, const char* src, size_t len)
    {
        while (len > 0 && (*src == ' ' || *src == '\t')) { ++src; --len; }
        while (len > 0 && (src[len - 1] == ' ' || src[len - 1] == '\t')) --len;
        if (len >= cap) len = cap - 1;
        memcpy(dst, src, len);
        dst[len] = '\0';
    }

    static void SetFlag(const char* name)
    {
        if (!name || !name[0]) return;
        for (int i = 0; i < g_FlagCount; ++i)
        {
            if (strcmp(g_Flags[i], name) == 0) return;
        }
        if (g_FlagCount < MAX_FLAGS)
        {
            strncpy_s(g_Flags[g_FlagCount], sizeof(g_Flags[g_FlagCount]), name, sizeof(g_Flags[g_FlagCount]) - 1);
            g_FlagCount++;
        }
    }

    void Clear()
    {
        g_RuleCount = 0;
        g_FlagCount = 0;
    }

    void Load(const char* path)
    {
        g_RuleCount = 0;
        if (!path || !path[0]) return;

        HANDLE hFile = CreateFileA(
            path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            return;
        }

        DWORD got = 0;
        BOOL ok = ReadFile(hFile, g_FileBuf, sizeof(g_FileBuf) - 1, &got, NULL);
        CloseHandle(hFile);
        if (!ok || got == 0) return;
        g_FileBuf[got] = '\0';

        char* p = g_FileBuf;
        while (*p && g_RuleCount < MAX_RULES)
        {
            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
            if (!*p) break;

            char* lineEnd = p;
            while (*lineEnd && *lineEnd != '\n' && *lineEnd != '\r') ++lineEnd;
            char saved = *lineEnd;
            *lineEnd = '\0';

            if (p[0] != '#')
            {
                const char* arrow = strstr(p, "->");
                if (arrow)
                {
                    char evt[24], evtArg[24];
                    ZeroMemory(evt, sizeof(evt));
                    ZeroMemory(evtArg, sizeof(evtArg));

                    const char* rhs = arrow + 2;
                    TrimLeft(rhs);

                    size_t lhsLen = (size_t)(arrow - p);
                    char lhs[64];
                    CopyTrimmed(lhs, sizeof(lhs), p, lhsLen);

                    if (sscanf_s(lhs, "%23s %23s",
                            evt, (unsigned)sizeof(evt),
                            evtArg, (unsigned)sizeof(evtArg)) >= 1)
                    {
                        Rule& r = g_Rules[g_RuleCount];
                        ZeroMemory(&r, sizeof(r));
                        strncpy_s(r.eventName, sizeof(r.eventName), evt, sizeof(r.eventName) - 1);
                        strncpy_s(r.eventArg,  sizeof(r.eventArg),  evtArg, sizeof(r.eventArg) - 1);

                        if (strncmp(rhs, "log ", 4) == 0)
                        {
                            r.action = ACT_LOG;
                            CopyTrimmed(r.actionArg, sizeof(r.actionArg), rhs + 4, strlen(rhs + 4));
                            g_RuleCount++;
                        }
                        else if (strncmp(rhs, "set_flag ", 9) == 0)
                        {
                            r.action = ACT_SET_FLAG;
                            CopyTrimmed(r.actionArg, sizeof(r.actionArg), rhs + 9, strlen(rhs + 9));
                            g_RuleCount++;
                        }
                        else if (strncmp(rhs, "open_dialogue ", 14) == 0)
                        {
                            r.action = ACT_OPEN_DIALOGUE;
                            CopyTrimmed(r.actionArg, sizeof(r.actionArg), rhs + 14, strlen(rhs + 14));
                            g_RuleCount++;
                        }
                        else if (strncmp(rhs, "request_level ", 14) == 0)
                        {
                            r.action = ACT_REQUEST_LEVEL;
                            CopyTrimmed(r.actionArg, sizeof(r.actionArg), rhs + 14, strlen(rhs + 14));
                            g_RuleCount++;
                        }
                    }
                }
            }

            if (saved == '\0') break;
            p = lineEnd + 1;
        }

        Log360::Write("[SCRIPT] Loaded %d rules from %s", g_RuleCount, path);
    }

    int GetRuleCount()
    {
        return g_RuleCount;
    }

    void FireEvent(const char* eventName, const char* arg)
    {
        if (!eventName || !eventName[0]) return;
        for (int i = 0; i < g_RuleCount; ++i)
        {
            const Rule& r = g_Rules[i];
            if (strcmp(r.eventName, eventName) != 0) continue;
            if (r.eventArg[0] && (!arg || strcmp(r.eventArg, arg) != 0)) continue;

            switch (r.action)
            {
            case ACT_LOG:
                Log360::Write("[SCRIPT] %s", r.actionArg);
                break;
            case ACT_SET_FLAG:
                SetFlag(r.actionArg);
                Log360::Write("[SCRIPT] Flag set: %s", r.actionArg);
                break;
            case ACT_OPEN_DIALOGUE:
                Log360::Write("[SCRIPT] Dialogue trigger ignored (core-only): %s", r.actionArg);
                break;
            case ACT_REQUEST_LEVEL:
                LevelManager360::RequestLevelChange(r.actionArg);
                break;
            }
        }
    }
}
