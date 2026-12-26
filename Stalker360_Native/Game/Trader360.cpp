// ============================================================================
// Trader360.cpp — Sidorovich Bunker Trader NPC & Pause-Style Trade Menu
// - Procedural Sidorovich behind wooden counter at bunker entrance alcove
//   (-8.65, 0.0, -4.00), facing East under bunker_lamp (-8.40, 2.25, -4.00)
// - Zero heap allocations (fixed state, C++98, UTF-8 without BOM)
// - Controls: [X] open, D-Pad Up/Down select, [A] buy/sell, [B]/[X]/[Start] close
// ============================================================================

#include <xtl.h>
#include <xboxmath.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "Game/Trader360.h"
#include "Game/PlayerWeapon360.h"
#include "Engine/Input360.h"
#include "Engine/Audio360.h"
#include "Engine/Log360.h"

namespace Trader360
{
    static const FLOAT SID_X          = -92.65f;
    static const FLOAT SID_Z          = -18.00f;
    static const FLOAT SID_IDLE_YAW   =  1.5708f; // Facing East (+X) out of bunker
    static const FLOAT COUNTER_X      = -91.85f;
    static const FLOAT COUNTER_Z      = -18.00f;
    static const FLOAT INTERACT_RANGE =  3.40f;
    static const int   MENU_ITEM_COUNT = 5;

    static bool  g_MenuOpen      = false;
    static int   g_SelectedIdx   = 0;
    static FLOAT g_HeadYaw       = 0.0f;
    static bool  g_StatusError   = false;
    static char  g_StatusText[128];

    static FLOAT ClampF(FLOAT v, FLOAT lo, FLOAT hi)
    {
        return (v < lo) ? lo : ((v > hi) ? hi : v);
    }

    static FLOAT WrapAngleDelta(FLOAT a)
    {
        while (a >  3.1415926f) a -= 6.2831853f;
        while (a < -3.1415926f) a += 6.2831853f;
        return a;
    }

    static FLOAT DistXZ(const XMFLOAT3& playerPos, FLOAT tx, FLOAT tz)
    {
        FLOAT dx = tx - playerPos.x;
        FLOAT dz = tz - playerPos.z;
        return sqrtf(dx * dx + dz * dz);
    }

    static void SetStatus(const char* msg, bool isError)
    {
        g_StatusError = isError;
        sprintf_s(g_StatusText, sizeof(g_StatusText), "%s", msg);
    }

    void Reset()
    {
        g_MenuOpen    = false;
        g_SelectedIdx = 0;
        g_HeadYaw     = 0.0f;
        SetStatus("СИДОРОВИЧ: НУ, ЧТО ПРИНЁС, МЕЧЕНЫЙ?", false);
    }

    bool IsMenuOpen()
    {
        return g_MenuOpen;
    }

    bool HasActivePrompt(const XMFLOAT3& playerPos)
    {
        if (g_MenuOpen) return false;
        return (DistXZ(playerPos, COUNTER_X, COUNTER_Z) <= INTERACT_RANGE);
    }

    void UpdateWorld(FLOAT dt, FLOAT nowSec, const XMFLOAT3& playerPos, bool allowInteract)
    {
        (void)nowSec;
        FLOAT dist = DistXZ(playerPos, SID_X, SID_Z);

        // Smooth head tracking toward player when approaching the bunker counter
        FLOAT desiredHeadYaw = 0.0f;
        if (dist < 7.5f && dist > 0.1f)
        {
            FLOAT toPlayer = atan2f(playerPos.x - SID_X, playerPos.z - SID_Z);
            desiredHeadYaw = ClampF(WrapAngleDelta(toPlayer - SID_IDLE_YAW), -0.55f, 0.55f);
        }
        g_HeadYaw += (desiredHeadYaw - g_HeadYaw) * (1.0f - expf(-6.5f * dt));

        if (allowInteract && !g_MenuOpen && DistXZ(playerPos, COUNTER_X, COUNTER_Z) <= INTERACT_RANGE)
        {
            g_MenuOpen    = true;
            g_SelectedIdx = 0;
            SetStatus("СИДОРОВИЧ: НУ, ЧТО ПРИНЁС, МЕЧЕНЫЙ?", false);
            Audio360::PlayFlashlightClick();
            Log360::Write("[TRADER] Opened Sidorovich trade menu (RUB=%d)", PlayerWeapon360::GetRubles());
        }
    }

