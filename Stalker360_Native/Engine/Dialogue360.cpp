// ============================================================================
// Dialogue360.cpp — Data-driven branching dialogue system (zero-alloc)
// ============================================================================

#include <xtl.h>
#include <stdio.h>
#include <string.h>
#include "Engine/Dialogue360.h"
#include "Engine/NpcAnim360.h"
#include "Engine/QuestFlow360.h"
#include "Engine/Log360.h"

namespace Dialogue360
{
    static Node g_Nodes[MAX_NODES];
    static int  g_NodeCount    = 0;
    static char g_Flags[MAX_FLAGS][24];
    static int  g_FlagCount    = 0;

    static int  g_CurrentNode  = -1;
    static int  g_Selected     = 0;
    static int  g_ActiveNpc    = -1;
    static char g_FileBuf[8192];

    static void CopyField(char* dst, size_t dstCap, const char* src, size_t len)
    {
        if (!dst || dstCap == 0) return;
        if (len >= dstCap) len = dstCap - 1;
        memcpy(dst, src, len);
        dst[len] = '\0';
    }

    static bool SplitPipe(const char* line, const char** outPtrs, size_t* outLens, int expected)
    {
        const char* p = line;
        for (int i = 0; i < expected; ++i)
        {
            outPtrs[i] = p;
            if (i < expected - 1)
            {
                const char* bar = strchr(p, '|');
                if (!bar) return false;
                outLens[i] = (size_t)(bar - p);
                p = bar + 1;
            }
            else
            {
                outLens[i] = strlen(p);
            }
        }
        return true;
    }

    static int FindNode(const char* id)
    {
        if (!id || !id[0]) return -1;
        for (int i = 0; i < g_NodeCount; ++i)
        {
            if (strcmp(g_Nodes[i].id, id) == 0) return i;
        }
        return -1;
    }

    static void ApplyNodeAnim(int nodeIdx)
    {
        if (g_ActiveNpc < 0 || nodeIdx < 0 || nodeIdx >= g_NodeCount) return;
        const char* a = g_Nodes[nodeIdx].anim;
        if (strcmp(a, "talk") == 0)         NpcAnim360::SetState(g_ActiveNpc, NpcAnim360::ANIM_TALK);
        else if (strcmp(a, "gesture") == 0) NpcAnim360::SetState(g_ActiveNpc, NpcAnim360::ANIM_GESTURE);
        else if (strcmp(a, "sit") == 0)     NpcAnim360::SetState(g_ActiveNpc, NpcAnim360::ANIM_SIT);
        else                                NpcAnim360::SetState(g_ActiveNpc, NpcAnim360::ANIM_IDLE);
    }

    void LoadFromFile(const char* path)
    {
        g_NodeCount = 0;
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
        while (*p)
        {
            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
            if (!*p) break;

            char* lineEnd = p;
            while (*lineEnd && *lineEnd != '\n' && *lineEnd != '\r') ++lineEnd;
            char saved = *lineEnd;
            *lineEnd = '\0';

            if (p[0] != '#')
            {
                if (strncmp(p, "node ", 5) == 0 && g_NodeCount < MAX_NODES)
                {
                    const char* ptrs[4];
                    size_t lens[4];
                    if (SplitPipe(p + 5, ptrs, lens, 4))
                    {
                        Node& n = g_Nodes[g_NodeCount++];
                        ZeroMemory(&n, sizeof(n));
                        CopyField(n.id,      sizeof(n.id),      ptrs[0], lens[0]);
                        CopyField(n.speaker, sizeof(n.speaker), ptrs[1], lens[1]);
                        CopyField(n.anim,    sizeof(n.anim),    ptrs[2], lens[2]);
                        CopyField(n.text,    sizeof(n.text),    ptrs[3], lens[3]);
                    }
                }
                else if (strncmp(p, "choice ", 7) == 0 && g_NodeCount > 0)
                {
                    Node& n = g_Nodes[g_NodeCount - 1];
                    if (n.choiceCount < MAX_CHOICES)
                    {
                        const char* ptrs[4];
                        size_t lens[4];
                        if (SplitPipe(p + 7, ptrs, lens, 4))
                        {
                            Choice& c = n.choices[n.choiceCount++];
                            ZeroMemory(&c, sizeof(c));
                            CopyField(c.nextId,  sizeof(c.nextId),  ptrs[0], lens[0]);
                            CopyField(c.reqFlag, sizeof(c.reqFlag), ptrs[1], lens[1]);
                            CopyField(c.setFlag, sizeof(c.setFlag), ptrs[2], lens[2]);
                            CopyField(c.text,    sizeof(c.text),    ptrs[3], lens[3]);
                        }
                    }
                }
            }

            if (saved == '\0') break;
            p = lineEnd + 1;
        }

        Log360::Write("[DIALOGUE] Loaded %d nodes from %s", g_NodeCount, path);
    }

