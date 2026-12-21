#pragma once
#include <xtl.h>
#include <xboxmath.h>
#include "Engine/Physics360.h"

// ============================================================================
// CordonSectors360.h — Light sector / portal framework (Rookie Village + Bunker)
// - SECTOR_OUTDOOR: terrain-following (heightmap), SECTOR_BUNKER: local AABB with
//   explicit floor / ceiling and soft wall clamp (xrCDB / r__sector spirit)
// - SECTOR_STAIRS: the real SoC 3-flight stone staircase west of the bunker (landing 0,
//   flight 1 west, landing 1, flight 2 south, landing 2, flight 3 east up to the surface).
//   Walkable rectangles give the floor height (no teleport, continuous height), solid
//   wall segments keep the player inside the stairwell
// - Links between sectors are walked through: bunker west door -> stairs -> surface opening
// - Intro sequence: INTRO_CUTSCENE (camera fly/turn) -> SIDOR_MONOLOGUE -> FREE_ROAM
// - Story task tracker of the original start (Find Strelok -> talk to Sidorovich ->
//   scout info -> talk to Wolf)
// - Zero heap allocations: all state in static storage
// ============================================================================

namespace CordonSectors360
{
    enum SectorId
    {
        SECTOR_OUTDOOR = 0,
        SECTOR_BUNKER  = 1,
        SECTOR_STAIRS  = 2,
        SECTOR_COUNT   = 3
    };

    enum IntroStage
    {
        INTRO_CUTSCENE  = 0,
        SIDOR_MONOLOGUE = 1,
        FREE_ROAM       = 2
    };

    enum QuestStage
    {
        QUEST_FIND_STRELKA = 0,   // "Найти Стрелка" (intro)
        QUEST_TALK_TRADER  = 1,   // "Поговорить с Сидоровичем"
        QUEST_SCOUT_INFO   = 2,   // "Забрать информацию у разведчика"
        QUEST_TALK_WOLF    = 3,   // "Поговорить с Волком"
        QUEST_GET_FLASH    = 4,   // "Забрать флешку у бандитов"
        QUEST_BRING_FLASH  = 5,   // "Отнести флешку Сидоровичу"
        QUEST_COMPLETE     = 6    // "Задание выполнено"
    };

    // false = something stops the view: the heightmap (relief / roofs) rises 0.4 m above the
    // ray, or the bunker / stair volumes sit between the two points. Step-marched, no alloc.
    bool LineOfSight(const XMFLOAT3& from, const XMFLOAT3& to);

    // First hit of a ray with the heightmap or the bunker / stair volumes (false = clear
    // within maxDist). Used for the bullet marks of the player's missed rounds.
    bool TraceWorld(
        const XMFLOAT3& origin, const XMFLOAT3& dir, FLOAT maxDist,
        FLOAT& outDist, XMFLOAT3& outPos, XMFLOAT3& outNormal);

    // Bullet marks (wallmark_manager spirit): fixed ring buffer, oldest slot is reused
    static const int WALLMARK_COUNT = 48;
    void AddWallmark(const XMFLOAT3& pos, const XMFLOAT3& normal);
    void UpdateWallmarks(FLOAT dt);      // from Update(): pop-in age

    // Story flags bit mask (saved): bit0 = Wolf's supplies were given,
    // bit1 = flash drive picked up, bit2 = task handed to Sidorovich
    static const UINT QUEST_FLAG_WOLF_AID = 0x01u;
    static const UINT QUEST_FLAG_FLASH    = 0x02u;
    static const UINT QUEST_FLAG_DONE     = 0x04u;

    // Builds the static sector / portal tables (idempotent). Only active with CordonReal.
    void Init();

    // Spawns the player inside the bunker and restarts the intro sequence.
    void StartInBunker(FLOAT eyeY);

    // Per-frame AFTER PlayerWeapon360::Update: applies the current sector's ground
    // rule / wall clamp and walks the sector links (door / stairs / surface opening).
    void Update(FLOAT dt, FLOAT eyeY);

    SectorId   CurrentSector();
    IntroStage GetIntroStage();
    bool       IsIntroActive();

    // Intro input + timing. Returns true while the intro owns input (START/B skip,
    // A advances the monologue). Call before locking gameplay input.
    bool UpdateIntro(FLOAT dt);

    // Camera for INTRO_CUTSCENE (false when the player camera should be used).
    bool GetCutsceneCamera(FLOAT eyeY, XMFLOAT3& outPos, FLOAT& outYaw, FLOAT& outPitch);

    // Sidorovich's opening monologue (4 lines).
    int         GetMonologueLineCount();
    int         GetMonologueLineIndex();
    const char* GetMonologueLine(int index);
    const char* GetMonologueSpeaker();

    // Sector geometry (world space) for renderers / NPC placement.
    void GetBunkerBounds(XMFLOAT3& outMin, XMFLOAT3& outMax);
    void GetBunkerFloorCeil(FLOAT& outFloorY, FLOAT& outCeilY);
    void GetBunkerLampPos(XMFLOAT3& outPos);
    void GetBunkerTraderSpot(XMFLOAT3& outPos, FLOAT& outYaw);
    void GetBunkerSpawn(FLOAT eyeY, XMFLOAT3& outPos, FLOAT& outYaw);

    // Staircase floor height at world x (z = doorway centre line), its x range / z band /
    // surface height.
    FLOAT StairFloorY(FLOAT x);
    void  GetStairsRange(FLOAT& outX0, FLOAT& outX1, FLOAT& outMinZ, FLOAT& outMaxZ, FLOAT& outTopY);

    // Dynamic props of the sector pass (Shustry's flash drive, bullet marks) as unit cubes.
    // Call inside the world pass; it (re)binds the renderer's unit cube geometry. There is
    // no procedural stair geometry any more: the west staircase is real level geometry.
    void RenderStairs(DrawCubeCallback drawCube);

    // Small free-flying props (bolts): keeps pos inside the current sector's volume and
    // reflects vel off floor / ceiling / walls. Returns the impact speed (0 = no contact).
    FLOAT ConstrainProp(XMFLOAT3& pos, XMFLOAT3& vel, FLOAT radius);

    // 0 = full outdoor light, 1 = deep bunker (sun / fog damped, lamp leads).
    FLOAT GetInteriorTarget();

    // Story task: current stage, its title, banner on change and the PDA marker.
    void        SetQuestStage(QuestStage stage);

    // Save load: jumps straight to a sector + task stage; the intro is never replayed,
    // banners are cleared and the light blend target follows the new sector.
    bool ApplySavedState(int sector, int taskStage);

    // First quest cycle: Wolf -> bandit camp -> flash drive -> Sidorovich
    void  SetQuestFlags(UINT flags);
    UINT  GetQuestFlags();
    // The flash drive lies in the bandit camp; it can be taken once the camp is cleared.
    void  GetFlashDrivePos(XMFLOAT3& outPos);
    bool  IsFlashDriveAvailable(int aliveBandits);
    // true = picked up (stage -> "Отнести флешку Сидоровичу"); false = nothing to take
    bool  TryTakeFlashDrive(int aliveBandits);
    QuestStage  GetQuestStage();
    const char* GetQuestTitle();
    bool        GetQuestTarget(XMFLOAT3& outPos);
    const char* GetTaskBanner(FLOAT& outTimer);

    // Location banner: name + remaining seconds (0 = hidden).
    const char* GetLocationBanner(FLOAT& outTimer);

    UINT GetPortalCount();
}
