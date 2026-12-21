#pragma once
#include <xtl.h>
#include <xboxmath.h>

// ============================================================================
// CordonNpc360.h — Original SoC NPCs (.ogf -> .m360/.t360) in the Rookie Village
// - Loads game:\Data\CordonReal\NPCs\npcs_manifest.txt once at Init()
// - Fixed static pools (types, submeshes, instances): zero heap allocations
// - Instances turn to face the player, RenderShadow/RenderMain via CordonShader
    // - X-button dialogue menu: prompt, reply list (DPad/stick + A), walk-away auto close
// ============================================================================

namespace CordonNpc360
{
    static const int MAX_NPC_TYPES     = 4;
    static const int MAX_NPC_SUBMESHES = 4;
    static const int MAX_NPC_INSTANCES = 16;
    static const int MAX_DIALOG_TOPICS  = 9;
    static const int MAX_DIALOG_NODES   = 8;
    static const int MAX_DIALOG_REPLIES = 4;
    static const int NPC_LINE_BYTES     = 512;   // long story phrases (UTF-8, 2 bytes per Cyrillic letter)
    static const int NPC_NAME_BYTES     = 40;
    static const int NPC_REPLY_BYTES    = 96;

    enum NpcType
    {
        NPC_NOVICE = 0,
        NPC_WOLF,
        NPC_BANDIT,
        NPC_TRADER
    };

    // Dialogue tree: an NPC line plus up to 4 player replies, each leading to another node (-1 = end)
    struct DialogReply
    {
        char text[NPC_REPLY_BYTES];
        int  nextNode;
    };

    struct DialogNode
    {
        char        text[NPC_LINE_BYTES];
        int         replyCount;
        DialogReply replies[MAX_DIALOG_REPLIES];
    };

    struct DialogTopic
    {
        int        nodeCount;
        DialogNode nodes[MAX_DIALOG_NODES];
    };

    struct NpcInstance
    {
        NpcType type;
        FLOAT   x, y, z;
        FLOAT   yaw;
        char    name[NPC_NAME_BYTES];
        int     topic;   // index into the dialogue topic table
    };

    // --- Bandit camp: light combat (fixed pool, zero heap) ---
    static const int BANDIT_COUNT     = 4;
    static const int BANDIT_FIRST_SLOT = 4;

    // Dialogue topics (indices into the topic table)
    static const int TRADER_TOPIC_FIRST    = 3;
    static const int TRADER_TOPIC_DONE     = 4;   // Shustry task given, no flash drive yet
    static const int TRADER_TOPIC_FLASH    = 5;   // player carries the flash drive
    static const int TRADER_TOPIC_COMPLETE = 6;   // task closed
    static const int WOLF_TOPIC_FIRST      = 0;
    static const int WOLF_TOPIC_QUEST      = 7;   // briefs the bandit camp
    static const int WOLF_TOPIC_AFTER      = 8;   // quest already given
    static const int TRADER_SLOT           = 3;   // bunker instance slot
    static const int WOLF_SLOT             = 0;   // village instance slot

    // Loads manifest + all submeshes/textures (idempotent). Fails soft: IsActive() stays false.
    bool Init(IDirect3DDevice9* dev);
    void Shutdown();
    bool IsActive();

    // (Re)spawns the village NPCs. y is taken strictly from CordonReal360::GetTerrainHeight().
    void SpawnVillage();

    // 4 bandits on the clearing east of the village (slots BANDIT_FIRST_SLOT .. +3).
    void SpawnBandits();

    // Places / replaces one NPC instance at an explicit position (bunker trader).
    // Returns false when the slot or the NPC model is unavailable.
    bool PlaceNpc(int slot, NpcType type, const char* name, FLOAT x, FLOAT y, FLOAT z, FLOAT yaw, int topic);

