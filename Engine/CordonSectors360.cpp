// ============================================================================
// CordonSectors360.cpp — Light sector / portal framework + intro sequence + start task
// - Three sectors: OUTDOOR (heightmap ground), BUNKER (explicit floor/ceiling, soft
//   wall clamp) and STAIRS (the real SoC 3-flight stone staircase west of the bunker:
//   walkable rectangles give the floor height, wall segments keep the player inside)
// - Links are walked through (no teleport): bunker west door -> stairs -> surface opening
// - PlayerWeapon360 re-snaps Y to the heightmap every frame; Update() re-applies the
//   sector floor afterwards
// - Zero heap allocations in game loop
// ============================================================================

#include <xtl.h>
#include <xboxmath.h>
#include <math.h>
#include <string.h>
#include "Engine/CordonSectors360.h"
#include "Engine/CordonReal360.h"
#include "Engine/Input360.h"
#include "Engine/Renderer360.h"
#include "Game/PlayerWeapon360.h"
#include "Engine/Log360.h"

namespace CordonSectors360
{
    // --- Sidorovich bunker (village_manifest.txt: crete_podval / crete_plitka_qllab) ---
    static const FLOAT BUNKER_MIN_X = -248.08f;
    static const FLOAT BUNKER_MIN_Y = -24.80f;   // floor
    static const FLOAT BUNKER_MIN_Z = -136.11f;
    static const FLOAT BUNKER_MAX_X = -240.81f;
    static const FLOAT BUNKER_MAX_Y = -21.61f;   // ceiling
    static const FLOAT BUNKER_MAX_Z = -132.74f;

    // Canonical SoC layout (verified from village_manifest.txt & grnd_grnd_concrete_1.m360):
    // - Player spawns in the west vestibule facing east (+X) at the service window/table
    // - Sidorovich stands east of wood_table_03 (-245.67..-244.89), in the clear gap between
    //   the table and the mtl_fence2n cage (-243.39), right behind the service window
    // - Behind the player (-X) is the real west bunker exit leading to the 3-flight staircase
    static const FLOAT BUNKER_SPAWN_X   = -246.70f;
    static const FLOAT BUNKER_SPAWN_Z   = -134.10f;    // service window centre line
    static const FLOAT BUNKER_SPAWN_YAW =  1.5708f;    // facing east (+X) toward Sidorovich

    // Window in the partition (x = -245.85): opening Z[-134.76..-133.26], sill Y = -23.94,
    // counter board Y = -23.80, bars Y[-23.00..-22.28]; the head (top ~ -23.05) sits in the
    // open band between the counter and the bars. 2.60 m from the spawn, 3.78 m from the
    // outer door threshold: the 3.5 m talk radius never reaches the west exit.
    static const FLOAT TRADER_X   = -244.10f;          // centre of the gap: table leg (-244.58) .. cage (-243.39)
    static const FLOAT TRADER_Z   = -134.10f;
    static const FLOAT TRADER_YAW = -1.5708f;          // facing west (-X) toward the player

    // glow_galogen ceiling lamp (village_manifest.txt)
    static const FLOAT LAMP_X = -244.50f;
    static const FLOAT LAMP_Y = -21.70f;
    static const FLOAT LAMP_Z = -134.45f;

    // Real west exit (mtl_mtl_bochka_03_r jamb faces): doorway Z[-135.04..-133.82],
    // Y[-24.63..-21.99] in the west wall x = -248.08; the closed leaf mtl_mtl_walls2_1
    // (X[-248.30..-248.11]) is hidden by CordonReal360 so the landing is visible
    static const FLOAT DOOR_Z_MIN        = -135.04f;
    static const FLOAT DOOR_Z_MAX        = -133.82f;
    static const FLOAT DOOR_CENTER_Z     = -134.43f;
    static const FLOAT BUNKER_EXIT_X     = -247.88f;   // walking west through doorway -> SECTOR_STAIRS
    static const FLOAT STAIRS_RETURN_X   = -247.55f;   // 0.33 m hysteresis back into SECTOR_BUNKER

    // Real 3-flight west staircase (grnd_grnd_concrete_1.m360 landings + step treads of
    // mtl_mtl_bochka_01.m360), walkable rectangles { minX, minZ, maxX, maxZ }:
    //   L0  X[-251.63..-248.08] Z[-136.43..-132.42] Y=-24.80   landing outside the bunker door
    //   F1  X[-254.65..-251.63] Z[-135.49..-133.37] 6 steps west,  Y -24.80 -> -23.38
    //   L1  X[-256.77..-254.65] Z[-135.49..-133.18] Y=-23.38
    //   F2  X[-256.77..-254.65] Z[-133.18..-128.30] 10 steps +Z,   Y -23.38 -> -21.02
    //   L2  X[-256.77..-254.46] Z[-128.30..-126.18] Y=-21.02
    //   F3  X[-254.46..-251.70] Z[-128.30..-126.18] 6 steps east,  Y -21.02 -> surface
    enum StairRect
    {
        RECT_L0 = 0,
        RECT_F1,
        RECT_L1,
        RECT_F2,
        RECT_L2,
        RECT_F3,
        RECT_COUNT
    };
    static const FLOAT STAIR_RECTS[RECT_COUNT][4] =
    {
        { -251.63f, -136.43f, -248.08f, -132.42f },
        { -254.65f, -135.49f, -251.63f, -133.37f },
        { -256.77f, -135.49f, -254.65f, -133.18f },
        { -256.77f, -133.18f, -254.65f, -128.30f },
        { -256.77f, -128.30f, -254.46f, -126.18f },
        { -254.46f, -128.30f, -251.70f, -126.18f }
    };
    static const FLOAT STAIR_Y_L0    = -24.80f;
    static const FLOAT STAIR_Y_L1    = -23.38f;
    static const FLOAT STAIR_Y_L2    = -21.02f;

    // Walking surface of every flight: a polyline through the real nosing points (treads
    // measured on the exported meshes: 0.47 m treads, 0.23 m risers). The first key of a
    // flight lies on the lower landing, the last one on the upper landing, so each junction
    // is flush; between two nosings the smooth line never drops below a visible step by
    // more than the first riser. F1 / F3 are keyed by x, F2 by z.
    struct StairKey
    {
        FLOAT s, y;
    };
    static const StairKey F1_KEYS[5] =
    {
        { -254.65f, STAIR_Y_L1    }, { -254.00f, -23.418f }, { -253.06f, -23.852f },
        { -252.12f, -24.323f },     { -251.63f, STAIR_Y_L0 }
    };
    static const StairKey F2_KEYS[7] =
    {
        { -133.18f, STAIR_Y_L1    }, { -132.72f, -22.964f }, { -131.78f, -22.499f },
        { -130.84f, -22.027f },     { -129.90f, -21.558f }, { -128.96f, -21.090f },
        { -128.30f, STAIR_Y_L2 }
    };
    static const StairKey F3_KEYS[5] =
    {
        { -254.46f, STAIR_Y_L2    }, { -254.01f, -20.619f }, { -253.07f, -20.153f },
        { -252.59f, -19.902f },     { -252.06f, -19.657f }
    };
    // From the last F3 nosing the real steps are followed by the ground slab, so the last
    // 0.36 m of the flight ease into the heightmap height of the surface exit
    static const FLOAT F3_TOP_S     = -252.06f;
    static const FLOAT F3_TOP_Y     = -19.657f;

