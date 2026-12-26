// ============================================================================
// Items360.cpp — Pickupable Artifacts (Medusa, Vyvert) & AI-2 Medkits
// - Zero heap allocations (fixed static pool of 8 items)
// - Hovering glowing artifacts near anomalies & orange AI-2 medkit boxes
// - Pickup via X without overriding Wolf dialogue or Nimble flash drive priority
// ============================================================================

#include <xtl.h>
#include <xboxmath.h>
#include <math.h>
#include <stdio.h>
#include "Game/Items360.h"
#include "Game/PlayerWeapon360.h"
#include "Engine/Particles360.h"
#include "Engine/Audio360.h"
#include "Engine/Log360.h"

namespace Items360
{
    static const FLOAT PICKUP_RANGE = 2.6f;

    struct WorldItem
    {
        bool     active;
        bool     collected;
        ItemType type;
        XMFLOAT3 pos;
        FLOAT    phase;
    };

    static WorldItem g_Items[MAX_ITEMS];
    static int       g_ItemCount  = 0;
    static FLOAT     g_ToastTimer = 0.0f;
    static int       g_ToastType  = -1; // 0=medkit, 1=medusa, 2=vyvert, 3=flower, 4=flash
    static FLOAT     g_GlowAccum  = 0.0f;

    static void AddItem(ItemType type, FLOAT x, FLOAT y, FLOAT z, FLOAT phase)
    {
        if (g_ItemCount >= MAX_ITEMS) return;
        WorldItem& it = g_Items[g_ItemCount++];
        ZeroMemory(&it, sizeof(it));
        it.active    = true;
        it.collected = false;
        it.type      = type;
        it.pos       = XMFLOAT3(x, y, z);
        it.phase     = phase;
    }

    static FLOAT DistXZ(const XMFLOAT3& a, const XMFLOAT3& b)
    {
        FLOAT dx = b.x - a.x;
        FLOAT dz = b.z - a.z;
        return sqrtf(dx * dx + dz * dz);
    }

    static int FindNearestInRange(const XMFLOAT3& playerPos)
    {
        int   bestIdx  = -1;
        FLOAT bestDist = PICKUP_RANGE + 0.001f;
        for (int i = 0; i < g_ItemCount; ++i)
        {
            const WorldItem& it = g_Items[i];
            if (!it.active || it.collected) continue;
            FLOAT d = DistXZ(playerPos, it.pos);
            if (d <= PICKUP_RANGE && d < bestDist)
            {
                bestDist = d;
                bestIdx  = i;
            }
        }
        return bestIdx;
    }

    void Reset()
    {
        ZeroMemory(g_Items, sizeof(g_Items));
        g_ItemCount  = 0;
        g_ToastTimer = 0.0f;
        g_ToastType  = -1;
        g_GlowAccum  = 0.0f;

        // 6 glowing hovering artifacts beside the 4 anomaly fields
        // 1. "Medusa" — Field 1 (Hollow between Village & ATP)
        AddItem(ITEM_ART_MEDUSA,  30.50f, 0.45f,   5.50f, 0.4f);
        // 2. "Stone Flower" — Field 1 (Hollow between Village & ATP)
        AddItem(ITEM_ART_FLOWER,  34.00f, 0.45f, -14.50f, 1.1f);
        // 3. "Vyvert" — Field 2 (Near Elevator)
        AddItem(ITEM_ART_VYVERT, -12.00f, 0.45f, 126.00f, 1.9f);
        // 4. "Flash" — Field 2 (Behind Elevator)
        AddItem(ITEM_ART_FLASH,  -29.00f, 0.45f, 160.00f, 2.5f);
        // 5. "Stone Flower" — Field 3 (East field north of road bridge)
        AddItem(ITEM_ART_FLOWER,  40.00f, 0.45f, 106.00f, 3.2f);
        // 6. "Flash" — Field 4 (West railway embankment bypass tunnel)
        AddItem(ITEM_ART_FLASH,  -42.00f, 0.45f, 248.00f, 4.1f);

        // AI-2 Medkits (safe village & ATP courtyard)
        AddItem(ITEM_MEDKIT,     -69.00f, 0.14f, -35.00f, 0.8f);
        AddItem(ITEM_MEDKIT,      86.00f, 0.24f,  29.00f, 2.6f);

        Log360::Write("[ITEMS] Initialized %d/%d pickups (6 artifacts, 2x AI-2 Medkit)", g_ItemCount, MAX_ITEMS);
    }

