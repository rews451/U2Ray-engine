// ============================================================================
// DebugDraw360.cpp — Zero-Alloc Wireframe Collider & Axis Line Renderer
// ============================================================================

#include <xtl.h>
#include <string.h>
#include <math.h>
#include "Engine/DebugDraw360.h"
#include "Engine/Entity360.h"
#include "Engine/Log360.h"

namespace DebugDraw360
{
    struct LineVertex
    {
        FLOAT x, y, z;
        DWORD color;
    };

    static const int MAX_LINE_VERTS = 4096;
    static LineVertex g_LineVerts[MAX_LINE_VERTS];
    static int        g_VertCount = 0;
    static bool       g_Enabled   = false;

    static void PushLine(const XMFLOAT3& a, const XMFLOAT3& b, DWORD col)
    {
        if (g_VertCount + 2 > MAX_LINE_VERTS) return;
        g_LineVerts[g_VertCount].x = a.x;
        g_LineVerts[g_VertCount].y = a.y;
        g_LineVerts[g_VertCount].z = a.z;
        g_LineVerts[g_VertCount].color = col;
        g_VertCount++;
        g_LineVerts[g_VertCount].x = b.x;
        g_LineVerts[g_VertCount].y = b.y;
        g_LineVerts[g_VertCount].z = b.z;
        g_LineVerts[g_VertCount].color = col;
        g_VertCount++;
    }

    static void PushBox(const XMFLOAT3& mn, const XMFLOAT3& mx, DWORD col)
    {
        XMFLOAT3 p000(mn.x, mn.y, mn.z), p100(mx.x, mn.y, mn.z);
        XMFLOAT3 p010(mn.x, mx.y, mn.z), p110(mx.x, mx.y, mn.z);
        XMFLOAT3 p001(mn.x, mn.y, mx.z), p101(mx.x, mn.y, mx.z);
        XMFLOAT3 p011(mn.x, mx.y, mx.z), p111(mx.x, mx.y, mx.z);
        PushLine(p000, p100, col); PushLine(p100, p110, col); PushLine(p110, p010, col); PushLine(p010, p000, col);
        PushLine(p001, p101, col); PushLine(p101, p111, col); PushLine(p111, p011, col); PushLine(p011, p001, col);
        PushLine(p000, p001, col); PushLine(p100, p101, col); PushLine(p110, p111, col); PushLine(p010, p011, col);
    }

    static void PushAxes(const XMFLOAT3& o, FLOAT len)
    {
        PushLine(o, XMFLOAT3(o.x + len, o.y, o.z), 0xFFFF3030u);
        PushLine(o, XMFLOAT3(o.x, o.y + len, o.z), 0xFF30FF30u);
        PushLine(o, XMFLOAT3(o.x, o.y, o.z + len), 0xFF3080FFu);
    }

    void Init()
    {
        g_Enabled = false;
        HANDLE hFile = CreateFileA(
            "game:\\Data\\game_config.txt",
            GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE) return;

        char buf[2048];
        DWORD got = 0;
        if (ReadFile(hFile, buf, sizeof(buf) - 1, &got, NULL) && got > 0)
        {
            buf[got] = '\0';
            const char* p = strstr(buf, "debug_colliders");
            if (p)
            {
                const char* eq = strchr(p, '=');
                if (eq)
                {
                    ++eq;
                    while (*eq == ' ' || *eq == '\t') ++eq;
                    g_Enabled = (*eq == '1');
                }
            }
        }
        CloseHandle(hFile);
        if (g_Enabled) Log360::Write("[DEBUG] Wireframe collider rendering enabled");
    }

    bool IsEnabled()
    {
        return g_Enabled;
    }

    void SetEnabled(bool enabled)
    {
        g_Enabled = enabled;
    }

    void RenderColliders(IDirect3DDevice9* dev, const XMMATRIX& viewProj)
    {
        if (!g_Enabled || !dev) return;

        g_VertCount = 0;
        const int count = Entity360::GetCount();
        for (int i = 0; i < count; ++i)
        {
            const Entity360::EntityRecord* e = Entity360::GetByIndex(i);
            if (!e || !e->active) continue;
            const XMFLOAT3 p = e->transform.position;
            PushAxes(p, 0.75f);
            if (e->colliderType == Entity360::COLLIDER_AABB)
            {
                XMFLOAT3 mn(p.x - e->colliderHalfExtents.x, p.y - e->colliderHalfExtents.y, p.z - e->colliderHalfExtents.z);
                XMFLOAT3 mx(p.x + e->colliderHalfExtents.x, p.y + e->colliderHalfExtents.y, p.z + e->colliderHalfExtents.z);
                PushBox(mn, mx, 0xFF00FF80u);
            }
            else if (e->colliderType == Entity360::COLLIDER_SPHERE)
            {
                FLOAT r = e->colliderRadius;
                PushBox(XMFLOAT3(p.x - r, p.y - r, p.z - r), XMFLOAT3(p.x + r, p.y + r, p.z + r), 0xFFFFD030u);
            }
        }

        if (g_VertCount < 2) return;

        (void)viewProj; // Caller binds current view-projection shader/state
        dev->DrawPrimitiveUP(D3DPT_LINELIST, (UINT)(g_VertCount / 2), g_LineVerts, sizeof(LineVertex));
    }
}
