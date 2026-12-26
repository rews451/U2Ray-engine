#pragma once
#include <xtl.h>

namespace Dialogue360
{
    static const int MAX_NODES   = 32;
    static const int MAX_CHOICES = 4;
    static const int MAX_FLAGS   = 16;

    struct Choice
    {
        char nextId[24];
        char reqFlag[24];
        char setFlag[24];
        char text[96];
    };

    struct Node
    {
        char   id[24];
        char   speaker[32];
        char   anim[16];     // "idle", "talk", "gesture", "sit"
        char   text[256];
        int    choiceCount;
        Choice choices[MAX_CHOICES];
    };

    // Loads game:\Data\dialogues.txt once at startup (zero-alloc, silent if missing)
    void LoadFromFile(const char* path = "game:\\Data\\dialogues.txt");

    bool Start(const char* nodeId, int npcSlot = 0);
    void Close();
    bool IsOpen();

    void MoveSelection(int dir); // -1 up, +1 down
    bool Confirm();              // returns false when dialogue ends

    const Node* GetCurrentNode();
    int         GetSelectedChoice();
    int         GetActiveNpcSlot();
    bool        HasFlag(const char* flagName);
    void        SetFlag(const char* flagName);
}