    // Solid walls around the stairwell { x1, z1, x2, z2 }: the player circle is pushed out.
    // The bunker west wall is 0.22 m thick (X[-248.30..-248.08]): indices 0 / 1 are its inner
    // (bunker) face, 2 / 3 its outer (landing) face; the doorway is the tunnel between them.
    // A zero-length entry is a point obstacle (ResolveWallSeg uses its end point).
    static const int STAIR_WALL_COUNT = 18;
    static const FLOAT STAIR_WALLS[STAIR_WALL_COUNT][4] =
    {
        { -248.08f, -136.43f, -248.08f, -135.04f },   // 0: bunker west wall, inner face, south of the door
        { -248.08f, -133.82f, -248.08f, -132.42f },   // 1: bunker west wall, inner face, north of the door
        { -248.30f, -136.43f, -248.30f, -135.04f },   // 2: bunker west wall, outer face, south of the door
        { -248.30f, -133.82f, -248.30f, -132.42f },   // 3: bunker west wall, outer face, north of the door
        { -251.63f, -136.43f, -248.30f, -136.43f },   // landing 0, south
        { -251.63f, -132.42f, -248.30f, -132.42f },   // landing 0, north
        { -251.63f, -135.49f, -251.63f, -136.43f },   // landing 0 -> flight 1, south return
        { -251.63f, -132.42f, -251.63f, -133.37f },   // landing 0 -> flight 1, north return
        { -254.65f, -135.49f, -251.63f, -135.49f },   // flight 1, south
        { -254.65f, -133.37f, -251.63f, -133.37f },   // flight 1, north
        { -256.77f, -135.49f, -254.65f, -135.49f },   // landing 1, south
        { -256.77f, -126.18f, -256.77f, -135.49f },   // west wall: landing 1 + flight 2 + landing 2
        { -254.65f, -133.37f, -254.65f, -133.18f },   // corner stub: flight 1 north wall -> flight 2
        { -254.65f, -128.30f, -254.65f, -133.18f },   // flight 2, east
        { -254.46f, -128.30f, -251.70f, -128.30f },   // flight 3, south
        { -254.46f, -126.18f, -251.70f, -126.18f },   // flight 3, north
        { -256.77f, -126.18f, -254.46f, -126.18f },   // landing 2, north
        { -251.215f, -132.866f, -251.215f, -132.866f }  // lamp bollard on landing 0 (r 0.045, 1.53 m tall)
    };
    static const int BUNKER_JAMB_WALLS = 2;           // indices 0 .. 1: applied inside the bunker too

    static const FLOAT STAIR_X0          = -248.08f;   // bunker west wall (kept for API compatibility)
    static const FLOAT STAIR_X1          = -251.70f;   // top surface exit X
    static const FLOAT STAIR_MIN_Z       = -136.43f;
    static const FLOAT STAIR_MAX_Z       = -126.18f;
    static const FLOAT STAIR_EXIT_Z_MIN  = -128.30f;
    static const FLOAT STAIR_EXIT_Z_MAX  = -126.18f;
    static const FLOAT STAIR_CLEAR       = 2.60f;
    static const FLOAT STAIR_ENTRY_DEPTH = 0.30f;   // outdoor band in front of the flight 3 mouth

    static const FLOAT WOLF_X = -206.0f;                // Rookie Village marker
    static const FLOAT WOLF_Z = -136.0f;

    static const FLOAT PLAYER_RADIUS = 0.45f;
    static const FLOAT BLOCKER_RADIUS = 0.15f;        // tight interior prop pad so the aisle stays walkable

    // Interior solids the player circle is kept out of: { minX, minZ, maxX, maxZ, pad }
    struct Blocker
    {
        FLOAT minX, minZ, maxX, maxZ, pad;
    };
    static const int BLOCKER_COUNT = 3;
    static const Blocker BLOCKERS[BLOCKER_COUNT] =
    {
        // Partition with the service window (crete_podval + mtl_mtl_arm_2, x -245.98..-245.75,
        // wall to wall): Sidorovich is talked to through the opening, never walked around
        { -245.98f, -136.11f, -245.75f, -132.74f, PLAYER_RADIUS },
        // Wall shelf on the west wall north of the exit door (mtl_mtl_bochka_01, board at
        // Y -23.90..-23.79, 0.54 m deep). No pad: it only stops the camera point from
        // entering the board, so a player sliding along the north wall is not caught by it
        { -248.08f, -133.40f, -247.49f, -133.26f, 0.0f },
        { -245.77f, -134.80f, -244.90f, -133.30f, BLOCKER_RADIUS }    // wood_table_03
    };

    static const FLOAT WALL_SOFTNESS = 16.0f;         // 1/s, soft clamp rate
    static const FLOAT CEILING_CLEAR = 0.20f;
    static const FLOAT PROP_RESTITUTION = 0.40f;
    static const FLOAT PROP_FRICTION    = 0.76f;

    // --- Intro sequence ---
    static const FLOAT CUTSCENE_DURATION  = 5.5f;
    static const FLOAT MONOLOGUE_LINE_SEC = 6.4f;

    // Camera keyframes (time, pos, yaw, pitch); positive pitch looks down.
    // The last key is the player eye pose (x/y/z replaced at runtime).
    struct CamKey
    {
        FLOAT t, x, y, z, yaw, pitch;
    };
    static const CamKey CUT_KEYS[3] =
    {
        { 0.0f, -247.70f, -22.30f, -133.20f, 1.95f, 0.30f },   // west corner above vestibule, looking down east
        { 2.8f, -247.30f, -22.95f, -133.80f, 1.72f, 0.12f },   // settling toward the service window
        { 5.5f,   0.0f,    0.0f,    0.0f,    1.5708f, 0.0f }   // player eye pose facing Sidorovich (+X)
    };

    // Sidorovich over the unconscious Marked One: rescue, amnesia, Strelok
    static const char* MONOLOGUE[4] =
    {
        "Очнулся, Меченый? Еле дотащили тебя до бункера: весь в крови, без сознания. Хорошо, что мои люди неподалеку оказались.",
        "Сам-то ничего не помнишь? И как тебя зовут, и как ты в Зоне оказался? Вот то-то и оно. Память к тебе вернется, если поживешь.",
        "Но ты не тоскуй. Есть у меня к тебе дело. Люди бают, что шел ты от самого Стрелка, когда тебя нашли. А Стрелок - фигура серьезная.",
        "Ладно, подойди, поговорим. Выбирай, как мы с тобой поступим."
    };
    static const int MONOLOGUE_COUNT = (int)(sizeof(MONOLOGUE) / sizeof(MONOLOGUE[0]));

    static const char* QUEST_TITLES[7] =
    {
        "Найти Стрелка",
        "Поговорить с Сидоровичем",
        "Забрать информацию у разведчика",
        "Поговорить с Волком",
        "Забрать флешку у бандитов",
        "Отнести флешку Сидоровичу",
        "Задание выполнено"
    };