    // Bandit AI: patrol -> spotting the player (distance + view angle + line of sight, or a
    // player shot) -> aimed bursts (each burst needs a clear line). playerShot = the player
    // fired this frame (noise); playerExposed = the player stands outdoors (not in the
    // bunker / stair corridor). Dead bandits only finish their fall. Call after Update().
    void  UpdateCombat(FLOAT dt, const XMFLOAT3& playerPos, bool playerAlive, bool playerShot, bool playerExposed);

    // Damage the bandits dealt since the last call (apply to the player, then it resets).
    FLOAT TakePlayerDamage();
    // Shots fired since the last call (one enemy-shot sound / rumble each).
    int   TakeBanditShots();
    // Muzzle flashes of the last ~70 ms for tracers: fills outPos, returns the count.
    int   GetMuzzleFlashes(XMFLOAT3* outPos, int maxCount);

    // Player fire: nearest living bandit hit by the ray (body AABB), -1 when none.
    int   RaycastBandits(const XMFLOAT3& origin, const XMFLOAT3& dir, FLOAT maxDist, FLOAT& outDist);
    // Applies damage; outHitPos = impact point. Returns true when this hit killed the bandit.
    bool  DamageBandit(int index, FLOAT damage, XMFLOAT3& outHitPos);

    int   GetAliveBanditCount();
    FLOAT GetNearestBanditDistance(const XMFLOAT3& p);
    UINT  GetAliveMask();              // bit i = bandit i alive
    void  SetAliveMask(UINT mask);     // save load: dead ones are already lying on the ground

    // Changes an NPC's dialogue topic in place (same spot and pose).
    void  SetNpcTopic(int slot, int topic);

    // Sidorovich inside the bunker (explicit floor height, no heightmap lookup).
    bool PlaceBunkerTrader(FLOAT x, FLOAT y, FLOAT z, FLOAT yaw);

    // Switches the bunker trader to the after-task topic (same spot and pose).
    bool RetopicBunkerTrader();

    // Smooth face-the-player turn (within 6 m) and talk-target / walk-away dialogue bookkeeping.
    void Update(FLOAT dt, const XMFLOAT3& playerPos, FLOAT playerYaw, FLOAT playerPitch);

    // Call before PlayerWeapon360::Update so a dialog A-press does not jump.
    // Returns true when the press was consumed by the dialog system.
    // Open: X. Navigate: DPad Up/Down (see UpdateDialogInput). Select: A or X. Exit: B.
    bool HandleInteract(bool xPressed, bool aPressed, bool bPressed);
    void CloseDialog();

    // Dialogue menu navigation with debounce (DPad edges + left stick Y with repeat).
    void UpdateDialogInput(FLOAT dt, bool dpadUp, bool dpadDown, FLOAT stickY);

    // Index of the NPC the prompt belongs to, or -1.
    int  GetTalkTarget();
    bool GetNpcName(int index, const char*& outName);
    bool IsDialogOpen();
    bool GetDialog(const char*& outName, const char*& outLine, int& outIndex, int& outCount);

    // Reply menu: current NPC line, highlighted reply index and the reply texts.
    bool GetDialogInfo(const char*& outName, const char*& outText, int& outSel, int& outReplyCount);
    const char* GetDialogReply(int index);

    // Story progress: open dialogue's topic (-1 = closed), its node index, and the topic
    // of the dialogue that was closed since the last take (-1 = none).
    int GetDialogTopic();
    int GetDialogNodeIndex();
    int TakeClosedDialogTopic();

    int GetLoadedSubmeshCount();
    UINT GetTotalTriangles();

    void RenderShadow(IDirect3DDevice9* dev, const XMMATRIX& lightViewProj, const XMFLOAT3& camPos);
    void RenderMain(
        IDirect3DDevice9* dev,
        const XMMATRIX& viewProj,
        const XMMATRIX& lightViewProj,
        const XMFLOAT3& camPos,
        IDirect3DTexture9* fallbackTex);
}
