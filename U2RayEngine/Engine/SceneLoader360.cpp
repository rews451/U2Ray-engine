// ============================================================================
// SceneLoader360.cpp — Zero-Alloc .u2s Scene Format Loader (U2Ray Engine)
// - Fixed static storage (no heap allocations in frame loop)
// - Supports .u2m binary meshes, custom sky palette & live RAM-logged switches
// ============================================================================

#include <xtl.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "Engine/SceneLoader360.h"
#include "Engine/MeshLoader360.h"
#include "Engine/TargetPool360.h"
#include "Engine/Entity360.h"
#include "Engine/Physics360.h"
#include "Engine/Log360.h"

namespace SceneLoader360
{
    static const DWORD MAX_FILE_BYTES = 12288;
    static SceneData   g_Scene;
    static char        g_FileBuf[MAX_FILE_BYTES];

    static DWORD QueryFreeRamMB()
    {
        MEMORYSTATUS ms;
        ZeroMemory(&ms, sizeof(ms));
        ms.dwLength = sizeof(ms);
        GlobalMemoryStatus(&ms);
        return (DWORD)(ms.dwAvailPhys / (1024u * 1024u));
    }

    static FLOAT MaxF(FLOAT a, FLOAT b)
    {
        return (a > b) ? a : b;
    }

    static void ResetScene(const char* name)
    {
        ZeroMemory(&g_Scene, sizeof(g_Scene));
        if (name && name[0])
        {
            strncpy_s(g_Scene.name, sizeof(g_Scene.name), name, sizeof(g_Scene.name) - 1);
        }
        g_Scene.ambient    = XMFLOAT3(0.28f, 0.30f, 0.34f);
        g_Scene.sunDir     = XMFLOAT3(0.40f, 0.80f, -0.45f);
        g_Scene.sunColor   = XMFLOAT3(0.80f, 0.82f, 0.85f);
        g_Scene.skyZenith  = XMFLOAT3(0.16f, 0.30f, 0.56f);
        g_Scene.skyHorizon = XMFLOAT3(0.46f, 0.56f, 0.68f);
        g_Scene.fogColor   = g_Scene.skyHorizon;
        g_Scene.fogStart   = 26.0f;
        g_Scene.fogEnd     = 115.0f;
        g_Scene.spawnPos   = XMFLOAT3(0.0f, 1.7f, -10.0f);
    }

    static void AddBox(FLOAT x, FLOAT y, FLOAT z, FLOAT sx, FLOAT sy, FLOAT sz, FLOAT r, FLOAT g, FLOAT b, int texId)
    {
        if (g_Scene.boxCount >= MAX_SCENE_BOXES) return;
        BoxDef& bx = g_Scene.boxes[g_Scene.boxCount++];
        bx.pos       = XMFLOAT3(x, y, z);
        bx.scale     = XMFLOAT3(sx, sy, sz);
        bx.color     = XMFLOAT3(r, g, b);
        bx.textureId = texId;
        bx.uvX       = MaxF(1.0f, MaxF(sx, sz) * 0.35f);
        bx.uvY       = MaxF(1.0f, MaxF(sy, sz) * 0.35f);
    }

    static void AddMesh(
        FLOAT x, FLOAT y, FLOAT z,
        FLOAT sx, FLOAT sy, FLOAT sz,
        FLOAT rotY,
        FLOAT r, FLOAT g, FLOAT b,
        const char* path,
        int texId)
    {
        if (g_Scene.meshCount >= MAX_SCENE_MESHES) return;
        MeshDef& m = g_Scene.meshes[g_Scene.meshCount++];
        ZeroMemory(&m, sizeof(m));
        m.pos        = XMFLOAT3(x, y, z);
        m.scale      = XMFLOAT3(sx, sy, sz);
        m.rotY       = rotY;
        m.color      = XMFLOAT3(r, g, b);
        m.textureId  = texId;
        m.meshHandle = -1;
        if (path && path[0])
        {
            strncpy_s(m.path, sizeof(m.path), path, sizeof(m.path) - 1);
            m.meshHandle = MeshLoader360::LoadMesh(m.path);
        }
    }

