// ============================================================================
// Hud360.cpp — Batched 2D Core Overlay, Bitmap Font & Telemetry (U2Ray Engine)
// - Zero heap allocations (static vertex batch + built-in 5x7 bitmap font)
// - Renders compact FPS / Frame ms / RAM / location / DebugOverlay360 readout
// ============================================================================

#include <xtl.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "Engine/Hud360.h"
#include "Engine/EngineConfig.h"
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
    static bool g_ShowPerfHud = false;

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
            if (p[1] != '\0' && p[2] != '\0' && p[3] != '\0') p += 4;
            else ++p;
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

    static const unsigned char* GetGlyph5x7Codepoint(unsigned int cp)
    {
        static const unsigned char BLANK[7]  = {0x00,0x00,0x00,0x00,0x00,0x00,0x00};
        static const unsigned char DIGITS[10][7] = {
            {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E},
            {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
            {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F},
            {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},
            {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02},
            {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
            {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E},
            {0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
            {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},
            {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}
        };
        static const unsigned char LETTERS[26][7] = {
            {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11},
            {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},
            {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E},
            {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C},
            {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F},
            {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},
            {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F},
            {0x11,0x11,0x11,0x1F,0x11,0x11,0x11},
            {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E},
            {0x07,0x02,0x02,0x02,0x02,0x12,0x0C},
            {0x11,0x12,0x14,0x18,0x14,0x12,0x11},
            {0x10,0x10,0x10,0x10,0x10,0x10,0x1F},
            {0x11,0x1B,0x15,0x15,0x11,0x11,0x11},
            {0x11,0x19,0x15,0x13,0x11,0x11,0x11},
            {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E},
            {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},
            {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D},
            {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},
            {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E},
            {0x1F,0x04,0x04,0x04,0x04,0x04,0x04},
            {0x11,0x11,0x11,0x11,0x11,0x11,0x0E},
            {0x11,0x11,0x11,0x11,0x11,0x0A,0x04},
            {0x11,0x11,0x11,0x15,0x15,0x15,0x0A},
            {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},
            {0x11,0x11,0x0A,0x04,0x04,0x04,0x04},
            {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}
        };
        static const unsigned char CYRILLIC[32][7] = {
            {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11},
            {0x1F,0x10,0x10,0x1E,0x11,0x11,0x1E},
            {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},
            {0x1F,0x10,0x10,0x10,0x10,0x10,0x10},
            {0x0E,0x0A,0x0A,0x0A,0x0A,0x1F,0x11},
            {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F},
            {0x15,0x15,0x0E,0x04,0x0E,0x15,0x15},
            {0x0E,0x11,0x01,0x06,0x01,0x11,0x0E},
            {0x11,0x11,0x13,0x15,0x19,0x11,0x11},
            {0x0A,0x04,0x11,0x13,0x15,0x19,0x11},
            {0x11,0x12,0x14,0x18,0x14,0x12,0x11},
            {0x0F,0x09,0x09,0x09,0x09,0x09,0x11},
            {0x11,0x1B,0x15,0x15,0x11,0x11,0x11},
            {0x11,0x11,0x11,0x1F,0x11,0x11,0x11},
            {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E},
            {0x1F,0x11,0x11,0x11,0x11,0x11,0x11},
            {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},
            {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E},
            {0x1F,0x04,0x04,0x04,0x04,0x04,0x04},
            {0x11,0x11,0x0A,0x04,0x04,0x08,0x10},
            {0x04,0x0E,0x15,0x15,0x15,0x0E,0x04},
            {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},
            {0x12,0x12,0x12,0x12,0x12,0x1F,0x01},
            {0x11,0x11,0x11,0x0F,0x01,0x01,0x01},
            {0x15,0x15,0x15,0x15,0x15,0x15,0x1F},
            {0x15,0x15,0x15,0x15,0x15,0x1F,0x01},
            {0x18,0x08,0x08,0x0E,0x09,0x09,0x0E},
            {0x11,0x11,0x11,0x1D,0x15,0x15,0x1D},
            {0x10,0x10,0x10,0x1E,0x11,0x11,0x1E},
            {0x0E,0x11,0x01,0x0F,0x01,0x11,0x0E},
            {0x12,0x15,0x15,0x1D,0x15,0x15,0x12},
            {0x0F,0x11,0x11,0x0F,0x05,0x09,0x11}
        };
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
        static const unsigned char PIPE[7]   = {0x04,0x04,0x04,0x04,0x04,0x04,0x04};
        static const unsigned char EQ[7]     = {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00};

        if (cp >= 0x0430u && cp <= 0x044Fu) cp -= 0x20u;
        if (cp == 0x0451u) cp = 0x0415u;
        if (cp == 0x0401u) cp = 0x0415u;

        if (cp >= '0' && cp <= '9') return DIGITS[cp - '0'];
        if (cp >= 'A' && cp <= 'Z') return LETTERS[cp - 'A'];
        if (cp >= 'a' && cp <= 'z') return LETTERS[cp - 'a'];
        if (cp >= 0x0410u && cp <= 0x042Fu) return CYRILLIC[cp - 0x0410u];
        switch (cp)
        {
            case '/': return SLASH;
            case ':': return COLON;
            case '.': return DOT;
            case '-': return MINUS;
            case '+': return PLUS;
            case '!': return BANG;
            case '%': return PCT;
            case '(': return LPAREN;
            case ')': return RPAREN;
            case '[': return LBRACK;
            case ']': return RBRACK;
            case ',': return COMMA;
            case '?': return QUEST;
            case '|': return PIPE;
            case '=': return EQ;
            default:  return BLANK;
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

    void Render(
        IDirect3DDevice9* dev,
        IDirect3DVertexDeclaration9* decl,
        IDirect3DVertexShader9* vs,
        IDirect3DPixelShader9* ps,
        UINT screenW,
        UINT screenH,
        const HudState& s)
    {
        if (!dev) return;
        g_ScreenW = screenW;
        g_ScreenH = screenH;

        dev->SetVertexDeclaration(decl);
        dev->SetVertexShader(vs);
        dev->SetPixelShader(ps);
        dev->SetRenderState(D3DRS_ZENABLE, FALSE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);

        const FLOAT cx = (FLOAT)screenW * 0.5f;
        const FLOAT cy = (FLOAT)screenH * 0.5f;

        // Dynamic crosshair (expands on shot/spread)
        {
            const FLOAT gap = 6.0f + ClampF(s.spreadHeat, 0.0f, 1.0f) * 14.0f;
            const FLOAT len = 9.0f;
            const FLOAT thick = 2.0f;
            DrawSolidRect(dev, cx - gap - len, cy - thick * 0.5f, len, thick, 0.92f, 0.97f, 1.00f, 0.88f);
            DrawSolidRect(dev, cx + gap,       cy - thick * 0.5f, len, thick, 0.92f, 0.97f, 1.00f, 0.88f);
            DrawSolidRect(dev, cx - thick * 0.5f, cy - gap - len, thick, len, 0.92f, 0.97f, 1.00f, 0.88f);
            DrawSolidRect(dev, cx - thick * 0.5f, cy + gap,       thick, len, 0.92f, 0.97f, 1.00f, 0.88f);
            DrawSolidRect(dev, cx - 1.5f, cy - 1.5f, 3.0f, 3.0f, 0.45f, 0.90f, 1.00f, 0.95f);
        }

        // Dynamic hitmarker flash (4 stepped diagonal pips; crimson-gold on kill)
        if (s.hitMarkerTimer > 0.0f)
        {
            FLOAT ha = ClampF(s.hitMarkerTimer * 6.5f, 0.0f, 1.0f);
            FLOAT hr = s.hitMarkerHeadshot ? 1.00f : 1.00f;
            FLOAT hg = s.hitMarkerHeadshot ? 0.34f : 0.94f;
            FLOAT hb = s.hitMarkerHeadshot ? 0.22f : 0.86f;
            for (int step = 0; step < 3; ++step)
            {
                FLOAT d = 7.0f + (FLOAT)step * 3.2f;
                DrawSolidRect(dev, cx - d - 1.5f, cy - d - 1.5f, 3.0f, 3.0f, hr, hg, hb, ha);
                DrawSolidRect(dev, cx + d - 1.5f, cy - d - 1.5f, 3.0f, 3.0f, hr, hg, hb, ha);
                DrawSolidRect(dev, cx - d - 1.5f, cy + d - 1.5f, 3.0f, 3.0f, hr, hg, hb, ha);
                DrawSolidRect(dev, cx + d - 1.5f, cy + d - 1.5f, 3.0f, 3.0f, hr, hg, hb, ha);
            }
        }

        // Minimalist action HUD (separate from BACK debug overlay)
        if (s.showGameHud)
        {
            char gbuf[96];
            // Bottom-left HP bar
            const FLOAT hx = 28.0f;
            const FLOAT hy = (FLOAT)screenH - 68.0f;
            DrawSolidRect(dev, hx, hy, 224.0f, 44.0f, 0.02f, 0.04f, 0.06f, 0.78f);
            FLOAT maxHp = (s.maxHealth > 1.0f) ? s.maxHealth : 100.0f;
            FLOAT hpFrac = ClampF(s.health / maxHp, 0.0f, 1.0f);
            sprintf_s(gbuf, sizeof(gbuf), "HP  %d", (int)(s.health + 0.5f));
            DrawText(dev, hx + 12.0f, hy + 8.0f, 1.5f, 0.92f, 0.96f, 0.98f, 0.96f, gbuf);
            DrawSolidRect(dev, hx + 12.0f, hy + 26.0f, 200.0f, 8.0f, 0.14f, 0.18f, 0.22f, 0.90f);
            DrawSolidRect(dev, hx + 12.0f, hy + 26.0f, 200.0f * hpFrac, 8.0f, 0.24f, 0.86f, 0.56f, 0.96f);

            // Bottom-right Score / Combo / Targets
            const FLOAT sx = (FLOAT)screenW - 284.0f;
            const FLOAT sy = (FLOAT)screenH - 86.0f;
            DrawSolidRect(dev, sx, sy, 256.0f, 62.0f, 0.02f, 0.04f, 0.06f, 0.78f);
            sprintf_s(gbuf, sizeof(gbuf), "SCORE: %d", s.score);
            DrawText(dev, sx + 12.0f, sy + 9.0f, 1.6f, 0.98f, 0.86f, 0.36f, 0.98f, gbuf);
            if (s.combo > 1)
            {
                sprintf_s(gbuf, sizeof(gbuf), "COMBO: x%d", s.combo);
                DrawText(dev, sx + 12.0f, sy + 29.0f, 1.4f, 1.00f, 0.54f, 0.24f, 0.98f, gbuf);
            }
            else
            {
                DrawText(dev, sx + 12.0f, sy + 29.0f, 1.4f, 0.62f, 0.70f, 0.76f, 0.86f, "COMBO: x1");
            }
            sprintf_s(gbuf, sizeof(gbuf), "TARGETS: %d / %d", s.targetsLeft, s.targetsTotal);
            DrawText(dev, sx + 12.0f, sy + 46.0f, 1.4f, 0.72f, 0.92f, 1.00f, 0.95f, gbuf);
        }

        // Top banner (scene name / controls)
        if (s.locationName[0] != '\0' && s.locationTimer > 0.0f)
        {
            FLOAT a = ClampF(s.locationTimer, 0.0f, 1.0f);
            FLOAT tw = MeasureTextWidth(s.locationName, 1.6f);
            FLOAT bw = tw + 36.0f;
            if (bw < 280.0f) bw = 280.0f;
            DrawSolidRect(dev, cx - bw * 0.5f, 24.0f, bw, 32.0f, 0.03f, 0.05f, 0.07f, 0.76f * a);
            DrawCenteredText(dev, cx, 34.0f, 1.6f, 0.90f, 0.94f, 0.98f, 0.96f * a, s.locationName);
        }

        // Compact FPS / Frame ms / RAM overlay (always visible in core test mode when showDebug or PerfHud enabled)
        if (s.showDebug || g_ShowPerfHud)
        {
            char line[128];
            EngineMemoryStats mem;
            QueryEngineMemoryStats(mem);
            const FLOAT x = 28.0f;
            const FLOAT y = 24.0f;
            DrawSolidRect(dev, x, y, 310.0f, 84.0f, 0.02f, 0.04f, 0.06f, 0.80f);
            DrawText(dev, x + 12.0f, y + 8.0f, 1.6f, 0.45f, 0.86f, 1.00f, 0.98f, "U2RAY ENGINE");
            sprintf_s(line, sizeof(line), "FPS: %.1f  (%.2f ms)", s.fps, s.frameMs);
            DrawText(dev, x + 12.0f, y + 28.0f, 1.5f, 0.92f, 0.96f, 0.92f, 0.96f, line);
            sprintf_s(line, sizeof(line), "RAM: %lu / %lu MB (FREE %lu)",
                (unsigned long)mem.usedPhysMB,
                (unsigned long)mem.totalPhysMB,
                (unsigned long)mem.availPhysMB);
            DrawText(dev, x + 12.0f, y + 46.0f, 1.4f, 0.82f, 0.88f, 0.92f, 0.94f, line);
            sprintf_s(line, sizeof(line), "POS: %.1f  %.1f  %.1f", s.playerPos.x, s.playerPos.y, s.playerPos.z);
            DrawText(dev, x + 12.0f, y + 64.0f, 1.4f, 0.78f, 0.84f, 0.88f, 0.92f, line);
        }

        // Universal DebugOverlay360 panel (toggled via Back)
        if (DebugOverlay360::IsEnabled())
        {
            const DebugOverlay360::TelemetrySnapshot& m = DebugOverlay360::GetSnapshot();
            char buf[128];
            const FLOAT dx = (FLOAT)screenW - 388.0f;
            const FLOAT dy = 24.0f;
            DrawSolidRect(dev, dx, dy, 360.0f, 152.0f, 0.02f, 0.04f, 0.06f, 0.84f);
            sprintf_s(buf, sizeof(buf), "APP: %s", m.gameName ? m.gameName : "U2Ray Engine");
            DrawText(dev, dx + 12.0f, dy + 10.0f, 1.5f, 0.45f, 0.86f, 1.00f, 0.98f, buf);
            sprintf_s(buf, sizeof(buf), "SCENE: %s", (m.sceneName && m.sceneName[0]) ? m.sceneName : "N/A");
            DrawText(dev, dx + 12.0f, dy + 30.0f, 1.4f, 0.96f, 0.82f, 0.42f, 0.98f, buf);
            sprintf_s(buf, sizeof(buf), "FPS: %.1f  CPU: %.2f  GPU: %.2f ms", m.fps, m.cpuMs, m.gpuMs);
            DrawText(dev, dx + 12.0f, dy + 50.0f, 1.3f, 0.92f, 0.96f, 0.92f, 0.96f, buf);
            sprintf_s(buf, sizeof(buf), "RAM FREE: %lu / %lu MB",
                (unsigned long)m.freeRamMB, (unsigned long)m.totalRamMB);
            DrawText(dev, dx + 12.0f, dy + 70.0f, 1.4f, 0.86f, 0.90f, 0.88f, 0.95f, buf);
            sprintf_s(buf, sizeof(buf), "CAM: %.1f  %.1f  %.1f", m.camPos.x, m.camPos.y, m.camPos.z);
            DrawText(dev, dx + 12.0f, dy + 90.0f, 1.4f, 0.78f, 0.86f, 0.92f, 0.95f, buf);
            sprintf_s(buf, sizeof(buf), "CULL: %d REND / %d CULLED", m.renderedCount, m.culledCount);
            DrawText(dev, dx + 12.0f, dy + 110.0f, 1.4f, 0.72f, 0.95f, 0.76f, 0.96f, buf);
            sprintf_s(buf, sizeof(buf), "CALLS: %lu  TRIS: %lu",
                (unsigned long)m.drawCalls, (unsigned long)m.tris);
            DrawText(dev, dx + 12.0f, dy + 130.0f, 1.4f, 0.82f, 0.86f, 0.90f, 0.94f, buf);
        }

        // Optional status prompt line
        if (s.showPrompt && s.promptText[0] != '\0')
        {
            FLOAT pw = MeasureTextWidth(s.promptText, 1.5f) + 32.0f;
            DrawSolidRect(dev, cx - pw * 0.5f, (FLOAT)screenH - 72.0f, pw, 30.0f, 0.03f, 0.05f, 0.07f, 0.78f);
            DrawCenteredText(dev, cx, (FLOAT)screenH - 62.0f, 1.5f, 0.96f, 0.84f, 0.42f, 0.98f, s.promptText);
        }

        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        dev->SetRenderState(D3DRS_ZENABLE, TRUE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_CCW);
    }

    void RenderMainMenu(
        IDirect3DDevice9* dev,
        IDirect3DVertexDeclaration9* decl,
        IDirect3DVertexShader9* vs,
        IDirect3DPixelShader9* ps,
        UINT screenW,
        UINT screenH,
        const MainMenuState& s)
    {
        if (!dev) return;
        g_ScreenW = screenW;
        g_ScreenH = screenH;

        dev->SetVertexDeclaration(decl);
        dev->SetVertexShader(vs);
        dev->SetPixelShader(ps);
        dev->SetRenderState(D3DRS_ZENABLE, FALSE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);

        const FLOAT cx = (FLOAT)screenW * 0.5f;
        DrawSolidRect(dev, 0.0f, 0.0f, (FLOAT)screenW, (FLOAT)screenH, 0.03f, 0.05f, 0.08f, 0.85f);
        DrawCenteredText(dev, cx, 180.0f, 3.2f, 0.45f, 0.86f, 1.00f, 0.98f, "U2RAY ENGINE");

        static const char* const ITEMS[4] = { "START", "CONTINUE", "SETTINGS", "EXIT" };
        for (int i = 0; i < 4; ++i)
        {
            const bool active = (i == s.selected);
            const bool disabled = (i == 1 && !s.continueEnabled);
            FLOAT r = disabled ? 0.40f : (active ? 0.98f : 0.78f);
            FLOAT g = disabled ? 0.42f : (active ? 0.82f : 0.82f);
            FLOAT b = disabled ? 0.44f : (active ? 0.34f : 0.86f);
            DrawCenteredText(dev, cx, 320.0f + (FLOAT)i * 44.0f, 2.0f, r, g, b, 0.98f, ITEMS[i]);
        }

        if (s.buildTime[0] != '\0')
        {
            DrawCenteredText(dev, cx, (FLOAT)screenH - 40.0f, 1.3f, 0.55f, 0.62f, 0.68f, 0.85f, s.buildTime);
        }

        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        dev->SetRenderState(D3DRS_ZENABLE, TRUE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_CCW);
    }

    bool GetPerfHud()
    {
        return g_ShowPerfHud;
    }

    void SetPerfHud(bool enabled)
    {
        g_ShowPerfHud = enabled;
    }
}