    // Shustry's flash drive: middle of the bandit camp clearing (flat heightmap cell)
    static const FLOAT FLASH_X = -186.2f;
    static const FLOAT FLASH_Z = -166.6f;

    static const int LINK_COUNT = 2;   // bunker <-> stairs, stairs <-> surface

    static bool        g_Active        = false;
    static SectorId    g_Sector        = SECTOR_OUTDOOR;
    static FLOAT       g_StairTopY     = -19.75f;
    static FLOAT       g_BannerTimer   = 0.0f;
    static const char* g_BannerName    = "";
    static UINT        g_QuestFlags    = 0;

    static QuestStage  g_Quest         = QUEST_FIND_STRELKA;
    static FLOAT       g_TaskTimer     = 0.0f;
    static const char* g_TaskName      = "";

    static IntroStage  g_IntroStage    = FREE_ROAM;
    static FLOAT       g_CutsceneT     = 0.0f;
    static FLOAT       g_MonologueT    = 0.0f;
    static int         g_MonologueLine = 0;
    static FLOAT       g_DoorDbgTimer  = 0.0f;

    static FLOAT ClampF(FLOAT v, FLOAT lo, FLOAT hi)
    {
        return (v < lo) ? lo : ((v > hi) ? hi : v);
    }

    static FLOAT SmoothStep01(FLOAT t)
    {
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        return t * t * (3.0f - 2.0f * t);
    }

    // Soft push-out of the player circle from an interior solid AABB (already padded)
    static void ResolveBlocker(FLOAT& px, FLOAT& pz, FLOAT k, const Blocker& b)
    {
        FLOAT loX = b.minX - b.pad, hiX = b.maxX + b.pad;
        FLOAT loZ = b.minZ - b.pad, hiZ = b.maxZ + b.pad;
        if (px <= loX || px >= hiX || pz <= loZ || pz >= hiZ) return;

        FLOAT dW = px - loX, dE = hiX - px, dN = pz - loZ, dS = hiZ - pz;
        FLOAT best = dW;
        FLOAT tx = px, tz = pz;
        if (dE < best) { best = dE; tx = hiX; tz = pz; }
        if (dN < best) { best = dN; tx = px; tz = loZ; }
        if (dS < best) { best = dS; tx = px; tz = hiZ; }
        if (best == dW) { tx = loX; tz = pz; }
        px += (tx - px) * k;
        pz += (tz - pz) * k;
    }

    static void SetSector(SectorId to)
    {
        if (to == g_Sector) return;
        g_Sector = to;
        g_BannerName = (to == SECTOR_BUNKER) ? "БУНКЕР СИДОРОВИЧА"
                      : (to == SECTOR_OUTDOOR) ? "ДЕРЕВНЯ НОВИЧКОВ" : "";
        g_BannerTimer = (g_BannerName[0] != '\0') ? 3.0f : 0.0f;
        const XMFLOAT3& p = PlayerWeapon360::GetPos();
        Log360::Write("[SECTOR] -> %s at (%.2f, %.2f, %.2f)",
            (to == SECTOR_BUNKER) ? "BUNKER" : ((to == SECTOR_STAIRS) ? "STAIRS" : "OUTDOOR"),
            p.x, p.y, p.z);
        Log360::Flush();
    }

    void Init()
    {
        g_Active = CordonReal360::IsActive();
        if (!g_Active)
        {
            g_IntroStage = FREE_ROAM;
            return;
        }

        // Top of the 3rd flight = real terrain height at the surface exit (-251.70, -127.20)
        FLOAT top = CordonReal360::GetTerrainHeight(STAIR_X1, -127.20f);
        if (top < -20.5f) top = -19.6f;
        g_StairTopY = top;

        Log360::Write("[SECTOR] OUTDOOR + BUNKER x[-248.08..-240.81] y[-24.80..-21.61] z[-136.11..-132.74] + WEST 3-FLIGHT STAIRS (door z[-135.04..-133.82]) -> surface (%.2f, %.2f, %.2f), %d links",
            STAIR_X1, g_StairTopY, -127.20f, LINK_COUNT);
    }

    void GetBunkerBounds(XMFLOAT3& outMin, XMFLOAT3& outMax)
    {
        outMin = XMFLOAT3(BUNKER_MIN_X, BUNKER_MIN_Y, BUNKER_MIN_Z);
        outMax = XMFLOAT3(BUNKER_MAX_X, BUNKER_MAX_Y, BUNKER_MAX_Z);
    }

    void GetBunkerFloorCeil(FLOAT& outFloorY, FLOAT& outCeilY)
    {
        outFloorY = BUNKER_MIN_Y;
        outCeilY  = BUNKER_MAX_Y;
    }

    void GetBunkerLampPos(XMFLOAT3& outPos)
    {
        outPos = XMFLOAT3(LAMP_X, LAMP_Y, LAMP_Z);
    }

    void GetBunkerTraderSpot(XMFLOAT3& outPos, FLOAT& outYaw)
    {
        outYaw = TRADER_YAW;
        outPos = XMFLOAT3(TRADER_X, BUNKER_MIN_Y, TRADER_Z);
    }

    void GetBunkerSpawn(FLOAT eyeY, XMFLOAT3& outPos, FLOAT& outYaw)
    {
        outYaw = BUNKER_SPAWN_YAW;
        outPos = XMFLOAT3(BUNKER_SPAWN_X, BUNKER_MIN_Y + eyeY, BUNKER_SPAWN_Z);
    }

    // Linear interpolation along a flight polyline (clamped at both ends)
    static FLOAT StairPolyY(const StairKey* keys, int count, FLOAT s)
    {
        if (s <= keys[0].s) return keys[0].y;
        for (int i = 1; i < count; ++i)
        {
            if (s <= keys[i].s)
            {
                FLOAT t = (s - keys[i - 1].s) / (keys[i].s - keys[i - 1].s);
                return keys[i - 1].y + (keys[i].y - keys[i - 1].y) * t;
            }
        }
        return keys[count - 1].y;
    }

    // Floor height of the staircase at (x, z): the level of the rectangle that contains the
    // point, flights along their nosing polylines. Shared edges are flush in every
    // direction. Outside every rectangle (only the doorway itself) the bunker floor level
    // is used. Flight 3 eases into the heightmap height (terrainY), so the hand-over to
    // SECTOR_OUTDOOR has no step.
    static FLOAT StairFloorAt(FLOAT x, FLOAT z, FLOAT terrainY)
    {
        for (int i = 0; i < RECT_COUNT; ++i)
        {
            const FLOAT* r = STAIR_RECTS[i];
            if (x < r[0] || x > r[2] || z < r[1] || z > r[3]) continue;

            switch (i)
            {
                case RECT_F1:
                    return StairPolyY(F1_KEYS, 5, x);
                case RECT_F2:
                    return StairPolyY(F2_KEYS, 7, z);
                case RECT_F3:
                {
                    FLOAT y = StairPolyY(F3_KEYS, 5, x);
                    if (x > F3_TOP_S)
                    {
                        y += (terrainY - F3_TOP_Y) * ClampF((x - F3_TOP_S) / (STAIR_X1 - F3_TOP_S), 0.0f, 1.0f);
                    }
                    return y;
                }
                case RECT_L1:
                    return STAIR_Y_L1;
                case RECT_L2:
                    return STAIR_Y_L2;
                default:
                    return STAIR_Y_L0;
            }
        }
        return BUNKER_MIN_Y;
    }