    static void AddLight(FLOAT x, FLOAT y, FLOAT z, FLOAT range, FLOAT r, FLOAT g, FLOAT b)
    {
        if (g_Scene.lightCount >= MAX_SCENE_LIGHTS) return;
        PointLightDef& l = g_Scene.lights[g_Scene.lightCount++];
        l.pos   = XMFLOAT3(x, y, z);
        l.range = (range > 0.5f) ? range : 10.0f;
        l.color = XMFLOAT3(r, g, b);
    }

    static void BuildFallbackRoom()
    {
        ResetScene("demo_room.u2s");
        g_Scene.ambient    = XMFLOAT3(0.32f, 0.34f, 0.38f);
        g_Scene.sunDir     = XMFLOAT3(0.35f, 0.85f, -0.35f);
        g_Scene.sunColor   = XMFLOAT3(0.82f, 0.84f, 0.88f);
        g_Scene.skyZenith  = XMFLOAT3(0.18f, 0.34f, 0.62f);
        g_Scene.skyHorizon = XMFLOAT3(0.56f, 0.66f, 0.78f);
        g_Scene.fogColor   = g_Scene.skyHorizon;
        g_Scene.fogStart   = 20.0f;
        g_Scene.fogEnd     = 90.0f;
        g_Scene.spawnPos   = XMFLOAT3(0.0f, 1.7f, -10.5f);

        AddLight(-6.0f, 4.2f,  2.0f, 16.0f, 1.00f, 0.82f, 0.58f);
        AddLight( 6.0f, 4.2f,  2.0f, 16.0f, 0.58f, 0.80f, 1.00f);
        AddLight( 0.0f, 4.6f, -6.0f, 14.0f, 0.92f, 0.95f, 0.88f);

        AddBox(  0.0f, -0.25f,  0.0f, 28.0f, 0.5f, 28.0f, 0.62f, 0.64f, 0.68f, 2);
        AddBox(  0.0f,  2.2f,  14.0f, 28.0f, 4.4f,  0.8f, 0.70f, 0.68f, 0.64f, 2);
        AddBox(-14.0f,  2.2f,   0.0f,  0.8f, 4.4f, 28.0f, 0.68f, 0.66f, 0.62f, 2);
        AddBox( 14.0f,  2.2f,   0.0f,  0.8f, 4.4f, 28.0f, 0.68f, 0.66f, 0.62f, 2);

        AddBox(-5.0f, 1.1f,  2.0f, 2.2f, 2.2f, 2.2f, 0.82f, 0.48f, 0.30f, 3);
        AddBox( 0.0f, 1.4f,  3.5f, 2.8f, 2.8f, 2.8f, 0.78f, 0.82f, 0.88f, 4);
        AddBox( 5.0f, 1.1f,  2.0f, 2.2f, 2.2f, 2.2f, 0.42f, 0.66f, 0.86f, 2);
        AddMesh(-2.5f, 0.6f, -3.5f, 1.2f, 1.2f, 1.2f, 0.35f, 0.90f, 0.76f, 0.34f, "game:\\Data\\Meshes\\crate.u2m", 3);
        AddMesh( 2.5f, 0.7f, -4.0f, 1.4f, 1.4f, 1.4f, -0.50f, 0.56f, 0.78f, 0.52f, "game:\\Data\\Meshes\\crate.u2m", 3);
        TargetPool360::AddTarget(-4.0f, 2.2f,  6.0f, 1.0f, 70, 0);
        TargetPool360::AddTarget( 0.0f, 2.6f,  7.0f, 1.1f, 70, 0);
        TargetPool360::AddTarget( 4.0f, 2.2f,  6.0f, 1.0f, 70, 1);
    }