    void Update(FLOAT dt, FLOAT nowSec, const XMFLOAT3& playerPos, bool allowInteract)
    {
        (void)nowSec;
        if (g_ToastTimer > 0.0f)
        {
            g_ToastTimer -= dt;
            if (g_ToastTimer <= 0.0f)
            {
                g_ToastTimer = 0.0f;
                g_ToastType  = -1;
            }
        }

        // Soft additive glow particles around uncollected artifacts within 65m
        g_GlowAccum += dt;
        if (g_GlowAccum >= 0.22f)
        {
            g_GlowAccum = 0.0f;
            for (int i = 0; i < g_ItemCount; ++i)
            {
                const WorldItem& it = g_Items[i];
                if (!it.active || it.collected || it.type == ITEM_MEDKIT) continue;
                FLOAT dx = it.pos.x - playerPos.x;
                FLOAT dz = it.pos.z - playerPos.z;
                if ((dx * dx + dz * dz) > (65.0f * 65.0f)) continue;

                XMFLOAT4 glowCol(0.24f, 0.96f, 0.78f, 0.75f);
                if (it.type == ITEM_ART_VYVERT)      glowCol = XMFLOAT4(1.00f, 0.72f, 0.18f, 0.75f);
                else if (it.type == ITEM_ART_FLOWER) glowCol = XMFLOAT4(0.68f, 0.92f, 1.00f, 0.80f);
                else if (it.type == ITEM_ART_FLASH)  glowCol = XMFLOAT4(0.42f, 0.82f, 1.00f, 0.90f);

                Particles360::SpawnCustomParticle(
                    XMFLOAT3(it.pos.x, it.pos.y + 0.18f, it.pos.z),
                    XMFLOAT3(0.0f, 0.35f, 0.0f),
                    0.0f,
                    0.18f, 0.42f,
                    0.65f,
                    glowCol,
                    true);
            }
        }

        if (!allowInteract) return;

        int idx = FindNearestInRange(playerPos);
        if (idx < 0) return;

        WorldItem& it = g_Items[idx];
        if (it.type == ITEM_MEDKIT)
        {
            if (PlayerWeapon360::AddMedkit())
            {
                it.collected = true;
                g_ToastType  = 0;
                g_ToastTimer = 3.0f;
                Audio360::PlayPickup();
                Log360::Write("[ITEM] Picked up AI-2 Medkit at (%.1f, %.1f), count=%d",
                    it.pos.x, it.pos.z, PlayerWeapon360::GetMedkitCount());
            }
            else
            {
                Audio360::PlayDryFire();
            }
        }
        else if (it.type == ITEM_ART_MEDUSA)
        {
            it.collected = true;
            if (!PlayerWeapon360::HasArtifactMedusa())
            {
                PlayerWeapon360::SetArtifactMedusa(true);
                PlayerWeapon360::AddRubles(500);
            }
            else
            {
                PlayerWeapon360::AddRubles(1200);
            }
            Particles360::SpawnImpact(it.pos, MAT_METAL);
            Audio360::PlayPickup();
            g_ToastType  = 1;
            g_ToastTimer = 4.0f;
            Log360::Write("[ITEM] Picked up Artifact MEDUSA (+1.5 HP/s regen, +500 RUB)");
        }
        else if (it.type == ITEM_ART_VYVERT)
        {
            it.collected = true;
            if (!PlayerWeapon360::HasArtifactVyvert())
            {
                PlayerWeapon360::SetArtifactVyvert(true);
                PlayerWeapon360::AddRubles(500);
            }
            else
            {
                PlayerWeapon360::AddRubles(1200);
            }
            Particles360::SpawnImpact(it.pos, MAT_METAL);
            Audio360::PlayPickup();
            g_ToastType  = 2;
            g_ToastTimer = 4.0f;
            Log360::Write("[ITEM] Picked up Artifact VYVERT (-20%% incoming damage, +500 RUB)");
        }
        else if (it.type == ITEM_ART_FLOWER)
        {
            it.collected = true;
            PlayerWeapon360::AddRubles(1500);
            Particles360::SpawnImpact(it.pos, MAT_METAL);
            Audio360::PlayPickup();
            g_ToastType  = 3;
            g_ToastTimer = 4.0f;
            Log360::Write("[ITEM] Picked up Artifact STONE FLOWER (+1500 RUB)");
        }
        else if (it.type == ITEM_ART_FLASH)
        {
            it.collected = true;
            PlayerWeapon360::AddRubles(2000);
            Particles360::SpawnImpact(it.pos, MAT_METAL);
            Audio360::PlayPickup();
            g_ToastType  = 4;
            g_ToastTimer = 4.0f;
            Log360::Write("[ITEM] Picked up Artifact FLASH (+2000 RUB)");
        }
    }

