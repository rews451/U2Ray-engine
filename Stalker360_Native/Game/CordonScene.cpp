// ============================================================================
// CordonScene.cpp — Cordon Level Orchestration (Data/ Load, Reset, Update, Render)
// - Loads game_config.txt & cordon_level.txt via DataLoader360 with safe fallback
// - Populates Physics360 colliders, Renderer360 static batches, and Enemies360
// - Zero heap allocations during Update/Render
// ============================================================================

#include <xtl.h>
#include <xboxmath.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "Game/CordonScene.h"
#include "Game/PlayerWeapon360.h"
#include "Game/Enemies360.h"
#include "Game/FriendlyNPC360.h"
#include "Game/Quest360.h"
#include "Game/Anomalies360.h"
#include "Game/Items360.h"
#include "Game/Trader360.h"
#include "Game/PropsBolts360.h"
#include "Engine/EngineConfig.h"
#include "Engine/LevelTypes.h"
#include "Engine/DataLoader360.h"
#include "Engine/Input360.h"
#include "Engine/Renderer360.h"
#include "Engine/Textures360.h"
#include "Engine/Mesh360.h"
#include "Engine/CordonReal360.h"
#include "Engine/CordonNpc360.h"
#include "Engine/CordonSectors360.h"
#include "Engine/Combat360.h"
#include "Engine/SaveSystem360.h"
#include "Engine/Physics360.h"
#include "Engine/Particles360.h"
#include "Engine/Audio360.h"
#include "Engine/Hud360.h"
#include "Engine/Log360.h"

namespace CordonScene
{
    static const FLOAT CAM_NEAR_Z = 0.1f;
    static const FLOAT CAM_FAR_Z  = 520.0f;

    static GameConfig        g_Config;
    static LevelData         g_Level;
    static EngineMemoryStats g_MemStats;
    static bool              g_ShowDebugOverlay = false;
    static FLOAT             g_MemPollAccum     = 0.0f;
    static FLOAT             g_AnomDanger       = 0.0f;
    static Anomalies360::AnomalyType g_AnomType = Anomalies360::ANOM_ELECTRO;
    static int               g_WeatherMode      = 0; // 0=Overcast Day, 1=Dusk, 2=Zone Night
    static bool              g_WeatherFromMenu = false; // set by the main menu, survives Init()/Reset()
    static FLOAT             g_WeatherBannerTimer = 0.0f;
    static FLOAT             g_InteriorBlend    = 0.0f; // 0 = outdoor light, 1 = bunker
    static FLOAT             g_DeadTimer        = 0.0f; // seconds since the player died
    static bool              g_PauseFromDeath   = false; // pause menu opened by the death screen
    static FLOAT             g_HitPulse         = 0.0f; // HUD hit marker after a bandit hit

    // NPC dialogue topics follow the task stage (Sidorovich in the bunker, Wolf in the village)
    static void ApplyQuestTopics(int stage)
    {
        int traderTopic = CordonNpc360::TRADER_TOPIC_FIRST;
        if (stage == CordonSectors360::QUEST_TALK_WOLF || stage == CordonSectors360::QUEST_GET_FLASH)
            traderTopic = CordonNpc360::TRADER_TOPIC_DONE;
        else if (stage == CordonSectors360::QUEST_BRING_FLASH)
            traderTopic = CordonNpc360::TRADER_TOPIC_FLASH;
        else if (stage == CordonSectors360::QUEST_COMPLETE)
            traderTopic = CordonNpc360::TRADER_TOPIC_COMPLETE;

        int wolfTopic = CordonNpc360::WOLF_TOPIC_FIRST;
        if (stage == CordonSectors360::QUEST_TALK_WOLF)      wolfTopic = CordonNpc360::WOLF_TOPIC_QUEST;
        else if (stage > CordonSectors360::QUEST_TALK_WOLF)  wolfTopic = CordonNpc360::WOLF_TOPIC_AFTER;

        CordonNpc360::SetNpcTopic(CordonNpc360::TRADER_SLOT, traderTopic);
        CordonNpc360::SetNpcTopic(CordonNpc360::WOLF_SLOT, wolfTopic);
    }

    void Reset();   // defined below; the pause menu restarts through it

    // --- Pause menu (Start in free roam) ---
    static const int PAUSE_ITEM_COUNT = 5;
    static const int PAUSE_CONTINUE   = 0;
    static const int PAUSE_SAVE       = 1;
    static const int PAUSE_LOAD       = 2;
    static const int PAUSE_RESTART    = 3;
    static const int PAUSE_EXIT       = 4;      // Back+Start path: clean shutdown -> dashboard

    static int       g_PauseSel        = 0;
    static int       g_PauseSlot       = 1;     // 1..3
    static int       g_PauseNavRowDir  = 0;     // last vertical direction (autorepeat)
    static FLOAT     g_PauseNavRowT    = 0.0f;
    static int       g_PauseNavSlotDir = 0;     // last horizontal direction (autorepeat)
    static FLOAT     g_PauseNavSlotT   = 0.0f;
    static char      g_PauseNote[48]   = "";
    static FLOAT     g_PauseNoteTimer  = 0.0f;

    // Edge + autorepeat: first step at once, then every 0.12 s after a 0.40 s hold
    static int PauseRepeat(int dir, int& lastDir, FLOAT& timer, FLOAT dt)
    {
        if (dir == 0)
        {
            lastDir = 0;
            timer   = 0.0f;
            return 0;
        }
        if (dir != lastDir)
        {
            lastDir = dir;
            timer   = 0.40f;
            return dir;
        }
        timer -= dt;
        if (timer > 0.0f) return 0;
        timer = 0.12f;
        return dir;
    }

    static void PauseSetNote(const char* text)
    {
        strcpy_s(g_PauseNote, sizeof(g_PauseNote), text);
        g_PauseNoteTimer = 2.4f;
    }

    static void PauseOpen()
    {
        g_PauseSel        = 0;
        g_PauseSlot       = 1;
        g_PauseNavRowDir  = 0;
        g_PauseNavRowT    = 0.0f;
        g_PauseNavSlotDir = 0;
        g_PauseNavSlotT   = 0.0f;
        g_PauseNote[0]    = '\0';
        g_PauseNoteTimer  = 0.0f;
        Input360::StopRumble();          // no motors while the menu is up
        SaveSystem360::RefreshSlots();   // one pass over the stick, not once per frame
    }

    static void PauseClose(SceneState& state)
    {
        // opened from the death screen: there is no game to continue, start over
        if (g_PauseFromDeath)
        {
            g_PauseFromDeath = false;
            Reset();
        }
        state = STATE_PLAYING;
        // the closing press must not fire / jump / reload on the next frame
        Input360::SuppressPressed(
            XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_X |
            XINPUT_GAMEPAD_Y | XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN |
            XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT);
    }

    static void PauseCaptureSave(SaveSystem360::SaveGame& sg)
    {
        const bool realMode = CordonReal360::IsActive();
        ZeroMemory(&sg, sizeof(sg));

        const XMFLOAT3& p = PlayerWeapon360::GetPos();
        sg.payload.posX = p.x;
        sg.payload.posY = p.y;
        sg.payload.posZ = p.z;
        sg.payload.yaw   = PlayerWeapon360::GetFinalYaw();
        sg.payload.pitch = PlayerWeapon360::GetFinalPitch();

        PlayerWeapon360::SaveStats st;
        ZeroMemory(&st, sizeof(st));
        PlayerWeapon360::GetSaveStats(st);
        sg.payload.health         = st.health;
        sg.payload.stamina        = st.stamina;
        sg.payload.weapon         = st.weapon;
        sg.payload.akAmmoInMag    = st.akAmmoInMag;
        sg.payload.akAmmoReserve  = st.akAmmoReserve;
        sg.payload.bmAmmoInMag    = st.bmAmmoInMag;
        sg.payload.bmAmmoReserve  = st.bmAmmoReserve;
        sg.payload.medkits        = st.medkits;
        sg.payload.rubles         = st.rubles;
        sg.payload.flags          = (st.flashlight ? 1 : 0) | (st.medusa ? 2 : 0) | (st.vyvert ? 4 : 0);

        // Only meaningful on the real Cordon; the menu cannot open during the intro
        sg.payload.sector    = realMode ? (int)CordonSectors360::CurrentSector() : 0;
        sg.payload.taskStage = realMode ? (int)CordonSectors360::GetQuestStage() : 0;
        sg.payload.questFlags = realMode ? (INT32)CordonSectors360::GetQuestFlags() : 0;
        sg.payload.banditMask = realMode ? (UINT32)CordonNpc360::GetAliveMask() : 0xFu;

        SaveSystem360::Finalize(sg);
    }