    static void BuildFallbackProvingGround()
    {
        ResetScene("proving_ground.u2s");
        g_Scene.ambient    = XMFLOAT3(0.26f, 0.30f, 0.36f);
        g_Scene.sunDir     = XMFLOAT3(0.48f, 0.72f, -0.50f);
        g_Scene.sunColor   = XMFLOAT3(0.96f, 0.86f, 0.72f);
        g_Scene.skyZenith  = XMFLOAT3(0.14f, 0.28f, 0.56f);
        g_Scene.skyHorizon = XMFLOAT3(0.58f, 0.64f, 0.74f);
        g_Scene.fogColor   = g_Scene.skyHorizon;
        g_Scene.fogStart   = 28.0f;
        g_Scene.fogEnd     = 115.0f;
        g_Scene.spawnPos   = XMFLOAT3(0.0f, 1.7f, -24.0f);

        AddLight(  0.0f, 7.2f,   0.0f, 24.0f, 1.00f, 0.90f, 0.68f);
        AddLight(-14.0f, 5.0f, -10.0f, 20.0f, 0.42f, 0.76f, 1.00f);
        AddLight( 14.0f, 5.0f, -10.0f, 20.0f, 1.00f, 0.60f, 0.32f);
        AddLight(  0.0f, 5.0f,  22.0f, 22.0f, 0.72f, 0.94f, 0.76f);

        AddBox(0.0f, -0.25f, 0.0f, 64.0f, 0.5f, 64.0f, 0.44f, 0.46f, 0.50f, 1);
        AddBox(0.0f,  0.40f, 0.0f, 14.0f, 0.8f, 14.0f, 0.58f, 0.60f, 0.64f, 2);
        AddBox(0.0f,  2.4f,  31.5f, 64.0f, 4.8f, 1.2f, 0.52f, 0.54f, 0.58f, 2);
        AddBox(0.0f,  2.4f, -31.5f, 64.0f, 4.8f, 1.2f, 0.52f, 0.54f, 0.58f, 2);
        AddBox(-31.5f, 2.4f, 0.0f, 1.2f, 4.8f, 64.0f, 0.50f, 0.52f, 0.56f, 2);
        AddBox( 31.5f, 2.4f, 0.0f, 1.2f, 4.8f, 64.0f, 0.50f, 0.52f, 0.56f, 2);

        AddMesh(-5.2f, 0.8f, -5.2f, 1.1f, 1.25f, 1.1f, 0.0f, 0.78f, 0.76f, 0.72f, "game:\\Data\\Meshes\\pillar.u2m", 2);
        AddMesh( 5.2f, 0.8f, -5.2f, 1.1f, 1.25f, 1.1f, 0.0f, 0.78f, 0.76f, 0.72f, "game:\\Data\\Meshes\\pillar.u2m", 2);
        AddMesh(-5.2f, 0.8f,  5.2f, 1.1f, 1.25f, 1.1f, 0.0f, 0.78f, 0.76f, 0.72f, "game:\\Data\\Meshes\\pillar.u2m", 2);
        AddMesh( 5.2f, 0.8f,  5.2f, 1.1f, 1.25f, 1.1f, 0.0f, 0.78f, 0.76f, 0.72f, "game:\\Data\\Meshes\\pillar.u2m", 2);

        for (int i = 0; i < 8; ++i)
        {
            FLOAT ang = (6.2831853f * (FLOAT)i) / 8.0f + 0.25f;
            TargetPool360::AddTarget(cosf(ang) * 10.5f, 2.4f, sinf(ang) * 10.5f, 1.05f, 70, 0);
        }
        TargetPool360::AddTarget(0.0f, 3.4f, 0.0f, 1.45f, 120, 0);
        TargetPool360::AddTarget(-4.0f, 1.9f, -15.5f, 1.10f, 70, 1);
        TargetPool360::AddTarget( 4.0f, 1.9f, -15.5f, 1.10f, 70, 1);
    }

