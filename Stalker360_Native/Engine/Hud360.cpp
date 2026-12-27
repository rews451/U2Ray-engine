// ============================================================================
// Hud360.cpp — Batched 2D HUD, Bitmap Font, Death Screen & Debug Telemetry
// - Zero heap allocations (static vertex batch + built-in 5x7 bitmap font)
// - Renders crosshair, hitmarker (body/2.5x headshot), HP/Stamina,
//   AK-74 Ammo (30 / 120), Damage Vignette, Debug Overlay, and Death Screen
// ============================================================================

#include <xtl.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "Engine/Hud360.h"
#include "Engine/SaveSystem360.h"
#include "Engine/CordonReal360.h"
#include "Engine/Renderer360.h"
#include "Engine/Dialogue360.h"
#include "Engine/Cutscene360.h"
#include "Engine/Combat360.h"
#include "Engine/QuestFlow360.h"
#include "Engine/DebugOverlay360.h"

namespace Hud360
{
    struct HudVertex
    {
        FLOAT x, y;
    };

    static const int MAX_BATCH_VERTS = 2048;
    static HudVertex g_Batch[MAX_BATCH_VERTS];
    static int       g_BatchCount = 0;

    static UINT g_ScreenW = 1280;
    static UINT g_ScreenH = 720;

    static FLOAT ClampF(FLOAT v, FLOAT lo, FLOAT hi)
    {
        return (v < lo) ? lo : ((v > hi) ? hi : v);
    }