    // Pushes a circle (x, z, radius) out of one wall segment
    static void ResolveWallSeg(FLOAT& px, FLOAT& pz, FLOAT radius, const FLOAT* w)
    {
        FLOAT ex = w[2] - w[0], ez = w[3] - w[1];
        FLOAT dx = px - w[0], dz = pz - w[1];
        FLOAT lenSq = ex * ex + ez * ez;
        FLOAT t = (lenSq > 0.0001f) ? ((dx * ex + dz * ez) / lenSq) : 0.0f;
        if (t < 0.0f) t = 0.0f;
        else if (t > 1.0f) t = 1.0f;
        FLOAT cx = w[0] + ex * t, cz = w[1] + ez * t;
        FLOAT ox = px - cx, oz = pz - cz;
        FLOAT dSq = ox * ox + oz * oz;
        if (dSq >= radius * radius || dSq < 1e-8f) return;
        FLOAT inv = radius / sqrtf(dSq);
        px = cx + ox * inv;
        pz = cz + oz * inv;
    }

    // Pushes a circle (x, z, radius) out of every stairwell wall; two passes settle corners
    static void ResolveStairWalls(FLOAT& px, FLOAT& pz, FLOAT radius)
    {
        for (int pass = 0; pass < 2; ++pass)
        {
            for (int i = 0; i < STAIR_WALL_COUNT; ++i)
            {
                ResolveWallSeg(px, pz, radius, STAIR_WALLS[i]);
            }
        }
    }

    static FLOAT WestStairFloorY(FLOAT x, FLOAT z)
    {
        return StairFloorAt(x, z, g_StairTopY);
    }

    FLOAT StairFloorY(FLOAT x)
    {
        return StairFloorAt(x, DOOR_CENTER_Z, g_StairTopY);
    }

    void GetStairsRange(FLOAT& outX0, FLOAT& outX1, FLOAT& outMinZ, FLOAT& outMaxZ, FLOAT& outTopY)
    {
        outX0 = STAIR_X0; outX1 = STAIR_X1;
        outMinZ = STAIR_MIN_Z; outMaxZ = STAIR_MAX_Z;
        outTopY = g_StairTopY;
    }

    UINT GetPortalCount()
    {
        return (UINT)LINK_COUNT;
    }

    void StartInBunker(FLOAT eyeY)
    {
        if (!g_Active) return;

        XMFLOAT3 spawnPos(0.0f, 0.0f, 0.0f);
        FLOAT    spawnYaw = 0.0f;
        GetBunkerSpawn(eyeY, spawnPos, spawnYaw);
        PlayerWeapon360::Teleport(spawnPos.x, spawnPos.y, spawnPos.z, spawnYaw);

        g_Sector        = SECTOR_BUNKER;
        g_BannerTimer   = 0.0f;
        g_BannerName    = "";
        g_IntroStage    = INTRO_CUTSCENE;
        g_CutsceneT     = 0.0f;
        g_MonologueT    = 0.0f;
        g_MonologueLine = 0;
        g_Quest         = QUEST_FIND_STRELKA;
        g_QuestFlags    = 0;
        g_TaskName      = QUEST_TITLES[QUEST_FIND_STRELKA];   // title over the fade-in, like the original
        g_TaskTimer     = 6.0f;
        Log360::Write("[SECTOR] Start in BUNKER at (%.3f, %.3f, %.3f)", spawnPos.x, spawnPos.y, spawnPos.z);
    }

    void Update(FLOAT dt, FLOAT eyeY)
    {
        if (!g_Active) return;

        if (g_BannerTimer > 0.0f)
        {
            g_BannerTimer = (g_BannerTimer > dt) ? (g_BannerTimer - dt) : 0.0f;
        }
        if (g_TaskTimer > 0.0f)
        {
            g_TaskTimer = (g_TaskTimer > dt) ? (g_TaskTimer - dt) : 0.0f;
        }
        UpdateWallmarks(dt);

        XMFLOAT3& p = PlayerWeapon360::GetMutablePos();
        const FLOAT terrainY = CordonReal360::GetTerrainHeight(p.x, p.z);
        const FLOAT k = 1.0f - expf(-WALL_SOFTNESS * dt);

        if (g_Sector == SECTOR_BUNKER)
        {
            // PlayerWeapon360 just set y = terrain + eyeY + jump: keep only the jump arc
            FLOAT jumpOff = p.y - (terrainY + eyeY);
            if (jumpOff < 0.0f) jumpOff = 0.0f;
            FLOAT maxJump = (BUNKER_MAX_Y - CEILING_CLEAR) - (BUNKER_MIN_Y + eyeY);
            if (jumpOff > maxJump) jumpOff = maxJump;
            p.y = BUNKER_MIN_Y + eyeY + jumpOff;

            // Soft wall clamp inside the bunker. The west doorway (jamb faces Z[-135.04..-133.82])
            // opens straight onto the real 3-flight staircase; the east wall stays closed.
            FLOAT loX = BUNKER_MIN_X - 0.30f;
            FLOAT hiX = BUNKER_MAX_X - PLAYER_RADIUS;
            FLOAT loZ = BUNKER_MIN_Z + PLAYER_RADIUS;
            FLOAT hiZ = BUNKER_MAX_Z - PLAYER_RADIUS;
            const bool inDoorZ = (p.z > DOOR_Z_MIN) && (p.z < DOOR_Z_MAX);
            if (!inDoorZ)
            {
                loX = BUNKER_MIN_X + PLAYER_RADIUS;
            }
            p.x += (ClampF(p.x, loX, hiX) - p.x) * k;
            p.z += (ClampF(p.z, loZ, hiZ) - p.z) * k;
            for (int i = 0; i < BLOCKER_COUNT; ++i)
            {
                ResolveBlocker(p.x, p.z, k, BLOCKERS[i]);
            }
            // Door jambs are solid: the circle slides around the corner into the opening, so
            // it is always centred in the doorway before the sector hands over to the stairs
            for (int i = 0; i < BUNKER_JAMB_WALLS; ++i)
            {
                ResolveWallSeg(p.x, p.z, PLAYER_RADIUS, STAIR_WALLS[i]);
            }

            if (p.x < BUNKER_MIN_X + 1.8f)
            {
                g_DoorDbgTimer -= dt;
                if (g_DoorDbgTimer <= 0.0f)
                {
                    g_DoorDbgTimer = 1.0f;
                    Log360::Write("[DOOR_DBG] sec=%d pos=(%.2f,%.2f,%.2f) inDoorZ=%d",
                        (int)g_Sector, p.x, p.y, p.z, inDoorZ ? 1 : 0);
                    Log360::Flush();
                }
            }
            else
            {
                g_DoorDbgTimer = 0.0f;
            }

            // Walked west through the bunker exit door -> real 3-flight staircase
            if (p.x < BUNKER_EXIT_X && p.z > DOOR_Z_MIN && p.z < DOOR_Z_MAX)
            {
                g_DoorDbgTimer = 0.0f;
                SetSector(SECTOR_STAIRS);
            }
        }
        else if (g_Sector == SECTOR_STAIRS)
        {
            // Follow the real 3-flight staircase floor height continuously
            FLOAT floorY  = StairFloorAt(p.x, p.z, terrainY);
            FLOAT jumpOff = p.y - (terrainY + eyeY);
            if (jumpOff < 0.0f) jumpOff = 0.0f;
            FLOAT maxJump = STAIR_CLEAR - CEILING_CLEAR - eyeY;
            if (jumpOff > maxJump) jumpOff = maxJump;
            p.y = floorY + eyeY + jumpOff;

            // Solid stairwell walls: landing 0 -> flight 1 -> landing 1 -> flight 2 -> landing 2 -> flight 3
            ResolveStairWalls(p.x, p.z, PLAYER_RADIUS);

            if (p.x > STAIRS_RETURN_X && p.z > DOOR_Z_MIN && p.z < DOOR_Z_MAX)
            {
                SetSector(SECTOR_BUNKER);          // back into the bunker vestibule
            }
            else if (p.x >= STAIR_X1 && p.z >= STAIR_EXIT_Z_MIN && p.z <= STAIR_EXIT_Z_MAX)
            {
                p.y = terrainY + eyeY;             // reached surface: hand over to heightmap
                SetSector(SECTOR_OUTDOOR);
            }
        }
        else
        {
            // Outdoors: stepping west into the top opening of flight 3 (band narrowed by the
            // player radius, so the stairwell walls never have to shove the circle on entry)
            if (p.x <= STAIR_X1 && p.x >= STAIR_X1 - STAIR_ENTRY_DEPTH &&
                p.z >= STAIR_EXIT_Z_MIN + PLAYER_RADIUS && p.z <= STAIR_EXIT_Z_MAX - PLAYER_RADIUS)
            {
                p.y = StairFloorAt(p.x, p.z, terrainY) + eyeY;
                SetSector(SECTOR_STAIRS);
            }
        }
    }