    static void BuildFallbackArena()
    {
        ResetScene("demo_arena.u2s");
        g_Scene.ambient    = XMFLOAT3(0.22f, 0.24f, 0.32f);
        g_Scene.sunDir     = XMFLOAT3(-0.60f, 0.42f, 0.68f);
        g_Scene.sunColor   = XMFLOAT3(0.98f, 0.70f, 0.42f);
        g_Scene.skyZenith  = XMFLOAT3(0.08f, 0.14f, 0.32f);
        g_Scene.skyHorizon = XMFLOAT3(0.68f, 0.42f, 0.28f);
        g_Scene.fogColor   = g_Scene.skyHorizon;
        g_Scene.fogStart   = 22.0f;
        g_Scene.fogEnd     = 95.0f;
        g_Scene.spawnPos   = XMFLOAT3(0.0f, 1.7f, -18.0f);

        AddLight(-12.0f, 5.0f,  0.0f, 20.0f, 1.00f, 0.58f, 0.28f);
        AddLight( 12.0f, 5.0f,  0.0f, 20.0f, 0.38f, 0.72f, 1.00f);
        AddLight(  0.0f, 5.0f, 14.0f, 22.0f, 0.95f, 0.86f, 0.45f);
        AddLight(  0.0f, 4.0f, -8.0f, 16.0f, 0.52f, 0.92f, 0.68f);

        AddBox(  0.0f, -0.25f,  0.0f, 48.0f, 0.5f, 48.0f, 0.42f, 0.44f, 0.46f, 1);

        // Detailed .u2m fluted pillars at arena corners
        AddMesh(-12.0f, 0.0f, -10.0f, 1.1f, 1.2f, 1.1f, 0.0f, 0.72f, 0.70f, 0.66f, "game:\\Data\\Meshes\\pillar.u2m", 2);
        AddMesh( 12.0f, 0.0f, -10.0f, 1.1f, 1.2f, 1.1f, 0.0f, 0.72f, 0.70f, 0.66f, "game:\\Data\\Meshes\\pillar.u2m", 2);
        AddMesh(-12.0f, 0.0f,  10.0f, 1.1f, 1.2f, 1.1f, 0.0f, 0.72f, 0.70f, 0.66f, "game:\\Data\\Meshes\\pillar.u2m", 2);
        AddMesh( 12.0f, 0.0f,  10.0f, 1.1f, 1.2f, 1.1f, 0.0f, 0.72f, 0.70f, 0.66f, "game:\\Data\\Meshes\\pillar.u2m", 2);

        // Chamfered .u2m crates clustered around the center
        AddMesh(-1.6f, 0.7f, -2.0f, 1.4f, 1.4f, 1.4f,  0.28f, 0.86f, 0.64f, 0.36f, "game:\\Data\\Meshes\\crate.u2m", 3);
        AddMesh( 1.6f, 0.7f, -1.6f, 1.4f, 1.4f, 1.4f, -0.45f, 0.76f, 0.56f, 0.34f, "game:\\Data\\Meshes\\crate.u2m", 3);
        AddMesh( 0.0f, 1.9f, -1.8f, 1.1f, 1.1f, 1.1f,  0.72f, 0.58f, 0.76f, 0.82f, "game:\\Data\\Meshes\\crate.u2m", 4);

        AddBox(  0.0f, 2.2f,  14.0f, 8.0f, 4.4f, 1.8f, 0.54f, 0.52f, 0.56f, 2);
        AddBox(-18.0f, 1.4f,   0.0f, 1.8f, 2.8f, 9.0f, 0.58f, 0.52f, 0.46f, 2);
        AddBox( 18.0f, 1.4f,   0.0f, 1.8f, 2.8f, 9.0f, 0.58f, 0.52f, 0.46f, 2);
        TargetPool360::AddTarget(-5.0f, 2.4f,  6.0f, 1.0f, 70, 0);
        TargetPool360::AddTarget( 0.0f, 3.0f,  8.0f, 1.2f, 100, 0);
        TargetPool360::AddTarget( 5.0f, 2.4f,  6.0f, 1.0f, 70, 1);
    }

    static void SyncEntities()
    {
        Entity360::Clear();
        Physics360::Clear();
        for (int i = 0; i < g_Scene.boxCount; ++i)
        {
            const BoxDef& bx = g_Scene.boxes[i];
            char nm[24];
            sprintf_s(nm, sizeof(nm), "u2s_box_%d", i);
            Entity360::CreateEntity(
                nm, bx.pos, XMFLOAT3(0.0f, 0.0f, 0.0f), bx.scale,
                -1, bx.textureId, Entity360::COLLIDER_AABB);

            // Skip flat floor slabs when building horizontal wall-sliding colliders
            const FLOAT topY = bx.pos.y + bx.scale.y * 0.5f;
            if (topY > 0.20f)
            {
                Physics360::AddBoxCollider(
                    bx.pos.x, bx.pos.y, bx.pos.z,
                    bx.scale.x, bx.scale.y, bx.scale.z,
                    0.0f, true, true, MAT_CONCRETE);
            }
        }
        for (int i = 0; i < g_Scene.meshCount; ++i)
        {
            const MeshDef& m = g_Scene.meshes[i];
            XMFLOAT3 ext = m.scale;
            XMFLOAT3 center = m.pos;
            const MeshLoader360::MeshAsset* asset = MeshLoader360::GetMesh(m.meshHandle);
            if (asset)
            {
                ext.x = (asset->boundsMax.x - asset->boundsMin.x) * m.scale.x;
                ext.y = (asset->boundsMax.y - asset->boundsMin.y) * m.scale.y;
                ext.z = (asset->boundsMax.z - asset->boundsMin.z) * m.scale.z;
                center.x += (asset->boundsMax.x + asset->boundsMin.x) * 0.5f * m.scale.x;
                center.y += (asset->boundsMax.y + asset->boundsMin.y) * 0.5f * m.scale.y;
                center.z += (asset->boundsMax.z + asset->boundsMin.z) * 0.5f * m.scale.z;
            }
            char nm[24];
            sprintf_s(nm, sizeof(nm), "u2s_mesh_%d", i);
            Entity360::CreateEntity(
                nm, center, XMFLOAT3(0.0f, m.rotY, 0.0f), ext,
                -1, m.textureId, Entity360::COLLIDER_AABB);
            Physics360::AddBoxCollider(
                center.x, center.y, center.z,
                ext.x, ext.y, ext.z,
                m.rotY * 57.29578f, true, true, MAT_CONCRETE);
        }
        Entity360::UpdateWorldMatrices();
    }

