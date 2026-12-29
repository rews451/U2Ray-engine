// ============================================================================
// Entity360.cpp — Static Scene Graph & Entity Pool (zero-alloc, C++98)
// ============================================================================

#include <xtl.h>
#include <stdio.h>
#include <string.h>
#include "Engine/Entity360.h"
#include "Engine/Log360.h"

namespace Entity360
{
    static EntityRecord g_Entities[MAX_ENTITIES];
    static int          g_EntityCount = 0;
    static char         g_SceneBuf[8192];

    static XMMATRIX BuildLocalMatrix(const Transform360& tr)
    {
        XMMATRIX S = XMMatrixScaling(tr.scale.x, tr.scale.y, tr.scale.z);
        XMMATRIX R = XMMatrixRotationRollPitchYaw(tr.rotation.x, tr.rotation.y, tr.rotation.z);
        XMMATRIX T = XMMatrixTranslation(tr.position.x, tr.position.y, tr.position.z);
        return XMMatrixMultiply(XMMatrixMultiply(S, R), T);
    }

    static ColliderType ParseCollider(const char* token)
    {
        if (!token) return COLLIDER_NONE;
        if (strcmp(token, "AABB") == 0 || strcmp(token, "aabb") == 0)     return COLLIDER_AABB;
        if (strcmp(token, "SPHERE") == 0 || strcmp(token, "sphere") == 0) return COLLIDER_SPHERE;
        return COLLIDER_NONE;
    }

    void Clear()
    {
        g_EntityCount = 0;
        for (int i = 0; i < MAX_ENTITIES; ++i)
        {
            ZeroMemory(&g_Entities[i], sizeof(EntityRecord));
            g_Entities[i].id = -1;
            g_Entities[i].transform.parentIndex = -1;
            g_Entities[i].transform.scale = XMFLOAT3(1.0f, 1.0f, 1.0f);
            g_Entities[i].meshId = -1;
        }
    }

    void Init()
    {
        Clear();
        LoadFromFile("game:\\Data\\scene.txt");
        UpdateWorldMatrices();
    }

    int CreateEntity(
        const char* name,
        const XMFLOAT3& pos,
        const XMFLOAT3& rot,
        const XMFLOAT3& scale,
        int parentIndex,
        int meshId,
        ColliderType colliderType)
    {
        if (g_EntityCount >= MAX_ENTITIES) return -1;
        const int idx = g_EntityCount++;
        EntityRecord& e = g_Entities[idx];
        ZeroMemory(&e, sizeof(e));
        e.id = idx;
        e.active = true;
        if (name && name[0])
        {
            strncpy_s(e.name, sizeof(e.name), name, sizeof(e.name) - 1);
        }
        else
        {
            sprintf_s(e.name, sizeof(e.name), "ent_%d", idx);
        }
        e.transform.position    = pos;
        e.transform.rotation    = rot;
        e.transform.scale       = scale;
        e.transform.parentIndex = (parentIndex >= 0 && parentIndex < idx) ? parentIndex : -1;
        e.meshId                = meshId;
        e.colliderType          = colliderType;
        e.colliderHalfExtents   = XMFLOAT3(0.5f * scale.x, 0.5f * scale.y, 0.5f * scale.z);
        e.colliderRadius        = 0.5f * ((scale.x > scale.y) ? ((scale.x > scale.z) ? scale.x : scale.z)
                                                              : ((scale.y > scale.z) ? scale.y : scale.z));
        XMStoreFloat4x4(&e.worldMatrix, BuildLocalMatrix(e.transform));
        return idx;
    }

    void LoadFromFile(const char* path)
    {
        if (!path || !path[0]) return;
        HANDLE hFile = CreateFileA(
            path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            // Silent fallback when scene.txt is absent
            return;
        }

        DWORD got = 0;
        BOOL ok = ReadFile(hFile, g_SceneBuf, sizeof(g_SceneBuf) - 1, &got, NULL);
        CloseHandle(hFile);
        if (!ok || got == 0) return;
        g_SceneBuf[got] = '\0';

        int loaded = 0;
        char* p = g_SceneBuf;
        while (*p && g_EntityCount < MAX_ENTITIES)
        {
            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
            if (!*p) break;

            char* lineEnd = p;
            while (*lineEnd && *lineEnd != '\n' && *lineEnd != '\r') ++lineEnd;
            char saved = *lineEnd;
            *lineEnd = '\0';

            if (p[0] != '#' && strncmp(p, "entity ", 7) == 0)
            {
                char name[32];
                char parentName[32];
                char colStr[16];
                FLOAT px = 0.0f, py = 0.0f, pz = 0.0f;
                FLOAT rx = 0.0f, ry = 0.0f, rz = 0.0f;
                FLOAT sx = 1.0f, sy = 1.0f, sz = 1.0f;
                int n = sscanf_s(
                    p + 7,
                    "%31s %f %f %f %f %f %f %f %f %f %31s %15s",
                    name, (unsigned)sizeof(name),
                    &px, &py, &pz,
                    &rx, &ry, &rz,
                    &sx, &sy, &sz,
                    parentName, (unsigned)sizeof(parentName),
                    colStr, (unsigned)sizeof(colStr));
                if (n >= 10)
                {
                    int parentIdx = -1;
                    if (n >= 11 && strcmp(parentName, "-") != 0 && strcmp(parentName, "none") != 0)
                    {
                        parentIdx = FindByName(parentName);
                    }
                    ColliderType ct = (n >= 12) ? ParseCollider(colStr) : COLLIDER_NONE;
                    CreateEntity(
                        name,
                        XMFLOAT3(px, py, pz),
                        XMFLOAT3(rx, ry, rz),
                        XMFLOAT3(sx, sy, sz),
                        parentIdx,
                        -1,
                        ct);
                    ++loaded;
                }
            }

            if (saved == '\0') break;
            p = lineEnd + 1;
        }

        if (loaded > 0)
        {
            Log360::Write("[ENTITY] Loaded %d entities from %s", loaded, path);
        }
    }

    int GetCount()
    {
        return g_EntityCount;
    }

    const EntityRecord* GetByIndex(int index)
    {
        if (index < 0 || index >= g_EntityCount) return NULL;
        return &g_Entities[index];
    }

    EntityRecord* GetMutableByIndex(int index)
    {
        if (index < 0 || index >= g_EntityCount) return NULL;
        return &g_Entities[index];
    }

    int FindByName(const char* name)
    {
        if (!name || !name[0]) return -1;
        for (int i = 0; i < g_EntityCount; ++i)
        {
            if (g_Entities[i].active && strcmp(g_Entities[i].name, name) == 0)
            {
                return i;
            }
        }
        return -1;
    }

    void UpdateWorldMatrices()
    {
        // Entities are created parent-before-child; guard depth to avoid cycles.
        for (int i = 0; i < g_EntityCount; ++i)
        {
            EntityRecord& e = g_Entities[i];
            if (!e.active) continue;
            XMMATRIX local = BuildLocalMatrix(e.transform);
            int pIdx = e.transform.parentIndex;
            if (pIdx >= 0 && pIdx < i && g_Entities[pIdx].active)
            {
                XMMATRIX parentW = XMLoadFloat4x4(&g_Entities[pIdx].worldMatrix);
                XMMATRIX world = XMMatrixMultiply(local, parentW);
                XMStoreFloat4x4(&e.worldMatrix, world);
            }
            else
            {
                XMStoreFloat4x4(&e.worldMatrix, local);
            }
        }
    }
}