    SectorId CurrentSector()
    {
        return g_Sector;
    }

    IntroStage GetIntroStage()
    {
        return g_IntroStage;
    }

    bool IsIntroActive()
    {
        return g_Active && (g_IntroStage != FREE_ROAM);
    }

    static void EndIntro()
    {
        g_IntroStage = FREE_ROAM;
        g_MonologueLine = MONOLOGUE_COUNT;
        if (g_Quest == QUEST_FIND_STRELKA)
        {
            SetQuestStage(QUEST_TALK_TRADER);
        }
    }

    bool UpdateIntro(FLOAT dt)
    {
        if (!IsIntroActive()) return false;

        const bool skip = Input360::IsPressed(XINPUT_GAMEPAD_START) || Input360::IsPressed(XINPUT_GAMEPAD_B);
        const bool next = Input360::IsPressed(XINPUT_GAMEPAD_A);

        if (g_IntroStage == INTRO_CUTSCENE)
        {
            g_CutsceneT += dt;
            if (skip || g_CutsceneT >= CUTSCENE_DURATION)
            {
                g_IntroStage    = SIDOR_MONOLOGUE;
                g_MonologueT    = 0.0f;
                g_MonologueLine = 0;
            }
        }
        else if (g_IntroStage == SIDOR_MONOLOGUE)
        {
            if (skip)
            {
                EndIntro();
            }
            else
            {
                g_MonologueT += dt;
                if (next || g_MonologueT >= MONOLOGUE_LINE_SEC)
                {
                    g_MonologueLine++;
                    g_MonologueT = 0.0f;
                    if (g_MonologueLine >= MONOLOGUE_COUNT) EndIntro();
                }
            }
        }

        // The gameplay lock must drop as soon as the intro is over
        return IsIntroActive();
    }

    bool GetCutsceneCamera(FLOAT eyeY, XMFLOAT3& outPos, FLOAT& outYaw, FLOAT& outPitch)
    {
        if (!g_Active || g_IntroStage != INTRO_CUTSCENE) return false;

        XMFLOAT3 eye(0.0f, 0.0f, 0.0f);
        FLOAT    eyeYaw = 0.0f;
        GetBunkerSpawn(eyeY, eye, eyeYaw);
        const int last = (int)(sizeof(CUT_KEYS) / sizeof(CUT_KEYS[0])) - 1;

        FLOAT x = CUT_KEYS[0].x, y = CUT_KEYS[0].y, z = CUT_KEYS[0].z;
        FLOAT yaw = CUT_KEYS[0].yaw, pitch = CUT_KEYS[0].pitch;
        for (int i = 0; i < last; ++i)
        {
            const CamKey& a = CUT_KEYS[i];
            const CamKey& b = CUT_KEYS[i + 1];
            FLOAT bx = b.x, by = b.y, bz = b.z;
            if (i + 1 == last)   // final key = the player's eye pose
            {
                bx = eye.x;
                by = eye.y;
                bz = eye.z;
            }
            if (g_CutsceneT <= a.t) break;

            FLOAT seg = b.t - a.t;
            FLOAT u   = (seg > 0.0001f) ? SmoothStep01((g_CutsceneT - a.t) / seg) : 1.0f;
            x     = a.x     + (bx      - a.x)     * u;
            y     = a.y     + (by      - a.y)     * u;
            z     = a.z     + (bz      - a.z)     * u;
            yaw   = a.yaw   + (b.yaw   - a.yaw)   * u;
            pitch = a.pitch + (b.pitch - a.pitch) * u;
            if (g_CutsceneT <= b.t) break;
        }

        outPos   = XMFLOAT3(x, y, z);
        outYaw   = yaw;
        outPitch = pitch;
        return true;
    }

    int GetMonologueLineCount()
    {
        return MONOLOGUE_COUNT;
    }

    int GetMonologueLineIndex()
    {
        return g_MonologueLine;
    }

    const char* GetMonologueLine(int index)
    {
        if (index < 0 || index >= MONOLOGUE_COUNT) return "";
        return MONOLOGUE[index];
    }

    const char* GetMonologueSpeaker()
    {
        return "Сидорович";
    }

    // --- Dynamic props of the sector pass (unit cubes via the world shader): Shustry's
    // flash drive and the bullet marks. The procedural stair corridor of the old east exit
    // (RenderStairs steps / walls / lamps behind door_door_trader) is gone: the exit is the
    // real SoC west 3-flight staircase, drawn by CordonReal360 from the level meshes. ---
    static void StairBox(DrawCubeCallback drawCube, FLOAT cx, FLOAT cy, FLOAT cz,
                         FLOAT sx, FLOAT sy, FLOAT sz, FLOAT r, FLOAT g, FLOAT b, bool emissive)
    {
        XMMATRIX world = XMMatrixScaling(sx, sy, sz) * XMMatrixTranslation(cx, cy, cz);
        drawCube(world, XMFLOAT4(r, g, b, 1.0f), emissive);
    }

