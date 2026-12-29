#pragma once
#include <xtl.h>
#include <xboxmath.h>
#include "Engine/Textures360.h"
#include "Engine/Physics360.h"

// ---------------------------------------------------------------------------
// Binary Asset Format Headers (Asset Pipeline v1 - PowerPC Big-Endian)
// Note: Python exporters must pack all multi-byte integers/floats with '>'
// (Big-Endian) so Xbox 360 can memory-map or ReadFile directly zero-alloc.
// ---------------------------------------------------------------------------
#define MESH360_MAGIC   0x4D333630u  // 'M360'
#define MESH360_VERSION 1u
#define TEX360_MAGIC    0x54333630u  // 'T360'
#define TEX360_VERSION  1u

struct Mesh360Header
{
    DWORD magic;        // MESH360_MAGIC (Big-Endian)
    DWORD version;      // MESH360_VERSION
    DWORD vertexCount;  // Pos(3f) + Normal(3f) + UV(2f) = 32 bytes/vertex
    DWORD indexCount;   // 16-bit indices (3 per triangle)
    FLOAT boundsMin[3]; // AABB min
    FLOAT boundsMax[3]; // AABB max
    DWORD materialTag;  // Physics360::SurfaceMat
    DWORD reserved;
};

struct Tex360Header
{
    DWORD magic;        // TEX360_MAGIC (Big-Endian)
    DWORD version;      // TEX360_VERSION
    WORD  width;        // Power of 2, <= 1024 (weapons/chars) or <= 512 (world)
    WORD  height;
    BYTE  mipLevels;    // Full mip chain count
    BYTE  format;       // 0 = A8R8G8B8, 1 = DXT1, 2 = DXT5
    WORD  flags;        // Reserved
    DWORD dataSize;     // Total payload bytes following this header
};

// ---------------------------------------------------------------------------
// Runtime Configuration & Level Data (Zero-Alloc Fixed Structures)
// ---------------------------------------------------------------------------
#define MAX_LEVEL_BOXES     512
#define MAX_LEVEL_ENEMIES   32
#define MAX_LEVEL_MESHES    256
#define MAX_LEVEL_COLLIDERS 256

struct GameConfig
{
    // Player
    FLOAT playerHP;
    FLOAT playerStamina;
    FLOAT walkSpeed;
    FLOAT sprintSpeed;
    FLOAT adsSpeedMult;
    FLOAT staminaDrain;
    FLOAT staminaRegen;
    FLOAT staminaDelay;
    FLOAT eyeY;
    FLOAT radius;

    // AK-74
    FLOAT akBodyDamage;
    FLOAT akHeadMult;
    int   akMagSize;
    int   akReserve;
    FLOAT akHipSpread;
    FLOAT akAdsSpread;
    FLOAT akRpmDelay;
    FLOAT akReloadSec;

    // Atmosphere & Flashlight
    FLOAT fogR, fogG, fogB;
    FLOAT fogDensity;
    FLOAT ambientR, ambientG, ambientB;
    FLOAT sunR, sunG, sunB;
    FLOAT flashlightRange;
    FLOAT flashlightIntensity;

    bool  loadedFromFile;
};

struct LevelBoxDef
{
    FLOAT cx, cy, cz;
    FLOAT sx, sy, sz;
    FLOAT rx, ry, rz;
    FLOAT r, g, b, grain;
    FLOAT uvX, uvY;
    int   texId;       // Textures360::TextureId
    int   surfaceMat;  // Physics360::SurfaceMat
    bool  solid;
    bool  isEmissive;
};

struct EnemySpawnDef
{
    int   kind;       // 0 = Bandit, 1 = BlindDog
    bool  patrols;
    FLOAT x, y, z;
    FLOAT yaw;
    FLOAT maxHP;
};

struct LevelMeshDef
{
    char  meshPath[96];
    char  texPath[96];
    FLOAT x, y, z;
    FLOAT rx, ry, rz;
    FLOAT scale;
    FLOAT r, g, b, grain;
    int   fallbackTexId;
    int   surfaceMat;
    bool  solid;
};

struct LevelColliderDef
{
    FLOAT cx, cy, cz;
    FLOAT sx, sy, sz;
    int   surfaceMat;
};

struct LevelData
{
    FLOAT playerSpawnX, playerSpawnY, playerSpawnZ;
    FLOAT bunkerLampX, bunkerLampY, bunkerLampZ;
    FLOAT campfireX, campfireY, campfireZ;

    int              boxCount;
    LevelBoxDef      boxes[MAX_LEVEL_BOXES];

    int              meshCount;
    LevelMeshDef     meshes[MAX_LEVEL_MESHES];

    int              colliderCount;
    LevelColliderDef colliders[MAX_LEVEL_COLLIDERS];

    int              enemyCount;
    EnemySpawnDef    enemies[MAX_LEVEL_ENEMIES];

    bool             loadedFromFile;
};