    // Applies a validated record: placement, stats, sector + light, trader topic, bolts
    static void PauseApplySave(const SaveSystem360::SaveGame& sg)
    {
        const bool realMode = CordonReal360::IsActive();

        // no stale dialogue / quest bookkeeping may fire from the closed state
        CordonNpc360::CloseDialog();
        CordonNpc360::TakeClosedDialogTopic();

        PlayerWeapon360::Teleport(sg.payload.posX, sg.payload.posY, sg.payload.posZ, sg.payload.yaw);
        PlayerWeapon360::SetPitch(sg.payload.pitch);

        PlayerWeapon360::SaveStats st;
        ZeroMemory(&st, sizeof(st));
        st.health        = sg.payload.health;
        st.stamina       = sg.payload.stamina;
        st.weapon        = sg.payload.weapon;
        st.akAmmoInMag   = sg.payload.akAmmoInMag;
        st.akAmmoReserve = sg.payload.akAmmoReserve;
        st.bmAmmoInMag   = sg.payload.bmAmmoInMag;
        st.bmAmmoReserve = sg.payload.bmAmmoReserve;
        st.medkits       = sg.payload.medkits;
        st.rubles        = sg.payload.rubles;
        st.flashlight    = (sg.payload.flags & 1) != 0;
        st.medusa        = (sg.payload.flags & 2) != 0;
        st.vyvert        = (sg.payload.flags & 4) != 0;
        PlayerWeapon360::SetSaveStats(st);
        PlayerWeapon360::SetDead(false);

        if (realMode)
        {
            int sector = sg.payload.sector;
            int task   = sg.payload.taskStage;
            CordonSectors360::SetQuestFlags((UINT)sg.payload.questFlags);
            CordonNpc360::SetAliveMask((UINT)sg.payload.banditMask);
            if (!CordonSectors360::ApplySavedState(sector, task))
            {
                CordonSectors360::ApplySavedState(0, CordonSectors360::QUEST_TALK_TRADER);
                CordonSectors360::SetQuestFlags(0);
                CordonNpc360::SetAliveMask(0xFu);
            }

            // Sidorovich / Wolf pick the topic that matches the restored task
            ApplyQuestTopics((int)CordonSectors360::GetQuestStage());

            PropsBolts360::ClearBolts();
            // light follows the saved sector at once (no outdoor flash in the bunker)
            g_InteriorBlend = CordonSectors360::GetInteriorTarget();
        }
    }

    // Runs instead of the whole gameplay update while paused
    static void UpdatePauseMenu(FLOAT dt, SceneState& state, bool& outWantExit)
    {
        // raw edges: the gameplay lock is re-armed after this function
        const bool up     = Input360::IsPressed(XINPUT_GAMEPAD_DPAD_UP);
        const bool down   = Input360::IsPressed(XINPUT_GAMEPAD_DPAD_DOWN);
        const bool left   = Input360::IsPressed(XINPUT_GAMEPAD_DPAD_LEFT);
        const bool right  = Input360::IsPressed(XINPUT_GAMEPAD_DPAD_RIGHT);
        const bool accept = Input360::IsPressed(XINPUT_GAMEPAD_A);
        const bool back   = Input360::IsPressed(XINPUT_GAMEPAD_B) ||
                            Input360::IsPressed(XINPUT_GAMEPAD_START);
        FLOAT sx = 0.0f, sy = 0.0f;
        Input360::GetMoveStick(sx, sy);

        // left stick: the dominant axis only (diagonal pushes must not skip rows)
        const FLOAT stickDead = 0.55f;
        int stickRow  = 0;
        int stickSlot = 0;
        if (fabsf(sy) >= fabsf(sx))
        {
            if (sy >  stickDead) stickRow  = -1;
            if (sy < -stickDead) stickRow  =  1;
        }
        else
        {
            if (sx < -stickDead) stickSlot = -1;
            if (sx >  stickDead) stickSlot =  1;
        }

        // Rows: DPad up / down (+ stick Y)
        int dir = up ? -1 : (down ? 1 : stickRow);
        int step = PauseRepeat(dir, g_PauseNavRowDir, g_PauseNavRowT, dt);
        if (step != 0)
        {
            g_PauseSel = (g_PauseSel + step + PAUSE_ITEM_COUNT) % PAUSE_ITEM_COUNT;
        }

        // On the save / load rows: DPad left / right (+ stick X) moves the slot highlight
        if (g_PauseSel == PAUSE_SAVE || g_PauseSel == PAUSE_LOAD)
        {
            int sdir  = left ? -1 : (right ? 1 : stickSlot);
            int sstep = PauseRepeat(sdir, g_PauseNavSlotDir, g_PauseNavSlotT, dt);
            if (sstep != 0)
            {
                g_PauseSlot = 1 + (g_PauseSlot - 1 + sstep + SaveSystem360::SLOT_COUNT) % SaveSystem360::SLOT_COUNT;
            }
        }
        else
        {
            g_PauseNavSlotDir = 0;
            g_PauseNavSlotT   = 0.0f;
        }

        if (back)
        {
            PauseClose(state);
            Log360::Write("[PAUSE] Closed");
            return;
        }

        if (!accept) return;

        switch (g_PauseSel)
        {
        case PAUSE_CONTINUE:
            PauseClose(state);
            Log360::Write("[PAUSE] Closed");
            break;

        case PAUSE_SAVE:
        {
            SaveSystem360::SaveGame sg;
            PauseCaptureSave(sg);
            const bool saveOk = (SaveSystem360::WriteSlot(g_PauseSlot, sg) == SaveSystem360::IO_OK);
            Log360::Write("[SAVE] Quick save ok=%d", saveOk ? 1 : 0);
            if (saveOk)
            {
                PauseSetNote("Игра сохранена");
            }
            else
            {
                PauseSetNote("ОШИБКА ЗАПИСИ");
            }
            SaveSystem360::RefreshSlots();
            Input360::SuppressPressed(XINPUT_GAMEPAD_A);
            break;
        }

        case PAUSE_LOAD:
        {
            SaveSystem360::SaveGame sg;
            int rc = SaveSystem360::ReadSlot(g_PauseSlot, sg);
            Log360::Write("[LOAD] Quick load ok=%d", (rc == SaveSystem360::IO_OK) ? 1 : 0);
            if (rc == SaveSystem360::IO_OK)
            {
                PauseApplySave(sg);
                g_PauseFromDeath = false;
                PauseClose(state);
                Log360::Write("[PAUSE] Closed");
                PauseSetNote("ЗАГРУЖЕНО");
                Input360::SuppressPressed(0xFFFF);   // start the loaded game with no stale presses
            }
            else if (rc == SaveSystem360::IO_EMPTY)
            {
                PauseSetNote("Нет сохранения");
            }
            else
            {
                PauseSetNote("ПОВРЕЖДЕННОЕ СОХРАНЕНИЕ");
            }
            Input360::SuppressPressed(XINPUT_GAMEPAD_A);
            break;
        }

        case PAUSE_RESTART:
            Reset();
            PauseClose(state);
            break;

        case PAUSE_EXIT:
        default:
            // same path as Back + Start: modules shut down, then XLaunchNewImage("")
            outWantExit = true;
            Input360::StopRumble();
            break;
        }
    }