    // Bullet marks: fixed ring buffer, the oldest slot is reused first
    struct Wallmark
    {
        bool     used;
        XMFLOAT3 pos;
        XMFLOAT3 nrm;
        FLOAT    age;     // seconds; 0..0.08 = pop-in, < 0.06 = spark
    };
    static Wallmark g_Marks[WALLMARK_COUNT];
    static int      g_MarkCursor = 0;

    void RenderStairs(DrawCubeCallback drawCube)
    {
        if (!g_Active || !drawCube) return;

        // World pass state may have been changed by the interior / NPC renderers
        Renderer360::BindCubeGeometry();
        // No procedural stairs any more (the old east-wall steps behind door_door_trader were
        // removed): landing 0, the three flights and the landings are real level geometry.

        // Shustry's flash drive in the bandit camp: a small case with a light beam,
        // visible once the camp is cleared and the task points at it
        if ((g_QuestFlags & QUEST_FLAG_FLASH) == 0 && g_Quest == QUEST_GET_FLASH)
        {
            XMFLOAT3 fp(0.0f, 0.0f, 0.0f);
            GetFlashDrivePos(fp);
            StairBox(drawCube, fp.x, fp.y + 0.06f, fp.z, 0.16f, 0.12f, 0.24f, 0.10f, 0.12f, 0.14f, false);
            StairBox(drawCube, fp.x, fp.y + 0.07f, fp.z, 0.06f, 0.02f, 0.10f, 1.0f, 0.86f, 0.36f, true);
            StairBox(drawCube, fp.x, fp.y + 1.30f, fp.z, 0.035f, 2.60f, 0.035f, 1.0f, 0.86f, 0.36f, true);
        }

        // Bullet marks: thin dark patches sitting 12 mm off the surface; the first 60 ms
        // show a small spark, the patch pops in over 80 ms. Only near ones are drawn.
        {
            const XMFLOAT3& cam = PlayerWeapon360::GetPos();
            for (int i = 0; i < WALLMARK_COUNT; ++i)
            {
                const Wallmark& m = g_Marks[i];
                if (!m.used) continue;
                FLOAT mdx = m.pos.x - cam.x;
                FLOAT mdz = m.pos.z - cam.z;
                if (mdx * mdx + mdz * mdz > 60.0f * 60.0f) continue;

                FLOAT pop = (m.age < 0.08f) ? (m.age / 0.08f) : 1.0f;
                FLOAT ax = fabsf(m.nrm.x), ay = fabsf(m.nrm.y), az = fabsf(m.nrm.z);
                FLOAT sx = 0.075f, sy = 0.010f, sz = 0.075f;      // ground / ceiling
                if (ax >= ay && ax >= az) { sx = 0.010f; sy = 0.075f; sz = 0.075f; }   // wall facing X
                else if (az >= ay)       { sx = 0.075f; sy = 0.075f; sz = 0.010f; }   // wall facing Z

                if (m.age < 0.06f)
                {
                    StairBox(drawCube, m.pos.x + m.nrm.x * 0.05f, m.pos.y + m.nrm.y * 0.05f, m.pos.z + m.nrm.z * 0.05f,
                             0.035f, 0.035f, 0.035f, 1.0f, 0.72f, 0.30f, true);
                }
                StairBox(drawCube, m.pos.x + m.nrm.x * 0.012f, m.pos.y + m.nrm.y * 0.012f, m.pos.z + m.nrm.z * 0.012f,
                         sx * pop + 0.01f, sy, sz * pop + 0.01f, 0.05f, 0.045f, 0.040f, false);
            }
        }
    }

    FLOAT ConstrainProp(XMFLOAT3& pos, XMFLOAT3& vel, FLOAT radius)
    {
        FLOAT impact = 0.0f;

        if (g_Sector == SECTOR_BUNKER || g_Sector == SECTOR_STAIRS)
        {
            // The model follows the bolt, not the player's sector: west of the bunker wall a
            // bolt is inside the stairwell volume, east of it inside the bunker box
            if (pos.x < BUNKER_MIN_X)
            {
                if (pos.x < STAIR_X1) return 0.0f;     // flew out of the top opening: outdoor rules

                // Stairwell: rectangle floor, the solid walls, ceiling STAIR_CLEAR above the floor
                FLOAT floorY = StairFloorAt(pos.x, pos.z, CordonReal360::GetTerrainHeight(pos.x, pos.z));
                FLOAT loY = floorY + radius;
                FLOAT hiY = floorY + STAIR_CLEAR - radius;

                FLOAT px = pos.x, pz = pos.z;
                ResolveStairWalls(px, pz, radius);
                FLOAT nx = px - pos.x, nz = pz - pos.z;
                FLOAT nl = sqrtf(nx * nx + nz * nz);
                pos.x = px;
                pos.z = pz;
                if (nl > 0.0001f)
                {
                    nx /= nl;
                    nz /= nl;
                    FLOAT vn = vel.x * nx + vel.z * nz;
                    if (vn < 0.0f)
                    {
                        impact = -vn;
                        vel.x -= (1.0f + PROP_RESTITUTION) * vn * nx;
                        vel.z -= (1.0f + PROP_RESTITUTION) * vn * nz;
                    }
                }

                if (pos.y < loY)
                {
                    pos.y = loY; impact = -vel.y;
                    if (vel.y < 0.0f) vel.y = -vel.y * PROP_RESTITUTION;
                    vel.x *= PROP_FRICTION; vel.z *= PROP_FRICTION;
                }
                if (pos.y > hiY)
                {
                    pos.y = hiY; impact = vel.y;
                    if (vel.y > 0.0f) vel.y = -vel.y * PROP_RESTITUTION;
                }
                if (impact < 0.0f) impact = -impact;
                return impact;
            }

            // Bunker box. The only opening is the west doorway (Z[-135.04..-133.82], landing
            // behind it); the east wall with Sidorovich's closed cage door stays solid.
            FLOAT loX = BUNKER_MIN_X + radius, hiX = BUNKER_MAX_X - radius;
            FLOAT loZ = BUNKER_MIN_Z + radius, hiZ = BUNKER_MAX_Z - radius;
            FLOAT loY = BUNKER_MIN_Y + radius, hiY = BUNKER_MAX_Y - radius;
            if (pos.x < BUNKER_MIN_X + 0.25f)
            {
                const bool inDoorZ = (pos.z > DOOR_Z_MIN + radius) && (pos.z < DOOR_Z_MAX - radius);
                loX = inDoorZ ? (BUNKER_MIN_X - 1.0f) : (BUNKER_MIN_X + radius);   // jamb face or through
                if (inDoorZ)
                {
                    loZ = DOOR_Z_MIN + radius;
                    hiZ = DOOR_Z_MAX - radius;
                }
            }
            if (pos.x < loX) { pos.x = loX; impact = -vel.x; vel.x = -vel.x * PROP_RESTITUTION; }
            if (pos.x > hiX) { pos.x = hiX; impact =  vel.x; vel.x = -vel.x * PROP_RESTITUTION; }
            if (pos.z < loZ) { pos.z = loZ; impact = -vel.z; vel.z = -vel.z * PROP_RESTITUTION; }
            if (pos.z > hiZ) { pos.z = hiZ; impact =  vel.z; vel.z = -vel.z * PROP_RESTITUTION; }
            if (pos.y < loY)
            {
                pos.y = loY; impact = -vel.y;
                if (vel.y < 0.0f) vel.y = -vel.y * PROP_RESTITUTION;
                vel.x *= PROP_FRICTION; vel.z *= PROP_FRICTION;
            }
            if (pos.y > hiY)
            {
                pos.y = hiY; impact = vel.y;
                if (vel.y > 0.0f) vel.y = -vel.y * PROP_RESTITUTION;
            }
        }

        if (impact < 0.0f) impact = -impact;
        return impact;
    }

