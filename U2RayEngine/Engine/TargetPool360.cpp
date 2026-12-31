// ============================================================================
// TargetPool360.cpp — Zero-Alloc Interactive Target & Score Pool (U2Ray Engine)
// Fixed pool of 32 targets with hit flash, combo multiplier & score tracking.
// ============================================================================

#include <xtl.h>
#include <math.h>
#include "Engine/TargetPool360.h"

namespace TargetPool360
{
    static const FLOAT COMBO_WINDOW_SEC = 3.2f;

    static TargetItem g_Targets[MAX_TARGETS];
    static int   g_TargetCount = 0;
    static int   g_Score       = 0;
    static int   g_Combo       = 0;
    static FLOAT g_ComboTimer  = 0.0f;

    void Init()
    {
        Clear();
    }

    void Clear()
    {
        ZeroMemory(g_Targets, sizeof(g_Targets));
        g_TargetCount = 0;
        g_Score       = 0;
        g_Combo       = 0;
        g_ComboTimer  = 0.0f;
    }

    void ResetRound()
    {
        g_Score      = 0;
        g_Combo      = 0;
        g_ComboTimer = 0.0f;
        for (int i = 0; i < g_TargetCount; ++i)
        {
            g_Targets[i].alive    = true;
            g_Targets[i].hp       = g_Targets[i].maxHp;
            g_Targets[i].pos      = g_Targets[i].basePos;
            g_Targets[i].hitFlash = 0.0f;
        }
    }

    int AddTarget(FLOAT x, FLOAT y, FLOAT z, FLOAT scale, int hp, int mode)
    {
        if (g_TargetCount >= MAX_TARGETS) return -1;
        int idx = g_TargetCount++;
        TargetItem& t = g_Targets[idx];
        t.active   = true;
        t.alive    = true;
        t.id       = idx;
        t.mode     = (mode == MODE_CRATE) ? MODE_CRATE : MODE_ENERGY_CUBE;
        t.maxHp    = (hp > 0) ? hp : 100;
        t.hp       = t.maxHp;
        t.scale    = (scale > 0.25f) ? scale : 1.0f;
        t.basePos  = XMFLOAT3(x, y, z);
        t.pos      = t.basePos;
        t.hitFlash = 0.0f;
        t.phase    = (FLOAT)idx * 0.9f;
        return idx;
    }

    void Update(FLOAT dt, FLOAT nowSec)
    {
        if (g_ComboTimer > 0.0f)
        {
            g_ComboTimer -= dt;
            if (g_ComboTimer <= 0.0f)
            {
                g_ComboTimer = 0.0f;
                g_Combo      = 0;
            }
        }

        for (int i = 0; i < g_TargetCount; ++i)
        {
            TargetItem& t = g_Targets[i];
            if (!t.active || !t.alive) continue;

            if (t.hitFlash > 0.0f)
            {
                t.hitFlash -= dt;
                if (t.hitFlash < 0.0f) t.hitFlash = 0.0f;
            }

            if (t.mode == MODE_ENERGY_CUBE)
            {
                t.pos.y = t.basePos.y + sinf(nowSec * 2.2f + t.phase) * 0.22f;
            }
            else
            {
                t.pos = t.basePos;
            }
        }
    }