    static const char* ExtractFileName(const char* path)
    {
        if (!path || !path[0]) return "scene.u2s";
        const char* s1 = strrchr(path, '\\');
        const char* s2 = strrchr(path, '/');
        const char* last = (s1 > s2) ? s1 : s2;
        return last ? (last + 1) : path;
    }

    bool LoadScene(const char* path, int fallbackPresetId)
    {
        const DWORD ramBefore = QueryFreeRamMB();
        MeshLoader360::UnloadAll();
        TargetPool360::Clear();
        bool loadedFromFile = false;

        if (path && path[0])
        {
            HANDLE hFile = CreateFileA(
                path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
            if (hFile != INVALID_HANDLE_VALUE)
            {
                DWORD got = 0;
                BOOL ok = ReadFile(hFile, g_FileBuf, sizeof(g_FileBuf) - 1, &got, NULL);
                CloseHandle(hFile);
                if (ok && got > 0)
                {
                    g_FileBuf[got] = '\0';
                    ResetScene(ExtractFileName(path));

                    char* p = g_FileBuf;
                    while (*p)
                    {
                        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
                        if (!*p) break;
                        char* end = p;
                        while (*end && *end != '\n' && *end != '\r') ++end;
                        char saved = *end;
                        *end = '\0';

                        if (p[0] != '#')
                        {
                            FLOAT a, b, c, d, e, f, g, h, i, j;
                            int texId = -1;
                            char mpath[96];
                            mpath[0] = '\0';

                            if (sscanf_s(p, "ambient %f %f %f", &a, &b, &c) == 3)
                            {
                                g_Scene.ambient = XMFLOAT3(a, b, c);
                            }
                            else if (sscanf_s(p, "sun %f %f %f %f %f %f", &a, &b, &c, &d, &e, &f) == 6)
                            {
                                g_Scene.sunDir   = XMFLOAT3(a, b, c);
                                g_Scene.sunColor = XMFLOAT3(d, e, f);
                            }
                            else if (sscanf_s(p, "sky %f %f %f %f %f %f", &a, &b, &c, &d, &e, &f) == 6)
                            {
                                g_Scene.skyZenith  = XMFLOAT3(a, b, c);
                                g_Scene.skyHorizon = XMFLOAT3(d, e, f);
                            }
                            else if (sscanf_s(p, "fog %f %f %f %f %f", &a, &b, &c, &d, &e) == 5)
                            {
                                g_Scene.fogColor = XMFLOAT3(a, b, c);
                                g_Scene.fogStart = d;
                                g_Scene.fogEnd   = (e > d + 1.0f) ? e : (d + 1.0f);
                            }
                            else if (strncmp(p, "target ", 7) == 0)
                            {
                                int hp = 70, mode = 0;
                                int tp = sscanf_s(p, "target %f %f %f %f %d %d", &a, &b, &c, &d, &hp, &mode);
                                if (tp >= 5)
                                {
                                    TargetPool360::AddTarget(a, b, c, d, hp, (tp >= 6) ? mode : 0);
                                }
                            }
                            else if (sscanf_s(p, "point_light %f %f %f %f %f %f %f", &a, &b, &c, &d, &e, &f, &g) == 7)
                            {
                                AddLight(a, b, c, d, e, f, g);
                            }
                            else if (sscanf_s(p, "box %f %f %f %f %f %f %f %f %f %d",
                                         &a, &b, &c, &d, &e, &f, &g, &h, &i, &texId) >= 9)
                            {
                                if (texId < -1 || texId > 5) texId = -1;
                                AddBox(a, b, c, d, e, f, g, h, i, texId);
                            }
                            else if (strncmp(p, "mesh ", 5) == 0)
                            {
                                int parsed = sscanf_s(p, "mesh %f %f %f %f %f %f %f %f %f %f %95s %d",
                                    &a, &b, &c, &d, &e, &f, &g, &h, &i, &j,
                                    mpath, (unsigned)sizeof(mpath), &texId);
                                if (parsed >= 11)
                                {
                                    if (parsed < 12 || texId < -1 || texId > 5) texId = -1;
                                    AddMesh(a, b, c, d, e, f, g, h, i, j, mpath, texId);
                                }
                            }
                            else if (sscanf_s(p, "spawn %f %f %f", &a, &b, &c) == 3)
                            {
                                g_Scene.spawnPos = XMFLOAT3(a, b, c);
                            }
                        }

                        if (saved == '\0') break;
                        p = end + 1;
                    }
                    loadedFromFile = (g_Scene.boxCount > 0 || g_Scene.meshCount > 0);
                }
            }
        }

        if (!loadedFromFile)
        {
            if (fallbackPresetId == 0)      BuildFallbackProvingGround();
            else if (fallbackPresetId == 2) BuildFallbackArena();
            else                            BuildFallbackRoom();
        }

        SyncEntities();
        const DWORD ramAfter = QueryFreeRamMB();
        Log360::Write("[SCENE] Loaded %s (%s, %d boxes, %d meshes, %d targets, %d lights) | free RAM: %lu MB -> %lu MB",
            g_Scene.name,
            loadedFromFile ? "FILE" : "BUILTIN",
            g_Scene.boxCount,
            g_Scene.meshCount,
            TargetPool360::GetTotalCount(),
            g_Scene.lightCount,
            (unsigned long)ramBefore,
            (unsigned long)ramAfter);
        return loadedFromFile;
    }

    const SceneData& GetCurrentScene()
    {
        return g_Scene;
    }

    const char* GetCurrentSceneName()
    {
        return g_Scene.name;
    }

    void SelectTwoNearestLights(
        const XMFLOAT3& targetPos,
        XMFLOAT3& outPos0, FLOAT& outRange0, XMFLOAT3& outCol0,
        XMFLOAT3& outPos1, FLOAT& outRange1, XMFLOAT3& outCol1)
    {
        int best0 = -1, best1 = -1;
        FLOAT d0 = 1e30f, d1 = 1e30f;

        for (int i = 0; i < g_Scene.lightCount; ++i)
        {
            const PointLightDef& l = g_Scene.lights[i];
            FLOAT dx = l.pos.x - targetPos.x;
            FLOAT dy = l.pos.y - targetPos.y;
            FLOAT dz = l.pos.z - targetPos.z;
            FLOAT dSq = dx * dx + dy * dy + dz * dz;
            if (dSq < d0)
            {
                d1 = d0; best1 = best0;
                d0 = dSq; best0 = i;
            }
            else if (dSq < d1)
            {
                d1 = dSq; best1 = i;
            }
        }

        if (best0 >= 0)
        {
            outPos0   = g_Scene.lights[best0].pos;
            outRange0 = g_Scene.lights[best0].range;
            outCol0   = g_Scene.lights[best0].color;
        }
        else
        {
            outPos0   = XMFLOAT3(0.0f, 10.0f, 0.0f);
            outRange0 = 1.0f;
            outCol0   = XMFLOAT3(0.0f, 0.0f, 0.0f);
        }

        if (best1 >= 0)
        {
            outPos1   = g_Scene.lights[best1].pos;
            outRange1 = g_Scene.lights[best1].range;
            outCol1   = g_Scene.lights[best1].color;
        }
        else
        {
            outPos1   = XMFLOAT3(0.0f, 10.0f, 0.0f);
            outRange1 = 1.0f;
            outCol1   = XMFLOAT3(0.0f, 0.0f, 0.0f);
        }
    }
}