    // ------------------------------------------------------------------
    // Visibility / bullet traces over the heightmap + the bunker / stair volumes.
    // The heightmap has the roofs and trees baked in, so a rise above the ray blocks it.
    // ------------------------------------------------------------------
    static const FLOAT LOS_STEP  = 0.75f;   // march step, meters
    static const FLOAT LOS_CLEAR = 0.40f;   // terrain may rise this much above the ray

    static bool PointInBox(const XMFLOAT3& p, const XMFLOAT3& lo, const XMFLOAT3& hi)
    {
        return p.x > lo.x && p.x < hi.x && p.y > lo.y && p.y < hi.y && p.z > lo.z && p.z < hi.z;
    }

    static bool SegmentCrossesBox(const XMFLOAT3& a, const XMFLOAT3& b, const XMFLOAT3& lo, const XMFLOAT3& hi)
    {
        if (PointInBox(a, lo, hi) || PointInBox(b, lo, hi)) return false;   // shooter or target inside

        FLOAT tMin = 0.0f, tMax = 1.0f;
        const FLOAT pa[3] = { a.x, a.y, a.z };
        const FLOAT pd[3] = { b.x - a.x, b.y - a.y, b.z - a.z };
        const FLOAT plo[3] = { lo.x, lo.y, lo.z };
        const FLOAT phi[3] = { hi.x, hi.y, hi.z };
        for (int k = 0; k < 3; ++k)
        {
            if (fabsf(pd[k]) < 1e-6f)
            {
                if (pa[k] < plo[k] || pa[k] > phi[k]) return false;
                continue;
            }
            FLOAT t1 = (plo[k] - pa[k]) / pd[k];
            FLOAT t2 = (phi[k] - pa[k]) / pd[k];
            if (t1 > t2) { FLOAT tmp = t1; t1 = t2; t2 = tmp; }
            if (t1 > tMin) tMin = t1;
            if (t2 < tMax) tMax = t2;
            if (tMin > tMax) return false;
        }
        return true;
    }

    // Entry distance of a ray into a box from outside (-1 = missed / starts inside)
    static FLOAT RayBoxEntry(const XMFLOAT3& o, const XMFLOAT3& d, FLOAT maxT,
                             const XMFLOAT3& lo, const XMFLOAT3& hi, XMFLOAT3& outNormal)
    {
        if (PointInBox(o, lo, hi)) return -1.0f;

        FLOAT tMin = 0.0f, tMax = maxT;
        int   axis = 1;
        FLOAT sign = 1.0f;
        const FLOAT po[3] = { o.x, o.y, o.z };
        const FLOAT pd[3] = { d.x, d.y, d.z };
        const FLOAT plo[3] = { lo.x, lo.y, lo.z };
        const FLOAT phi[3] = { hi.x, hi.y, hi.z };
        for (int k = 0; k < 3; ++k)
        {
            if (fabsf(pd[k]) < 1e-6f)
            {
                if (po[k] < plo[k] || po[k] > phi[k]) return -1.0f;
                continue;
            }
            FLOAT t1 = (plo[k] - po[k]) / pd[k];
            FLOAT t2 = (phi[k] - po[k]) / pd[k];
            FLOAT s = -1.0f;
            if (t1 > t2) { FLOAT tmp = t1; t1 = t2; t2 = tmp; s = 1.0f; }
            if (t1 > tMin) { tMin = t1; axis = k; sign = s; }
            if (t2 < tMax) tMax = t2;
            if (tMin > tMax) return -1.0f;
        }
        outNormal = XMFLOAT3(axis == 0 ? sign : 0.0f, axis == 1 ? sign : 0.0f, axis == 2 ? sign : 0.0f);
        return tMin;
    }

    static void StairBounds(XMFLOAT3& lo, XMFLOAT3& hi)
    {
        lo = XMFLOAT3(-256.77f, BUNKER_MIN_Y, STAIR_MIN_Z);
        hi = XMFLOAT3(STAIR_X0, g_StairTopY + STAIR_CLEAR, STAIR_MAX_Z);
    }

    bool LineOfSight(const XMFLOAT3& from, const XMFLOAT3& to)
    {
        if (!g_Active) return true;

        FLOAT dx = to.x - from.x;
        FLOAT dy = to.y - from.y;
        FLOAT dz = to.z - from.z;
        FLOAT len = sqrtf(dx * dx + dy * dy + dz * dz);
        if (len < 0.75f) return true;

        // solid volumes: bunker shell and the stair corridor
        XMFLOAT3 blo(0.0f, 0.0f, 0.0f), bhi(0.0f, 0.0f, 0.0f);
        XMFLOAT3 slo(0.0f, 0.0f, 0.0f), shi(0.0f, 0.0f, 0.0f);
        GetBunkerBounds(blo, bhi);
        StairBounds(slo, shi);
        if (SegmentCrossesBox(from, to, blo, bhi) || SegmentCrossesBox(from, to, slo, shi)) return false;

        // relief / roofs: sampled along the ray, short of the target itself
        FLOAT invLen = 1.0f / len;
        for (FLOAT t = LOS_STEP; t < len - 0.50f; t += LOS_STEP)
        {
            FLOAT px = from.x + dx * t * invLen;
            FLOAT py = from.y + dy * t * invLen;
            FLOAT pz = from.z + dz * t * invLen;
            if (CordonReal360::GetTerrainHeight(px, pz) > py + LOS_CLEAR) return false;
        }
        return true;
    }