    static void RebuildWorldFromData()
    {
        Physics360::Clear();
        Particles360::Clear();
        Renderer360::ClearStaticBoxes();
        Renderer360::ClearMeshInstances();
        Renderer360::ClearDecals();
        CordonNpc360::CloseDialog();

        for (int i = 0; i < g_Level.boxCount; ++i)
        {
            const LevelBoxDef& b = g_Level.boxes[i];
            Renderer360::AddStaticBox(b);

            bool blocksBullets = b.solid || (!b.isEmissive && b.cy > 0.25f);
            Physics360::AddBoxCollider(
                b.cx, b.cy, b.cz,
                b.sx, b.sy, b.sz,
                b.ry,
                b.solid,
                blocksBullets,
                (SurfaceMat)b.surfaceMat);
        }

        for (int i = 0; i < g_Level.meshCount; ++i)
        {
            const LevelMeshDef& m = g_Level.meshes[i];
            int meshHandle = Mesh360::LoadM360(m.meshPath);
            int texSlot = m.texPath[0]
                ? Textures360::LoadT360(m.texPath, m.fallbackTexId)
                : m.fallbackTexId;

            if (meshHandle >= 0)
            {
                const Mesh360::MeshAsset* asset = Mesh360::GetAsset(meshHandle);
                XMMATRIX world = XMMatrixScaling(m.scale, m.scale, m.scale)
                    * XMMatrixRotationRollPitchYaw(
                        XMConvertToRadians(m.rx),
                        XMConvertToRadians(m.ry),
                        XMConvertToRadians(m.rz))
                    * XMMatrixTranslation(m.x, m.y, m.z);

                Renderer360::AddMeshInstance(meshHandle, texSlot, world, XMFLOAT4(m.r, m.g, m.b, m.grain));

                if (asset)
                {
                    FLOAT sx = (asset->boundsMax.x - asset->boundsMin.x) * m.scale;
                    FLOAT sy = (asset->boundsMax.y - asset->boundsMin.y) * m.scale;
                    FLOAT sz = (asset->boundsMax.z - asset->boundsMin.z) * m.scale;
                    FLOAT cy = m.y + 0.5f * (asset->boundsMin.y + asset->boundsMax.y) * m.scale;
                    Physics360::AddBoxCollider(
                        m.x, cy, m.z,
                        sx, sy, sz,
                        m.ry,
                        m.solid,
                        m.solid,
                        asset->materialTag);
                }
            }
            else
            {
                // Seamless fallback if .m360 is missing or invalid
                LevelBoxDef proxy;
                proxy.cx         = m.x;
                proxy.cy         = m.y + 0.5f * m.scale;
                proxy.cz         = m.z;
                proxy.sx         = 0.85f * m.scale;
                proxy.sy         = 1.00f * m.scale;
                proxy.sz         = 0.85f * m.scale;
                proxy.rx         = m.rx;
                proxy.ry         = m.ry;
                proxy.rz         = m.rz;
                proxy.r          = 0.82f;
                proxy.g          = 0.78f;
                proxy.b          = 0.72f;
                proxy.grain      = 0.45f;
                proxy.uvX        = 1.0f;
                proxy.uvY        = 1.0f;
                proxy.texId      = m.fallbackTexId;
                proxy.surfaceMat = m.surfaceMat;
                proxy.solid      = m.solid;
                proxy.isEmissive = false;
                Renderer360::AddStaticBox(proxy);

                Physics360::AddBoxCollider(
                    proxy.cx, proxy.cy, proxy.cz,
                    proxy.sx, proxy.sy, proxy.sz,
                    proxy.ry,
                    proxy.solid,
                    proxy.solid,
                    (SurfaceMat)proxy.surfaceMat);
            }
        }

        Renderer360::BuildStaticBatches();

        // Invisible physical colliders (do not enter render batches)
        for (int i = 0; i < g_Level.colliderCount; ++i)
        {
            const LevelColliderDef& c = g_Level.colliders[i];
            Physics360::AddBoxCollider(
                c.cx, c.cy, c.cz,
                c.sx, c.sy, c.sz,
                0.0f,
                true,
                true,
                (SurfaceMat)c.surfaceMat);
        }

        // Pilot authentic Rookie Village mode (auto-enabled if game:\Data\CordonReal\village_manifest.txt exists)
        if (CordonReal360::Init(Renderer360::GetDevice()))
        {
            Physics360::Clear();
            Renderer360::ClearStaticBoxes();
            Renderer360::ClearMeshInstances();
            Renderer360::ClearDecals();
            Particles360::Clear();
            g_AnomDanger         = 0.0f;
            if (!g_WeatherFromMenu) g_WeatherMode = 0;   // the main-menu setting wins
            g_WeatherBannerTimer = 0.0f;
            Audio360::SetAmbientWindGain(
                (g_WeatherMode == 2) ? 0.30f : ((g_WeatherMode == 1) ? 0.24f : 0.22f));
            PlayerWeapon360::Reset(g_Level, g_Config);

            // Original SoC NPCs (novice / wolf / bandit / trader) in the Rookie Village
            CordonNpc360::Init(Renderer360::GetDevice());
            CordonNpc360::SpawnVillage();
            CordonNpc360::SpawnBandits();   // camp east of the village (combat AI)

            // Sectors / portals: Sidorovich inside the bunker, player starts next to him (intro)
            CordonSectors360::Init();
            PropsBolts360::SetWorldRaycast(false);   // bolts bounce off the sector volumes
            {
                XMFLOAT3 traderPos(0.0f, 0.0f, 0.0f);
                FLOAT    traderYaw = 0.0f;
                CordonSectors360::GetBunkerTraderSpot(traderPos, traderYaw);
                CordonNpc360::PlaceBunkerTrader(traderPos.x, traderPos.y, traderPos.z, traderYaw);
                CordonSectors360::StartInBunker(g_Config.eyeY);
            }

            const XMFLOAT3& sp = PlayerWeapon360::GetPos();
            QueryEngineMemoryStats(g_MemStats);
            Log360::Write(
                "[SCENE] CordonReal ACTIVE: %d chunks / %u tris | NPCs: %d submeshes / %u tris | spawn=(%.2f, %.2f, %.2f) | RAM free: %lu MB / %lu MB",
                CordonReal360::GetChunkCount(),
                CordonReal360::GetTotalTriangles(),
                CordonNpc360::GetLoadedSubmeshCount(),
                CordonNpc360::GetTotalTriangles(),
                sp.x, sp.y, sp.z,
                (unsigned long)g_MemStats.availPhysMB,
                (unsigned long)g_MemStats.totalPhysMB);
            Log360::Flush();
            return;
        }

        Enemies360::InitFromData(g_Level.enemies, g_Level.enemyCount, g_Config.akBodyDamage, g_Config.akHeadMult);
        FriendlyNPC360::Reset();
        Quest360::Reset();
        Anomalies360::Reset();
        Items360::Reset();
        Trader360::Reset();
        PropsBolts360::Reset();
        PropsBolts360::SetWorldRaycast(true);
        g_AnomDanger         = 0.0f;
        if (!g_WeatherFromMenu) g_WeatherMode = 0;   // the main-menu setting wins
        g_WeatherBannerTimer = 0.0f;
        Audio360::SetAmbientWindGain(
            (g_WeatherMode == 2) ? 0.30f : ((g_WeatherMode == 1) ? 0.24f : 0.20f));
        PlayerWeapon360::Reset(g_Level, g_Config);

        QueryEngineMemoryStats(g_MemStats);
        Log360::Write(
            "[SCENE] Cordon rebuilt (%s): %d boxes (%d batches), %d meshes (%d unique / %u tris), %d custom tex, %d col directives, %d colliders, %d enemies | RAM free: %lu MB / %lu MB",
            (g_Config.loadedFromFile && g_Level.loadedFromFile) ? "FILE" : "FALLBACK",
            g_Level.boxCount,
            Renderer360::GetStaticBatchCount(),
            g_Level.meshCount,
            Mesh360::GetLoadedCount(),
            Mesh360::GetTotalTriangles(),
            Textures360::GetCustomCount(),
            g_Level.colliderCount,
            Physics360::GetColliderCount(),
            Enemies360::GetTotalCount(),
            (unsigned long)g_MemStats.availPhysMB,
            (unsigned long)g_MemStats.totalPhysMB);
        Log360::Flush();
    }

    bool Init()
    {
        DataLoader360::LoadGameConfig(g_Config);
        DataLoader360::LoadLevelData(g_Level);
        RebuildWorldFromData();
        return true;
    }

    void Reset()
    {
        DataLoader360::LoadGameConfig(g_Config);
        DataLoader360::LoadLevelData(g_Level);
        RebuildWorldFromData();
        Log360::Write("[RESET] Cordon level, config, player, and enemies reset cleanly.");
    }

    // --- STATE_MAIN_MENU support ---

    // Chronological compare of two local save stamps (day-of-week is skipped:
    // it does not sort). True = a is newer than b.
    static bool SaveStampNewer(const SaveSystem360::SavePayload& a, const SaveSystem360::SavePayload& b)
    {
        if (a.year   != b.year)   return a.year   > b.year;
        if (a.month  != b.month)  return a.month  > b.month;
        if (a.day    != b.day)    return a.day    > b.day;
        if (a.hour   != b.hour)   return a.hour   > b.hour;
        if (a.minute != b.minute) return a.minute > b.minute;
        if (a.second != b.second) return a.second > b.second;
        return a.milliseconds > b.milliseconds;
    }

    int FindLatestSaveSlot()
    {
        SaveSystem360::RefreshSlots();   // one pass over the stick, not once per frame
        int best = 0;
        SaveSystem360::SavePayload bestPl;
        SaveSystem360::SavePayload pl;
        ZeroMemory(&bestPl, sizeof(bestPl));
        ZeroMemory(&pl, sizeof(pl));
        for (int slot = 1; slot <= SaveSystem360::SLOT_COUNT; ++slot)
        {
            if (SaveSystem360::GetSlotState(slot) != SaveSystem360::SLOT_VALID) continue;
            if (!SaveSystem360::GetSlotStamp(slot, pl)) continue;
            if (best == 0 || SaveStampNewer(pl, bestPl))
            {
                best    = slot;
                bestPl  = pl;
            }
        }
        return best;
    }

    bool ContinueFromSave(int slot)
    {
        if (slot < 1 || slot > SaveSystem360::SLOT_COUNT) return false;
        SaveSystem360::SaveGame sg;
        if (SaveSystem360::ReadSlot(slot, sg) != SaveSystem360::IO_OK) return false;
        Init();                 // build the world once (menu weather survives), then
        PauseApplySave(sg);     // apply the validated record (the intro is never replayed)
        Input360::SuppressPressed(0xFFFF);   // start the loaded game with no stale presses
        return true;
    }

    int GetWeatherMode()
    {
        return g_WeatherMode;
    }