    static void ExecuteSelectedTransaction()
    {
        switch (g_SelectedIdx)
        {
            case 0: // Buy AK-74 ammo (+30) — 400 RUB
                if (PlayerWeapon360::SpendRubles(400))
                {
                    PlayerWeapon360::AddAkAmmo(30);
                    Audio360::PlayPickup();
                    SetStatus("СИДОРОВИЧ: ХОРОШИЙ ТОВАР! +30 АК-74", false);
                    Log360::Write("[TRADER] Bought AK-74 x30 (-400 RUB, bal=%d)", PlayerWeapon360::GetRubles());
                }
                else
                {
                    Audio360::PlayDryFire();
                    SetStatus("НЕ ХВАТАЕТ РУБЛЕЙ", true);
                }
                break;

            case 1: // Buy BM-16 buckshot (+8) — 300 RUB
                if (PlayerWeapon360::SpendRubles(300))
                {
                    PlayerWeapon360::AddBmAmmo(8);
                    Audio360::PlayPickup();
                    SetStatus("СИДОРОВИЧ: ХОРОШИЙ ТОВАР! +8 КАРТЕЧИ", false);
                    Log360::Write("[TRADER] Bought BM-16 x8 (-300 RUB, bal=%d)", PlayerWeapon360::GetRubles());
                }
                else
                {
                    Audio360::PlayDryFire();
                    SetStatus("НЕ ХВАТАЕТ РУБЛЕЙ", true);
                }
                break;

            case 2: // Buy AI-2 medkit (+1) — 500 RUB (max 5)
                if (!PlayerWeapon360::CanAddMedkit())
                {
                    Audio360::PlayDryFire();
                    SetStatus("АПТЕЧЕК МАКСИМУМ", true);
                }
                else if (PlayerWeapon360::SpendRubles(500))
                {
                    PlayerWeapon360::AddMedkit();
                    Audio360::PlayPickup();
                    SetStatus("СИДОРОВИЧ: АПТЕЧКА ПРИГОДИТСЯ!", false);
                    Log360::Write("[TRADER] Bought AI-2 Medkit (-500 RUB, medkits=%d, bal=%d)",
                        PlayerWeapon360::GetMedkitCount(), PlayerWeapon360::GetRubles());
                }
                else
                {
                    Audio360::PlayDryFire();
                    SetStatus("НЕ ХВАТАЕТ РУБЛЕЙ", true);
                }
                break;

            case 3: // Sell Artifact Medusa (+1500 RUB)
                if (PlayerWeapon360::HasArtifactMedusa())
                {
                    PlayerWeapon360::SetArtifactMedusa(false);
                    PlayerWeapon360::AddRubles(1500);
                    Audio360::PlayPickup();
                    SetStatus("СИДОРОВИЧ: ХОРОШИЙ ТОВАР! +1500 РУБ", false);
                    Log360::Write("[TRADER] Sold MEDUSA (+1500 RUB, bal=%d)", PlayerWeapon360::GetRubles());
                }
                else
                {
                    Audio360::PlayDryFire();
                    SetStatus("НЕТ В НАЛИЧИИ", true);
                }
                break;

            case 4: // Sell Artifact Vyvert (+1800 RUB)
                if (PlayerWeapon360::HasArtifactVyvert())
                {
                    PlayerWeapon360::SetArtifactVyvert(false);
                    PlayerWeapon360::AddRubles(1800);
                    Audio360::PlayPickup();
                    SetStatus("СИДОРОВИЧ: ХОРОШИЙ ТОВАР! +1800 РУБ", false);
                    Log360::Write("[TRADER] Sold VYVERT (+1800 RUB, bal=%d)", PlayerWeapon360::GetRubles());
                }
                else
                {
                    Audio360::PlayDryFire();
                    SetStatus("НЕТ В НАЛИЧИИ", true);
                }
                break;
        }
    }

