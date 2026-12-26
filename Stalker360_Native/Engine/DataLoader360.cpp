// ============================================================================
// DataLoader360.cpp — Zero-Alloc Key-Value & Scene Data Parser (Xbox 360)
// - Reads static 32 KB buffer via Win32 CreateFileA / ReadFile at startup/reset
// - Always initializes exact built-in defaults first so missing files or keys
//   seamlessly trigger fallback with zero crashes
// ============================================================================

#include <xtl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "Engine/DataLoader360.h"
#include "Engine/Log360.h"

namespace DataLoader360
{
    static const DWORD DATA_BUF_SIZE = 131072; // 128 KB level/config static read buffer
    static char        g_FileBuffer[DATA_BUF_SIZE];

    static int StrEqNoCase(const char* a, const char* b)
    {
        while (*a && *b)
        {
            char ca = *a;
            char cb = *b;
            if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + ('a' - 'A'));
            if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + ('a' - 'A'));
            if (ca != cb) return 0;
            ++a;
            ++b;
        }
        return (*a == '\0' && *b == '\0') ? 1 : 0;
    }

    static char* TrimSpan(char* s)
    {
        while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') ++s;
        int len = 0;
        while (s[len] != '\0') ++len;
        while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r' || s[len - 1] == '\n'))
        {
            s[--len] = '\0';
        }
        return s;
    }

    static void StripComments(char* line)
    {
        for (int i = 0; line[i] != '\0'; ++i)
        {
            if (line[i] == '#' || (line[i] == '/' && line[i + 1] == '/'))
            {
                line[i] = '\0';
                break;
            }
        }
    }

    static bool ReadTextFileStatic(const char* path, DWORD& outBytes)
    {
        outBytes = 0;
        HANDLE hFile = CreateFileA(
            path,
            GENERIC_READ,
            FILE_SHARE_READ,
            NULL,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            return false;
        }

        DWORD fileSize = GetFileSize(hFile, NULL);
        if (fileSize == INVALID_FILE_SIZE || fileSize == 0 || fileSize >= DATA_BUF_SIZE)
        {
            CloseHandle(hFile);
            return false;
        }

        DWORD bytesRead = 0;
        BOOL ok = ReadFile(hFile, g_FileBuffer, fileSize, &bytesRead, NULL);
        CloseHandle(hFile);
        if (!ok || bytesRead == 0)
        {
            return false;
        }

        g_FileBuffer[bytesRead] = '\0';
        outBytes = bytesRead;
        return true;
    }

    static int SplitTokens(char* line, char* tokens[], int maxTokens)
    {
        int count = 0;
        char* p = line;
        while (*p && count < maxTokens)
        {
            while (*p == ' ' || *p == '\t' || *p == ',' || *p == '=') ++p;
            if (*p == '\0') break;
            tokens[count++] = p;
            while (*p && *p != ' ' && *p != '\t' && *p != ',' && *p != '=') ++p;
            if (*p)
            {
                *p = '\0';
                ++p;
            }
        }
        return count;
    }

    static int ParseTexName(const char* name)
    {
        if (StrEqNoCase(name, "white"))   return TEX_WHITE;
        if (StrEqNoCase(name, "ground"))  return TEX_GROUND;
        if (StrEqNoCase(name, "concrete"))return TEX_CONCRETE;
        if (StrEqNoCase(name, "metal"))   return TEX_RUSTY_METAL;
        if (StrEqNoCase(name, "wood"))    return TEX_WOOD;
        if (StrEqNoCase(name, "brick"))   return TEX_BRICK;
        // Photo .t360 backed slots (procedural fallback when the file is missing)
        if (StrEqNoCase(name, "asphalt")) return TEX_ASPHALT;
        if (StrEqNoCase(name, "trail"))   return TEX_TRAIL;
        if (StrEqNoCase(name, "planks"))  return TEX_PLANKS;
        if (StrEqNoCase(name, "rust2"))   return TEX_RUST_HEAVY;
        return atoi(name);
    }

    static int ParseMatName(const char* name)
    {
        if (StrEqNoCase(name, "ground"))   return MAT_GROUND;
        if (StrEqNoCase(name, "concrete")) return MAT_CONCRETE;
        if (StrEqNoCase(name, "metal"))    return MAT_METAL;
        if (StrEqNoCase(name, "wood"))     return MAT_WOOD;
        if (StrEqNoCase(name, "brick"))    return MAT_BRICK;
        if (StrEqNoCase(name, "flesh"))    return MAT_FLESH;
        return atoi(name);
    }

    static void PushBox(
        LevelData& lvl,
        FLOAT cx, FLOAT cy, FLOAT cz,
        FLOAT sx, FLOAT sy, FLOAT sz,
        FLOAT rx, FLOAT ry, FLOAT rz,
        FLOAT r, FLOAT g, FLOAT b, FLOAT grain,
        int texId, FLOAT uvX, FLOAT uvY,
        int mat, bool emissive, bool solid)
    {
        if (lvl.boxCount >= MAX_LEVEL_BOXES) return;
        LevelBoxDef& box = lvl.boxes[lvl.boxCount++];
        box.cx = cx; box.cy = cy; box.cz = cz;
        box.sx = sx; box.sy = sy; box.sz = sz;
        box.rx = rx; box.ry = ry; box.rz = rz;
        box.r  = r;  box.g  = g;  box.b  = b;  box.grain = grain;
        box.texId      = texId;
        box.uvX        = uvX;
        box.uvY        = uvY;
        box.surfaceMat = mat;
        box.isEmissive = emissive;
        box.solid      = solid;
    }

    static void PushEnemy(
        LevelData& lvl,
        int kind, bool patrols,
        FLOAT x, FLOAT y, FLOAT z,
        FLOAT yaw, FLOAT maxHP)
    {
        if (lvl.enemyCount >= MAX_LEVEL_ENEMIES) return;
        EnemySpawnDef& e = lvl.enemies[lvl.enemyCount++];
        e.kind    = kind;
        e.patrols = patrols;
        e.x       = x;
        e.y       = y;
        e.z       = z;
        e.yaw     = yaw;
        e.maxHP   = maxHP;
    }

    void FillDefaultGameConfig(GameConfig& cfg)
    {
        cfg.playerHP      = 100.0f;
        cfg.playerStamina = 100.0f;
        cfg.walkSpeed     = 4.2f;
        cfg.sprintSpeed   = 7.0f;
        cfg.adsSpeedMult  = 0.58f;
        cfg.staminaDrain  = 22.0f;
        cfg.staminaRegen  = 16.0f;
        cfg.staminaDelay  = 1.0f;
        cfg.eyeY          = 1.7f;
        cfg.radius        = 0.42f;

        cfg.akBodyDamage  = 34.0f;
        cfg.akHeadMult    = 2.5f;
        cfg.akMagSize     = 30;
        cfg.akReserve     = 120;
        cfg.akHipSpread   = 0.032f;
        cfg.akAdsSpread   = 0.004f;
        cfg.akRpmDelay    = 0.10f;
        cfg.akReloadSec   = 1.8f;

        // exp2 Zone fog: 1 - exp2(-dist * density). Day = light horizon haze
        cfg.fogR          = 0.220f;
        cfg.fogG          = 0.275f;
        cfg.fogB          = 0.243f;
        cfg.fogDensity    = 0.0045f;
        cfg.ambientR      = 0.24f;
        cfg.ambientG      = 0.28f;
        cfg.ambientB      = 0.25f;
        cfg.sunR          = 0.56f;
        cfg.sunG          = 0.63f;
        cfg.sunB          = 0.58f;
        cfg.flashlightRange     = 42.0f;
        cfg.flashlightIntensity = 2.8f;

        cfg.loadedFromFile = false;
    }

    void FillDefaultLevelData(LevelData& lvl)
    {
        lvl.playerSpawnX = 0.0f;  lvl.playerSpawnY = 1.7f;  lvl.playerSpawnZ = -10.5f;
        lvl.bunkerLampX  = -8.4f; lvl.bunkerLampY  = 2.25f; lvl.bunkerLampZ  = -4.0f;
        lvl.campfireX    = -3.4f; lvl.campfireY    = 0.85f; lvl.campfireZ    = 7.2f;
        lvl.boxCount     = 0;
        lvl.meshCount    = 0;
        lvl.colliderCount = 0;
        lvl.enemyCount   = 0;
        lvl.loadedFromFile = false;

        // 1. Soviet concrete road
        PushBox(lvl, 5.0f, 0.04f, 12.0f, 6.2f, 0.06f, 84.0f, 0, 0, 0,
            0.72f, 0.74f, 0.70f, 0.5f, TEX_CONCRETE, 1.5f, 18.0f, MAT_CONCRETE, false, false);

        // 2. Sidorovich's Bunker
        const FLOAT bx = -13.5f;
        const FLOAT bz = -4.0f;
        PushBox(lvl, bx, 1.35f, bz, 7.5f, 2.7f, 6.5f, 0, 0, 0,
            0.84f, 0.86f, 0.82f, 0.6f, TEX_CONCRETE, 2.5f, 1.0f, MAT_CONCRETE, false, true);
        PushBox(lvl, bx - 0.3f, 2.85f, bz, 8.4f, 0.75f, 7.6f, 0, 0, 0,
            0.66f, 0.70f, 0.56f, 0.8f, TEX_GROUND, 2.5f, 2.5f, MAT_GROUND, false, false);
        PushBox(lvl, bx + 5.4f, 1.20f, bz + 1.45f, 3.6f, 2.4f, 0.45f, 0, 0, 0,
            0.84f, 0.86f, 0.82f, 0.5f, TEX_CONCRETE, 1.5f, 1.0f, MAT_CONCRETE, false, true);
        PushBox(lvl, bx + 5.4f, 1.20f, bz - 1.45f, 3.6f, 2.4f, 0.45f, 0, 0, 0,
            0.84f, 0.86f, 0.82f, 0.5f, TEX_CONCRETE, 1.5f, 1.0f, MAT_CONCRETE, false, true);
        PushBox(lvl, bx + 5.2f, 2.55f, bz, 3.8f, 0.35f, 3.35f, 0, 0, 0,
            0.78f, 0.80f, 0.76f, 0.5f, TEX_CONCRETE, 1.5f, 1.5f, MAT_CONCRETE, false, false);
        PushBox(lvl, bx + 3.85f, 1.15f, bz, 0.26f, 2.15f, 1.65f, 0, 0, 0,
            0.88f, 0.80f, 0.76f, 0.5f, TEX_RUSTY_METAL, 1.0f, 1.0f, MAT_METAL, false, true);
        PushBox(lvl, bx + 5.1f, 2.30f, bz, 0.22f, 0.18f, 0.22f, 0, 0, 0,
            1.0f, 0.78f, 0.40f, 0.0f, TEX_WHITE, 1.0f, 1.0f, MAT_METAL, true, false);
        PushBox(lvl, bx + 7.5f, 0.25f, bz - 2.2f, 1.3f, 0.50f, 0.9f, 0, 12.0f, 0,
            0.88f, 0.84f, 0.78f, 0.4f, TEX_WOOD, 1.0f, 1.0f, MAT_WOOD, false, true);
        PushBox(lvl, bx + 7.6f, 0.60f, bz - 2.2f, 0.48f, 0.24f, 0.34f, 0, -8.0f, 0,
            0.62f, 0.74f, 0.52f, 0.3f, TEX_RUSTY_METAL, 1.0f, 1.0f, MAT_METAL, false, false);

        // 3. Half-ruined Brick Farmstead / ATP
        const FLOAT fx = -3.0f;
        const FLOAT fz = 7.5f;
        PushBox(lvl, fx, 0.08f, fz, 10.0f, 0.12f, 8.6f, 0, 0, 0,
            0.76f, 0.78f, 0.74f, 0.5f, TEX_CONCRETE, 3.0f, 3.0f, MAT_CONCRETE, false, false);
        PushBox(lvl, fx - 2.85f, 1.75f, fz - 4.1f, 3.4f, 3.5f, 0.38f, 0, 0, 0,
            0.94f, 0.88f, 0.84f, 0.5f, TEX_BRICK, 1.5f, 1.5f, MAT_BRICK, false, true);
        PushBox(lvl, fx + 2.85f, 1.75f, fz - 4.1f, 3.4f, 3.5f, 0.38f, 0, 0, 0,
            0.94f, 0.88f, 0.84f, 0.5f, TEX_BRICK, 1.5f, 1.5f, MAT_BRICK, false, true);
        PushBox(lvl, fx, 3.05f, fz - 4.1f, 2.4f, 0.9f, 0.40f, 0, 0, 0,
            0.84f, 0.85f, 0.82f, 0.5f, TEX_CONCRETE, 1.0f, 0.5f, MAT_CONCRETE, false, false);
        PushBox(lvl, fx - 4.8f, 1.75f, fz, 0.38f, 3.5f, 8.0f, 0, 0, 0,
            0.94f, 0.88f, 0.84f, 0.5f, TEX_BRICK, 3.2f, 1.5f, MAT_BRICK, false, true);
        PushBox(lvl, fx + 4.8f, 1.75f, fz - 2.2f, 0.38f, 3.5f, 3.4f, 0, 0, 0,
            0.94f, 0.88f, 0.84f, 0.5f, TEX_BRICK, 1.5f, 1.5f, MAT_BRICK, false, true);
        PushBox(lvl, fx + 4.8f, 0.95f, fz + 2.6f, 0.38f, 1.9f, 2.6f, 0, 0, 0,
            0.92f, 0.86f, 0.82f, 0.5f, TEX_BRICK, 1.2f, 1.0f, MAT_BRICK, false, true);
        PushBox(lvl, fx - 2.4f, 1.75f, fz + 4.1f, 4.4f, 3.5f, 0.38f, 0, 0, 0,
            0.94f, 0.88f, 0.84f, 0.5f, TEX_BRICK, 1.8f, 1.5f, MAT_BRICK, false, true);
        PushBox(lvl, fx + 2.4f, 0.85f, fz + 4.1f, 4.4f, 1.7f, 0.38f, 0, 0, 0,
            0.92f, 0.86f, 0.82f, 0.5f, TEX_BRICK, 1.8f, 0.8f, MAT_BRICK, false, true);
        PushBox(lvl, fx - 2.3f, 3.85f, fz, 5.6f, 0.16f, 9.2f, 0, 0, 8.0f,
            0.88f, 0.82f, 0.78f, 0.6f, TEX_RUSTY_METAL, 2.2f, 3.5f, MAT_METAL, false, false);
        PushBox(lvl, fx + 2.4f, 3.60f, fz - 2.1f, 5.2f, 0.16f, 4.6f, 0, 0, -9.0f,
            0.86f, 0.80f, 0.76f, 0.6f, TEX_RUSTY_METAL, 2.0f, 2.0f, MAT_METAL, false, false);
        PushBox(lvl, lvl.campfireX, 0.22f, lvl.campfireZ, 0.85f, 0.24f, 0.85f, 0, 18.0f, 0,
            1.0f, 0.46f, 0.10f, 0.0f, TEX_WHITE, 1.0f, 1.0f, MAT_WOOD, true, false);
        PushBox(lvl, lvl.campfireX, 0.24f, lvl.campfireZ, 1.15f, 0.14f, 0.18f, 0, 35.0f, 0,
            0.64f, 0.56f, 0.46f, 0.4f, TEX_WOOD, 1.0f, 0.5f, MAT_WOOD, false, false);
        PushBox(lvl, lvl.campfireX, 0.24f, lvl.campfireZ, 1.15f, 0.14f, 0.18f, 0, -45.0f, 0,
            0.64f, 0.56f, 0.46f, 0.4f, TEX_WOOD, 1.0f, 0.5f, MAT_WOOD, false, false);

        // 4. Abandoned Checkpoint / KPP
        const FLOAT kx = 5.0f;
        const FLOAT kz = 28.0f;
        PushBox(lvl, kx - 2.0f, 0.55f, kz - 3.5f, 2.8f, 1.1f, 0.78f, 0, 8.0f, 0,
            0.86f, 0.88f, 0.84f, 0.5f, TEX_CONCRETE, 1.2f, 0.6f, MAT_CONCRETE, false, true);
        PushBox(lvl, kx + 2.2f, 0.55f, kz - 1.2f, 2.8f, 1.1f, 0.78f, 0, -12.0f, 0,
            0.86f, 0.88f, 0.84f, 0.5f, TEX_CONCRETE, 1.2f, 0.6f, MAT_CONCRETE, false, true);
        PushBox(lvl, kx - 1.8f, 0.55f, kz + 2.8f, 2.8f, 1.1f, 0.78f, 0, 0, 0,
            0.86f, 0.88f, 0.84f, 0.5f, TEX_CONCRETE, 1.2f, 0.6f, MAT_CONCRETE, false, true);
        PushBox(lvl, kx + 4.2f, 0.55f, kz + 2.6f, 2.6f, 1.1f, 0.78f, 0, 18.0f, 0,
            0.86f, 0.88f, 0.84f, 0.5f, TEX_CONCRETE, 1.2f, 0.6f, MAT_CONCRETE, false, true);
        PushBox(lvl, kx - 3.6f, 0.65f, kz + 0.5f, 0.65f, 1.3f, 0.65f, 0, 0, 0,
            0.84f, 0.86f, 0.82f, 0.5f, TEX_CONCRETE, 0.6f, 0.8f, MAT_CONCRETE, false, true);
        PushBox(lvl, kx - 1.2f, 1.85f, kz + 0.5f, 5.4f, 0.15f, 0.15f, 0, 0, 18.0f,
            0.82f, 0.24f, 0.18f, 0.3f, TEX_RUSTY_METAL, 2.0f, 0.5f, MAT_METAL, false, false);
        const FLOAT tx = kx - 6.2f;
        const FLOAT tz = kz + 1.8f;
        PushBox(lvl, tx - 1.2f, 2.0f, tz - 1.2f, 0.26f, 4.0f, 0.26f, 0, 0, 0,
            0.86f, 0.80f, 0.72f, 0.5f, TEX_WOOD, 0.4f, 2.0f, MAT_WOOD, false, true);
        PushBox(lvl, tx + 1.2f, 2.0f, tz - 1.2f, 0.26f, 4.0f, 0.26f, 0, 0, 0,
            0.86f, 0.80f, 0.72f, 0.5f, TEX_WOOD, 0.4f, 2.0f, MAT_WOOD, false, true);
        PushBox(lvl, tx - 1.2f, 2.0f, tz + 1.2f, 0.26f, 4.0f, 0.26f, 0, 0, 0,
            0.86f, 0.80f, 0.72f, 0.5f, TEX_WOOD, 0.4f, 2.0f, MAT_WOOD, false, true);
        PushBox(lvl, tx + 1.2f, 2.0f, tz + 1.2f, 0.26f, 4.0f, 0.26f, 0, 0, 0,
            0.86f, 0.80f, 0.72f, 0.5f, TEX_WOOD, 0.4f, 2.0f, MAT_WOOD, false, true);
        PushBox(lvl, tx, 3.95f, tz, 3.1f, 0.24f, 3.1f, 0, 0, 0,
            0.88f, 0.82f, 0.74f, 0.5f, TEX_WOOD, 1.5f, 1.5f, MAT_WOOD, false, false);
        PushBox(lvl, tx, 4.65f, tz + 1.35f, 2.8f, 1.3f, 0.22f, 0, 0, 0,
            0.88f, 0.82f, 0.74f, 0.5f, TEX_WOOD, 1.5f, 0.8f, MAT_WOOD, false, false);
        PushBox(lvl, tx, 6.00f, tz, 3.6f, 0.18f, 3.6f, 8.0f, 0, 0,
            0.88f, 0.82f, 0.78f, 0.5f, TEX_RUSTY_METAL, 1.5f, 1.5f, MAT_METAL, false, false);

        // 5. Anomalous barrels & glowing Medusa artifact
        PushBox(lvl, 14.5f, 0.65f, 11.5f, 0.78f, 1.3f, 0.78f, 0, 0, 0,
            0.94f, 0.76f, 0.68f, 0.6f, TEX_RUSTY_METAL, 1.0f, 1.0f, MAT_METAL, false, true);
        PushBox(lvl, 15.6f, 0.65f, 12.2f, 0.78f, 1.3f, 0.78f, 0, 22.0f, 0,
            0.90f, 0.72f, 0.64f, 0.6f, TEX_RUSTY_METAL, 1.0f, 1.0f, MAT_METAL, false, true);
        PushBox(lvl, 13.8f, 0.42f, 12.6f, 1.3f, 0.78f, 0.78f, 0, 40.0f, 0,
            0.92f, 0.74f, 0.66f, 0.6f, TEX_RUSTY_METAL, 1.0f, 1.0f, MAT_METAL, false, true);
        PushBox(lvl, 11.4f, 0.28f, 13.8f, 0.36f, 0.36f, 0.36f, 0, 45.0f, 0,
            0.24f, 0.52f, 0.30f, 0.0f, TEX_WHITE, 1.0f, 1.0f, MAT_METAL, true, false);

        // 6. Grounded 2-tier perimeter pine trees
        const int treeCount = 16;
        for (int i = 0; i < treeCount; ++i)
        {
            FLOAT angle = (i / (FLOAT)treeCount) * 6.2831853f;
            FLOAT radius = 40.0f + ((i % 3) * 4.5f);
            FLOAT px = cosf(angle) * radius;
            FLOAT pz = sinf(angle) * radius + 8.0f;
            if (fabsf(px - 5.0f) < 5.0f) px += (px >= 5.0f) ? 6.0f : -6.0f;

            PushBox(lvl, px, 1.6f, pz, 0.50f, 3.2f, 0.50f, 0, 0, 0,
                0.48f, 0.40f, 0.34f, 0.5f, TEX_WOOD, 0.5f, 2.0f, MAT_WOOD, false, true);
            PushBox(lvl, px, 2.3f, pz, 2.2f, 2.2f, 2.2f, 0, i * 17.0f, 0,
                0.34f, 0.42f, 0.27f, 0.8f, TEX_GROUND, 1.2f, 1.2f, MAT_WOOD, false, false);
            PushBox(lvl, px, 4.0f, pz, 1.2f, 1.6f, 1.2f, 0, i * 31.0f, 0,
                0.32f, 0.40f, 0.26f, 0.8f, TEX_GROUND, 1.0f, 1.0f, MAT_WOOD, false, false);
        }

        // Default enemies (matching Stage 2 exactly)
        PushEnemy(lvl, 0, true,   2.6f, 0.0f,  3.0f, 3.14159f, 100.0f);
        PushEnemy(lvl, 1, true,   7.5f, 0.0f,  4.5f, 2.75f,     60.0f);
        PushEnemy(lvl, 1, true,  -6.8f, 0.0f,  2.5f, 3.45f,     60.0f);
        PushEnemy(lvl, 0, false, -1.2f, 0.0f,  9.5f, 3.14159f, 100.0f);
        PushEnemy(lvl, 0, true,   4.2f, 0.0f, 24.5f, 3.14159f, 100.0f);
    }

    bool LoadGameConfig(GameConfig& cfg, const char* path)
    {
        FillDefaultGameConfig(cfg);

        DWORD bytes = 0;
        if (!ReadTextFileStatic(path, bytes))
        {
            Log360::Write("[DATA] %s missing -> using built-in FALLBACK config", path);
            return false;
        }

        char* cursor = g_FileBuffer;
        while (*cursor)
        {
            char* lineEnd = cursor;
            while (*lineEnd && *lineEnd != '\n') ++lineEnd;
            if (*lineEnd == '\n')
            {
                *lineEnd = '\0';
                ++lineEnd;
            }

            StripComments(cursor);
            char* line = TrimSpan(cursor);
            if (*line)
            {
                char* eq = line;
                while (*eq && *eq != '=') ++eq;
                if (*eq == '=')
                {
                    *eq = '\0';
                    char* key = TrimSpan(line);
                    char* val = TrimSpan(eq + 1);

                    if      (StrEqNoCase(key, "player_hp"))           cfg.playerHP = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "player_stamina"))      cfg.playerStamina = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "walk_speed"))          cfg.walkSpeed = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "sprint_speed"))        cfg.sprintSpeed = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "ads_speed_mult"))      cfg.adsSpeedMult = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "stamina_drain"))       cfg.staminaDrain = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "stamina_regen"))       cfg.staminaRegen = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "stamina_delay"))       cfg.staminaDelay = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "player_eye_y"))        cfg.eyeY = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "player_radius"))       cfg.radius = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "ak_body_damage"))      cfg.akBodyDamage = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "ak_head_mult"))        cfg.akHeadMult = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "ak_mag_size"))         cfg.akMagSize = atoi(val);
                    else if (StrEqNoCase(key, "ak_reserve"))          cfg.akReserve = atoi(val);
                    else if (StrEqNoCase(key, "ak_hip_spread"))       cfg.akHipSpread = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "ak_ads_spread"))       cfg.akAdsSpread = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "ak_rpm_delay"))        cfg.akRpmDelay = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "ak_reload_sec"))       cfg.akReloadSec = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "fog_density"))         cfg.fogDensity = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "flashlight_range"))    cfg.flashlightRange = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "flashlight_intensity"))cfg.flashlightIntensity = (FLOAT)atof(val);
                    else if (StrEqNoCase(key, "fog_rgb"))
                    {
                        char* tok[4];
                        if (SplitTokens(val, tok, 4) >= 3)
                        {
                            cfg.fogR = (FLOAT)atof(tok[0]);
                            cfg.fogG = (FLOAT)atof(tok[1]);
                            cfg.fogB = (FLOAT)atof(tok[2]);
                        }
                    }
                    else if (StrEqNoCase(key, "ambient_rgb"))
                    {
                        char* tok[4];
                        if (SplitTokens(val, tok, 4) >= 3)
                        {
                            cfg.ambientR = (FLOAT)atof(tok[0]);
                            cfg.ambientG = (FLOAT)atof(tok[1]);
                            cfg.ambientB = (FLOAT)atof(tok[2]);
                        }
                    }
                    else if (StrEqNoCase(key, "sun_rgb"))
                    {
                        char* tok[4];
                        if (SplitTokens(val, tok, 4) >= 3)
                        {
                            cfg.sunR = (FLOAT)atof(tok[0]);
                            cfg.sunG = (FLOAT)atof(tok[1]);
                            cfg.sunB = (FLOAT)atof(tok[2]);
                        }
                    }
                }
            }
            cursor = lineEnd;
        }

        cfg.loadedFromFile = true;
        Log360::Write("[DATA] Loaded %s (%lu bytes)", path, (unsigned long)bytes);
        return true;
    }

    bool LoadLevelData(LevelData& lvl, const char* path)
    {
        DWORD bytes = 0;
        if (!ReadTextFileStatic(path, bytes))
        {
            FillDefaultLevelData(lvl);
            Log360::Write("[DATA] %s missing -> using built-in FALLBACK level (%d boxes, %d enemies)",
                path, lvl.boxCount, lvl.enemyCount);
            return false;
        }

        // Initialize empty lists, preserving default spawn/campfire coords until overridden
        lvl.playerSpawnX = 0.0f;  lvl.playerSpawnY = 1.7f;  lvl.playerSpawnZ = -10.5f;
        lvl.bunkerLampX  = -8.4f; lvl.bunkerLampY  = 2.25f; lvl.bunkerLampZ  = -4.0f;
        lvl.campfireX    = -3.4f; lvl.campfireY    = 0.85f; lvl.campfireZ    = 7.2f;
        lvl.boxCount     = 0;
        lvl.meshCount    = 0;
        lvl.colliderCount = 0;
        lvl.enemyCount   = 0;
        lvl.loadedFromFile = true;

        char* cursor = g_FileBuffer;
        while (*cursor)
        {
            char* lineEnd = cursor;
            while (*lineEnd && *lineEnd != '\n') ++lineEnd;
            if (*lineEnd == '\n')
            {
                *lineEnd = '\0';
                ++lineEnd;
            }

            StripComments(cursor);
            char* line = TrimSpan(cursor);
            if (*line)
            {
                char* tok[24];
                int n = SplitTokens(line, tok, 24);
                if (n > 0)
                {
                    if (StrEqNoCase(tok[0], "player_spawn") && n >= 4)
                    {
                        lvl.playerSpawnX = (FLOAT)atof(tok[1]);
                        lvl.playerSpawnY = (FLOAT)atof(tok[2]);
                        lvl.playerSpawnZ = (FLOAT)atof(tok[3]);
                    }
                    else if (StrEqNoCase(tok[0], "bunker_lamp") && n >= 4)
                    {
                        lvl.bunkerLampX = (FLOAT)atof(tok[1]);
                        lvl.bunkerLampY = (FLOAT)atof(tok[2]);
                        lvl.bunkerLampZ = (FLOAT)atof(tok[3]);
                    }
                    else if (StrEqNoCase(tok[0], "campfire") && n >= 4)
                    {
                        lvl.campfireX = (FLOAT)atof(tok[1]);
                        lvl.campfireY = (FLOAT)atof(tok[2]);
                        lvl.campfireZ = (FLOAT)atof(tok[3]);
                    }
                    else if (StrEqNoCase(tok[0], "box") && n >= 19)
                    {
                        // box cx cy cz  sx sy sz  rx ry rz  r g b grain  tex uvX uvY  mat emissive solid
                        PushBox(
                            lvl,
                            (FLOAT)atof(tok[1]),  (FLOAT)atof(tok[2]),  (FLOAT)atof(tok[3]),
                            (FLOAT)atof(tok[4]),  (FLOAT)atof(tok[5]),  (FLOAT)atof(tok[6]),
                            (FLOAT)atof(tok[7]),  (FLOAT)atof(tok[8]),  (FLOAT)atof(tok[9]),
                            (FLOAT)atof(tok[10]), (FLOAT)atof(tok[11]), (FLOAT)atof(tok[12]), (FLOAT)atof(tok[13]),
                            ParseTexName(tok[14]), (FLOAT)atof(tok[15]), (FLOAT)atof(tok[16]),
                            ParseMatName(tok[17]), atoi(tok[18]) != 0, (n >= 20 ? (atoi(tok[19]) != 0) : true));
                    }
                    else if (StrEqNoCase(tok[0], "tree_ring") && n >= 5)
                    {
                        // tree_ring count radius zOffset avoidRoadX
                        int count      = atoi(tok[1]);
                        FLOAT radius   = (FLOAT)atof(tok[2]);
                        FLOAT zOffset  = (FLOAT)atof(tok[3]);
                        FLOAT avoidX   = (FLOAT)atof(tok[4]);
                        for (int i = 0; i < count; ++i)
                        {
                            FLOAT angle = (i / (FLOAT)count) * 6.2831853f;
                            FLOAT r     = radius + ((i % 3) * 4.5f);
                            FLOAT px    = cosf(angle) * r;
                            FLOAT pz    = sinf(angle) * r + zOffset;
                            if (fabsf(px - avoidX) < 5.0f) px += (px >= avoidX) ? 6.0f : -6.0f;

                            PushBox(lvl, px, 1.6f, pz, 0.50f, 3.2f, 0.50f, 0, 0, 0,
                                0.48f, 0.40f, 0.34f, 0.5f, TEX_WOOD, 0.5f, 2.0f, MAT_WOOD, false, true);
                            PushBox(lvl, px, 2.3f, pz, 2.2f, 2.2f, 2.2f, 0, i * 17.0f, 0,
                                0.34f, 0.42f, 0.27f, 0.8f, TEX_GROUND, 1.2f, 1.2f, MAT_WOOD, false, false);
                            PushBox(lvl, px, 4.0f, pz, 1.2f, 1.6f, 1.2f, 0, i * 31.0f, 0,
                                0.32f, 0.40f, 0.26f, 0.8f, TEX_GROUND, 1.0f, 1.0f, MAT_WOOD, false, false);
                        }
                    }
                    else if (StrEqNoCase(tok[0], "mesh") && n >= 10)
                    {
                        // mesh <meshPath> x y z rx ry rz scale <texOrT360Path> [solid] [mat]
                        if (lvl.meshCount < MAX_LEVEL_MESHES)
                        {
                            LevelMeshDef& m = lvl.meshes[lvl.meshCount++];
                            ZeroMemory(&m, sizeof(m));

                            // Normalize '/' -> '\' and prefix game:\Data\ if relative
                            const char* rawMesh = tok[1];
                            if (strchr(rawMesh, ':') != NULL)
                                sprintf_s(m.meshPath, sizeof(m.meshPath), "%s", rawMesh);
                            else
                                sprintf_s(m.meshPath, sizeof(m.meshPath), "game:\\Data\\%s", rawMesh);
                            for (int ci = 0; m.meshPath[ci]; ++ci)
                                if (m.meshPath[ci] == '/') m.meshPath[ci] = '\\';

                            m.x     = (FLOAT)atof(tok[2]);
                            m.y     = (FLOAT)atof(tok[3]);
                            m.z     = (FLOAT)atof(tok[4]);
                            m.rx    = (FLOAT)atof(tok[5]);
                            m.ry    = (FLOAT)atof(tok[6]);
                            m.rz    = (FLOAT)atof(tok[7]);
                            m.scale = (FLOAT)atof(tok[8]);
                            if (m.scale <= 0.01f) m.scale = 1.0f;

                            const char* texTok = tok[9];
                            m.solid      = (n >= 11) ? (atoi(tok[10]) != 0) : true;
                            m.surfaceMat = (n >= 12) ? ParseMatName(tok[11]) : MAT_METAL;
                            m.r = 1.0f; m.g = 1.0f; m.b = 1.0f; m.grain = 0.35f;

                            if (strstr(texTok, ".t360") != NULL || strstr(texTok, ".T360") != NULL)
                            {
                                if (strchr(texTok, ':') != NULL)
                                    sprintf_s(m.texPath, sizeof(m.texPath), "%s", texTok);
                                else
                                    sprintf_s(m.texPath, sizeof(m.texPath), "game:\\Data\\%s", texTok);
                                for (int ci = 0; m.texPath[ci]; ++ci)
                                    if (m.texPath[ci] == '/') m.texPath[ci] = '\\';

                                m.fallbackTexId = (m.surfaceMat == MAT_WOOD) ? TEX_WOOD : TEX_RUSTY_METAL;
                            }
                            else
                            {
                                m.texPath[0]    = '\0';
                                m.fallbackTexId = ParseTexName(texTok);
                            }
                        }
                    }
                    else if (StrEqNoCase(tok[0], "col") && n >= 7)
                    {
                        // Invisible collider: col cx cy cz sx sy sz [mat]
                        if (lvl.colliderCount < MAX_LEVEL_COLLIDERS)
                        {
                            LevelColliderDef& c = lvl.colliders[lvl.colliderCount++];
                            c.cx = (FLOAT)atof(tok[1]);
                            c.cy = (FLOAT)atof(tok[2]);
                            c.cz = (FLOAT)atof(tok[3]);
                            c.sx = (FLOAT)atof(tok[4]);
                            c.sy = (FLOAT)atof(tok[5]);
                            c.sz = (FLOAT)atof(tok[6]);
                            c.surfaceMat = (n >= 8) ? ParseMatName(tok[7]) : MAT_CONCRETE;
                        }
                    }
                    else if (StrEqNoCase(tok[0], "enemy") && n >= 7)
                    {
                        // enemy kind patrols x y z yaw maxHP
                        int kind = (StrEqNoCase(tok[1], "dog") || StrEqNoCase(tok[1], "blinddog")) ? 1 : atoi(tok[1]);
                        if (StrEqNoCase(tok[1], "bandit")) kind = 0;
                        bool patrols = (atoi(tok[2]) != 0);
                        PushEnemy(lvl, kind, patrols,
                            (FLOAT)atof(tok[3]), (FLOAT)atof(tok[4]), (FLOAT)atof(tok[5]),
                            (FLOAT)atof(tok[6]), (n >= 8 ? (FLOAT)atof(tok[7]) : (kind == 1 ? 60.0f : 100.0f)));
                    }
                }
            }
            cursor = lineEnd;
        }

        if (lvl.boxCount == 0 && lvl.meshCount == 0 && lvl.colliderCount == 0 && lvl.enemyCount == 0)
        {
            FillDefaultLevelData(lvl);
            Log360::Write("[DATA] %s empty/invalid -> FALLBACK level restored", path);
            return false;
        }

        Log360::Write("[DATA] Loaded %s (%lu bytes): %d boxes, %d meshes, %d cols, %d enemies",
            path, (unsigned long)bytes, lvl.boxCount, lvl.meshCount, lvl.colliderCount, lvl.enemyCount);
        return true;
    }
}