    void SetWeatherMode(int mode)
    {
        if (mode < 0 || mode > 2) return;
        g_WeatherMode      = mode;
        g_WeatherFromMenu  = true;   // survives the Init()/Reset() of the coming start
        Audio360::SetAmbientWindGain(
            (mode == 2) ? 0.30f : ((mode == 1) ? 0.24f : 0.20f));
        Log360::Write("[MENU] Weather mode -> %d", mode);
    }

    bool GetDebugOverlay()
    {
        return g_ShowDebugOverlay;
    }

    void SetDebugOverlay(bool on)
    {
        g_ShowDebugOverlay = on;
    }

    void Update(FLOAT dt, FLOAT nowSec, SceneState& inOutState, bool& outWantExit)
    {
        outWantExit = false;
        Input360::Update();
        Input360::SetGameplayLocked(false);   // re-armed below while the intro is running

        if (g_PauseNoteTimer > 0.0f)          // save / load pop-up (also after the menu closes)
        {
            g_PauseNoteTimer = (g_PauseNoteTimer > dt) ? (g_PauseNoteTimer - dt) : 0.0f;
        }
        if (g_HitPulse > 0.0f)
        {
            g_HitPulse = (g_HitPulse > dt) ? (g_HitPulse - dt) : 0.0f;
        }

        // Back + Start -> cleanly exit back to Aurora Dashboard
        if (Input360::IsHeld(XINPUT_GAMEPAD_BACK) && Input360::IsHeld(XINPUT_GAMEPAD_START))
        {
            outWantExit = true;
            Input360::StopRumble();
            return;
        }

#if ENGINE_ENABLE_DEBUG_HUD
        if (Input360::IsPressed(XINPUT_GAMEPAD_BACK) && !Input360::IsHeld(XINPUT_GAMEPAD_START))
        {
            g_ShowDebugOverlay = !g_ShowDebugOverlay;
        }
#endif

        if (inOutState == STATE_DEAD)
        {
            // fade-in, then the pause menu (cursor on "ЗАГРУЗИТЬ ИГРУ"); A / Start still restarts at once
            g_DeadTimer += dt;
            if ((Input360::IsPressed(XINPUT_GAMEPAD_A) || Input360::IsPressed(XINPUT_GAMEPAD_START))
                && !Input360::IsHeld(XINPUT_GAMEPAD_BACK))
            {
                Reset();
                inOutState = STATE_PLAYING;
                g_DeadTimer = 0.0f;
            }
            else if (g_DeadTimer >= 2.2f)
            {
                g_DeadTimer      = 0.0f;
                g_PauseFromDeath = true;
                inOutState = STATE_PAUSED;
                PauseOpen();
                g_PauseSel = PAUSE_LOAD;
            }
            else
            {
                Input360::StopRumble();
            }
            Audio360::SetListener(PlayerWeapon360::GetPos(), PlayerWeapon360::GetFinalYaw());
            Audio360::Update(PlayerWeapon360::GetPos(), XMFLOAT3(g_Level.campfireX, g_Level.campfireY, g_Level.campfireZ));
            return;
        }

        if (inOutState == STATE_CREDITS)
        {
            Quest360::UpdateCredits(dt);
            if ((Input360::IsPressed(XINPUT_GAMEPAD_A) || Input360::IsPressed(XINPUT_GAMEPAD_START))
                && !Input360::IsHeld(XINPUT_GAMEPAD_BACK))
            {
                Reset();
                inOutState = STATE_PLAYING;
            }
            Audio360::SetListener(PlayerWeapon360::GetPos(), PlayerWeapon360::GetFinalYaw());
            Audio360::Update(PlayerWeapon360::GetPos(), XMFLOAT3(g_Level.campfireX, g_Level.campfireY, g_Level.campfireZ));
            return;
        }

        if (Trader360::IsMenuOpen())
        {
            Trader360::UpdateMenu(dt);
            Audio360::SetListener(PlayerWeapon360::GetPos(), PlayerWeapon360::GetFinalYaw());
            Audio360::Update(PlayerWeapon360::GetPos(), XMFLOAT3(g_Level.campfireX, g_Level.campfireY, g_Level.campfireZ));
            return;
        }

        if (inOutState == STATE_PAUSED)
        {
            // Gameplay is frozen (nothing below runs); menu input is read before the lock
            UpdatePauseMenu(dt, inOutState, outWantExit);
            if (inOutState == STATE_PAUSED)
            {
                Input360::SetGameplayLocked(true);
                Input360::SetFireLocked(true);
            }
            Audio360::SetListener(PlayerWeapon360::GetPos(), PlayerWeapon360::GetFinalYaw());
            Audio360::Update(PlayerWeapon360::GetPos(), XMFLOAT3(g_Level.campfireX, g_Level.campfireY, g_Level.campfireZ));
            return;
        }

        // Start opens the pause menu when alive and in free roam; the intro (Start = skip)
        // and an open dialogue keep their own use of the button
        if (Input360::IsPressed(XINPUT_GAMEPAD_START) && !Input360::IsHeld(XINPUT_GAMEPAD_BACK) &&
            !CordonSectors360::IsIntroActive() && !CordonNpc360::IsDialogOpen())
        {
            inOutState = STATE_PAUSED;
            PauseOpen();
            Log360::Write("[PAUSE] Opened");
            Input360::SetGameplayLocked(true);
            Input360::SetFireLocked(true);
            return;
        }

        // Intro (bunker cutscene -> Sidorovich monologue) owns input: START/B skip instead of
        // pause, A advances. While it runs the gameplay lock zeroes sticks/fire/button edges.
        const bool realMode = CordonReal360::IsActive();
        if (realMode && CordonSectors360::IsIntroActive())
        {
            CordonSectors360::UpdateIntro(dt);
            if (CordonSectors360::IsIntroActive())
            {
                Input360::SetGameplayLocked(true);
            }
            else
            {
                // intro just ended on a button: do not let that press pause / jump / fire
                Input360::SetGameplayLocked(false);
                Input360::SuppressPressed(XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B);
            }
        }
        else
        {
            Input360::SetGameplayLocked(false);
        }

        // STATE_PLAYING
        if (g_WeatherBannerTimer > 0.0f)
        {
            g_WeatherBannerTimer = (g_WeatherBannerTimer > dt) ? (g_WeatherBannerTimer - dt) : 0.0f;
        }
        if (Input360::IsPressed(XINPUT_GAMEPAD_DPAD_DOWN) && !CordonNpc360::IsDialogOpen())
        {
            g_WeatherMode        = (g_WeatherMode + 1) % 3;
            g_WeatherBannerTimer = 2.5f;
            FLOAT windGain = (g_WeatherMode == 2) ? 0.30f : ((g_WeatherMode == 1) ? 0.24f : 0.20f);
            Audio360::SetAmbientWindGain(windGain);
            Audio360::PlayFlashlightClick();
            Log360::Write("[WEATHER] Mode -> %d", g_WeatherMode);
        }

        // Village NPCs: face-the-player turn, talk prompt, X-button dialogue menu.
        // Runs before PlayerWeapon360::Update so the dialog can consume gameplay buttons.
        bool dialogLocked = false;
        if (realMode)
        {
            FLOAT stickX = 0.0f, stickY = 0.0f;
            Input360::GetMoveStick(stickX, stickY);
            CordonNpc360::Update(
                dt, PlayerWeapon360::GetPos(), PlayerWeapon360::GetFinalYaw(), PlayerWeapon360::GetFinalPitch());
            CordonNpc360::UpdateDialogInput(
                dt,
                Input360::IsPressed(XINPUT_GAMEPAD_DPAD_UP),
                Input360::IsPressed(XINPUT_GAMEPAD_DPAD_DOWN),
                stickY);
            bool dialogConsumed = CordonNpc360::HandleInteract(
                Input360::IsPressed(XINPUT_GAMEPAD_X),
                Input360::IsPressed(XINPUT_GAMEPAD_A),
                Input360::IsPressed(XINPUT_GAMEPAD_B));
            dialogLocked = dialogConsumed || CordonNpc360::IsDialogOpen();
            if (dialogLocked)
            {
                // Freeze movement, look, sprint, jump, reload, bolt, flashlight and fire while talking
                Input360::SetGameplayLocked(true);
                Input360::SetFireLocked(true);
                Input360::SuppressPressed(
                    XINPUT_GAMEPAD_X | XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B |
                    XINPUT_GAMEPAD_Y | XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER |
                    XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN |
                    XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT);
                Input360::StopRumble();
            }

            // --- story bookkeeping: every talk is driven by the task stage ---
            const int   quest      = (int)CordonSectors360::GetQuestStage();
            const int   topic      = CordonNpc360::GetDialogTopic();
            const bool  talking    = CordonNpc360::IsDialogOpen();
            const int   node       = CordonNpc360::GetDialogNodeIndex();
            const UINT  qflags     = CordonSectors360::GetQuestFlags();
            const int   closedTopic = CordonNpc360::TakeClosedDialogTopic();
            bool        retopic    = false;

            // Sidorovich's Shustry branch (nodes 1..4) opens the scout-info task
            if (topic == CordonNpc360::TRADER_TOPIC_FIRST && talking && node >= 1 && node <= 4)
            {
                CordonSectors360::SetQuestStage(CordonSectors360::QUEST_SCOUT_INFO);
            }
            if (closedTopic == CordonNpc360::TRADER_TOPIC_FIRST &&
                quest == CordonSectors360::QUEST_SCOUT_INFO)
            {
                CordonSectors360::SetQuestStage(CordonSectors360::QUEST_TALK_WOLF);
                retopic = true;
            }

            // Wolf: the briefing (node 3 = "флешку ищи у них в лагере") hands out the camp task;
            // node 2 = supplies, given once
            if (topic == CordonNpc360::WOLF_TOPIC_QUEST && talking)
            {
                if (node == 2 && (qflags & CordonSectors360::QUEST_FLAG_WOLF_AID) == 0)
                {
                    CordonSectors360::SetQuestFlags(qflags | CordonSectors360::QUEST_FLAG_WOLF_AID);
                    PlayerWeapon360::AddAkAmmo(30);
                    PlayerWeapon360::AddBmAmmo(4);
                    if (PlayerWeapon360::CanAddMedkit()) PlayerWeapon360::AddMedkit();
                    Audio360::PlayPickup();
                    Input360::TriggerRumble(0.30f, 0.50f, 0.20f);
                }
                if (node == 3 && quest == CordonSectors360::QUEST_TALK_WOLF)
                {
                    CordonSectors360::SetQuestStage(CordonSectors360::QUEST_GET_FLASH);
                    retopic = true;
                }
            }

            // Sidorovich receives the flash drive: reward + task closed
            if (closedTopic == CordonNpc360::TRADER_TOPIC_FLASH &&
                quest == CordonSectors360::QUEST_BRING_FLASH)
            {
                CordonSectors360::SetQuestFlags(CordonSectors360::GetQuestFlags() | CordonSectors360::QUEST_FLAG_DONE);
                CordonSectors360::SetQuestStage(CordonSectors360::QUEST_COMPLETE);
                PlayerWeapon360::AddRubles(1500);
                if (PlayerWeapon360::CanAddMedkit()) PlayerWeapon360::AddMedkit();
                PlayerWeapon360::AddAkAmmo(60);
                PlayerWeapon360::AddBmAmmo(10);
                Audio360::PlayPickup();
                Input360::TriggerRumble(0.30f, 0.50f, 0.25f);
                retopic = true;
            }

            if (retopic)
            {
                ApplyQuestTopics((int)CordonSectors360::GetQuestStage());
            }

            // Shustry's flash drive: pick it up with X once the camp is cleared
            if (!talking && Input360::IsPressed(XINPUT_GAMEPAD_X))
            {
                XMFLOAT3 flashPos(0.0f, 0.0f, 0.0f);
                CordonSectors360::GetFlashDrivePos(flashPos);
                const XMFLOAT3& pp = PlayerWeapon360::GetPos();
                FLOAT fdx = pp.x - flashPos.x;
                FLOAT fdz = pp.z - flashPos.z;
                if (CordonSectors360::IsFlashDriveAvailable(CordonNpc360::GetAliveBanditCount()) &&
                    fdx * fdx + fdz * fdz < 2.6f * 2.6f)
                {
                    CordonSectors360::TryTakeFlashDrive(CordonNpc360::GetAliveBanditCount());
                    Audio360::PlayPickup();
                    Input360::TriggerRumble(0.30f, 0.50f, 0.20f);
                    Input360::SuppressPressed(XINPUT_GAMEPAD_X);
                }
            }
        }

        // Bunker = safe zone: firearm stays holstered (no fire, no reload / switch);
        // LT becomes binoculars, RB still throws bolts
        const bool inBunker = realMode &&
            (CordonSectors360::CurrentSector() == CordonSectors360::SECTOR_BUNKER);
        Input360::SetFireLocked(inBunker || dialogLocked);
        if (inBunker)
        {
            Input360::SuppressPressed(
                XINPUT_GAMEPAD_Y | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT);
        }

        // Interior light: damp the sun / fog smoothly while walking in and out
        {
            FLOAT target = realMode ? CordonSectors360::GetInteriorTarget() : 0.0f;
            FLOAT k      = 1.0f - expf(-3.5f * dt);
            g_InteriorBlend += (target - g_InteriorBlend) * k;
        }

        XMFLOAT3 campfirePos = realMode
            ? XMFLOAT3(-206.0f, CordonReal360::GetTerrainHeight(-206.0f, -140.0f) + 0.35f, -140.0f)
            : XMFLOAT3(g_Level.campfireX, g_Level.campfireY, g_Level.campfireZ);
        if (!realMode)
        {
            Particles360::SpawnCampfireStep(dt, campfirePos);
        }

        Particles360::Update(dt);

        bool firedThisFrame = false;
        PlayerWeapon360::Update(dt, nowSec, g_Level, g_Config, firedThisFrame);

        // Sector rules / portals: re-applies the bunker floor after the heightmap snap
        if (realMode)
        {
            CordonSectors360::Update(dt, g_Config.eyeY);
            PropsBolts360::Update(dt, PlayerWeapon360::GetPos(), g_Config.radius);
            if (PropsBolts360::TakeBounceCount() > 0)
            {
                Input360::TriggerRumble(0.14f, 0.22f, 0.06f);   // light tap on a bolt bounce
            }
        }

        // Weapon rumble: the shotgun kicks harder than the AK
        if (firedThisFrame)
        {
            if (PlayerWeapon360::GetActiveWeaponId() == 1) Input360::TriggerRumble(0.70f, 0.90f, 0.18f);
            else                                           Input360::TriggerRumble(0.35f, 0.60f, 0.09f);
        }

        // --- Bandit camp: player fire, AI, incoming damage ---
        if (realMode)
        {
            // 1. the player's round: camera ray against the standing bandits
            if (firedThisFrame)
            {
                const XMFLOAT3& eye = PlayerWeapon360::GetPos();
                FLOAT cp = cosf(PlayerWeapon360::GetFinalPitch());
                XMFLOAT3 origin(eye.x, eye.y, eye.z);
                XMFLOAT3 dir(
                    cp * sinf(PlayerWeapon360::GetFinalYaw()),
                    -sinf(PlayerWeapon360::GetFinalPitch()),
                    cp * cosf(PlayerWeapon360::GetFinalYaw()));
                FLOAT hitDist = 0.0f;
                int hit = CordonNpc360::RaycastBandits(origin, dir, 140.0f, hitDist);

                // the same visibility rule as for the bandits: relief / roofs / the bunker
                // shell in front of the target swallow the round and take the mark
                FLOAT    worldDist = 0.0f;
                XMFLOAT3 worldPos(0.0f, 0.0f, 0.0f);
                XMFLOAT3 worldNrm(0.0f, 1.0f, 0.0f);
                bool worldHit = CordonSectors360::TraceWorld(origin, dir, 140.0f, worldDist, worldPos, worldNrm);
                bool blocked  = (hit >= 0) && worldHit && (worldDist < hitDist - 0.05f);

                if (hit >= 0 && !blocked)
                {
                    bool shotgun = (PlayerWeapon360::GetActiveWeaponId() == 1);
                    XMFLOAT3 hitPos(0.0f, 0.0f, 0.0f);
                    bool head = false;
                    if (shotgun)
                    {
                        CordonNpc360::DamageBandit(hit, 90.0f, hitPos);
                    }
                    else
                    {
                        // aim above the shoulders counts as a head shot (hitPos.y = bandit y + 1.20)
                        FLOAT aimY = origin.y + dir.y * hitDist;
                        CordonNpc360::DamageBandit(hit, g_Config.akBodyDamage, hitPos);
                        head = (aimY > hitPos.y + 0.42f);
                        if (head && g_Config.akHeadMult > 1.0f)
                        {
                            CordonNpc360::DamageBandit(hit, g_Config.akBodyDamage * (g_Config.akHeadMult - 1.0f), hitPos);
                        }
                    }
                    g_HitPulse = 0.25f;
                    Audio360::PlaySound3D(Audio360::SND_HIT_FLESH, hitPos, 40.0f, 0.9f, 1.0f);
                    Input360::TriggerRumble(0.20f, 0.30f, 0.06f);
                }
                else if (worldHit)
                {
                    CordonSectors360::AddWallmark(worldPos, worldNrm);
                }
            }

            // 2. AI: patrol / spotting / bursts (a player shot is heard; only outdoors)
            CordonNpc360::UpdateCombat(
                dt, PlayerWeapon360::GetPos(), !PlayerWeapon360::IsDead(), firedThisFrame,
                CordonSectors360::CurrentSector() == CordonSectors360::SECTOR_OUTDOOR);

            // 3. incoming rounds: sound, damage, rumble
            int shots = CordonNpc360::TakeBanditShots();
            if (shots > 0)
            {
                Audio360::PlayEnemyShot(
                    CordonNpc360::GetNearestBanditDistance(PlayerWeapon360::GetPos()));
            }
            FLOAT dmg = CordonNpc360::TakePlayerDamage();
            if (dmg > 0.0f)
            {
                PlayerWeapon360::ApplyEnemyDamage(dmg);
                Input360::TriggerRumble(0.60f, 0.60f, 0.25f);
            }
        }

        const XMFLOAT3& pPos = PlayerWeapon360::GetPos();
        if (!realMode)
        {
            bool inVillageBox = (pPos.x >= -102.0f && pPos.x <= -22.0f && pPos.z >= -54.0f && pPos.z <= -8.0f);
            FLOAT dCampX = pPos.x - g_Level.campfireX;
            FLOAT dCampZ = pPos.z - g_Level.campfireZ;
            bool nearCamp = (dCampX * dCampX + dCampZ * dCampZ) <= (12.5f * 12.5f);
            bool playerProtected = inVillageBox || nearCamp || Quest360::IsDialogActive();

            FLOAT enemyDamage = 0.0f;
            Enemies360::Update(
                dt, nowSec,
                pPos,
                PlayerWeapon360::IsFlashlightOn(),
                firedThisFrame,
                playerProtected,
                enemyDamage);
            PlayerWeapon360::ApplyEnemyDamage(enemyDamage);
            FriendlyNPC360::Update(dt, nowSec, pPos, firedThisFrame);

            FLOAT anomDamage   = 0.0f;
            FLOAT pullDX       = 0.0f;
            FLOAT pullDZ       = 0.0f;
            XMFLOAT3 anomImpulse(0.0f, 0.0f, 0.0f);
            FLOAT anomCamShake = 0.0f;
            Anomalies360::Update(
                dt, nowSec, pPos, playerProtected,
                anomDamage, pullDX, pullDZ, anomImpulse, anomCamShake, g_AnomDanger, g_AnomType);
            PlayerWeapon360::ApplyExternalPush(pullDX, pullDZ, g_Config);
            PlayerWeapon360::ApplyExternalImpulse(anomImpulse.x, anomImpulse.y, anomImpulse.z);
            PlayerWeapon360::AddCameraShake(anomCamShake);
            PlayerWeapon360::ApplyEnemyDamage(anomDamage);
            PropsBolts360::Update(dt, pPos, g_Config.radius);

            bool interactPressed = Input360::IsPressed(XINPUT_GAMEPAD_X);
            bool questHasPrompt  = Quest360::HasActivePrompt(pPos);
            bool traderHasPrompt = Trader360::HasActivePrompt(pPos);
            Quest360::Update(dt, nowSec, pPos, interactPressed);
            Trader360::UpdateWorld(dt, nowSec, pPos, interactPressed && !questHasPrompt);
            Items360::Update(dt, nowSec, pPos, interactPressed && !questHasPrompt && !traderHasPrompt);
            if (Quest360::GetStage() == Quest360::STAGE_CREDITS)
            {
                inOutState = STATE_CREDITS;
            }
        }
        else
        {
            g_AnomDanger = 0.0f;
        }

        if (PlayerWeapon360::IsDead())
        {
            inOutState = STATE_DEAD;
            g_DeadTimer = 0.0f;
            Input360::StopRumble();
        }

        Audio360::SetListener(PlayerWeapon360::GetPos(), PlayerWeapon360::GetFinalYaw());
        Audio360::Update(PlayerWeapon360::GetPos(), campfirePos);

        g_MemPollAccum += dt;
        if (g_MemPollAccum >= 1.0f)
        {
            g_MemPollAccum = 0.0f;
            if (g_ShowDebugOverlay)
            {
                QueryEngineMemoryStats(g_MemStats);
            }
        }
    }

