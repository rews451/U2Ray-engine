// ============================================================================
// SceneFormat360.cpp — Zero-Alloc Text Scene Parser (C++98, Xbox 360)
// ============================================================================

#include <xtl.h>
#include <stdio.h>
#include <string.h>
#include "Engine/SceneFormat360.h"
#include "Engine/Log360.h"

namespace SceneFormat360
{
    static char g_SceneFileBuf[8192];

    void Reset(SceneDesc360& outDesc)
    {
        ZeroMemory(&outDesc, sizeof(outDesc));
        outDesc.spawn.pos = XMFLOAT3(0.0f, 1.7f, -8.0f);
        outDesc.spawn.yaw = 0.0f;
    }

    bool Load(const char* path, SceneDesc360& outDesc)
    {
        Reset(outDesc);
        if (!path || !path[0]) return false;

        HANDLE hFile = CreateFileA(
            path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            return false;
        }

        DWORD got = 0;
        BOOL ok = ReadFile(hFile, g_SceneFileBuf, sizeof(g_SceneFileBuf) - 1, &got, NULL);
        CloseHandle(hFile);
        if (!ok || got == 0) return false;
        g_SceneFileBuf[got] = '\0';

        char* p = g_SceneFileBuf;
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
                if (strncmp(p, "SPAWN ", 6) == 0)
                {
                    FLOAT x = 0.0f, y = 0.0f, z = 0.0f, yaw = 0.0f;
                    if (sscanf_s(p + 6, "%f %f %f %f", &x, &y, &z, &yaw) == 4)
                    {
                        outDesc.spawn.valid = true;
                        outDesc.spawn.pos   = XMFLOAT3(x, y, z);
                        outDesc.spawn.yaw   = yaw;
                    }
                }
                else if (strncmp(p, "LIGHT ", 6) == 0 && outDesc.lightCount < MAX_LIGHTS)
                {
                    LightDef ld;
                    if (sscanf_s(
                            p + 6, "%f %f %f %f %f %f %f",
                            &ld.pos.x, &ld.pos.y, &ld.pos.z,
                            &ld.color.x, &ld.color.y, &ld.color.z,
                            &ld.intensity) == 7)
                    {
                        outDesc.lights[outDesc.lightCount++] = ld;
                    }
                }
                else if (strncmp(p, "BOX ", 4) == 0 && outDesc.boxCount < MAX_BOXES)
                {
                    BoxDef bd;
                    if (sscanf_s(
                            p + 4, "%d %f %f %f %f %f %f %f %f %f",
                            &bd.id,
                            &bd.pos.x, &bd.pos.y, &bd.pos.z,
                            &bd.scale.x, &bd.scale.y, &bd.scale.z,
                            &bd.color.x, &bd.color.y, &bd.color.z) == 10)
                    {
                        outDesc.boxes[outDesc.boxCount++] = bd;
                    }
                }
                else if (strncmp(p, "PICKUP ", 7) == 0 && outDesc.pickupCount < MAX_PICKUPS)
                {
                    PickupDef pd;
                    ZeroMemory(&pd, sizeof(pd));
                    if (sscanf_s(
                            p + 7, "%d %15s %f %f %f",
                            &pd.id, pd.type, (unsigned)sizeof(pd.type),
                            &pd.pos.x, &pd.pos.y, &pd.pos.z) == 5)
                    {
                        outDesc.pickups[outDesc.pickupCount++] = pd;
                    }
                }
            }

            if (saved == '\0') break;
            p = lineEnd + 1;
        }

        Log360::Write("[SCENE] Loaded %s: boxes=%d lights=%d pickups=%d",
            path, outDesc.boxCount, outDesc.lightCount, outDesc.pickupCount);
        return true;
    }
}