    bool TraceWorld(
        const XMFLOAT3& origin, const XMFLOAT3& dir, FLOAT maxDist,
        FLOAT& outDist, XMFLOAT3& outPos, XMFLOAT3& outNormal)
    {
        outDist = maxDist;
        bool   found = false;
        FLOAT  best  = maxDist;
        XMFLOAT3 nrm(0.0f, 1.0f, 0.0f);

        if (g_Active)
        {
            XMFLOAT3 blo(0.0f, 0.0f, 0.0f), bhi(0.0f, 0.0f, 0.0f);
            XMFLOAT3 slo(0.0f, 0.0f, 0.0f), shi(0.0f, 0.0f, 0.0f);
            GetBunkerBounds(blo, bhi);
            StairBounds(slo, shi);
            XMFLOAT3 bn(0.0f, 1.0f, 0.0f);
            FLOAT t = RayBoxEntry(origin, dir, best, blo, bhi, bn);
            if (t >= 0.0f) { best = t; nrm = bn; found = true; }
            t = RayBoxEntry(origin, dir, best, slo, shi, bn);
            if (t >= 0.0f) { best = t; nrm = bn; found = true; }
        }

        // heightmap: march, then bisect the crossing step
        FLOAT prevT = 0.0f;
        for (FLOAT t = 0.50f; t <= best; t += 0.50f)
        {
            FLOAT px = origin.x + dir.x * t;
            FLOAT py = origin.y + dir.y * t;
            FLOAT pz = origin.z + dir.z * t;
            if (py < CordonReal360::GetTerrainHeight(px, pz))
            {
                FLOAT lo = prevT, hiT = t;
                for (int i = 0; i < 5; ++i)
                {
                    FLOAT mid = (lo + hiT) * 0.5f;
                    if (origin.y + dir.y * mid < CordonReal360::GetTerrainHeight(origin.x + dir.x * mid, origin.z + dir.z * mid))
                        hiT = mid;
                    else
                        lo = mid;
                }
                best  = hiT;
                found = true;
                px = origin.x + dir.x * hiT;
                pz = origin.z + dir.z * hiT;
                FLOAT dhx = CordonReal360::GetTerrainHeight(px + 0.3f, pz) - CordonReal360::GetTerrainHeight(px - 0.3f, pz);
                FLOAT dhz = CordonReal360::GetTerrainHeight(px, pz + 0.3f) - CordonReal360::GetTerrainHeight(px, pz - 0.3f);
                FLOAT nx = -dhx / 0.6f, ny = 1.0f, nz = -dhz / 0.6f;
                FLOAT nl = sqrtf(nx * nx + ny * ny + nz * nz);
                nrm = XMFLOAT3(nx / nl, ny / nl, nz / nl);
                break;
            }
            prevT = t;
        }

        if (found)
        {
            outDist = best;
            outPos  = XMFLOAT3(origin.x + dir.x * best, origin.y + dir.y * best, origin.z + dir.z * best);
            outNormal = nrm;
        }
        return found;
    }

    void AddWallmark(const XMFLOAT3& pos, const XMFLOAT3& normal)
    {
        Wallmark& m = g_Marks[g_MarkCursor];
        g_MarkCursor = (g_MarkCursor + 1) % WALLMARK_COUNT;   // oldest slot goes first
        m.used = true;
        m.pos  = pos;
        m.nrm  = normal;
        m.age  = 0.0f;
    }

    void UpdateWallmarks(FLOAT dt)
    {
        for (int i = 0; i < WALLMARK_COUNT; ++i)
        {
            if (g_Marks[i].used) g_Marks[i].age += dt;
        }
    }

    FLOAT GetInteriorTarget()
    {
        if (!g_Active) return 0.0f;
        if (g_Sector == SECTOR_BUNKER) return 1.0f;
        if (g_Sector == SECTOR_STAIRS)
        {
            const XMFLOAT3& p = PlayerWeapon360::GetPos();
            FLOAT floorY = WestStairFloorY(p.x, p.z);
            FLOAT t = (floorY - (-24.80f)) / (g_StairTopY - (-24.80f));
            return ClampF(1.0f - t, 0.0f, 1.0f);   // smooth fade from cellar twilight to outdoor sun
        }
        return 0.0f;
    }

    void SetQuestStage(QuestStage stage)
    {
        if (stage < 0 || stage > QUEST_COMPLETE || stage == g_Quest) return;
        g_Quest    = stage;
        g_TaskName = (stage == QUEST_COMPLETE) ? "ЗАДАНИЕ ВЫПОЛНЕНО" : QUEST_TITLES[stage];
        g_TaskTimer = (stage == QUEST_COMPLETE) ? 5.0f : 4.0f;
        Log360::Write("[TASK] %s", g_TaskName);
    }

    bool ApplySavedState(int sector, int taskStage)
    {
        if (!g_Active) return false;
        if (sector < 0 || sector >= SECTOR_COUNT) return false;
        if (taskStage < 0 || taskStage > QUEST_COMPLETE) return false;

        // A save is only made in free roam: the intro never restarts on load
        g_IntroStage    = FREE_ROAM;
        g_MonologueLine = MONOLOGUE_COUNT;
        g_Sector        = (SectorId)sector;
        g_Quest         = (QuestStage)taskStage;
        g_BannerName    = "";
        g_BannerTimer   = 0.0f;
        g_TaskName      = "";
        g_TaskTimer     = 0.0f;

        const XMFLOAT3& p = PlayerWeapon360::GetPos();
        Log360::Write("[SAVE] sector %d, task %d, flags %u at (%.2f, %.2f, %.2f)",
            sector, taskStage, g_QuestFlags, p.x, p.y, p.z);
        return true;
    }

    // --- First quest cycle: flash drive + story flags ---
    void SetQuestFlags(UINT flags)
    {
        g_QuestFlags = flags & (QUEST_FLAG_WOLF_AID | QUEST_FLAG_FLASH | QUEST_FLAG_DONE);
    }

    UINT GetQuestFlags()
    {
        return g_QuestFlags;
    }

    void GetFlashDrivePos(XMFLOAT3& outPos)
    {
        outPos = XMFLOAT3(FLASH_X, CordonReal360::GetTerrainHeight(FLASH_X, FLASH_Z), FLASH_Z);
    }

    bool IsFlashDriveAvailable(int aliveBandits)
    {
        return g_Active && g_Quest == QUEST_GET_FLASH && aliveBandits <= 0 &&
               (g_QuestFlags & QUEST_FLAG_FLASH) == 0;
    }

    bool TryTakeFlashDrive(int aliveBandits)
    {
        if (!IsFlashDriveAvailable(aliveBandits)) return false;
        g_QuestFlags |= QUEST_FLAG_FLASH;
        SetQuestStage(QUEST_BRING_FLASH);
        return true;
    }

    QuestStage GetQuestStage()
    {
        return g_Quest;
    }

    const char* GetQuestTitle()
    {
        return QUEST_TITLES[g_Quest];
    }

    bool GetQuestTarget(XMFLOAT3& outPos)
    {
        if (g_Quest == QUEST_TALK_TRADER || g_Quest == QUEST_SCOUT_INFO)
        {
            outPos = XMFLOAT3(TRADER_X, BUNKER_MIN_Y, TRADER_Z);
            return true;
        }
        if (g_Quest == QUEST_TALK_WOLF)
        {
            outPos = XMFLOAT3(WOLF_X, CordonReal360::GetTerrainHeight(WOLF_X, WOLF_Z), WOLF_Z);
            return true;
        }
        if (g_Quest == QUEST_GET_FLASH)
        {
            GetFlashDrivePos(outPos);
            return true;
        }
        if (g_Quest == QUEST_BRING_FLASH)
        {
            outPos = XMFLOAT3(TRADER_X, BUNKER_MIN_Y, TRADER_Z);
            return true;
        }
        return false;
    }

    const char* GetTaskBanner(FLOAT& outTimer)
    {
        outTimer = g_TaskTimer;
        return g_TaskName;
    }

    const char* GetLocationBanner(FLOAT& outTimer)
    {
        outTimer = g_BannerTimer;
        return g_BannerName;
    }
}