    void Render(
        FLOAT nowSec,
        SceneState state,
        FLOAT smoothFps,
        FLOAT smoothFrameMs,
        FLOAT smoothUpdMs,
        FLOAT smoothRndMs,
        LARGE_INTEGER renderStartTick,
        DOUBLE invFreq,
        FLOAT& outRenderMs)
    {
        XMFLOAT3 eyePos = PlayerWeapon360::GetPos();
        FLOAT finalPitch = PlayerWeapon360::GetFinalPitch();
        FLOAT finalYaw   = PlayerWeapon360::GetFinalYaw();
        FLOAT fovDeg     = PlayerWeapon360::GetFovDeg();
        const bool realMode     = CordonReal360::IsActive();
        const bool introActive  = realMode && CordonSectors360::IsIntroActive();
        // Bunker: weapon holstered (intro included), LT = binoculars (strong zoom + HUD mask)
        const bool weaponHidden = realMode && (introActive ||
            (CordonSectors360::CurrentSector() == CordonSectors360::SECTOR_BUNKER));
        FLOAT binoBlend = 0.0f;
        if (weaponHidden && Input360::IsAimHeld() && !CordonNpc360::IsDialogOpen())
        {
            FLOAT ads = (65.0f - fovDeg) / 17.0f;
            if (ads < 0.0f) ads = 0.0f;
            if (ads > 1.0f) ads = 1.0f;
            binoBlend = ads;
            fovDeg   += (14.0f - fovDeg) * binoBlend;
        }
        // Intro fly/turn: scripted camera inside the bunker instead of the player's view
        const bool cutsceneCam  = realMode &&
            CordonSectors360::GetCutsceneCamera(g_Config.eyeY, eyePos, finalYaw, finalPitch);

        // Pass 1: X-Ray style live camera (head bob, landing dip, strafe roll) on top of the view.
        // Weapon feel gate: none during the intro / a dialogue / pause, fading out as the
        // binoculars zoom in, so bobbing and recoil never sit on top of a scripted camera.
        {
            FLOAT feel = 1.0f;
            if (introActive || state == STATE_PAUSED || state == STATE_DEAD || state == STATE_CREDITS ||
                CordonNpc360::IsDialogOpen())
            {
                feel = 0.0f;
            }
            else
            {
                feel -= binoBlend;
            }
            PlayerWeapon360::SetFeelScale(feel);
        }
        XMFLOAT3 camEye = eyePos;
        FLOAT camOffY = 0.0f, camOffLat = 0.0f, camOffPitch = 0.0f, camOffRoll = 0.0f;
        PlayerWeapon360::GetCameraOffsets(camOffY, camOffLat, camOffPitch, camOffRoll);
        if (state == STATE_CREDITS || state == STATE_DEAD || cutsceneCam)
        {
            camOffY = camOffLat = camOffPitch = camOffRoll = 0.0f;
        }
        {
            XMMATRIX rotOnly = XMMatrixRotationRollPitchYaw(finalPitch, finalYaw, 0.0f);
            XMVECTOR rightV = XMVector3TransformNormal(XMVectorSet(1.0f, 0.0f, 0.0f, 0.0f), rotOnly);
            camEye.x += XMVectorGetX(rightV) * camOffLat;
            camEye.z += XMVectorGetZ(rightV) * camOffLat;
        }
        camEye.y += camOffY;

        XMMATRIX camWorld, view, proj, viewProj, skyViewProj;
        XMFLOAT3 camRight, camUp, fwd3;
        Renderer360::BuildCameraMatrices(
            camEye, finalPitch + camOffPitch, finalYaw, fovDeg, CAM_NEAR_Z, CAM_FAR_Z,
            camWorld, view, proj, viewProj, skyViewProj, camRight, camUp, fwd3, camOffRoll);

        Renderer360::SceneLights lights;
        lights.camPos        = eyePos;
        lights.camFwd        = fwd3;
        lights.nowSec        = nowSec;
        lights.flashlightOn  = PlayerWeapon360::IsFlashlightOn();
        lights.muzzleFlashOn = PlayerWeapon360::IsMuzzleFlashActive(nowSec);
        lights.weatherMode   = g_WeatherMode;
        if (realMode)
        {
            // warm halogen lamp on the bunker ceiling (outdoor distance makes it inert)
            CordonSectors360::GetBunkerLampPos(lights.bunkerLampPos);
        }
        else
        {
            lights.bunkerLampPos = XMFLOAT3(g_Level.bunkerLampX, g_Level.bunkerLampY, g_Level.bunkerLampZ);
        }
        lights.campfirePos   = XMFLOAT3(g_Level.campfireX, g_Level.campfireY, g_Level.campfireZ);
        lights.interior      = realMode ? g_InteriorBlend : 0.0f;
        lights.cfg           = &g_Config;

        // Stable terrain / sun-shadow gate: the easing interior blend hovers around
        // its 0.5 threshold while the player stands in the doorway, flipping the
        // terrain draw on and off across camera turns. The sector state machine has
        // its own hand-over hysteresis, so it never oscillates frame to frame.
        const bool bunkerInterior = realMode &&
            (CordonSectors360::CurrentSector() == CordonSectors360::SECTOR_BUNKER);

        // Pass 0: Directional Sun Shadow Map. Skipped while the player is inside
        // the bunker (interior blend damps the sun to zero — shadows are not visible
        // there, the pass + EDRAM RT swap only costed frame time).
        if (!bunkerInterior)
        {
            Renderer360::BeginShadowPass(lights);
            if (!realMode)
            {
                Enemies360::Render(Renderer360::DrawShadowCube);
                FriendlyNPC360::Render(nowSec, Renderer360::DrawShadowCube);
                Quest360::Render(nowSec, Renderer360::DrawShadowCube);
                Trader360::Render(nowSec, Renderer360::DrawShadowCube);
                PropsBolts360::Render(Renderer360::DrawShadowCube);
            }
            else if (Renderer360::IsShadowReady())
            {
                CordonNpc360::RenderShadow(Renderer360::GetDevice(), Renderer360::GetLightViewProj(), eyePos);
            }
            Renderer360::EndShadowPass();
        }

        Renderer360::BeginFrame(skyViewProj, lights);
        Renderer360::RenderWorldStatic(viewProj, !bunkerInterior);
        if (realMode)
        {
            // Inside the bunker: never let outdoor frustum / distance culling drop interior chunks
            if (CordonSectors360::CurrentSector() == CordonSectors360::SECTOR_BUNKER)
            {
                XMFLOAT3 boxMin(0.0f, 0.0f, 0.0f), boxMax(0.0f, 0.0f, 0.0f);
                CordonSectors360::GetBunkerBounds(boxMin, boxMax);
                CordonReal360::RenderInterior(
                    Renderer360::GetDevice(), viewProj, Renderer360::GetLightViewProj(), eyePos,
                    Textures360::Get(TEX_CONCRETE), boxMin, boxMax);
            }
            // Sector props: flash drive + bullet marks (rebinds the cube geometry); the west
            // 3-flight staircase itself is real level geometry drawn above
            CordonSectors360::RenderStairs(Renderer360::DrawDynamicCube);
            PropsBolts360::RenderBolts(Renderer360::DrawDynamicCube);

            // Bandit muzzle flashes + tracers towards the player (world pass, unit cubes bound)
            {
                XMFLOAT3 flashes[CordonNpc360::BANDIT_COUNT];
                int flashCount = CordonNpc360::GetMuzzleFlashes(flashes, CordonNpc360::BANDIT_COUNT);
                if (flashCount > 0)
                {
                    const XMFLOAT3& pe = PlayerWeapon360::GetPos();
                    for (int fi = 0; fi < flashCount; ++fi)
                    {
                        const XMFLOAT3& mp = flashes[fi];
                        Renderer360::DrawDynamicCube(
                            XMMatrixScaling(0.22f, 0.22f, 0.22f) * XMMatrixTranslation(mp.x, mp.y, mp.z),
                            XMFLOAT4(1.0f, 0.78f, 0.36f, 1.0f), true);

                        FLOAT dx = pe.x - mp.x, dy = (pe.y - 0.25f) - mp.y, dz = pe.z - mp.z;
                        FLOAT len = sqrtf(dx * dx + dy * dy + dz * dz);
                        if (len > 1.0f)
                        {
                            FLOAT yaw = atan2f(dx, dz);
                            FLOAT pitch = asinf(dy / len);
                            XMMATRIX tracer =
                                XMMatrixScaling(0.025f, 0.025f, len * 0.92f) *
                                XMMatrixRotationX(-pitch) * XMMatrixRotationY(yaw) *
                                XMMatrixTranslation(mp.x + dx * 0.5f, mp.y + dy * 0.5f, mp.z + dz * 0.5f);
                            Renderer360::DrawDynamicCube(tracer, XMFLOAT4(1.0f, 0.80f, 0.42f, 1.0f), true);
                        }
                    }
                }
            }
            CordonNpc360::RenderMain(
                Renderer360::GetDevice(), viewProj, Renderer360::GetLightViewProj(), eyePos,
                Textures360::Get(TEX_CONCRETE));
        }
        if (!realMode)
        {
            Enemies360::Render(Renderer360::DrawDynamicCube);
            FriendlyNPC360::Render(nowSec, Renderer360::DrawDynamicCube);
            Quest360::Render(nowSec, Renderer360::DrawDynamicCube);
            Anomalies360::Render(nowSec, eyePos, Renderer360::DrawDynamicCube);
            Items360::Render(nowSec, Renderer360::DrawDynamicCube);
            Trader360::Render(nowSec, Renderer360::DrawDynamicCube);
            PropsBolts360::Render(Renderer360::DrawDynamicCube);
        }
        Renderer360::BindCubeGeometry();
        Combat360::Render(Renderer360::DrawDynamicCube, nowSec);
        Renderer360::RenderParticles(viewProj, camRight, camUp, eyePos);

        // Pass 2: Camera-local AK-74 Viewmodel (hidden during the intro fly and in the bunker)
        if (state != STATE_CREDITS && !cutsceneCam && !weaponHidden)
        {
            Renderer360::BeginViewmodelPass();
            FLOAT vmFov = 58.0f + (45.0f - 58.0f) * ((65.0f - fovDeg) / 17.0f);
            XMMATRIX vmProj = XMMatrixPerspectiveFovLH(
                XMConvertToRadians(vmFov), (FLOAT)Renderer360::SCREEN_W / (FLOAT)Renderer360::SCREEN_H, 0.05f, 4.0f);
            PlayerWeapon360::RenderViewmodel(camWorld, vmProj, nowSec);
        }

        // Pass 3: Zero-alloc batched 2D HUD, Pause, Death & Debug Telemetry
        Hud360::HudState hs;
        ZeroMemory(&hs, sizeof(hs));
        PlayerWeapon360::FillHud(hs);
        hs.isPaused        = (state == STATE_PAUSED);
        hs.isDead          = (state == STATE_DEAD) || hs.isDead;
        // the pause menu opened from the death screen must be able to draw and load
        if (state == STATE_PAUSED) hs.isDead = false;
#if ENGINE_ENABLE_DEBUG_HUD
        hs.showDebug       = g_ShowDebugOverlay;
#else
        hs.showDebug       = false;
#endif
        hs.dataFromFile       = (g_Config.loadedFromFile && g_Level.loadedFromFile);
        hs.weatherMode        = g_WeatherMode;
        hs.weatherBannerTimer = g_WeatherBannerTimer;
        hs.ramWithinBudget = g_MemStats.withinBudget;
        hs.ramUsedMB       = g_MemStats.usedPhysMB;
        hs.ramAvailMB      = g_MemStats.availPhysMB;
        hs.fps             = smoothFps;
        hs.frameMs         = smoothFrameMs;
        hs.updateMs        = smoothUpdMs;
        hs.renderMs        = smoothRndMs;
        if (realMode)
        {
            hs.aliveEnemies    = 0;
            hs.totalEnemies    = 0;
            hs.loadedMeshes    = CordonReal360::GetChunkCount();
            hs.loadedCustomTex = CordonReal360::GetLastVisibleChunks();
            hs.anomalyDanger   = 0.0f;
            hs.anomalyCount    = 0;
            hs.hasWolfPos      = true;
            hs.wolfPos         = XMFLOAT3(-206.0f, -19.88f, -136.0f);
            {
                FLOAT traderYaw = 0.0f;
                CordonSectors360::GetBunkerTraderSpot(hs.traderPos, traderYaw);
                // Sidorovich marker (cyan) while in the bunker / nearby
                FLOAT tdx = hs.traderPos.x - eyePos.x;
                FLOAT tdz = hs.traderPos.z - eyePos.z;
                hs.hasTraderPos = (tdx * tdx + tdz * tdz) < (60.0f * 60.0f);
            }
            // mini-radar scale: the bunker is a few metres across, the stairs a dozen or so
            {
                const CordonSectors360::SectorId sectorNow = CordonSectors360::CurrentSector();
                hs.radarRange = (sectorNow == CordonSectors360::SECTOR_BUNKER) ? 6.0f
                              : ((sectorNow == CordonSectors360::SECTOR_STAIRS) ? 14.0f : 0.0f);
            }
            if (CordonSectors360::CurrentSector() != CordonSectors360::SECTOR_OUTDOOR)
            {
                hs.hasExitPos = true;
                hs.exitPos    = XMFLOAT3(-248.05f, -24.80f, -134.48f);
            }
            hs.hasQuestTarget  = CordonSectors360::GetQuestTarget(hs.questTargetPos);
            hs.questActive     = (CordonSectors360::GetQuestStage() != CordonSectors360::QUEST_COMPLETE);
            strcpy_s(hs.questTitle, sizeof(hs.questTitle), CordonSectors360::GetQuestTitle());
            if (hs.hasQuestTarget)
            {
                FLOAT qdx = hs.questTargetPos.x - eyePos.x;
                FLOAT qdz = hs.questTargetPos.z - eyePos.z;
                sprintf_s(hs.questDistText, sizeof(hs.questDistText), "До цели: %d м",
                    (int)sqrtf(qdx * qdx + qdz * qdz));
            }
            else
            {
                hs.questDistText[0] = '\0';
            }
            hs.binocular = binoBlend;
            if (g_HitPulse > 0.0f) hs.hitMarkerTimer = g_HitPulse;   // a round found a bandit
            hs.deathFade = g_DeadTimer * 0.85f;
            FLOAT taskTimer = 0.0f;
            const char* taskName = CordonSectors360::GetTaskBanner(taskTimer);
            hs.taskTimer = taskTimer;
            strcpy_s(hs.taskName, sizeof(hs.taskName), taskName ? taskName : "");

            // Intro: letterbox; the monologue reuses the dialogue window in plain-line mode
            hs.cutscene = introActive;
            FLOAT bannerTimer = 0.0f;
            const char* bannerName = CordonSectors360::GetLocationBanner(bannerTimer);
            hs.locationTimer = bannerTimer;
            strcpy_s(hs.locationName, sizeof(hs.locationName), bannerName ? bannerName : "");

            if (introActive && CordonSectors360::GetIntroStage() == CordonSectors360::SIDOR_MONOLOGUE)
            {
                int monoCount = CordonSectors360::GetMonologueLineCount();
                int monoIndex = CordonSectors360::GetMonologueLineIndex();
                hs.npcDialogOpen  = true;
                hs.npcDialogIndex = monoIndex + 1;
                hs.npcDialogCount = monoCount;
                hs.npcReplyCount  = 0;
                hs.npcReplySel    = 0;
                strcpy_s(hs.npcDialogName, sizeof(hs.npcDialogName), CordonSectors360::GetMonologueSpeaker());
                strcpy_s(hs.npcDialogLine, sizeof(hs.npcDialogLine), CordonSectors360::GetMonologueLine(monoIndex));
                sprintf_s(hs.npcDialogHint, sizeof(hs.npcDialogHint),
                    "[A] ДАЛЕЕ (%d/%d)   [START]/[B] ПРОПУСТИТЬ", monoIndex + 1, monoCount);
            }

            // "[X] Поговорить" prompt + NPC dialogue menu (line + up to 4 replies)
            int talkIdx = CordonNpc360::GetTalkTarget();
            const char* npcName = "";
            if (talkIdx >= 0 && !CordonNpc360::IsDialogOpen() && !introActive &&
                CordonNpc360::GetNpcName(talkIdx, npcName))
            {
                hs.showPrompt = true;
                sprintf_s(hs.promptText, sizeof(hs.promptText), "[X] Поговорить: %s", npcName);
            }
            else if (!hs.showPrompt && CordonSectors360::IsFlashDriveAvailable(CordonNpc360::GetAliveBanditCount()))
            {
                // camp cleared: the flash drive lies on the clearing, X picks it up
                XMFLOAT3 flashPos(0.0f, 0.0f, 0.0f);
                CordonSectors360::GetFlashDrivePos(flashPos);
                FLOAT fdx = eyePos.x - flashPos.x;
                FLOAT fdz = eyePos.z - flashPos.z;
                if (fdx * fdx + fdz * fdz < 2.6f * 2.6f)
                {
                    hs.showPrompt = true;
                    strcpy_s(hs.promptText, sizeof(hs.promptText), "[X] ВЗЯТЬ ФЛЕШКУ");
                }
            }
            const char* dlgName = "";
            const char* dlgText = "";
            int dlgSel = 0;
            int dlgCnt = 0;
            if (CordonNpc360::GetDialogInfo(dlgName, dlgText, dlgSel, dlgCnt))
            {
                hs.npcDialogOpen  = true;
                hs.npcDialogIndex = dlgSel + 1;
                hs.npcDialogCount = dlgCnt;
                hs.npcReplyCount  = dlgCnt;
                hs.npcReplySel    = dlgSel;
                strcpy_s(hs.npcDialogName, sizeof(hs.npcDialogName), dlgName);
                strcpy_s(hs.npcDialogLine, sizeof(hs.npcDialogLine), dlgText);
                for (int ri = 0; ri < dlgCnt && ri < 4; ++ri)
                {
                    strcpy_s(hs.npcReplyText[ri], sizeof(hs.npcReplyText[ri]), CordonNpc360::GetDialogReply(ri));
                }
            }
        }
        else
        {
            hs.aliveEnemies    = Enemies360::GetAliveCount();
            hs.totalEnemies    = Enemies360::GetTotalCount();
            hs.loadedMeshes    = Mesh360::GetLoadedCount();
            hs.loadedCustomTex = Textures360::GetCustomCount();
            for (int ei = 0; ei < hs.totalEnemies && ei < MAX_HUD_ENEMY_PIPS; ++ei)
            {
                bool dummyBandit = false;
                hs.enemyAlivePips[ei] = Enemies360::GetEnemyInfo(ei, hs.enemyPositions[ei], dummyBandit);
            }

            hs.anomalyDanger = g_AnomDanger;
            hs.anomalyType   = (int)g_AnomType;
            hs.anomalyCount  = Anomalies360::GetCount();
            for (int ai = 0; ai < hs.anomalyCount && ai < MAX_HUD_ANOMALY_PIPS; ++ai)
            {
                Anomalies360::AnomalyType at = Anomalies360::ANOM_ELECTRO;
                bool dummyArmed = false;
                Anomalies360::GetAnomalyInfo(ai, hs.anomalyPositions[ai], at, dummyArmed);
                hs.anomalyTypes[ai] = (int)at;
            }

            hs.hasWolfPos = true;
            hs.wolfPos    = XMFLOAT3(-63.20f, 0.0f, -24.50f);

            Quest360::QuestStage qs = Quest360::GetStage();
            hs.hasQuestTarget = (qs != Quest360::STAGE_CREDITS);
            if (qs == Quest360::STAGE_TALK_WOLF_START || qs == Quest360::STAGE_RETURN_WOLF)
                hs.questTargetPos = XMFLOAT3(-63.20f, 0.0f, -24.50f);
            else if (qs == Quest360::STAGE_CLEAR_ATP)
                hs.questTargetPos = XMFLOAT3(77.0f, 0.0f, 28.0f);
            else if (qs == Quest360::STAGE_TAKE_FLASH)
                hs.questTargetPos = XMFLOAT3(79.5f, 1.08f, 17.5f);

            Quest360::FillHud(hs, state == STATE_CREDITS, eyePos, finalYaw);
            Trader360::FillHud(hs, eyePos);
            Items360::FillHud(hs, eyePos);
        }

        // Pause menu: items, cached slot list, pop-up note, build stamp
        hs.pauseMenu      = (state == STATE_PAUSED);
        hs.pauseSel       = g_PauseSel;
        hs.pauseSlot      = g_PauseSlot;
        hs.pauseNoteTimer = g_PauseNoteTimer;
        strcpy_s(hs.pauseNote, sizeof(hs.pauseNote), g_PauseNote);
        strcpy_s(hs.buildTime, sizeof(hs.buildTime), __DATE__ " " __TIME__);
        for (int si = 0; si < SaveSystem360::SLOT_COUNT; ++si)
        {
            static const char* SECTOR_NAMES[CordonSectors360::SECTOR_COUNT] =
            {
                "ДЕРЕВНЯ", "БУНКЕР", "ЛЕСТНИЦА"
            };
            const int slotNo = si + 1;
            const int st = SaveSystem360::GetSlotState(slotNo);
            hs.pauseSlotState[si] = st;
            if (st == SaveSystem360::SLOT_VALID)
            {
                SaveSystem360::SavePayload pl;
                ZeroMemory(&pl, sizeof(pl));
                SaveSystem360::GetSlotStamp(slotNo, pl);
                const char* where = (pl.sector >= 0 && pl.sector < CordonSectors360::SECTOR_COUNT)
                    ? SECTOR_NAMES[pl.sector] : "?";
                sprintf_s(hs.pauseSlotText[si], sizeof(hs.pauseSlotText[si]),
                    "СЛОТ %d   %s   %02d.%02d.%d %02d:%02d",
                    slotNo, where,
                    (int)pl.day, (int)pl.month, (int)pl.year, (int)pl.hour, (int)pl.minute);
            }
            else
            {
                sprintf_s(hs.pauseSlotText[si], sizeof(hs.pauseSlotText[si]),
                    "СЛОТ %d   %s", slotNo, (st == SaveSystem360::SLOT_EMPTY) ? "ПУСТО" : "ПОВРЕЖДЕНО");
            }
        }

        Renderer360::RenderHud(hs);
        LARGE_INTEGER renderEndTick;
        QueryPerformanceCounter(&renderEndTick);
        outRenderMs = (FLOAT)((renderEndTick.QuadPart - renderStartTick.QuadPart) * invFreq * 1000.0);

        Renderer360::EndFrame(true);
    }
}