    void UpdateMenu(FLOAT dt)
    {
        (void)dt;
        if (!g_MenuOpen) return;

        if (Input360::IsPressed(XINPUT_GAMEPAD_B)
            || Input360::IsPressed(XINPUT_GAMEPAD_X)
            || Input360::IsPressed(XINPUT_GAMEPAD_START))
        {
            g_MenuOpen = false;
            Audio360::PlayFlashlightClick();
            Log360::Write("[TRADER] Closed trade menu.");
            return;
        }

        if (Input360::IsPressed(XINPUT_GAMEPAD_DPAD_UP))
        {
            g_SelectedIdx = (g_SelectedIdx + MENU_ITEM_COUNT - 1) % MENU_ITEM_COUNT;
            Audio360::PlayFlashlightClick();
        }
        else if (Input360::IsPressed(XINPUT_GAMEPAD_DPAD_DOWN))
        {
            g_SelectedIdx = (g_SelectedIdx + 1) % MENU_ITEM_COUNT;
            Audio360::PlayFlashlightClick();
        }
        else if (Input360::IsPressed(XINPUT_GAMEPAD_A))
        {
            ExecuteSelectedTransaction();
        }
    }

    void Render(FLOAT nowSec, DrawCubeCallback drawCube)
    {
        if (drawCube == NULL) return;

        // 1. Wooden trading counter at bunker entrance alcove
        const XMFLOAT4 woodDark(0.36f, 0.27f, 0.19f, 0.5f);
        const XMFLOAT4 woodTop(0.50f, 0.38f, 0.26f, 0.4f);
        const XMFLOAT4 crateOlive(0.28f, 0.34f, 0.22f, 0.4f);
        const XMFLOAT4 tinCol(0.62f, 0.60f, 0.54f, 0.25f);
        const XMFLOAT4 lampGlow(1.00f, 0.78f, 0.34f, 0.0f);

        XMMATRIX cBase = XMMatrixTranslation(COUNTER_X, 0.0f, COUNTER_Z);
        drawCube(XMMatrixScaling(0.58f, 0.90f, 1.60f) * XMMatrixTranslation(0.0f, 0.45f, 0.0f) * cBase, woodDark, false);
        drawCube(XMMatrixScaling(0.68f, 0.07f, 1.72f) * XMMatrixTranslation(0.0f, 0.935f, 0.0f) * cBase, woodTop, false);
        // Props on counter: small ammo box, tin can & warm desk lamp/radio
        drawCube(XMMatrixScaling(0.30f, 0.16f, 0.22f) * XMMatrixRotationY(0.25f) * XMMatrixTranslation(0.04f, 1.05f, -0.52f) * cBase, crateOlive, false);
        drawCube(XMMatrixScaling(0.11f, 0.12f, 0.11f) * XMMatrixTranslation(-0.08f, 1.03f, -0.22f) * cBase, tinCol, false);
        drawCube(XMMatrixScaling(0.18f, 0.16f, 0.22f) * XMMatrixTranslation(-0.10f, 1.05f,  0.56f) * cBase, XMFLOAT4(0.22f, 0.24f, 0.22f, 0.3f), false);
        drawCube(XMMatrixScaling(0.08f, 0.08f, 0.08f) * XMMatrixTranslation( 0.00f, 1.09f,  0.56f) * cBase, lampGlow, true);

        // 2. Procedural Sidorovich behind counter (breathing + head tracking)
        FLOAT breath      = sinf(nowSec * 1.9f);
        FLOAT breathY     = breath * 0.015f;
        FLOAT breathPitch = breath * 0.022f;

        const XMFLOAT4 sweater(0.36f, 0.34f, 0.26f, 0.5f);
        const XMFLOAT4 vestBrown(0.28f, 0.22f, 0.17f, 0.5f);
        const XMFLOAT4 pants(0.20f, 0.21f, 0.22f, 0.5f);
        const XMFLOAT4 skin(0.80f, 0.62f, 0.48f, 0.18f);
        const XMFLOAT4 hairGrey(0.42f, 0.40f, 0.38f, 0.4f);

        XMMATRIX root = XMMatrixRotationY(SID_IDLE_YAW) * XMMatrixTranslation(SID_X, 0.0f, SID_Z);

        // Planted sturdy legs (behind counter)
        drawCube(XMMatrixScaling(0.21f, 0.74f, 0.22f) * XMMatrixTranslation(-0.14f, 0.37f, 0.0f) * root, pants, false);
        drawCube(XMMatrixScaling(0.21f, 0.74f, 0.22f) * XMMatrixTranslation( 0.14f, 0.37f, 0.0f) * root, pants, false);

        // Stocky breathing upper torso & vest
        XMMATRIX upper = XMMatrixRotationX(breathPitch) * XMMatrixTranslation(0.0f, 1.08f + breathY, 0.0f) * root;
        drawCube(XMMatrixScaling(0.56f, 0.66f, 0.38f) * upper, sweater, false);
        drawCube(XMMatrixScaling(0.58f, 0.40f, 0.40f) * XMMatrixTranslation(0.0f, -0.02f, 0.01f) * upper, vestBrown, false);

        // Shoulders & forearms resting slightly forward toward counter
        FLOAT armSway = breath * 0.03f;
        XMMATRIX armL = XMMatrixTranslation(0.0f, -0.22f, 0.0f) * XMMatrixRotationX(-0.52f + armSway) * XMMatrixTranslation(-0.34f, 0.20f, 0.08f) * upper;
        XMMATRIX armR = XMMatrixTranslation(0.0f, -0.22f, 0.0f) * XMMatrixRotationX(-0.52f - armSway) * XMMatrixTranslation( 0.34f, 0.20f, 0.08f) * upper;
        drawCube(XMMatrixScaling(0.16f, 0.50f, 0.16f) * armL, sweater, false);
        drawCube(XMMatrixScaling(0.16f, 0.50f, 0.16f) * armR, sweater, false);

        // Head tracking player
        XMMATRIX headMat = XMMatrixRotationX(-breathPitch * 0.5f) * XMMatrixRotationY(g_HeadYaw) * XMMatrixTranslation(0.0f, 0.49f, 0.02f) * upper;
        drawCube(XMMatrixScaling(0.30f, 0.31f, 0.30f) * headMat, skin, false);
        drawCube(XMMatrixScaling(0.31f, 0.10f, 0.31f) * XMMatrixTranslation(0.0f, 0.12f, -0.02f) * headMat, hairGrey, false);
    }

    void FillHud(Hud360::HudState& hs, const XMFLOAT3& playerPos)
    {
        hs.tradeMenuOpen    = g_MenuOpen;
        hs.tradeSelected    = g_SelectedIdx;
        hs.tradeStatusError = g_StatusError;
        sprintf_s(hs.tradeStatus, sizeof(hs.tradeStatus), "%s", g_StatusText);

        // Prompt only shown when trade menu is closed and Wolf / Flash Drive has no active prompt
        if (!g_MenuOpen && !hs.showPrompt)
        {
            if (DistXZ(playerPos, COUNTER_X, COUNTER_Z) <= INTERACT_RANGE)
            {
                hs.showPrompt = true;
                sprintf_s(hs.promptText, sizeof(hs.promptText), "[X] ТОРГОВАТЬ С СИДОРОВИЧЕМ");
            }
        }
    }
}