    void Render(FLOAT nowSec, DrawCubeCallback drawCube)
    {
        if (drawCube == NULL) return;

        for (int i = 0; i < g_ItemCount; ++i)
        {
            const WorldItem& it = g_Items[i];
            if (!it.active || it.collected) continue;

            FLOAT t = nowSec + it.phase;
            if (it.type == ITEM_ART_MEDUSA)
            {
                FLOAT bobY = it.pos.y + 0.14f * sinf(t * 2.8f);
                XMMATRIX base = XMMatrixRotationY(t * 1.9f) * XMMatrixRotationX(0.45f) * XMMatrixTranslation(it.pos.x, bobY, it.pos.z);

                // Glowing emerald-cyan Medusa core + outer spinning shard + 2 orbiting motes
                drawCube(XMMatrixScaling(0.24f, 0.24f, 0.24f) * base, XMFLOAT4(0.18f, 0.96f, 0.72f, 0.0f), true);
                drawCube(XMMatrixScaling(0.36f, 0.08f, 0.36f) * XMMatrixRotationY(-t * 3.1f) * XMMatrixTranslation(it.pos.x, bobY, it.pos.z),
                    XMFLOAT4(0.32f, 0.88f, 1.00f, 0.0f), true);
                for (int k = 0; k < 2; ++k)
                {
                    FLOAT ang = t * 3.6f + (FLOAT)k * 3.1415926f;
                    drawCube(
                        XMMatrixScaling(0.08f, 0.08f, 0.08f)
                        * XMMatrixTranslation(it.pos.x + cosf(ang) * 0.34f, bobY + 0.10f * sinf(ang * 2.0f), it.pos.z + sinf(ang) * 0.34f),
                        XMFLOAT4(0.62f, 1.00f, 0.88f, 0.0f), true);
                }
            }
            else if (it.type == ITEM_ART_VYVERT)
            {
                FLOAT bobY = it.pos.y + 0.15f * sinf(t * 3.1f);
                XMMATRIX base = XMMatrixRotationZ(t * 1.6f) * XMMatrixRotationY(t * 2.4f) * XMMatrixTranslation(it.pos.x, bobY, it.pos.z);

                // Golden-amber twisted Vyvert crystal + 2 orbiting sparks
                drawCube(XMMatrixScaling(0.26f, 0.14f, 0.26f) * base, XMFLOAT4(1.00f, 0.74f, 0.18f, 0.0f), true);
                drawCube(XMMatrixScaling(0.14f, 0.32f, 0.14f) * XMMatrixRotationX(0.70f) * base, XMFLOAT4(0.96f, 0.48f, 0.10f, 0.0f), true);
                for (int k = 0; k < 2; ++k)
                {
                    FLOAT ang = -t * 3.8f + (FLOAT)k * 3.1415926f;
                    drawCube(
                        XMMatrixScaling(0.08f, 0.08f, 0.08f)
                        * XMMatrixTranslation(it.pos.x + cosf(ang) * 0.36f, bobY + 0.12f * cosf(ang * 2.0f), it.pos.z + sinf(ang) * 0.36f),
                        XMFLOAT4(1.00f, 0.90f, 0.42f, 0.0f), true);
                }
            }
            else if (it.type == ITEM_ART_FLOWER)
            {
                FLOAT bobY = it.pos.y + 0.16f * sinf(t * 2.6f);
                XMMATRIX base = XMMatrixRotationY(t * 1.7f) * XMMatrixTranslation(it.pos.x, bobY, it.pos.z);

                // Pale blue-white crystalline petals (Stone Flower)
                drawCube(XMMatrixScaling(0.22f, 0.22f, 0.22f) * base, XMFLOAT4(0.45f, 0.78f, 1.00f, 0.0f), true);
                for (int k = 0; k < 4; ++k)
                {
                    FLOAT ang = t * 2.2f + (FLOAT)k * 1.5708f;
                    drawCube(
                        XMMatrixScaling(0.18f, 0.08f, 0.08f)
                        * XMMatrixRotationY(-ang)
                        * XMMatrixTranslation(it.pos.x + cosf(ang) * 0.26f, bobY + 0.04f * sinf(t * 4.0f + (FLOAT)k), it.pos.z + sinf(ang) * 0.26f),
                        XMFLOAT4(0.82f, 0.94f, 1.00f, 0.0f), true);
                }
            }
            else if (it.type == ITEM_ART_FLASH)
            {
                FLOAT bobY = it.pos.y + 0.18f * sinf(t * 3.8f);
                XMMATRIX base = XMMatrixRotationZ(t * 2.5f) * XMMatrixRotationY(-t * 3.2f) * XMMatrixTranslation(it.pos.x, bobY, it.pos.z);

                // Bright electric-blue Flash sphere + rapid orbiting arcs
                drawCube(XMMatrixScaling(0.26f, 0.26f, 0.26f) * base, XMFLOAT4(0.55f, 0.90f, 1.00f, 0.0f), true);
                for (int k = 0; k < 3; ++k)
                {
                    FLOAT ang = t * 5.2f + (FLOAT)k * 2.0944f;
                    drawCube(
                        XMMatrixScaling(0.09f, 0.09f, 0.09f)
                        * XMMatrixTranslation(it.pos.x + cosf(ang) * 0.36f, bobY + 0.14f * sinf(ang * 2.0f), it.pos.z + sinf(ang) * 0.36f),
                        XMFLOAT4(0.88f, 0.98f, 1.00f, 0.0f), true);
                }
            }
            else // ITEM_MEDKIT (orange Soviet AI-2 box with white cross)
            {
                XMMATRIX boxBase = XMMatrixRotationY(it.phase * 0.8f) * XMMatrixTranslation(it.pos.x, it.pos.y, it.pos.z);
                drawCube(XMMatrixScaling(0.30f, 0.11f, 0.24f) * boxBase, XMFLOAT4(0.98f, 0.42f, 0.10f, 0.2f), false);
                // White medical cross on top
                drawCube(XMMatrixScaling(0.14f, 0.02f, 0.045f) * XMMatrixTranslation(0.0f, 0.062f, 0.0f) * boxBase, XMFLOAT4(0.96f, 0.96f, 0.94f, 0.0f), true);
                drawCube(XMMatrixScaling(0.045f, 0.02f, 0.14f) * XMMatrixTranslation(0.0f, 0.062f, 0.0f) * boxBase, XMFLOAT4(0.96f, 0.96f, 0.94f, 0.0f), true);
                // Subtle floating glint so it's readable in overcast fog
                FLOAT glintY = it.pos.y + 0.26f + 0.06f * sinf(t * 4.0f);
                drawCube(XMMatrixScaling(0.06f, 0.06f, 0.06f) * XMMatrixRotationY(t * 2.2f) * XMMatrixTranslation(it.pos.x, glintY, it.pos.z),
                    XMFLOAT4(0.36f, 0.96f, 0.46f, 0.0f), true);
            }
        }
    }