    bool HasFlag(const char* flagName)
    {
        if (!flagName || !flagName[0] || strcmp(flagName, "-") == 0) return true;
        for (int i = 0; i < g_FlagCount; ++i)
        {
            if (strcmp(g_Flags[i], flagName) == 0) return true;
        }
        return false;
    }

    void SetFlag(const char* flagName)
    {
        if (!flagName || !flagName[0] || strcmp(flagName, "-") == 0) return;
        if (HasFlag(flagName))
        {
            if (strcmp(flagName, "met_sidorovich") == 0)
            {
                QuestFlow360::TryTurnIn();
            }
            return;
        }
        if (g_FlagCount < MAX_FLAGS)
        {
            strncpy_s(g_Flags[g_FlagCount], sizeof(g_Flags[0]), flagName, sizeof(g_Flags[0]) - 1);
            g_FlagCount++;
            if (strcmp(flagName, "met_sidorovich") == 0)
            {
                QuestFlow360::Accept();
            }
        }
    }

    bool Start(const char* nodeId, int npcSlot)
    {
        int idx = FindNode(nodeId);
        if (idx < 0) return false;
        g_CurrentNode = idx;
        g_Selected    = 0;
        g_ActiveNpc   = npcSlot;
        ApplyNodeAnim(idx);
        return true;
    }

    void Close()
    {
        if (g_ActiveNpc >= 0)
        {
            NpcAnim360::SetState(g_ActiveNpc, NpcAnim360::ANIM_IDLE);
        }
        g_CurrentNode = -1;
        g_Selected    = 0;
        g_ActiveNpc   = -1;
    }

    bool IsOpen()
    {
        return (g_CurrentNode >= 0 && g_CurrentNode < g_NodeCount);
    }

    void MoveSelection(int dir)
    {
        if (!IsOpen()) return;
        const Node& n = g_Nodes[g_CurrentNode];
        if (n.choiceCount <= 0) return;
        g_Selected = (g_Selected + dir + n.choiceCount) % n.choiceCount;
    }

    bool Confirm()
    {
        if (!IsOpen()) return false;
        const Node& n = g_Nodes[g_CurrentNode];
        if (n.choiceCount <= 0 || g_Selected < 0 || g_Selected >= n.choiceCount)
        {
            Close();
            return false;
        }
        const Choice& c = n.choices[g_Selected];
        if (!HasFlag(c.reqFlag))
        {
            return true;
        }
        SetFlag(c.setFlag);
        if (strcmp(c.nextId, "end") == 0)
        {
            Close();
            return false;
        }
        int nextIdx = FindNode(c.nextId);
        if (nextIdx < 0)
        {
            Close();
            return false;
        }
        g_CurrentNode = nextIdx;
        g_Selected    = 0;
        ApplyNodeAnim(nextIdx);
        return true;
    }

    const Node* GetCurrentNode()
    {
        if (!IsOpen()) return NULL;
        return &g_Nodes[g_CurrentNode];
    }

    int GetSelectedChoice()
    {
        return g_Selected;
    }

    int GetActiveNpcSlot()
    {
        return g_ActiveNpc;
    }
}