    bool RaycastAndDamage(
        const Physics360::Ray360& ray,
        FLOAT maxRange,
        int damage,
        bool& outDestroyed,
        XMFLOAT3& outHitPos,
        XMFLOAT3& outHitNormal)
    {
        outDestroyed = false;
        FLOAT bestDist = maxRange;
        int bestIdx = -1;
        Physics360::RayHit360 bestHit;
        ZeroMemory(&bestHit, sizeof(bestHit));

        for (int i = 0; i < g_TargetCount; ++i)
        {
            const TargetItem& t = g_Targets[i];
            if (!t.active || !t.alive) continue;

            FLOAT h = t.scale * 0.55f;
            Physics360::AABB360 box;
            box.min = XMFLOAT3(t.pos.x - h, t.pos.y - h, t.pos.z - h);
            box.max = XMFLOAT3(t.pos.x + h, t.pos.y + h, t.pos.z + h);

            Physics360::RayHit360 hit;
            if (Physics360::RaycastAABB(ray, box, bestDist, hit) && hit.distance < bestDist)
            {
                bestDist = hit.distance;
                bestHit  = hit;
                bestIdx  = i;
            }
        }

        if (bestIdx < 0) return false;

        TargetItem& t = g_Targets[bestIdx];
        t.hp -= (damage > 0) ? damage : 35;
        t.hitFlash = 0.14f;
        outHitPos    = bestHit.hitPoint;
        outHitNormal = bestHit.normal;

        g_Combo++;
        if (g_Combo > 12) g_Combo = 12;
        g_ComboTimer = COMBO_WINDOW_SEC;
        g_Score += 50 * g_Combo;

        if (t.hp <= 0)
        {
            t.hp         = 0;
            t.alive      = false;
            outDestroyed = true;
            g_Score += 150 * g_Combo;
        }
        return true;
    }

    void Render(DrawCubeCallback drawCube, FLOAT nowSec)
    {
        if (!drawCube) return;
        for (int i = 0; i < g_TargetCount; ++i)
        {
            const TargetItem& t = g_Targets[i];
            if (!t.active || !t.alive) continue;

            const bool flash = (t.hitFlash > 0.0f);
            const FLOAT hpFrac = (t.maxHp > 0) ? ((FLOAT)t.hp / (FLOAT)t.maxHp) : 0.0f;

            if (t.mode == MODE_ENERGY_CUBE)
            {
                XMMATRIX rot = XMMatrixRotationY(nowSec * 1.4f + t.phase) *
                               XMMatrixRotationX(sinf(nowSec + t.phase) * 0.25f);
                XMMATRIX world = XMMatrixScaling(t.scale, t.scale, t.scale) *
                                 rot *
                                 XMMatrixTranslation(t.pos.x, t.pos.y, t.pos.z);
                XMFLOAT4 col = flash
                    ? XMFLOAT4(1.00f, 0.96f, 0.85f, 1.0f)
                    : XMFLOAT4(0.18f + 0.72f * (1.0f - hpFrac), 0.78f * hpFrac + 0.18f, 0.96f * hpFrac + 0.12f, 1.0f);
                drawCube(world, col, true);
            }
            else
            {
                XMMATRIX world = XMMatrixScaling(t.scale, t.scale, t.scale) *
                                 XMMatrixTranslation(t.pos.x, t.pos.y, t.pos.z);
                XMFLOAT4 col = flash
                    ? XMFLOAT4(1.00f, 0.56f, 0.24f, 1.0f)
                    : XMFLOAT4(0.86f, 0.44f + 0.24f * hpFrac, 0.18f, 1.0f);
                drawCube(world, col, false);
            }

            // Minimal floating HP pip above damaged targets
            if (t.hp < t.maxHp)
            {
                FLOAT bw = t.scale * hpFrac * 0.9f;
                if (bw < 0.12f) bw = 0.12f;
                XMMATRIX barW = XMMatrixScaling(bw, 0.09f, 0.09f) *
                                XMMatrixTranslation(t.pos.x, t.pos.y + t.scale * 0.78f, t.pos.z);
                drawCube(barW, XMFLOAT4(1.0f - hpFrac * 0.7f, 0.2f + hpFrac * 0.75f, 0.15f, 1.0f), true);
            }
        }
    }

    int GetTotalCount()
    {
        return g_TargetCount;
    }

    int GetAliveCount()
    {
        int cnt = 0;
        for (int i = 0; i < g_TargetCount; ++i)
        {
            if (g_Targets[i].active && g_Targets[i].alive) cnt++;
        }
        return cnt;
    }

    int GetScore()
    {
        return g_Score;
    }

    int GetCombo()
    {
        return g_Combo;
    }

    FLOAT GetComboTimer()
    {
        return g_ComboTimer;
    }
}