    void FillHud(Hud360::HudState& hs, const XMFLOAT3& playerPos)
    {
        // Never override Wolf / Flash Drive interaction prompt
        if (!hs.showPrompt)
        {
            int idx = FindNearestInRange(playerPos);
            if (idx >= 0)
            {
                const WorldItem& it = g_Items[idx];
                hs.showPrompt = true;
                if (it.type == ITEM_ART_MEDUSA)
                {
                    sprintf_s(hs.promptText, sizeof(hs.promptText), "[X] ВЗЯТЬ: МЕДУЗА");
                }
                else if (it.type == ITEM_ART_VYVERT)
                {
                    sprintf_s(hs.promptText, sizeof(hs.promptText), "[X] ВЗЯТЬ: ВЫВЕРТ");
                }
                else if (it.type == ITEM_ART_FLOWER)
                {
                    sprintf_s(hs.promptText, sizeof(hs.promptText), "[X] ВЗЯТЬ: КАМЕННЫЙ ЦВЕТОК");
                }
                else if (it.type == ITEM_ART_FLASH)
                {
                    sprintf_s(hs.promptText, sizeof(hs.promptText), "[X] ВЗЯТЬ: ВСПЫШКА");
                }
                else if (PlayerWeapon360::CanAddMedkit())
                {
                    sprintf_s(hs.promptText, sizeof(hs.promptText), "[X] ВЗЯТЬ: АПТЕЧКА");
                }
                else
                {
                    sprintf_s(hs.promptText, sizeof(hs.promptText), "[X] АПТЕЧКИ ПОЛНЫ (5/5)");
                }
            }
        }

        // Never override active Wolf / PDA quest dialogue
        if (!hs.showDialog && g_ToastTimer > 0.0f && g_ToastType >= 0)
        {
            hs.showDialog = true;
            if (g_ToastType == 0)
            {
                sprintf_s(hs.dialogLine1, sizeof(hs.dialogLine1), "КПК: ПОДОБРАНА АПТЕЧКА АИ-2");
                sprintf_s(hs.dialogLine2, sizeof(hs.dialogLine2), "НАЖМИТЕ [КРЕСТОВИНА ВВЕРХ] ДЛЯ ЛЕЧЕНИЯ (+45 ЗДОРОВЬЯ).");
            }
            else if (g_ToastType == 1)
            {
                sprintf_s(hs.dialogLine1, sizeof(hs.dialogLine1), "КПК: АРТЕФАКТ \"МЕДУЗА\" (+500 РУБ)");
                sprintf_s(hs.dialogLine2, sizeof(hs.dialogLine2), "РЕГЕНЕРАЦИЯ +1.5 HP/С АКТИВНА.");
            }
            else if (g_ToastType == 2)
            {
                sprintf_s(hs.dialogLine1, sizeof(hs.dialogLine1), "КПК: АРТЕФАКТ \"ВЫВЕРТ\" (+500 РУБ)");
                sprintf_s(hs.dialogLine2, sizeof(hs.dialogLine2), "ЗАЩИТА -20%% ОТ УРОНА АКТИВНА.");
            }
            else if (g_ToastType == 3)
            {
                sprintf_s(hs.dialogLine1, sizeof(hs.dialogLine1), "КПК: КАМЕННЫЙ ЦВЕТОК (+1500 РУБ)");
                sprintf_s(hs.dialogLine2, sizeof(hs.dialogLine2), "АРТЕФАКТ ЗАСЧИТАН И ОПЛАЧЕН.");
            }
            else if (g_ToastType == 4)
            {
                sprintf_s(hs.dialogLine1, sizeof(hs.dialogLine1), "КПК: АРТЕФАКТ \"ВСПЫШКА\" (+2000 РУБ)");
                sprintf_s(hs.dialogLine2, sizeof(hs.dialogLine2), "РЕДКИЙ ЭЛЕКТРО-АРТЕФАКТ ОПЛАЧЕН.");
            }
        }
    }
}