    static void FlushColor(IDirect3DDevice9* dev, FLOAT r, FLOAT g, FLOAT b, FLOAT a)
    {
        if (g_BatchCount <= 0) return;
        XMFLOAT4 col(r, g, b, a);
        dev->SetPixelShaderConstantF(0, (const FLOAT*)&col, 1);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, g_BatchCount / 3, g_Batch, sizeof(HudVertex));
        g_BatchCount = 0;
    }

    static void PushRect(IDirect3DDevice9* dev, FLOAT x, FLOAT y, FLOAT w, FLOAT h, FLOAT r, FLOAT g, FLOAT b, FLOAT a)
    {
        if (g_BatchCount + 6 > MAX_BATCH_VERTS)
        {
            FlushColor(dev, r, g, b, a);
        }
        FLOAT x0 = (x / (FLOAT)g_ScreenW) * 2.0f - 1.0f;
        FLOAT x1 = ((x + w) / (FLOAT)g_ScreenW) * 2.0f - 1.0f;
        FLOAT y0 = 1.0f - (y / (FLOAT)g_ScreenH) * 2.0f;
        FLOAT y1 = 1.0f - ((y + h) / (FLOAT)g_ScreenH) * 2.0f;

        g_Batch[g_BatchCount + 0].x = x0; g_Batch[g_BatchCount + 0].y = y0;
        g_Batch[g_BatchCount + 1].x = x1; g_Batch[g_BatchCount + 1].y = y0;
        g_Batch[g_BatchCount + 2].x = x1; g_Batch[g_BatchCount + 2].y = y1;
        g_Batch[g_BatchCount + 3].x = x0; g_Batch[g_BatchCount + 3].y = y0;
        g_Batch[g_BatchCount + 4].x = x1; g_Batch[g_BatchCount + 4].y = y1;
        g_Batch[g_BatchCount + 5].x = x0; g_Batch[g_BatchCount + 5].y = y1;
        g_BatchCount += 6;
    }

    static void DrawSolidRect(IDirect3DDevice9* dev, FLOAT x, FLOAT y, FLOAT w, FLOAT h, FLOAT r, FLOAT g, FLOAT b, FLOAT a)
    {
        PushRect(dev, x, y, w, h, r, g, b, a);
        FlushColor(dev, r, g, b, a);
    }

    static void PushTri(
        IDirect3DDevice9* dev,
        FLOAT x0, FLOAT y0, FLOAT x1, FLOAT y1, FLOAT x2, FLOAT y2,
        FLOAT r, FLOAT g, FLOAT b, FLOAT a)
    {
        if (g_BatchCount + 3 > MAX_BATCH_VERTS)
        {
            FlushColor(dev, r, g, b, a);
        }
        g_Batch[g_BatchCount + 0].x = (x0 / (FLOAT)g_ScreenW) * 2.0f - 1.0f;
        g_Batch[g_BatchCount + 0].y = 1.0f - (y0 / (FLOAT)g_ScreenH) * 2.0f;
        g_Batch[g_BatchCount + 1].x = (x1 / (FLOAT)g_ScreenW) * 2.0f - 1.0f;
        g_Batch[g_BatchCount + 1].y = 1.0f - (y1 / (FLOAT)g_ScreenH) * 2.0f;
        g_Batch[g_BatchCount + 2].x = (x2 / (FLOAT)g_ScreenW) * 2.0f - 1.0f;
        g_Batch[g_BatchCount + 2].y = 1.0f - (y2 / (FLOAT)g_ScreenH) * 2.0f;
        g_BatchCount += 3;
    }

    static void PushThickLine(
        IDirect3DDevice9* dev,
        FLOAT x0, FLOAT y0, FLOAT x1, FLOAT y1, FLOAT halfW,
        FLOAT r, FLOAT g, FLOAT b, FLOAT a)
    {
        FLOAT dx  = x1 - x0;
        FLOAT dy  = y1 - y0;
        FLOAT len = sqrtf(dx * dx + dy * dy);
        if (len < 0.001f) return;
        FLOAT px = (-dy / len) * halfW;
        FLOAT py = ( dx / len) * halfW;
        PushTri(dev, x0 - px, y0 - py, x1 - px, y1 - py, x1 + px, y1 + py, r, g, b, a);
        PushTri(dev, x0 - px, y0 - py, x1 + px, y1 + py, x0 + px, y0 + py, r, g, b, a);
    }

    static bool ProjectRadarPoint(
        const XMFLOAT3& target,
        const XMFLOAT3& playerPos,
        FLOAT sinY, FLOAT cosY,
        FLOAT cxR, FLOAT cyR, FLOAT rad, FLOAT maxRange,
        bool clampToEdge,
        FLOAT& outX, FLOAT& outY)
    {
        FLOAT dx       = target.x - playerPos.x;
        FLOAT dz       = target.z - playerPos.z;
        FLOAT relFwd   = dx * sinY + dz * cosY;
        FLOAT relRight = dx * cosY - dz * sinY;
        FLOAT nx       = relRight / maxRange;
        FLOAT ny       = -relFwd / maxRange;
        FLOAT dNorm    = sqrtf(nx * nx + ny * ny);
        if (dNorm > 0.90f)
        {
            if (!clampToEdge) return false;
            FLOAT sc = 0.90f / dNorm;
            nx *= sc;
            ny *= sc;
        }
        outX = cxR + nx * rad;
        outY = cyR + ny * rad;
        return true;
    }

    static void RenderCircularRadar(IDirect3DDevice9* dev, const HudState& s)
    {
        const FLOAT cxR      = 92.0f;
        const FLOAT cyR      = 86.0f;
        const FLOAT rad      = 48.0f;
        // indoors the bunker is only a few metres across: use the scene-supplied scale so the
        // Sidorovich / exit / quest pips do not collapse onto the player arrow
        const FLOAT maxRange = (s.radarRange > 1.0f) ? s.radarRange : 35.0f;
        const int   SEGS     = 24;
        const FLOAT step     = 6.2831853f / (FLOAT)SEGS;

        // 1. Dark circular background disc
        g_BatchCount = 0;
        for (int i = 0; i < SEGS; ++i)
        {
            FLOAT a0 = (FLOAT)i * step;
            FLOAT a1 = (FLOAT)(i + 1) * step;
            PushTri(
                dev,
                cxR, cyR,
                cxR + cosf(a0) * rad, cyR + sinf(a0) * rad,
                cxR + cosf(a1) * rad, cyR + sinf(a1) * rad,
                0.03f, 0.05f, 0.04f, 0.80f);
        }
        FlushColor(dev, 0.03f, 0.05f, 0.04f, 0.80f);

        // 2. Inner cross-axis & range ring
        PushRect(dev, cxR - rad + 4.0f, cyR - 0.5f, (rad - 4.0f) * 2.0f, 1.0f, 0.18f, 0.28f, 0.20f, 0.45f);
        PushRect(dev, cxR - 0.5f, cyR - rad + 4.0f, 1.0f, (rad - 4.0f) * 2.0f, 0.18f, 0.28f, 0.20f, 0.45f);
        for (int i = 0; i < SEGS; ++i)
        {
            FLOAT a0 = (FLOAT)i * step;
            FLOAT a1 = (FLOAT)(i + 1) * step;
            PushThickLine(
                dev,
                cxR + cosf(a0) * (rad * 0.52f), cyR + sinf(a0) * (rad * 0.52f),
                cxR + cosf(a1) * (rad * 0.52f), cyR + sinf(a1) * (rad * 0.52f),
                0.7f, 0.18f, 0.28f, 0.20f, 0.45f);
        }
        FlushColor(dev, 0.18f, 0.28f, 0.20f, 0.45f);

        // 3. Outer circular frame ring
        for (int i = 0; i < SEGS; ++i)
        {
            FLOAT a0 = (FLOAT)i * step;
            FLOAT a1 = (FLOAT)(i + 1) * step;
            PushThickLine(
                dev,
                cxR + cosf(a0) * rad, cyR + sinf(a0) * rad,
                cxR + cosf(a1) * rad, cyR + sinf(a1) * rad,
                1.4f, 0.44f, 0.58f, 0.40f, 0.90f);
        }
        FlushColor(dev, 0.44f, 0.58f, 0.40f, 0.90f);

        const FLOAT sinY = sinf(s.playerYaw);
        const FLOAT cosY = cosf(s.playerYaw);

        // 4. Anomalies (blue/cyan Electro, orange Burner, grey-cyan Vortex)
        for (int ai = 0; ai < s.anomalyCount && ai < MAX_HUD_ANOMALY_PIPS; ++ai)
        {
            FLOAT px, py;
            if (!ProjectRadarPoint(s.anomalyPositions[ai], s.playerPos, sinY, cosY, cxR, cyR, rad, maxRange, false, px, py))
                continue;
            int at = s.anomalyTypes[ai];
            FLOAT ar = (at == 1) ? 1.00f : ((at == 2) ? 0.70f : 0.26f);
            FLOAT ag = (at == 1) ? 0.48f : ((at == 2) ? 0.80f : 0.84f);
            FLOAT ab = (at == 1) ? 0.12f : ((at == 2) ? 0.82f : 1.00f);
            DrawSolidRect(dev, px - 2.5f, py - 2.5f, 5.0f, 5.0f, ar, ag, ab, 0.92f);
        }

        // 5. Wolf NPC (green pip), Sidorovich (cyan pip), Bunker Exit (bright white-green marker)
        FLOAT traderX = 0.0f, traderY = 0.0f;
        bool  traderDrawn = false;
        if (s.hasWolfPos)
        {
            FLOAT wx, wy;
            if (ProjectRadarPoint(s.wolfPos, s.playerPos, sinY, cosY, cxR, cyR, rad, maxRange, false, wx, wy))
            {
                DrawSolidRect(dev, wx - 3.0f, wy - 3.0f, 6.0f, 6.0f, 0.24f, 0.94f, 0.36f, 0.98f);
            }
        }
        if (s.hasTraderPos)
        {
            FLOAT tx, ty;
            if (ProjectRadarPoint(s.traderPos, s.playerPos, sinY, cosY, cxR, cyR, rad, maxRange, true, tx, ty))
            {
                DrawSolidRect(dev, tx - 3.5f, ty - 3.5f, 7.0f, 7.0f, 0.16f, 0.84f, 0.96f, 0.98f);
                traderX = tx;
                traderY = ty;
                traderDrawn = true;
            }
        }
        if (s.hasExitPos)
        {
            FLOAT exx, exy;
            if (ProjectRadarPoint(s.exitPos, s.playerPos, sinY, cosY, cxR, cyR, rad, maxRange, true, exx, exy))
            {
                DrawSolidRect(dev, exx - 4.0f, exy - 4.0f, 8.0f, 8.0f, 0.04f, 0.10f, 0.06f, 0.92f);
                DrawSolidRect(dev, exx - 3.0f, exy - 3.0f, 6.0f, 6.0f, 0.62f, 1.00f, 0.66f, 0.98f);
            }
        }

        // 6. Living enemies within 35m (red pips)
        g_BatchCount = 0;
        for (int ei = 0; ei < s.totalEnemies && ei < MAX_HUD_ENEMY_PIPS; ++ei)
        {
            if (!s.enemyAlivePips[ei]) continue;
            FLOAT ex, ey;
            if (ProjectRadarPoint(s.enemyPositions[ei], s.playerPos, sinY, cosY, cxR, cyR, rad, maxRange, false, ex, ey))
            {
                PushRect(dev, ex - 2.5f, ey - 2.5f, 5.0f, 5.0f, 0.96f, 0.18f, 0.16f, 0.98f);
            }
        }
        FlushColor(dev, 0.96f, 0.18f, 0.16f, 0.98f);

        // 7. Current Quest Objective (bright gold marker, clings to border if > 35m)
        if (s.hasQuestTarget)
        {
            FLOAT qx, qy;
            if (ProjectRadarPoint(s.questTargetPos, s.playerPos, sinY, cosY, cxR, cyR, rad, maxRange, true, qx, qy))
            {
                // the quest target sits on Sidorovich (talk / bring the flash): keep his cyan
                // marker readable as a ring around the gold pip
                FLOAT tgx = qx - traderX, tgy = qy - traderY;
                if (traderDrawn && (tgx * tgx + tgy * tgy) < 36.0f)
                {
                    DrawSolidRect(dev, qx - 6.0f, qy - 6.0f, 12.0f, 12.0f, 0.16f, 0.84f, 0.96f, 0.98f);
                }
                DrawSolidRect(dev, qx - 4.5f, qy - 4.5f, 9.0f, 9.0f, 0.04f, 0.04f, 0.02f, 0.92f);
                DrawSolidRect(dev, qx - 3.5f, qy - 3.5f, 7.0f, 7.0f, 1.00f, 0.86f, 0.18f, 0.98f);
            }
        }

        // 8. Player center forward arrow
        g_BatchCount = 0;
        PushTri(dev, cxR, cyR - 5.5f, cxR + 4.0f, cyR + 4.0f, cxR - 4.0f, cyR + 4.0f, 0.94f, 0.98f, 0.88f, 0.98f);
        FlushColor(dev, 0.94f, 0.98f, 0.88f, 0.98f);
    }

    // Zero-alloc UTF-8 decoder (1-byte ASCII + 2-byte Cyrillic 0xD0/0xD1 + safe 3/4-byte skip)
    static unsigned int DecodeUtf8Next(const char*& p)
    {
        unsigned char b0 = (unsigned char)(*p);
        if ((b0 & 0x80u) == 0u)
        {
            ++p;
            return (unsigned int)b0;
        }
        if ((b0 & 0xE0u) == 0xC0u)
        {
            unsigned char b1 = (unsigned char)p[1];
            if ((b1 & 0xC0u) == 0x80u)
            {
                p += 2;
                return (((unsigned int)(b0 & 0x1Fu)) << 6) | (unsigned int)(b1 & 0x3Fu);
            }
            ++p;
            return (unsigned int)'?';
        }
        if ((b0 & 0xF0u) == 0xE0u)
        {
            unsigned char b1 = (unsigned char)p[1];
            if ((b1 & 0xC0u) == 0x80u)
            {
                unsigned char b2 = (unsigned char)p[2];
                if ((b2 & 0xC0u) == 0x80u)
                {
                    p += 3;
                    return (((unsigned int)(b0 & 0x0Fu)) << 12)
                         | (((unsigned int)(b1 & 0x3Fu)) << 6)
                         | (unsigned int)(b2 & 0x3Fu);
                }
            }
            ++p;
            return (unsigned int)'?';
        }
        if ((b0 & 0xF8u) == 0xF0u)
        {
            if (p[1] != '\0' && p[2] != '\0' && p[3] != '\0')
            {
                p += 4;
            }
            else
            {
                ++p;
            }
            return (unsigned int)'?';
        }
        ++p;
        return (unsigned int)'?';
    }

    static int CountUtf8Chars(const char* txt)
    {
        if (!txt) return 0;
        int count = 0;
        const char* p = txt;
        while (*p != '\0')
        {
            DecodeUtf8Next(p);
            ++count;
        }
        return count;
    }

    static FLOAT MeasureTextWidth(const char* txt, FLOAT scale)
    {
        int n = CountUtf8Chars(txt);
        return (n > 0) ? (((FLOAT)n * 6.0f - 1.0f) * scale) : 0.0f;
    }

    // 5x7 MSB-first bitmap glyph rows (5 bits wide: bit4..bit0), ASCII + Cyrillic (А-Я, Ё)
    static const unsigned char* GetGlyph5x7Codepoint(unsigned int cp)
    {
        static const unsigned char BLANK[7]  = {0x00,0x00,0x00,0x00,0x00,0x00,0x00};
        static const unsigned char DIGITS[10][7] = {
            {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, // 0
            {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, // 1
            {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, // 2
            {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}, // 3
            {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, // 4
            {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, // 5
            {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, // 6
            {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, // 7
            {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, // 8
            {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}  // 9
        };
        static const unsigned char LETTERS[26][7] = {
            {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, // A
            {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, // B
            {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, // C
            {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}, // D
            {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, // E
            {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, // F
            {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, // G
            {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, // H
            {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, // I
            {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}, // J
            {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, // K
            {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, // L
            {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, // M
            {0x11,0x19,0x15,0x13,0x11,0x11,0x11}, // N
            {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, // O
            {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, // P
            {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, // Q
            {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, // R
            {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, // S
            {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, // T
            {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, // U
            {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, // V
            {0x11,0x11,0x11,0x15,0x15,0x15,0x0A}, // W
            {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, // X
            {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, // Y
            {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}  // Z
        };
        static const unsigned char CYRILLIC[32][7] = {
            {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, // А (U+0410)
            {0x1F,0x10,0x10,0x1E,0x11,0x11,0x1E}, // Б (U+0411)
            {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, // В (U+0412)
            {0x1F,0x10,0x10,0x10,0x10,0x10,0x10}, // Г (U+0413)
            {0x0E,0x0A,0x0A,0x0A,0x0A,0x1F,0x11}, // Д (U+0414)
            {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, // Е (U+0415)
            {0x15,0x15,0x0E,0x04,0x0E,0x15,0x15}, // Ж (U+0416)
            {0x0E,0x11,0x01,0x06,0x01,0x11,0x0E}, // З (U+0417)
            {0x11,0x11,0x13,0x15,0x19,0x11,0x11}, // И (U+0418)
            {0x0A,0x04,0x11,0x13,0x15,0x19,0x11}, // Й (U+0419)
            {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, // К (U+041A)
            {0x0F,0x09,0x09,0x09,0x09,0x09,0x11}, // Л (U+041B)
            {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, // М (U+041C)
            {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, // Н (U+041D)
            {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, // О (U+041E)
            {0x1F,0x11,0x11,0x11,0x11,0x11,0x11}, // П (U+041F)
            {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, // Р (U+0420)
            {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, // С (U+0421)
            {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, // Т (U+0422)
            {0x11,0x11,0x0A,0x04,0x04,0x08,0x10}, // У (U+0423)
            {0x04,0x0E,0x15,0x15,0x15,0x0E,0x04}, // Ф (U+0424)
            {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, // Х (U+0425)
            {0x12,0x12,0x12,0x12,0x12,0x1F,0x01}, // Ц (U+0426)
            {0x11,0x11,0x11,0x0F,0x01,0x01,0x01}, // Ч (U+0427)
            {0x15,0x15,0x15,0x15,0x15,0x15,0x1F}, // Ш (U+0428)
            {0x15,0x15,0x15,0x15,0x15,0x1F,0x01}, // Щ (U+0429)
            {0x18,0x08,0x08,0x0E,0x09,0x09,0x0E}, // Ъ (U+042A)
            {0x11,0x11,0x11,0x1D,0x15,0x15,0x1D}, // Ы (U+042B)
            {0x10,0x10,0x10,0x1E,0x11,0x11,0x1E}, // Ь (U+042C)
            {0x0E,0x11,0x01,0x0F,0x01,0x11,0x0E}, // Э (U+042D)
            {0x12,0x15,0x15,0x1D,0x15,0x15,0x12}, // Ю (U+042E)
            {0x0F,0x11,0x11,0x0F,0x05,0x09,0x11}  // Я (U+042F)
        };
        static const unsigned char CYR_YO[7] = {0x0A,0x00,0x1F,0x10,0x1E,0x10,0x1F}; // Ё (U+0401)
        static const unsigned char SLASH[7]  = {0x01,0x02,0x02,0x04,0x08,0x08,0x10};
        static const unsigned char COLON[7]  = {0x00,0x04,0x04,0x00,0x04,0x04,0x00};
        static const unsigned char DOT[7]    = {0x00,0x00,0x00,0x00,0x00,0x04,0x04};
        static const unsigned char MINUS[7]  = {0x00,0x00,0x00,0x1F,0x00,0x00,0x00};
        static const unsigned char PLUS[7]   = {0x00,0x04,0x04,0x1F,0x04,0x04,0x00};
        static const unsigned char BANG[7]   = {0x04,0x04,0x04,0x04,0x04,0x00,0x04};
        static const unsigned char PCT[7]    = {0x18,0x19,0x02,0x04,0x08,0x13,0x03};
        static const unsigned char LPAREN[7] = {0x02,0x04,0x08,0x08,0x08,0x04,0x02};
        static const unsigned char RPAREN[7] = {0x08,0x04,0x02,0x02,0x02,0x04,0x08};
        static const unsigned char LBRACK[7] = {0x0E,0x08,0x08,0x08,0x08,0x08,0x0E};
        static const unsigned char RBRACK[7] = {0x0E,0x02,0x02,0x02,0x02,0x02,0x0E};
        static const unsigned char COMMA[7]  = {0x00,0x00,0x00,0x00,0x04,0x04,0x08};
        static const unsigned char QUEST[7]  = {0x0E,0x11,0x01,0x06,0x04,0x00,0x04};
        static const unsigned char QUOTE[7]  = {0x0A,0x0A,0x00,0x00,0x00,0x00,0x00};
        static const unsigned char CARET[7]  = {0x04,0x0A,0x11,0x00,0x00,0x00,0x00};
        static const unsigned char LT[7]     = {0x02,0x04,0x08,0x10,0x08,0x04,0x02};
        static const unsigned char GT[7]     = {0x08,0x04,0x02,0x01,0x02,0x04,0x08};

        // Map lowercase Cyrillic (а-я, ё) to uppercase (А-Я, Ё)
        if (cp >= 0x0430u && cp <= 0x044Fu) cp -= 0x20u;
        if (cp == 0x0451u) cp = 0x0401u;

        if (cp >= '0' && cp <= '9') return DIGITS[cp - '0'];
        if (cp >= 'A' && cp <= 'Z') return LETTERS[cp - 'A'];
        if (cp >= 'a' && cp <= 'z') return LETTERS[cp - 'a'];
        if (cp >= 0x0410u && cp <= 0x042Fu) return CYRILLIC[cp - 0x0410u];
        if (cp == 0x0401u) return CYR_YO;
        switch (cp)
        {
            case '/':    return SLASH;
            case ':':    return COLON;
            case '.':    return DOT;
            case '-':    return MINUS;
            case 0x2013: return MINUS;
            case 0x2014: return MINUS;
            case '+':    return PLUS;
            case '!':    return BANG;
            case '%':    return PCT;
            case '(':    return LPAREN;
            case ')':    return RPAREN;
            case '[':    return LBRACK;
            case ']':    return RBRACK;
            case ',':    return COMMA;
            case '?':    return QUEST;
            case '"':    return QUOTE;
            case '^':    return CARET;
            case '<':    return LT;
            case '>':    return GT;
            default:     return BLANK;
        }
    }

    static void DrawText(
        IDirect3DDevice9* dev,
        FLOAT x, FLOAT y, FLOAT scale,
        FLOAT r, FLOAT g, FLOAT b, FLOAT a,
        const char* txt)
    {
        if (!txt) return;
        g_BatchCount = 0;
        FLOAT curX = x;
        const char* p = txt;
        while (*p != '\0')
        {
            unsigned int cp = DecodeUtf8Next(p);
            if (cp != ' ')
            {
                const unsigned char* rows = GetGlyph5x7Codepoint(cp);
                for (int ry = 0; ry < 7; ++ry)
                {
                    unsigned char bits = rows[ry];
                    for (int rx = 0; rx < 5; ++rx)
                    {
                        if (bits & (0x10 >> rx))
                        {
                            PushRect(dev, curX + rx * scale, y + ry * scale, scale, scale, r, g, b, a);
                        }
                    }
                }
            }
            curX += 6.0f * scale;
        }
        FlushColor(dev, r, g, b, a);
    }

    static void DrawCenteredText(
        IDirect3DDevice9* dev,
        FLOAT centerX, FLOAT y, FLOAT scale,
        FLOAT r, FLOAT g, FLOAT b, FLOAT a,
        const char* txt)
    {
        if (!txt || !txt[0]) return;
        FLOAT w = MeasureTextWidth(txt, scale);
        DrawText(dev, centerX - w * 0.5f, y, scale, r, g, b, a, txt);
    }

    static void RenderTradeOverlay(
        IDirect3DDevice9* dev,
        UINT screenW,
        UINT screenH,
        const HudState& s)
    {
        static const char* ITEMS[5] = {
            "КУПИТЬ: ПАТРОНЫ АК-74 (+30) - 400 РУБ",
            "КУПИТЬ: КАРТЕЧЬ БМ-16 (+8) - 300 РУБ",
            "КУПИТЬ: АПТЕЧКА АИ-2 (+1) - 500 РУБ",
            "ПРОДАТЬ: АРТ. МЕДУЗА (+1500 РУБ)",
            "ПРОДАТЬ: АРТ. ВЫВЕРТ (+1800 РУБ)"
        };

        const FLOAT cx = screenW * 0.5f;
        const FLOAT cy = screenH * 0.5f;
        const FLOAT mw = 680.0f;
        const FLOAT mh = 390.0f;
        const FLOAT mx = cx - mw * 0.5f;
        const FLOAT my = cy - mh * 0.5f;

        // Dimmed backdrop + PDA frame
        DrawSolidRect(dev, 0.0f, 0.0f, (FLOAT)screenW, (FLOAT)screenH, 0.02f, 0.03f, 0.02f, 0.72f);
        DrawSolidRect(dev, mx - 3.0f, my - 3.0f, mw + 6.0f, mh + 6.0f, 0.46f, 0.58f, 0.38f, 0.90f);
        DrawSolidRect(dev, mx, my, mw, mh, 0.04f, 0.06f, 0.05f, 0.95f);

        // Header bar
        DrawSolidRect(dev, mx, my, mw, 48.0f, 0.08f, 0.12f, 0.09f, 0.96f);
        DrawText(dev, mx + 22.0f, my + 14.0f, 2.0f, 0.96f, 0.84f, 0.38f, 0.98f, "ТОРГОВЛЯ - СИДОРОВИЧ (БУНКЕР)");

        char buf[128];
        sprintf_s(buf, sizeof(buf), "БАЛАНС: %d РУБ", s.rubles);
        FLOAT balW = MeasureTextWidth(buf, 1.8f);
        DrawText(dev, mx + mw - balW - 22.0f, my + 16.0f, 1.8f, 0.98f, 0.88f, 0.32f, 0.98f, buf);

        // Inventory summary row
        sprintf_s(buf, sizeof(buf), "АПТЕЧКИ: %d/%d", s.medkitCount, (s.medkitMax > 0) ? s.medkitMax : 5);
        DrawText(dev, mx + 22.0f, my + 60.0f, 1.5f, 0.62f, 0.92f, 0.64f, 0.94f, buf);
        if (s.hasMedusa && s.hasVyvert)
            DrawText(dev, mx + 220.0f, my + 60.0f, 1.5f, 0.42f, 0.96f, 0.82f, 0.94f, "АРТ: МЕДУЗА, ВЫВЕРТ");
        else if (s.hasMedusa)
            DrawText(dev, mx + 220.0f, my + 60.0f, 1.5f, 0.26f, 0.96f, 0.74f, 0.94f, "АРТ: МЕДУЗА");
        else if (s.hasVyvert)
            DrawText(dev, mx + 220.0f, my + 60.0f, 1.5f, 1.00f, 0.78f, 0.28f, 0.94f, "АРТ: ВЫВЕРТ");
        else
            DrawText(dev, mx + 220.0f, my + 60.0f, 1.5f, 0.56f, 0.62f, 0.58f, 0.80f, "АРТ: НЕТ");

        // 5 Trade items
        for (int i = 0; i < 5; ++i)
        {
            FLOAT ry = my + 92.0f + (FLOAT)i * 42.0f;
            bool sel = (i == s.tradeSelected);
            bool avail = true;
            if (i == 2 && s.medkitCount >= ((s.medkitMax > 0) ? s.medkitMax : 5)) avail = false;
            if (i == 3 && !s.hasMedusa) avail = false;
            if (i == 4 && !s.hasVyvert) avail = false;

            if (sel)
            {
                DrawSolidRect(dev, mx + 18.0f, ry - 4.0f, mw - 36.0f, 34.0f, 0.22f, 0.30f, 0.18f, 0.95f);
                DrawSolidRect(dev, mx + 18.0f, ry - 4.0f, 5.0f, 34.0f, 0.98f, 0.84f, 0.28f, 0.98f);
            }
            else
            {
                DrawSolidRect(dev, mx + 18.0f, ry - 4.0f, mw - 36.0f, 34.0f, 0.06f, 0.09f, 0.07f, 0.82f);
            }

            FLOAT tr = sel ? 0.98f : (avail ? 0.84f : 0.48f);
            FLOAT tg = sel ? 0.92f : (avail ? 0.88f : 0.50f);
            FLOAT tb = sel ? 0.62f : (avail ? 0.80f : 0.48f);
            DrawText(dev, mx + 34.0f, ry + 5.0f, 1.8f, tr, tg, tb, 0.98f, ITEMS[i]);
        }

        // Status line
        DrawSolidRect(dev, mx + 18.0f, my + 308.0f, mw - 36.0f, 34.0f, 0.03f, 0.04f, 0.03f, 0.90f);
        if (s.tradeStatusError)
            DrawCenteredText(dev, cx, my + 318.0f, 1.6f, 0.98f, 0.36f, 0.24f, 0.98f, s.tradeStatus);
        else
            DrawCenteredText(dev, cx, my + 318.0f, 1.6f, 0.66f, 0.96f, 0.58f, 0.98f, s.tradeStatus);

        // Footer controls
        DrawCenteredText(dev, cx, my + 358.0f, 1.5f, 0.72f, 0.80f, 0.70f, 0.92f,
            "[ВВЕРХ/ВНИЗ] ВЫБОР   [A] КУПИТЬ/ПРОДАТЬ   [B/X] ВЫХОД");
    }

    static void RenderCreditsScreen(
        IDirect3DDevice9* dev,
        UINT screenW,
        UINT screenH,
        FLOAT scrollY)
    {
        static const char* CREDITS[] = {
            "S.T.A.L.K.E.R. 360 NATIVE",
            "",
            "МИССИЯ НА КОРДОНЕ ВЫПОЛНЕНА!",
            "",
            "--- ДЕЙСТВУЮЩИЕ ЛИЦА ---",
            "МЕЧЕНЫЙ - ИГРОК",
            "ВОЛК - ГЛАВА ДЕРЕВНИ НОВИЧКОВ",
            "СИДОРОВИЧ - ТОРГОВЕЦ В БУНКЕРЕ",
            "ШУСТРЫЙ - РАЗВЕДЧИК НА АТП",
            "",
            "--- ЛОКАЦИИ КОРДОНА ---",
            "ДЕРЕВНЯ НОВИЧКОВ И КОСТЕР",
            "БУНКЕР СИДОРОВИЧА",
            "АТП И БЛОКПОСТ КПП",
            "",
            "--- ДВИЖОК И ТЕХНОЛОГИИ ---",
            "C++98 + DIRECT3D 9 + HLSL",
            "XEDK 21256.3 / XAUDIO2 / XINPUT",
            "POWERPC XENON 720P 60HZ ZERO-ALLOC",
            "",
            "УДАЧНОЙ ОХОТЫ, СТАЛКЕР!"
        };
        static const int LINE_COUNT = (int)(sizeof(CREDITS) / sizeof(CREDITS[0]));

        const FLOAT cx = screenW * 0.5f;
        DrawSolidRect(dev, 0.0f, 0.0f, (FLOAT)screenW, (FLOAT)screenH, 0.02f, 0.03f, 0.02f, 0.94f);

        for (int i = 0; i < LINE_COUNT; ++i)
        {
            const char* line = CREDITS[i];
            if (!line[0]) continue;
            FLOAT ly = scrollY + (FLOAT)i * 44.0f;
            if (ly < -32.0f || ly > (FLOAT)screenH - 86.0f) continue;

            if (i == 0)
            {
                DrawCenteredText(dev, cx, ly, 3.2f, 0.96f, 0.80f, 0.28f, 0.98f, line);
            }
            else if (i == 2)
            {
                DrawCenteredText(dev, cx, ly, 2.4f, 0.42f, 0.96f, 0.48f, 0.98f, line);
            }
            else if (line[0] == '-')
            {
                DrawCenteredText(dev, cx, ly, 1.9f, 0.88f, 0.72f, 0.34f, 0.95f, line);
            }
            else
            {
                DrawCenteredText(dev, cx, ly, 1.8f, 0.88f, 0.92f, 0.86f, 0.94f, line);
            }
        }

        // Fixed bottom restart bar
        DrawSolidRect(dev, 0.0f, (FLOAT)screenH - 68.0f, (FLOAT)screenW, 68.0f, 0.03f, 0.05f, 0.04f, 0.92f);
        DrawCenteredText(dev, cx, (FLOAT)screenH - 52.0f, 1.8f, 0.94f, 0.88f, 0.54f, 0.98f, "[A] / [START] - ИГРАТЬ ЗАНОВО");
        DrawCenteredText(dev, cx, (FLOAT)screenH - 26.0f, 1.4f, 0.62f, 0.70f, 0.64f, 0.88f, "[BACK] + [START] - ВЫХОД В AURORA");
    }

    // Zero-alloc word wrap: copies up to maxChars UTF-8 chars of txt into out,
    // breaking after the last space. Returns the number of source bytes consumed (0 at end).
    static int WrapNextRow(const char* txt, int maxChars, char* out, int outCap)
    {
        if (!txt || !txt[0])
        {
            out[0] = '\0';
            return 0;
        }

        const char* p     = txt;
        int         chars = 0;
        int         cut   = 0;   // bytes up to (and including) the last space
        int         pos   = 0;

        while (*p != '\0' && chars < maxChars && pos + 4 < outCap)
        {
            const char* start = p;
            unsigned int cp = DecodeUtf8Next(p);
            pos  += (int)(p - start);
            chars++;
            if (cp == ' ') cut = pos;
        }

        int consumed;
        if (*p == '\0' || chars < maxChars)
        {
            consumed = pos;   // whole remainder fits
        }
        else if (cut > 0)
        {
            consumed = cut;   // break after the last space
        }
        else
        {
            consumed = pos;   // single long word: hard break
        }

        for (int i = 0; i < consumed; ++i) out[i] = txt[i];
        out[consumed] = '\0';
        return consumed;
    }

    static void DrawWrappedText(
        IDirect3DDevice9* dev,
        FLOAT x, FLOAT y, FLOAT rowStep, FLOAT scale,
        FLOAT r, FLOAT g, FLOAT b, FLOAT a,
        int maxChars, int maxRows,
        const char* txt)
    {
        char row[256];
        const char* rest = txt;
        for (int rowIdx = 0; rowIdx < maxRows; ++rowIdx)
        {
            int used = WrapNextRow(rest, maxChars, row, sizeof(row));
            if (used <= 0) break;
            DrawText(dev, x, y + rowStep * (FLOAT)rowIdx, scale, r, g, b, a, row);
            rest += used;
        }
    }

    static void RenderNpcDialog(
        IDirect3DDevice9* dev,
        UINT screenW,
        UINT screenH,
        const HudState& s)
    {
        // Compact window between the two bottom HUD panels; grows with the reply list
        const int   replies   = (s.npcReplyCount > 0) ? ((s.npcReplyCount > 4) ? 4 : s.npcReplyCount) : 0;

        // Long story phrases (up to 512 bytes) wrap onto several rows: size the window to fit
        char        rowBuf[256];
        const char* rest      = s.npcDialogLine;
        int         textRows  = 0;
        while (textRows < 6)
        {
            int used = WrapNextRow(rest, 70, rowBuf, sizeof(rowBuf));
            if (used <= 0) break;
            textRows++;
            rest += used;
        }
        if (textRows < 1) textRows = 1;
        const FLOAT textH     = 42.0f + (FLOAT)textRows * 21.0f;
        const FLOAT dw        = 640.0f;
        const FLOAT dh        = textH + (FLOAT)replies * 22.0f + 26.0f;
        const FLOAT dx        = (FLOAT)screenW * 0.5f - dw * 0.5f;
        // keep the window clear of the bottom letterbox bar during the intro
        const FLOAT dy        = (FLOAT)screenH - ((s.cutscene ? 86.0f : 22.0f)) - dh;

        DrawSolidRect(dev, dx - 2.0f, dy - 2.0f, dw + 4.0f, dh + 4.0f, 0.46f, 0.58f, 0.38f, 0.80f);
        DrawSolidRect(dev, dx, dy, dw, dh, 0.03f, 0.05f, 0.04f, 0.86f);
        DrawSolidRect(dev, dx, dy, dw, 2.0f, 0.96f, 0.84f, 0.38f, 0.92f);

        DrawText(dev, dx + 14.0f, dy + 9.0f, 1.7f, 0.96f, 0.84f, 0.38f, 0.98f, s.npcDialogName);

        DrawWrappedText(dev, dx + 14.0f, dy + 32.0f, 21.0f, 1.4f, 0.90f, 0.92f, 0.86f, 0.96f, 70, textRows, s.npcDialogLine);

        // Player replies: highlighted row gets a bar + marker
        FLOAT ry = dy + textH;
        for (int i = 0; i < replies; ++i)
        {
            bool sel = (i == s.npcReplySel);
            if (sel)
            {
                DrawSolidRect(dev, dx + 8.0f, ry - 3.0f, dw - 16.0f, 20.0f, 0.20f, 0.28f, 0.17f, 0.94f);
                DrawSolidRect(dev, dx + 14.0f, ry + 3.0f, 7.0f, 7.0f, 0.98f, 0.84f, 0.28f, 0.98f);
            }
            DrawText(dev, dx + 30.0f, ry, 1.4f,
                sel ? 0.98f : 0.74f, sel ? 0.90f : 0.80f, sel ? 0.54f : 0.76f, sel ? 0.98f : 0.90f,
                s.npcReplyText[i]);
            ry += 22.0f;
        }

        // Hint: caller-provided text wins (intro monologue), otherwise the menu defaults
        char hint[96];
        if (s.npcDialogHint[0] != '\0')
        {
            strcpy_s(hint, sizeof(hint), s.npcDialogHint);
        }
        else if (replies > 0)
        {
            sprintf_s(hint, sizeof(hint), "[^/V] ВЫБОР   [A] ОТВЕТИТЬ   [B] ВЫХОД");
        }
        else if (s.npcDialogIndex < s.npcDialogCount)
        {
            sprintf_s(hint, sizeof(hint), "[X]/[A] ДАЛЕЕ (%d/%d)   [B] ЗАКРЫТЬ", s.npcDialogIndex, s.npcDialogCount);
        }
        else
        {
            sprintf_s(hint, sizeof(hint), "[X]/[A] КОНЕЦ (%d/%d)   [B] ЗАКРЫТЬ", s.npcDialogIndex, s.npcDialogCount);
        }
        FLOAT hintW = MeasureTextWidth(hint, 1.3f);
        DrawText(dev, dx + dw - hintW - 14.0f, dy + dh - 19.0f, 1.3f, 0.68f, 0.78f, 0.66f, 0.92f, hint);
    }

    void Render(
        IDirect3DDevice9* dev,
        IDirect3DVertexDeclaration9* decl,
        IDirect3DVertexShader9* vs,
        IDirect3DPixelShader9* ps,
        UINT screenW,
        UINT screenH,
        const HudState& s)
    {
        g_ScreenW = screenW;
        g_ScreenH = screenH;
        g_BatchCount = 0;

        dev->SetRenderState(D3DRS_ZENABLE, FALSE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);

        dev->SetVertexDeclaration(decl);
        dev->SetVertexShader(vs);
        dev->SetPixelShader(ps);

        if (s.showCredits)
        {
            RenderCreditsScreen(dev, screenW, screenH, s.creditsScrollY);
            dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
            dev->SetRenderState(D3DRS_ZENABLE, TRUE);
            dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
            return;
        }

        const FLOAT cx = screenW * 0.5f;
        const FLOAT cy = screenH * 0.5f;

        // 1. Center S.T.A.L.K.E.R. Crosshair (hidden in ADS, Pause, Trade, or Death)
        if (!s.isDead && !s.isPaused && !s.tradeMenuOpen && !s.cutscene && s.adsBlend < 0.45f)
        {
            FLOAT gap = 7.0f + s.sprintBlend * 9.0f + fabsf(s.kickBackZ) * 140.0f + s.spreadHeat * 22.0f;
            FLOAT cr = s.lockActive ? 0.98f : 0.85f;
            FLOAT cg = s.lockActive ? 0.24f : 0.96f;
            FLOAT cb = s.lockActive ? 0.20f : 0.78f;
            PushRect(dev, cx - gap - 10.0f, cy - 1.0f, 10.0f, 2.0f, cr, cg, cb, 0.90f);
            PushRect(dev, cx + gap,         cy - 1.0f, 10.0f, 2.0f, cr, cg, cb, 0.90f);
            PushRect(dev, cx - 1.0f, cy - gap - 10.0f, 2.0f, 10.0f, cr, cg, cb, 0.90f);
            PushRect(dev, cx - 1.0f, cy + gap,         2.0f, 10.0f, cr, cg, cb, 0.90f);
            FlushColor(dev, cr, cg, cb, 0.90f);
        }

        // 1b. GTA 5 Target Lock-On Reticle Brackets (shown whenever LT lock is active)
        if (!s.isDead && !s.isPaused && !s.tradeMenuOpen && s.lockActive)
        {
            const FLOAT d = 16.0f;
            const FLOAT l = 8.0f;
            const FLOAT t = 2.5f;
            PushRect(dev, cx - d,     cy - d,     l, t, 0.98f, 0.24f, 0.18f, 0.95f);
            PushRect(dev, cx - d,     cy - d,     t, l, 0.98f, 0.24f, 0.18f, 0.95f);
            PushRect(dev, cx + d - l, cy - d,     l, t, 0.98f, 0.24f, 0.18f, 0.95f);
            PushRect(dev, cx + d - t, cy - d,     t, l, 0.98f, 0.24f, 0.18f, 0.95f);
            PushRect(dev, cx - d,     cy + d - t, l, t, 0.98f, 0.24f, 0.18f, 0.95f);
            PushRect(dev, cx - d,     cy + d - l, t, l, 0.98f, 0.24f, 0.18f, 0.95f);
            PushRect(dev, cx + d - l, cy + d - t, l, t, 0.98f, 0.24f, 0.18f, 0.95f);
            PushRect(dev, cx + d - t, cy + d - l, t, l, 0.98f, 0.24f, 0.18f, 0.95f);
            FlushColor(dev, 0.98f, 0.24f, 0.18f, 0.95f);
        }

        // 2. Hitmarker X (red-orange for 2.5x Headshot, bright gold-white for Body)
        if (!s.isDead && s.hitMarkerTimer > 0.0f)
        {
            FLOAT hr = s.hitMarkerHeadshot ? 1.00f : 1.00f;
            FLOAT hg = s.hitMarkerHeadshot ? 0.25f : 0.90f;
            FLOAT hb = s.hitMarkerHeadshot ? 0.16f : 0.45f;
            int maxD = s.hitMarkerHeadshot ? 13 : 10;
            for (int d = 4; d <= maxD; d += 3)
            {
                PushRect(dev, cx - d - 2.0f, cy - d - 2.0f, 4.0f, 4.0f, hr, hg, hb, 0.95f);
                PushRect(dev, cx + d - 2.0f, cy - d - 2.0f, 4.0f, 4.0f, hr, hg, hb, 0.95f);
                PushRect(dev, cx - d - 2.0f, cy + d - 2.0f, 4.0f, 4.0f, hr, hg, hb, 0.95f);
                PushRect(dev, cx + d - 2.0f, cy + d - 2.0f, 4.0f, 4.0f, hr, hg, hb, 0.95f);
            }
            FlushColor(dev, hr, hg, hb, 0.95f);
        }

        // 3. Red damage flash border on edges of screen
        if (s.damageFlashAlpha > 0.01f && !s.isDead)
        {
            FLOAT a = ClampF(s.damageFlashAlpha * 0.60f, 0.0f, 0.65f);
            PushRect(dev, 0.0f, 0.0f, (FLOAT)screenW, 18.0f, 0.90f, 0.08f, 0.06f, a);
            PushRect(dev, 0.0f, (FLOAT)screenH - 18.0f, (FLOAT)screenW, 18.0f, 0.90f, 0.08f, 0.06f, a);
            PushRect(dev, 0.0f, 18.0f, 18.0f, (FLOAT)screenH - 36.0f, 0.90f, 0.08f, 0.06f, a);
            PushRect(dev, (FLOAT)screenW - 18.0f, 18.0f, 18.0f, (FLOAT)screenH - 36.0f, 0.90f, 0.08f, 0.06f, a);
            FlushColor(dev, 0.90f, 0.08f, 0.06f, a);
        }

        // 3b. Green healing flash border on edges of screen (Medkit D-Pad Up)
        if (s.healFlashAlpha > 0.01f && !s.isDead)
        {
            FLOAT ha = ClampF(s.healFlashAlpha * 0.42f, 0.0f, 0.48f);
            PushRect(dev, 0.0f, 0.0f, (FLOAT)screenW, 14.0f, 0.16f, 0.90f, 0.34f, ha);
            PushRect(dev, 0.0f, (FLOAT)screenH - 14.0f, (FLOAT)screenW, 14.0f, 0.16f, 0.90f, 0.34f, ha);
            PushRect(dev, 0.0f, 14.0f, 14.0f, (FLOAT)screenH - 28.0f, 0.16f, 0.90f, 0.34f, ha);
            PushRect(dev, (FLOAT)screenW - 14.0f, 14.0f, 14.0f, (FLOAT)screenH - 28.0f, 0.16f, 0.90f, 0.34f, ha);
            FlushColor(dev, 0.16f, 0.90f, 0.34f, ha);
        }

        // 4. Bottom-Left Vitals, Medkits & Artifacts Panel
        const FLOAT px = 36.0f;
        const FLOAT py = (FLOAT)screenH - 128.0f;
        DrawSolidRect(dev, px, py, 272.0f, 98.0f, 0.04f, 0.06f, 0.04f, 0.76f);

        char txtBuf[128];
        int hpInt = (int)(s.health + 0.5f);
        if (hpInt < 0) hpInt = 0;
        sprintf_s(txtBuf, sizeof(txtBuf), "ЗДОРОВЬЕ %d", hpInt);
        DrawText(dev, px + 12.0f, py + 7.0f, 1.7f, 0.92f, 0.88f, 0.84f, 0.95f, txtBuf);

        sprintf_s(txtBuf, sizeof(txtBuf), "%d РУБ", s.rubles);
        FLOAT rubW = MeasureTextWidth(txtBuf, 1.5f);
        DrawText(dev, px + 260.0f - rubW, py + 8.0f, 1.5f, 0.98f, 0.84f, 0.28f, 0.96f, txtBuf);

        DrawSolidRect(dev, px + 12.0f, py + 24.0f, 248.0f, 11.0f, 0.16f, 0.16f, 0.16f, 0.85f);
        FLOAT hpFrac = ClampF(s.health / (s.maxHealth > 1.0f ? s.maxHealth : 100.0f), 0.0f, 1.0f);
        DrawSolidRect(dev, px + 12.0f, py + 24.0f, 248.0f * hpFrac, 11.0f, 0.86f, 0.18f, 0.14f, 0.95f);

        DrawSolidRect(dev, px + 12.0f, py + 39.0f, 248.0f, 9.0f, 0.16f, 0.16f, 0.16f, 0.85f);
        FLOAT stamFrac = ClampF(s.stamina / (s.maxStamina > 1.0f ? s.maxStamina : 100.0f), 0.0f, 1.0f);
        DrawSolidRect(dev, px + 12.0f, py + 39.0f, 248.0f * stamFrac, 9.0f, 0.22f, 0.58f, 0.92f, 0.95f);

        sprintf_s(txtBuf, sizeof(txtBuf), "АПТЕЧКИ: %d [^]", s.medkitCount);
        DrawText(dev, px + 12.0f, py + 54.0f, 1.5f,
            (s.medkitCount > 0) ? 0.54f : 0.72f,
            (s.medkitCount > 0) ? 0.96f : 0.42f,
            (s.medkitCount > 0) ? 0.56f : 0.36f,
            0.96f, txtBuf);

        if (s.hasMedusa && s.hasVyvert)
        {
            DrawText(dev, px + 12.0f, py + 74.0f, 1.4f, 0.42f, 0.96f, 0.82f, 0.96f, "АРТ: МЕДУЗА, ВЫВЕРТ");
        }
        else if (s.hasMedusa)
        {
            DrawText(dev, px + 12.0f, py + 74.0f, 1.4f, 0.26f, 0.96f, 0.74f, 0.96f, "АРТ: МЕДУЗА");
        }
        else if (s.hasVyvert)
        {
            DrawText(dev, px + 12.0f, py + 74.0f, 1.4f, 1.00f, 0.78f, 0.28f, 0.96f, "АРТ: ВЫВЕРТ");
        }
        else
        {
            DrawText(dev, px + 12.0f, py + 74.0f, 1.4f, 0.56f, 0.62f, 0.58f, 0.76f, "АРТ: НЕТ");
        }

        // 5. Bottom-Right Weapon, Ammo & Controls Panel
        const FLOAT rx = (FLOAT)screenW - 332.0f;
        const FLOAT ry = (FLOAT)screenH - 128.0f;
        DrawSolidRect(dev, rx, ry, 296.0f, 98.0f, 0.04f, 0.06f, 0.04f, 0.76f);

        const char* wepName = (s.weaponId == 1) ? "ОБРЕЗ БМ-16" : "АК-74";
        if (s.isReloading)
        {
            sprintf_s(txtBuf, sizeof(txtBuf), "ПЕРЕЗАРЯДКА (%d)", s.ammoReserve);
            DrawText(dev, rx + 12.0f, ry + 7.0f, 1.8f, 0.95f, 0.68f, 0.18f, 0.95f, txtBuf);
        }
        else if (s.ammoInMag == 0 && s.ammoReserve == 0)
        {
            sprintf_s(txtBuf, sizeof(txtBuf), "%s  0/0 ПУСТО", wepName);
            DrawText(dev, rx + 12.0f, ry + 7.0f, 1.7f, 0.92f, 0.22f, 0.18f, 0.95f, txtBuf);
        }
        else
        {
            sprintf_s(txtBuf, sizeof(txtBuf), "%s  %d/%d", wepName, s.ammoInMag, s.ammoReserve);
            DrawText(dev, rx + 12.0f, ry + 7.0f, 1.8f, 0.92f, 0.88f, 0.74f, 0.95f, txtBuf);
        }

        FLOAT ammoFrac = ClampF((FLOAT)s.ammoInMag / (FLOAT)(s.magSize > 0 ? s.magSize : 30), 0.0f, 1.0f);
        DrawSolidRect(dev, rx + 12.0f, ry + 27.0f, 272.0f, 11.0f, 0.16f, 0.16f, 0.16f, 0.85f);
        if (s.isReloading)
        {
            DrawSolidRect(dev, rx + 12.0f, ry + 27.0f, 272.0f, 11.0f, 0.90f, 0.52f, 0.12f, 0.85f);
        }
        else
        {
            DrawSolidRect(dev, rx + 12.0f, ry + 27.0f, 272.0f * ammoFrac, 11.0f, 0.88f, 0.74f, 0.24f, 0.95f);
        }

        if (s.flashlightOn)
        {
            DrawSolidRect(dev, rx + 12.0f, ry + 45.0f, 120.0f, 16.0f, 0.88f, 0.80f, 0.40f, 0.95f);
            DrawText(dev, rx + 18.0f, ry + 48.0f, 1.4f, 0.08f, 0.08f, 0.06f, 0.95f, "ФОНАРЬ ВКЛ");
        }
        else
        {
            DrawSolidRect(dev, rx + 12.0f, ry + 45.0f, 120.0f, 16.0f, 0.20f, 0.22f, 0.20f, 0.80f);
            DrawText(dev, rx + 16.0f, ry + 48.0f, 1.4f, 0.65f, 0.68f, 0.65f, 0.85f, "ФОНАРЬ ВЫКЛ");
        }
        DrawText(dev, rx + 144.0f, ry + 48.0f, 1.4f, 0.78f, 0.86f, 0.74f, 0.92f, "[<] АК  [>] БМ");
        DrawText(dev, rx + 12.0f,  ry + 71.0f, 1.3f, 0.64f, 0.70f, 0.66f, 0.86f, "[RB] БОЛТ [Y] ЗАРЯД [V] ПОГОДА");

        // 6. Top-Left Circular PDA Mini-Radar + Optional Debug Telemetry below (Back)
        if (!s.isDead)
        {
            RenderCircularRadar(dev, s);
        }

        // 6-overlay. Zero-alloc developer telemetry overlay (Back button)
        {
            const DebugOverlay360::TelemetrySnapshot& ov = DebugOverlay360::GetSnapshot();
            if (ov.enabled)
            {
                const FLOAT ox = (FLOAT)screenW - 358.0f;
                const FLOAT oy = 18.0f;
                DrawSolidRect(dev, ox, oy, 340.0f, 112.0f, 0.02f, 0.03f, 0.04f, 0.80f);
                sprintf_s(txtBuf, sizeof(txtBuf), "GAME: %s", ov.gameName ? ov.gameName : "None");
                DrawText(dev, ox + 10.0f, oy + 8.0f,  1.4f, 0.96f, 0.82f, 0.36f, 0.95f, txtBuf);
                sprintf_s(txtBuf, sizeof(txtBuf), "FPS %.1f  (%.1f ms)", ov.fps, ov.frameMs);
                DrawText(dev, ox + 10.0f, oy + 28.0f, 1.4f, 0.72f, 0.94f, 0.70f, 0.95f, txtBuf);
                sprintf_s(txtBuf, sizeof(txtBuf), "RAM FREE %lu / %lu MB", (unsigned long)ov.freeRamMB, (unsigned long)ov.totalRamMB);
                DrawText(dev, ox + 10.0f, oy + 48.0f, 1.4f, 0.68f, 0.88f, 0.94f, 0.95f, txtBuf);
                sprintf_s(txtBuf, sizeof(txtBuf), "CAM %.1f %.1f %.1f | %.2f/%.2f",
                    ov.camPos.x, ov.camPos.y, ov.camPos.z, ov.camYaw, ov.camPitch);
                DrawText(dev, ox + 10.0f, oy + 68.0f, 1.3f, 0.84f, 0.84f, 0.80f, 0.95f, txtBuf);
                sprintf_s(txtBuf, sizeof(txtBuf), "DC %lu  TRIS %lu",
                    (unsigned long)ov.drawCalls, (unsigned long)ov.tris);
                DrawText(dev, ox + 10.0f, oy + 88.0f, 1.4f, 0.92f, 0.78f, 0.62f, 0.95f, txtBuf);
            }
        }

        // 6-quest. Compact objective tracker (QuestFlow360)
        if (!s.isDead && !s.isPaused && !Cutscene360::IsActive())
        {
            const char* obj = QuestFlow360::GetObjectiveText();
            if (obj && obj[0])
            {
                DrawSolidRect(dev, 36.0f, 162.0f, 340.0f, 30.0f, 0.02f, 0.04f, 0.03f, 0.72f);
                DrawText(dev, 46.0f, 169.0f, 1.4f, 0.96f, 0.82f, 0.36f, 0.95f, obj);
            }
        }
        if (Combat360::GetHitmarkerTimer() > 0.0f && !s.isDead && !Combat360::IsPlayerDead() && !s.isPaused)
        {
            const bool isKill = Combat360::WasLastHitKill();
            const FLOAT mr = isKill ? 1.0f : 0.96f;
            const FLOAT mg = isKill ? 0.22f : 0.96f;
            const FLOAT mb = isKill ? 0.22f : 0.96f;
            DrawSolidRect(dev, cx - 12.0f, cy - 1.5f, 8.0f, 3.0f, mr, mg, mb, 0.95f);
            DrawSolidRect(dev, cx +  4.0f, cy - 1.5f, 8.0f, 3.0f, mr, mg, mb, 0.95f);
            DrawSolidRect(dev, cx -  1.5f, cy - 12.0f, 3.0f, 8.0f, mr, mg, mb, 0.95f);
            DrawSolidRect(dev, cx -  1.5f, cy +  4.0f, 3.0f, 8.0f, mr, mg, mb, 0.95f);
        }

        // Compact Combat360 HP bar + ammo readout next to bottom-right panel
        if (!s.isDead && !Combat360::IsPlayerDead() && !s.isPaused && !Cutscene360::IsActive())
        {
            const int   hp    = Combat360::GetPlayerHp();
            const int   maxHp = Combat360::GetPlayerMaxHp();
            const FLOAT frac  = ClampF((FLOAT)hp / (FLOAT)(maxHp > 0 ? maxHp : 100), 0.0f, 1.0f);
            const FLOAT bx = rx;
            const FLOAT by = ry - 36.0f;
            DrawSolidRect(dev, bx, by, 296.0f, 30.0f, 0.03f, 0.04f, 0.03f, 0.80f);
            DrawSolidRect(dev, bx + 10.0f, by + 18.0f, 146.0f, 6.0f, 0.18f, 0.08f, 0.08f, 0.90f);
            DrawSolidRect(dev, bx + 10.0f, by + 18.0f, 146.0f * frac, 6.0f, 0.88f, 0.22f, 0.18f, 0.95f);
            sprintf_s(txtBuf, sizeof(txtBuf), "HP %d/%d", hp, maxHp);
            DrawText(dev, bx + 10.0f, by + 4.0f, 1.3f, 0.96f, 0.82f, 0.80f, 0.95f, txtBuf);
            if (Combat360::IsReloading())
            {
                DrawText(dev, bx + 168.0f, by + 8.0f, 1.3f, 0.96f, 0.72f, 0.24f, 0.95f, "ПЕРЕЗАРЯДКА");
            }
            else
            {
                sprintf_s(txtBuf, sizeof(txtBuf), "ПТ %d/%d", Combat360::GetAmmoInMag(), Combat360::GetAmmoReserve());
                DrawText(dev, bx + 168.0f, by + 8.0f, 1.4f, 0.94f, 0.86f, 0.56f, 0.95f, txtBuf);
            }
        }

        // Red damage flash vignette on enemy hit
        {
            const FLOAT dmgT = Combat360::GetDamageFlashTimer();
            if (dmgT > 0.005f)
            {
                const FLOAT a = ClampF(dmgT / 0.35f, 0.0f, 1.0f) * 0.42f;
                DrawSolidRect(dev, 0.0f, 0.0f, (FLOAT)screenW, (FLOAT)screenH, 0.85f, 0.06f, 0.06f, a);
            }
        }

        // Death overlay & fast restart prompt (Combat360)
        if (Combat360::IsPlayerDead() && !s.isPaused)
        {
            DrawSolidRect(dev, 0.0f, 0.0f, (FLOAT)screenW, (FLOAT)screenH, 0.04f, 0.00f, 0.00f, 0.78f);
            DrawCenteredText(dev, cx, cy - 30.0f, 4.0f, 0.92f, 0.16f, 0.14f, 1.0f, "ВЫ ПОГИБЛИ");
            DrawCenteredText(dev, cx, cy + 28.0f, 2.0f, 0.92f, 0.90f, 0.84f, 0.95f, "Нажмите [A] для рестарта");
        }

        // 6a. Real-time intro cutscene fade-in, lightning flash & subtitles (Cutscene360)
        if (Cutscene360::IsActive())
        {
            XMFLOAT3 cPos, cTgt;
            FLOAT fadeAlpha = 1.0f;
            Cutscene360::EvaluateCamera(cPos, cTgt, fadeAlpha);
            if (fadeAlpha < 0.99f)
            {
                DrawSolidRect(dev, 0.0f, 0.0f, (FLOAT)screenW, (FLOAT)screenH,
                    0.02f, 0.03f, 0.055f, 1.0f - fadeAlpha);
            }
            const FLOAT flashAlpha = Cutscene360::GetFlashAlpha();
            if (flashAlpha > 0.01f)
            {
                DrawSolidRect(dev, 0.0f, 0.0f, (FLOAT)screenW, (FLOAT)screenH,
                    0.78f, 0.88f, 1.00f, flashAlpha);
            }
            const char* sub = Cutscene360::GetCurrentSubtitle();
            if (sub && sub[0])
            {
                DrawSolidRect(dev, 140.0f, 596.0f, 1000.0f, 68.0f, 0.02f, 0.02f, 0.02f, 0.72f);
                DrawText(dev, 166.0f, 616.0f, 1.8f, 0.95f, 0.86f, 0.62f, 0.98f, sub);
            }
        }

        // 6a2. Branching dialogue panel (Dialogue360)
        if (Dialogue360::IsOpen())
        {
            const Dialogue360::Node* dn = Dialogue360::GetCurrentNode();
            if (dn)
            {
                const FLOAT px = 120.0f;
                const FLOAT py = 456.0f;
                DrawSolidRect(dev, px, py, 1040.0f, 224.0f, 0.03f, 0.03f, 0.03f, 0.86f);
                DrawText(dev, px + 22.0f, py + 14.0f, 2.0f, 0.96f, 0.74f, 0.30f, 1.0f, dn->speaker);
                DrawText(dev, px + 22.0f, py + 46.0f, 1.6f, 0.90f, 0.90f, 0.88f, 0.98f, dn->text);
                const int sel = Dialogue360::GetSelectedChoice();
                for (int ci = 0; ci < dn->choiceCount; ++ci)
                {
                    const bool active = (ci == sel);
                    DrawText(dev, px + 34.0f, py + 108.0f + ci * 26.0f, 1.6f,
                        active ? 1.00f : 0.70f,
                        active ? 0.78f : 0.72f,
                        active ? 0.30f : 0.68f,
                        1.0f,
                        dn->choices[ci].text);
                }
            }
        }

        // 6b. Optional compact Perf HUD (controlled by show_perf_hud=0/1 in game_config.txt)
        {
            static bool  s_PerfCfgLoaded = false;
            static bool  s_ShowPerfHud   = false;
            static char  s_AtmoName[16]  = "overcast";
            static FLOAT s_MaxFrameMs    = 0.0f;
            if (!s_PerfCfgLoaded)
            {
                s_PerfCfgLoaded = true;
                HANDLE hCfg = CreateFileA(
                    "game:\\Data\\game_config.txt",
                    GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
                if (hCfg != INVALID_HANDLE_VALUE)
                {
                    char cfgBuf[2048];
                    DWORD got = 0;
                    if (ReadFile(hCfg, cfgBuf, sizeof(cfgBuf) - 1, &got, NULL) && got > 0)
                    {
                        cfgBuf[got] = '\0';
                        const char* p = strstr(cfgBuf, "show_perf_hud");
                        if (p)
                        {
                            const char* eq = strchr(p, '=');
                            if (eq)
                            {
                                ++eq;
                                while (*eq == ' ' || *eq == '\t') ++eq;
                                s_ShowPerfHud = (*eq == '1');
                            }
                        }
                        p = strstr(cfgBuf, "time_of_day");
                        if (p)
                        {
                            const char* eq = strchr(p, '=');
                            if (eq)
                            {
                                ++eq;
                                while (*eq == ' ' || *eq == '\t') ++eq;
                                int n = 0;
                                while (*eq && *eq != '\r' && *eq != '\n' && *eq != ' ' && *eq != '\t' && n < 15)
                                {
                                    s_AtmoName[n++] = *eq++;
                                }
                                s_AtmoName[n] = '\0';
                            }
                        }
                    }
                    CloseHandle(hCfg);
                }
            }
            if (s_ShowPerfHud)
            {
                if (s.frameMs > s_MaxFrameMs) s_MaxFrameMs = s.frameMs;
                DWORD dc = 0, tris = 0;
                FLOAT pms = 0.0f;
                Renderer360::TakeFrameStats(dc, tris, pms);
                const FLOAT px = 918.0f;
                const FLOAT py = 20.0f;
                DrawSolidRect(dev, px, py, 342.0f, 92.0f, 0.02f, 0.04f, 0.03f, 0.78f);
                char pbuf[96];
                sprintf_s(pbuf, sizeof(pbuf), "FPS %.1f | AVG %.1fms MAX %.1fms", s.fps, s.frameMs, s_MaxFrameMs);
                DrawText(dev, px + 10.0f, py + 8.0f,  1.4f, 0.74f, 0.94f, 0.70f, 0.95f, pbuf);
                sprintf_s(pbuf, sizeof(pbuf), "DC %lu | TRIS %lu | CH %d/%d",
                    (unsigned long)dc, (unsigned long)tris,
                    CordonReal360::GetLastVisibleChunks(), CordonReal360::GetChunkCount());
                DrawText(dev, px + 10.0f, py + 28.0f, 1.4f, 0.68f, 0.88f, 0.92f, 0.95f, pbuf);
                sprintf_s(pbuf, sizeof(pbuf), "SAVE: %s", SaveSystem360::GetSaveDevice());
                DrawText(dev, px + 10.0f, py + 48.0f, 1.4f, 0.92f, 0.82f, 0.56f, 0.95f, pbuf);
                sprintf_s(pbuf, sizeof(pbuf), "ATMO: %s", s_AtmoName);
                DrawText(dev, px + 10.0f, py + 68.0f, 1.4f, 0.82f, 0.84f, 0.78f, 0.95f, pbuf);
            }
        }

        if (s.showDebug)
        {
            const FLOAT dy = 148.0f;
            DrawSolidRect(dev, 36.0f, dy, 308.0f, 154.0f, 0.03f, 0.05f, 0.04f, 0.78f);

            sprintf_s(txtBuf, sizeof(txtBuf), "FPS %.1f  (%.1f MS)", s.fps, s.frameMs);
            DrawText(dev, 48.0f, dy + 10.0f, 1.8f, 0.74f, 0.94f, 0.70f, 0.95f, txtBuf);

            sprintf_s(txtBuf, sizeof(txtBuf), "UPD %.2f MS  RND %.2f MS", s.updateMs, s.renderMs);
            DrawText(dev, 48.0f, dy + 29.0f, 1.6f, 0.62f, 0.88f, 0.92f, 0.95f, txtBuf);

            sprintf_s(txtBuf, sizeof(txtBuf), "ENEMIES %d/%d", s.aliveEnemies, s.totalEnemies);
            DrawText(dev, 48.0f, dy + 48.0f, 1.8f, 0.94f, 0.72f, 0.62f, 0.95f, txtBuf);

            for (int ei = 0; ei < s.totalEnemies && ei < 12; ++ei)
            {
                bool alive = s.enemyAlivePips[ei];
                DrawSolidRect(dev, 212.0f + ei * 10.5f, dy + 50.0f, 8.0f, 10.0f,
                    alive ? 0.92f : 0.30f,
                    alive ? 0.22f : 0.32f,
                    alive ? 0.18f : 0.30f,
                    0.95f);
            }

            sprintf_s(txtBuf, sizeof(txtBuf), "POS %.1f / %.1f", s.playerPos.x, s.playerPos.z);
            DrawText(dev, 48.0f, dy + 69.0f, 1.8f, 0.72f, 0.80f, 0.78f, 0.90f, txtBuf);

            if (s.dataFromFile)
            {
                sprintf_s(txtBuf, sizeof(txtBuf), "DATA: FILE (%dM/%dT)", s.loadedMeshes, s.loadedCustomTex);
                DrawText(dev, 48.0f, dy + 89.0f, 1.6f, 0.56f, 0.92f, 0.58f, 0.95f, txtBuf);
            }
            else
                DrawText(dev, 48.0f, dy + 89.0f, 1.6f, 0.95f, 0.68f, 0.28f, 0.95f, "DATA: FALLBACK");

            sprintf_s(txtBuf, sizeof(txtBuf), "RAM %luM FREE  (%s)",
                (unsigned long)s.ramAvailMB,
                s.ramWithinBudget ? "OK" : "HIGH");
            DrawText(dev, 48.0f, dy + 108.0f, 1.5f,
                s.ramWithinBudget ? 0.70f : 0.95f,
                s.ramWithinBudget ? 0.86f : 0.35f,
                0.72f, 0.92f, txtBuf);

            DrawText(dev, 48.0f, dy + 128.0f, 1.4f, 0.56f, 0.64f, 0.58f, 0.80f, "BACK: TOGGLE STATS");
        }

        // 6a. Anomaly Proximity Detector Warning
        if (s.anomalyDanger > 0.05f && !s.isDead && !s.isPaused && !s.tradeMenuOpen)
        {
            const char* aname = (s.anomalyType == 1) ? "! АНОМАЛИЯ: ТРАМПЛИН !" :
                                ((s.anomalyType == 2) ? "! АНОМАЛИЯ: ВОРОНКА !" : "! АНОМАЛИЯ: ЭЛЕКТРА !");
            FLOAT rCol = (s.anomalyType == 1) ? 0.96f : ((s.anomalyType == 2) ? 0.86f : 0.34f);
            FLOAT gCol = (s.anomalyType == 1) ? 0.78f : ((s.anomalyType == 2) ? 0.92f : 0.90f);
            FLOAT bCol = (s.anomalyType == 1) ? 0.28f : ((s.anomalyType == 2) ? 0.88f : 1.00f);
            DrawSolidRect(dev, cx - 150.0f, cy + 44.0f, 300.0f, 32.0f, 0.06f, 0.04f, 0.03f, 0.82f);
            DrawCenteredText(dev, cx, cy + 50.0f, 1.5f, rCol, gCol, bCol, 0.98f, aname);
            DrawSolidRect(dev, cx - 134.0f, cy + 67.0f, 268.0f * ClampF(s.anomalyDanger, 0.0f, 1.0f), 4.0f, rCol, gCol, bCol, 0.95f);
        }

        // 6a-2. Top-Center Time-of-Day / Weather Switch Banner
        if (s.weatherBannerTimer > 0.0f && !s.isDead && !s.isPaused && !s.tradeMenuOpen)
        {
            const char* wname = (s.weatherMode == 1) ? "ВРЕМЯ: СУМЕРКИ" :
                                ((s.weatherMode == 2) ? "ВРЕМЯ: НОЧЬ В ЗОНЕ" : "ВРЕМЯ: ПАСМУРНЫЙ ДЕНЬ");
            FLOAT wr = (s.weatherMode == 1) ? 0.98f : ((s.weatherMode == 2) ? 0.56f : 0.88f);
            FLOAT wg = (s.weatherMode == 1) ? 0.68f : ((s.weatherMode == 2) ? 0.76f : 0.92f);
            FLOAT wb = (s.weatherMode == 1) ? 0.34f : ((s.weatherMode == 2) ? 0.98f : 0.82f);
            FLOAT bw = 350.0f;
            DrawSolidRect(dev, cx - bw * 0.5f, 28.0f, bw, 32.0f, 0.03f, 0.05f, 0.04f, 0.84f);
            DrawCenteredText(dev, cx, 38.0f, 1.6f, wr, wg, wb, 0.98f, wname);
        }

        // 6b. Top-Right Active Quest Tracker + Target Distance
        if (s.questActive && !s.isDead)
        {
            const FLOAT qx = (FLOAT)screenW - 440.0f;
            const FLOAT qy = 28.0f;
            DrawSolidRect(dev, qx, qy, 404.0f, 58.0f, 0.03f, 0.05f, 0.04f, 0.78f);
            DrawSolidRect(dev, qx + 12.0f, qy + 13.0f, 8.0f, 8.0f, 0.96f, 0.78f, 0.24f, 0.95f);
            DrawText(dev, qx + 28.0f, qy + 11.0f, 1.6f, 0.96f, 0.86f, 0.44f, 0.96f, s.questTitle);
            DrawText(dev, qx + 28.0f, qy + 34.0f, 1.5f, 0.72f, 0.88f, 0.76f, 0.92f, s.questDistText);
        }

        // 6c. Center Interaction Prompt
        if (s.showPrompt && !s.showDialog && !s.npcDialogOpen && !s.cutscene && !s.isDead && !s.isPaused && !s.tradeMenuOpen)
        {
            FLOAT pw = MeasureTextWidth(s.promptText, 1.8f) + 36.0f;
            DrawSolidRect(dev, cx - pw * 0.5f, cy + 90.0f, pw, 32.0f, 0.03f, 0.05f, 0.04f, 0.84f);
            DrawCenteredText(dev, cx, cy + 100.0f, 1.8f, 0.98f, 0.86f, 0.34f, 0.98f, s.promptText);
        }

        // 6d/6e. Legacy dialogue banners disabled — Dialogue360 owns the UI now.

        // 6f. Sector location banner (after a portal transition)
        if (s.locationTimer > 0.0f && s.locationName[0] != '\0' && !s.isDead && !s.isPaused && !s.cutscene)
        {
            FLOAT lw = MeasureTextWidth(s.locationName, 2.6f) + 64.0f;
            DrawSolidRect(dev, cx - lw * 0.5f, 100.0f, lw, 46.0f, 0.03f, 0.05f, 0.04f, 0.78f);
            DrawSolidRect(dev, cx - lw * 0.5f, 100.0f, lw, 2.0f, 0.96f, 0.84f, 0.38f, 0.92f);
            DrawCenteredText(dev, cx, 111.0f, 2.6f, 0.94f, 0.90f, 0.80f, 0.98f, s.locationName);
        }

        // 6h. New story task banner (also shown over the intro, like the original start)
        if (s.taskTimer > 0.0f && s.taskName[0] != '\0' && !s.isDead && !s.isPaused)
        {
            FLOAT ty = 108.0f + (s.cutscene ? 74.0f : 0.0f);
            FLOAT tw = MeasureTextWidth(s.taskName, 2.4f) + 150.0f;
            DrawSolidRect(dev, cx - tw * 0.5f, ty, tw, 50.0f, 0.03f, 0.05f, 0.04f, 0.84f);
            DrawCenteredText(dev, cx, ty + 6.0f, 1.3f, 0.72f, 0.88f, 0.62f, 0.96f, "НОВОЕ ЗАДАНИЕ");
            DrawCenteredText(dev, cx, ty + 23.0f, 2.4f, 0.96f, 0.90f, 0.62f, 0.98f, s.taskName);
        }

        // 6i. Binoculars (LT in a safe zone): black mask with a framed sight window
        if (s.binocular > 0.01f && !s.isDead && !s.isPaused)
        {
            const FLOAT bw = 420.0f * s.binocular;
            const FLOAT bh = 300.0f * s.binocular;
            const FLOAT a  = 0.96f * s.binocular;
            DrawSolidRect(dev, 0.0f, 0.0f, cx - bw * 0.5f, (FLOAT)screenH, 0.0f, 0.0f, 0.0f, a);
            DrawSolidRect(dev, cx + bw * 0.5f, 0.0f, cx - bw * 0.5f, (FLOAT)screenH, 0.0f, 0.0f, 0.0f, a);
            DrawSolidRect(dev, cx - bw * 0.5f, 0.0f, bw, cy - bh * 0.5f, 0.0f, 0.0f, 0.0f, a);
            DrawSolidRect(dev, cx - bw * 0.5f, cy + bh * 0.5f, bw, cy - bh * 0.5f, 0.0f, 0.0f, 0.0f, a);
            DrawSolidRect(dev, cx - bw * 0.5f, cy - bh * 0.5f, bw, 2.0f, 0.05f, 0.06f, 0.05f, a);
            DrawSolidRect(dev, cx - bw * 0.5f, cy + bh * 0.5f - 2.0f, bw, 2.0f, 0.05f, 0.06f, 0.05f, a);
            DrawSolidRect(dev, cx - bw * 0.5f, cy - bh * 0.5f, 2.0f, bh, 0.05f, 0.06f, 0.05f, a);
            DrawSolidRect(dev, cx + bw * 0.5f - 2.0f, cy - bh * 0.5f, 2.0f, bh, 0.05f, 0.06f, 0.05f, a);
            DrawSolidRect(dev, cx - 26.0f, cy - 1.0f, 52.0f, 2.0f, 0.10f, 0.12f, 0.10f, a);
            DrawSolidRect(dev, cx - 1.0f, cy - 26.0f, 2.0f, 52.0f, 0.10f, 0.12f, 0.10f, a);
        }

        // 6g. Intro cutscene: letterbox bars + skip hint (monologue uses the dialogue window)
        if (s.cutscene && !s.isDead)
        {
            const FLOAT bar = 74.0f;
            DrawSolidRect(dev, 0.0f, 0.0f, (FLOAT)screenW, bar, 0.0f, 0.0f, 0.0f, 0.94f);
            DrawSolidRect(dev, 0.0f, (FLOAT)screenH - bar, (FLOAT)screenW, bar, 0.0f, 0.0f, 0.0f, 0.94f);
            if (!s.npcDialogOpen)
            {
                const char* skipTxt = "[START] / [B] ПРОПУСТИТЬ";
                FLOAT sw = MeasureTextWidth(skipTxt, 1.5f);
                DrawSolidRect(dev, (FLOAT)screenW - sw - 52.0f, (FLOAT)screenH - bar - 34.0f, sw + 28.0f, 26.0f,
                    0.03f, 0.05f, 0.04f, 0.80f);
                DrawText(dev, (FLOAT)screenW - sw - 38.0f, (FLOAT)screenH - bar - 27.0f, 1.5f,
                    0.90f, 0.88f, 0.74f, 0.94f, skipTxt);
            }
        }

        // 7. Pause menu (opened by Start in free roam; blocks fire / jump / reload / switch)
        if (s.isPaused && !s.isDead)
        {
            static const char* PAUSE_ITEMS[5] =
            {
                "ПРОДОЛЖИТЬ", "СОХРАНИТЬ ИГРУ", "ЗАГРУЗИТЬ ИГРУ", "НАЧАТЬ ЗАНОВО", "ВЫХОД"
            };

            DrawSolidRect(dev, 0.0f, 0.0f, (FLOAT)screenW, (FLOAT)screenH, 0.02f, 0.03f, 0.03f, 0.78f);
            DrawCenteredText(dev, cx, cy - 232.0f, 5.0f, 0.86f, 0.92f, 0.76f, 0.98f, "ПАУЗА");

            // Items
            const FLOAT rowH = 44.0f;
            const FLOAT topY = cy - 150.0f;
            for (int i = 0; i < 5; ++i)
            {
                bool sel = (i == s.pauseSel);
                if (sel)
                {
                    DrawSolidRect(dev, cx - 270.0f, topY + rowH * (FLOAT)i - 6.0f, 540.0f, 34.0f, 0.20f, 0.28f, 0.17f, 0.95f);
                    DrawSolidRect(dev, cx - 270.0f, topY + rowH * (FLOAT)i - 6.0f, 4.0f, 34.0f, 0.98f, 0.84f, 0.28f, 0.98f);
                }
                DrawCenteredText(dev, cx, topY + rowH * (FLOAT)i, 2.4f,
                    sel ? 0.98f : 0.80f, sel ? 0.92f : 0.86f, sel ? 0.58f : 0.78f, sel ? 1.0f : 0.92f,
                    PAUSE_ITEMS[i]);
            }

            // Save / load: the three slots, DPad left / right moves the highlight
            if (s.pauseSel == 1 || s.pauseSel == 2)
            {
                DrawCenteredText(dev, cx, cy + 76.0f, 1.6f, 0.72f, 0.88f, 0.62f, 0.96f,
                    (s.pauseSel == 1) ? "СОХРАНИТЬ В СЛОТ" : "ЗАГРУЗИТЬ СЛОТ");
                const FLOAT sTop = cy + 100.0f;
                for (int i = 0; i < 3; ++i)
                {
                    bool sel  = (i + 1 == s.pauseSlot);
                    bool dead = (s.pauseSlotState[i] == 0);          // empty
                    bool bad  = (s.pauseSlotState[i] == 2);          // corrupt
                    FLOAT y   = sTop + 34.0f * (FLOAT)i;
                    if (sel)
                    {
                        DrawSolidRect(dev, cx - 270.0f, y - 5.0f, 540.0f, 27.0f, 0.20f, 0.28f, 0.17f, 0.95f);
                    }
                    DrawCenteredText(dev, cx, y, 1.9f,
                        dead ? 0.55f : (bad ? 0.86f : (sel ? 0.98f : 0.84f)),
                        dead ? 0.58f : (bad ? 0.40f : (sel ? 0.92f : 0.86f)),
                        dead ? 0.52f : (bad ? 0.34f : (sel ? 0.58f : 0.76f)),
                        1.0f, s.pauseSlotText[i]);
                }
            }

            DrawCenteredText(dev, cx, (FLOAT)screenH - 86.0f, 1.7f, 0.88f, 0.90f, 0.84f, 0.95f,
                "[DPAD/СТИК] ВЫБОР   [A] ДА   [B]/[START] НАЗАД");

            // Build stamp: shows at a glance which .xex is running
            if (s.buildTime[0] != '\0')
            {
                char stamp[48];
                sprintf_s(stamp, sizeof(stamp), "СБОРКА: %s", s.buildTime);
                DrawText(dev, 14.0f, (FLOAT)screenH - 20.0f, 1.3f, 0.62f, 0.70f, 0.60f, 0.90f, stamp);
            }
        }

        // 7a. Save / load pop-up (СОХРАНЕНО / ЗАГРУЖЕНО / СЛОТ ПУСТ / ...); also shown
        // for a moment after the menu has closed
        if (s.pauseNoteTimer > 0.0f && s.pauseNote[0] != '\0' && !s.isDead)
        {
            DrawCenteredText(dev, cx, cy + 214.0f, 2.2f, 0.98f, 0.90f, 0.56f, 0.98f, s.pauseNote);
        }

        // 7b. Sidorovich Trade Overlay
        if (s.tradeMenuOpen && !s.isDead && !s.isPaused)
        {
            RenderTradeOverlay(dev, screenW, screenH, s);
        }

        // 8. Full-screen Death Screen (A or Start to reset level cleanly); fades in
        if (s.isDead)
        {
            FLOAT fade = s.deathFade;
            if (fade < 0.0f) fade = 0.0f;
            if (fade > 1.0f) fade = 1.0f;
            DrawSolidRect(dev, 0.0f, 0.0f, (FLOAT)screenW, (FLOAT)screenH, 0.0f, 0.0f, 0.0f, 0.86f * fade);
            DrawCenteredText(dev, cx, cy - 64.0f, 6.0f, 0.94f, 0.16f, 0.14f, 0.98f * fade, "ВЫ ПОГИБЛИ");
            DrawCenteredText(dev, cx, cy + 16.0f, 2.0f, 0.92f, 0.88f, 0.82f, 0.95f * fade, "[A] / [START] - ЗАНОВО");
        }

        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        dev->SetRenderState(D3DRS_ZENABLE, TRUE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
    }

    // STATE_MAIN_MENU: SoC-2007 style dark screen with an amber-gray text block on
    // the left (the backdrop quad itself is drawn by Renderer360::RenderMainMenu).
    void RenderMainMenu(
        IDirect3DDevice9* dev,
        IDirect3DVertexDeclaration9* decl,
        IDirect3DVertexShader9* vs,
        IDirect3DPixelShader9* ps,
        UINT screenW,
        UINT screenH,
        const MainMenuState& s)
    {
        g_ScreenW = screenW;
        g_ScreenH = screenH;
        g_BatchCount = 0;

        dev->SetRenderState(D3DRS_ZENABLE, FALSE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);

        dev->SetVertexDeclaration(decl);
        dev->SetVertexShader(vs);
        dev->SetPixelShader(ps);

        static const char* MENU_ITEMS[4] =
        {
            "НОВАЯ ИГРА", "ПРОДОЛЖИТЬ", "НАСТРОЙКИ", "ВЫХОД"
        };

        // Title block (top-left, amber + gray-amber subtitle)
        DrawText(dev, 120.0f, 84.0f, 4.4f, 0.85f, 0.74f, 0.42f, 0.98f, "S.T.A.L.K.E.R.");
        DrawSolidRect(dev, 120.0f, 140.0f, 368.0f, 2.0f, 0.62f, 0.52f, 0.26f, 0.85f);
        DrawText(dev, 124.0f, 154.0f, 1.9f, 0.58f, 0.54f, 0.42f, 0.94f, "ТЕНЬ ЧЕРНОБЫЛЯ");

        if (!s.settingsOpen)
        {
            // Items block (left column; active = bright amber-orange + right shift)
            const FLOAT rowH = 62.0f;
            const FLOAT topY = 320.0f;
            for (int i = 0; i < 4; ++i)
            {
                const bool sel     = (i == s.selected);
                const bool off     = (i == 1 && !s.continueEnabled);
                const FLOAT x      = 120.0f + (sel ? 18.0f : 0.0f);
                const FLOAT y      = topY + rowH * (FLOAT)i;
                if (sel && !off)
                {
                    DrawSolidRect(dev, 104.0f, y - 3.0f, 4.0f, 26.0f, 0.99f, 0.76f, 0.16f, 0.95f);
                }
                DrawText(dev, x, y, 2.4f,
                    off ? 0.30f : (sel ? 0.99f : 0.60f),
                    off ? 0.29f : (sel ? 0.76f : 0.55f),
                    off ? 0.27f : (sel ? 0.16f : 0.42f),
                    off ? 0.80f : (sel ? 1.0f : 0.92f),
                    MENU_ITEMS[i]);
            }

            DrawText(dev, 120.0f, (FLOAT)screenH - 64.0f, 1.6f,
                0.55f, 0.52f, 0.44f, 0.92f, "[DPAD/СТИК] ВЫБОР   [A] ДА");
        }
        else
        {
            // НАСТРОЙКИ sub-menu (B returns): dim the main block behind it
            DrawSolidRect(dev, 0.0f, 0.0f, (FLOAT)screenW, (FLOAT)screenH, 0.01f, 0.02f, 0.02f, 0.72f);
            DrawText(dev, 120.0f, 208.0f, 3.4f, 0.86f, 0.78f, 0.48f, 0.98f, "НАСТРОЙКИ");
            DrawSolidRect(dev, 120.0f, 266.0f, 196.0f, 2.0f, 0.62f, 0.52f, 0.26f, 0.85f);

            static char row[64];
            const char* weather = (s.weatherMode == 1) ? "СУМЕРКИ" :
                                  (s.weatherMode == 2) ? "НОЧЬ ЗОНЫ" : "ОБЛАЧНО";
            sprintf_s(row, sizeof(row), "ПОГОДА: %s", weather);
            const char* rows[3] = { row, (s.debugOverlay ? "ТЕЛЕМЕТРИЯ: ВКЛ" : "ТЕЛЕМЕТРИЯ: ВЫКЛ"), "НАЗАД" };

            const FLOAT rowH = 54.0f;
            const FLOAT topY = 340.0f;
            for (int i = 0; i < 3; ++i)
            {
                const bool sel = (i == s.settingsSel);
                const FLOAT x   = 120.0f + (sel ? 18.0f : 0.0f);
                const FLOAT y   = topY + rowH * (FLOAT)i;
                if (sel)
                {
                    DrawSolidRect(dev, 104.0f, y - 3.0f, 4.0f, 24.0f, 0.99f, 0.76f, 0.16f, 0.95f);
                }
                DrawText(dev, x, y, 2.2f,
                    sel ? 0.99f : 0.60f, sel ? 0.76f : 0.55f, sel ? 0.16f : 0.42f,
                    sel ? 1.0f : 0.92f, rows[i]);
            }

            DrawText(dev, 120.0f, (FLOAT)screenH - 64.0f, 1.6f,
                0.55f, 0.52f, 0.44f, 0.92f, "[DPAD/СТИК] ВЫБОР   [A] ДА   [B] НАЗАД");
        }

        // Build stamp bottom-left (same spot as the pause menu)
        if (s.buildTime[0] != '\0')
        {
            char stamp[48];
            sprintf_s(stamp, sizeof(stamp), "СБОРКА: %s", s.buildTime);
            DrawText(dev, 14.0f, (FLOAT)screenH - 20.0f, 1.3f, 0.62f, 0.70f, 0.60f, 0.90f, stamp);
        }

        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        dev->SetRenderState(D3DRS_ZENABLE, TRUE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
    }
}
