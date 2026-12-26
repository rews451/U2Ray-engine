// ============================================================================
// Quest360.cpp — Cordon Story Mission State Machine (Zero-Alloc, C++98)
// - Wolf NPC at Rookie Village campfire (-63.20, 0.0, -24.50)
// - Clear ATP bandits (77.0, 28.0, radius 18.0m) -> Pick up Flash Drive (79.5, 1.08, 17.5)
// - Return to Wolf -> Scrolling Credits + Replay
// ============================================================================

#include <xtl.h>
#include <xboxmath.h>
#include <math.h>
#include <stdio.h>
#include "Game/Quest360.h"
#include "Game/Enemies360.h"
#include "Game/PlayerWeapon360.h"
#include "Engine/Audio360.h"
#include "Engine/Log360.h"

namespace Quest360
{
    static const FLOAT WOLF_X              = -63.20f;
    static const FLOAT WOLF_Z              = -24.50f;
    static const FLOAT WOLF_IDLE_YAW       = 1.95f;
    static const FLOAT WOLF_INTERACT_RANGE = 3.5f;

    static const FLOAT ATP_CENTER_X        = 77.0f;
    static const FLOAT ATP_CENTER_Z        = 28.0f;
    static const FLOAT ATP_BANDIT_RADIUS   = 18.0f;

    static const FLOAT FLASH_X             = 79.5f;
    static const FLOAT FLASH_Y             = 1.08f;
    static const FLOAT FLASH_Z             = 17.5f;
    static const FLOAT FLASH_PICKUP_RANGE  = 3.0f;

    static const FLOAT CREDITS_START_Y     = 760.0f;
    static const FLOAT CREDITS_SCROLL_SPD  = 38.0f;
    static const FLOAT CREDITS_LOOP_Y      = -640.0f;

    static QuestStage g_Stage          = STAGE_TALK_WOLF_START;
    static FLOAT      g_WolfYaw        = WOLF_IDLE_YAW;
    static FLOAT      g_WolfHeadYaw    = 0.0f;
    static FLOAT      g_WolfTalkBlend  = 0.0f;
    static FLOAT      g_DialogTimer    = 0.0f;
    static int        g_DialogId       = 0; // 0=none, 1=talkStart, 2=atpClear, 3=flashGot
    static int        g_AtpLeft        = 2;
    static FLOAT      g_CreditsScrollY = CREDITS_START_Y;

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

    static FLOAT DistXZ(const XMFLOAT3& a, FLOAT tx, FLOAT tz)
    {
        FLOAT dx = tx - a.x;
        FLOAT dz = tz - a.z;
        return sqrtf(dx * dx + dz * dz);
    }

    static const char* GetRelDirection(const XMFLOAT3& playerPos, FLOAT playerYaw, FLOAT tx, FLOAT tz)
    {
        FLOAT dx = tx - playerPos.x;
        FLOAT dz = tz - playerPos.z;
        FLOAT lenSq = dx * dx + dz * dz;
        if (lenSq < 0.01f) return "РЯДОМ";
        FLOAT invLen = 1.0f / sqrtf(lenSq);
        dx *= invLen;
        dz *= invLen;

        FLOAT fwdX   = sinf(playerYaw);
        FLOAT fwdZ   = cosf(playerYaw);
        FLOAT rightX = cosf(playerYaw);
        FLOAT rightZ = -sinf(playerYaw);

        FLOAT dotFwd   = dx * fwdX + dz * fwdZ;
        FLOAT dotRight = dx * rightX + dz * rightZ;

        if (fabsf(dotFwd) >= fabsf(dotRight))
        {
            return (dotFwd >= 0.0f) ? "ВПЕРЕДИ" : "СЗАДИ";
        }
        return (dotRight >= 0.0f) ? "СПРАВА" : "СЛЕВА";
    }

    void Reset()
    {
        g_Stage          = STAGE_TALK_WOLF_START;
        g_WolfYaw        = WOLF_IDLE_YAW;
        g_WolfHeadYaw    = 0.0f;
        g_WolfTalkBlend  = 0.0f;
        g_DialogTimer    = 0.0f;
        g_DialogId       = 0;
        g_AtpLeft        = Enemies360::GetAliveBanditCountNearHome(ATP_CENTER_X, ATP_CENTER_Z, ATP_BANDIT_RADIUS);
        g_CreditsScrollY = CREDITS_START_Y;
        Log360::Write("[QUEST] Cordon mission reset (STAGE_TALK_WOLF_START, ATP bandits=%d)", g_AtpLeft);
    }

    QuestStage GetStage()
    {
        return g_Stage;
    }

    bool IsDialogActive()
    {
        return (g_DialogTimer > 0.0f && g_DialogId > 0);
    }

    bool HasActivePrompt(const XMFLOAT3& playerPos)
    {
        if (g_Stage == STAGE_TALK_WOLF_START || g_Stage == STAGE_RETURN_WOLF)
        {
            return (DistXZ(playerPos, WOLF_X, WOLF_Z) <= WOLF_INTERACT_RANGE);
        }
        if (g_Stage == STAGE_TAKE_FLASH)
        {
            return (DistXZ(playerPos, FLASH_X, FLASH_Z) <= FLASH_PICKUP_RANGE);
        }
        return false;
    }

    void Update(FLOAT dt, FLOAT nowSec, const XMFLOAT3& playerPos, bool interactPressed)
    {
        (void)nowSec;

        if (g_DialogTimer > 0.0f)
        {
            g_DialogTimer -= dt;
            if (g_DialogTimer < 0.0f) g_DialogTimer = 0.0f;
        }

        FLOAT distWolf  = DistXZ(playerPos, WOLF_X, WOLF_Z);
        FLOAT distFlash = DistXZ(playerPos, FLASH_X, FLASH_Z);

        // Turn Wolf politely toward player when nearby, else face campfire
        FLOAT desiredYaw = WOLF_IDLE_YAW;
        if (distWolf < 6.0f && distWolf > 0.1f)
        {
            desiredYaw = atan2f(playerPos.x - WOLF_X, playerPos.z - WOLF_Z);
        }
        g_WolfYaw += WrapAngleDelta(desiredYaw - g_WolfYaw) * (1.0f - expf(-4.5f * dt));

        // Subtle head tracking toward player when slightly farther away
        FLOAT desiredHeadYaw = 0.0f;
        if (distWolf < 8.5f && distWolf > 0.1f)
        {
            FLOAT toPlayerYaw = atan2f(playerPos.x - WOLF_X, playerPos.z - WOLF_Z);
            desiredHeadYaw = ClampF(WrapAngleDelta(toPlayerYaw - g_WolfYaw), -0.48f, 0.48f);
        }
        g_WolfHeadYaw += (desiredHeadYaw - g_WolfHeadYaw) * (1.0f - expf(-7.0f * dt));

        FLOAT talkTarget = (IsDialogActive() && distWolf < 6.5f) ? 1.0f : 0.0f;
        g_WolfTalkBlend += (talkTarget - g_WolfTalkBlend) * (1.0f - expf(-8.0f * dt));

        if (g_Stage == STAGE_TALK_WOLF_START)
        {
            if (distWolf <= WOLF_INTERACT_RANGE && interactPressed)
            {
                g_Stage       = STAGE_CLEAR_ATP;
                g_DialogId    = 1;
                g_DialogTimer = 5.5f;
                g_AtpLeft     = Enemies360::GetAliveBanditCountNearHome(ATP_CENTER_X, ATP_CENTER_Z, ATP_BANDIT_RADIUS);
                Audio360::PlayFlashlightClick();
                Log360::Write("[QUEST] -> STAGE_CLEAR_ATP (ATP bandits=%d)", g_AtpLeft);
            }
        }
        else if (g_Stage == STAGE_CLEAR_ATP)
        {
            g_AtpLeft = Enemies360::GetAliveBanditCountNearHome(ATP_CENTER_X, ATP_CENTER_Z, ATP_BANDIT_RADIUS);
            if (g_AtpLeft <= 0)
            {
                g_Stage       = STAGE_TAKE_FLASH;
                g_DialogId    = 2;
                g_DialogTimer = 5.5f;
                Audio360::PlayHitMarker();
                Log360::Write("[QUEST] -> STAGE_TAKE_FLASH");
            }
        }
        else if (g_Stage == STAGE_TAKE_FLASH)
        {
            if (distFlash <= FLASH_PICKUP_RANGE && interactPressed)
            {
                g_Stage       = STAGE_RETURN_WOLF;
                g_DialogId    = 3;
                g_DialogTimer = 5.5f;
                Audio360::PlayReload();
                Log360::Write("[QUEST] -> STAGE_RETURN_WOLF");
            }
        }
        else if (g_Stage == STAGE_RETURN_WOLF)
        {
            if (distWolf <= WOLF_INTERACT_RANGE && interactPressed)
            {
                g_Stage          = STAGE_CREDITS;
                g_DialogId       = 0;
                g_DialogTimer    = 0.0f;
                g_CreditsScrollY = CREDITS_START_Y;
                PlayerWeapon360::AddRubles(1000);
                Audio360::PlayHeadshot();
                Log360::Write("[QUEST] -> STAGE_CREDITS (Mission Complete, +1000 RUB, total=%d)", PlayerWeapon360::GetRubles());
                Log360::Flush();
            }
        }
    }

    void UpdateCredits(FLOAT dt)
    {
        g_CreditsScrollY -= CREDITS_SCROLL_SPD * dt;
        if (g_CreditsScrollY < CREDITS_LOOP_Y)
        {
            g_CreditsScrollY = CREDITS_START_Y;
        }
    }

    static void RenderWolfNPC(FLOAT nowSec, DrawCubeCallback drawCube)
    {
        XMMATRIX root = XMMatrixRotationY(g_WolfYaw) * XMMatrixTranslation(WOLF_X, 0.0f, WOLF_Z);

        const XMFLOAT4 suitOlive(0.28f, 0.34f, 0.22f, 0.35f);
        const XMFLOAT4 suitDark(0.16f, 0.17f, 0.15f, 0.35f);
        const XMFLOAT4 skinMask(0.42f, 0.34f, 0.28f, 0.20f);
        const XMFLOAT4 packTan(0.48f, 0.42f, 0.28f, 0.35f);
        const XMFLOAT4 gunMetal(0.14f, 0.14f, 0.15f, 0.30f);

        // Breathing & subtle dialogue gestures
        FLOAT breath      = sinf(nowSec * 2.1f);
        FLOAT breathY     = breath * 0.016f;
        FLOAT breathPitch = breath * 0.024f;
        FLOAT talkNod     = g_WolfTalkBlend * sinf(nowSec * 5.2f) * 0.06f;
        FLOAT talkArm     = g_WolfTalkBlend * sinf(nowSec * 4.0f) * 0.16f;

        // Boots & legs (planted on ground)
        drawCube(XMMatrixScaling(0.18f, 0.78f, 0.20f) * XMMatrixTranslation(-0.12f, 0.39f, 0.0f) * root, suitDark, false);
        drawCube(XMMatrixScaling(0.18f, 0.78f, 0.20f) * XMMatrixTranslation( 0.12f, 0.39f, 0.0f) * root, suitDark, false);

        // Breathing upper torso hierarchy
        XMMATRIX upper = XMMatrixRotationX(breathPitch) * XMMatrixTranslation(0.0f, 1.12f + breathY, 0.0f) * root;
        // Sunrise jacket torso
        drawCube(XMMatrixScaling(0.46f, 0.68f, 0.28f) * upper, suitOlive, false);
        // Tactical chest harness & tan backpack
        drawCube(XMMatrixScaling(0.48f, 0.24f, 0.31f) * XMMatrixTranslation(0.0f, -0.04f, 0.0f) * upper, suitDark, false);
        drawCube(XMMatrixScaling(0.36f, 0.48f, 0.18f) * XMMatrixTranslation(0.0f,  0.04f, -0.22f) * upper, packTan, false);
        // Slung AK on back
        drawCube(XMMatrixScaling(0.07f, 0.78f, 0.09f) * XMMatrixRotationZ(0.42f) * XMMatrixTranslation(0.05f, 0.12f, -0.32f) * upper, gunMetal, false);

        // Hood & face (head tracking + dialogue nod)
        XMMATRIX headMat = XMMatrixRotationX(talkNod - breathPitch * 0.6f) * XMMatrixRotationY(g_WolfHeadYaw) * XMMatrixTranslation(0.0f, 0.50f, -0.02f) * upper;
        drawCube(XMMatrixScaling(0.30f, 0.32f, 0.30f) * headMat, suitOlive, false);
        drawCube(XMMatrixScaling(0.22f, 0.22f, 0.08f) * XMMatrixTranslation(0.0f, 0.0f, 0.14f) * headMat, skinMask, false);

        // Shoulder-pivoted arms with gentle breathing sway & talking gesture
        FLOAT armPitchL = -0.14f + breath * 0.04f - talkArm;
        FLOAT armPitchR = -0.14f - breath * 0.03f + talkArm * 0.8f;
        XMMATRIX armL = XMMatrixTranslation(0.0f, -0.24f, 0.0f) * XMMatrixRotationX(armPitchL) * XMMatrixTranslation(-0.30f, 0.24f, 0.04f) * upper;
        XMMATRIX armR = XMMatrixTranslation(0.0f, -0.24f, 0.0f) * XMMatrixRotationX(armPitchR) * XMMatrixTranslation( 0.30f, 0.24f, 0.04f) * upper;
        drawCube(XMMatrixScaling(0.13f, 0.56f, 0.14f) * armL, suitOlive, false);
        drawCube(XMMatrixScaling(0.13f, 0.56f, 0.14f) * armR, suitOlive, false);

        // Glowing quest indicator above Wolf's head when waiting for talk/turn-in
        if (g_Stage == STAGE_TALK_WOLF_START || g_Stage == STAGE_RETURN_WOLF)
        {
            FLOAT bobY  = 2.24f + 0.10f * sinf(nowSec * 3.2f);
            FLOAT spinY = nowSec * 1.8f;
            XMFLOAT4 questGlow = (g_Stage == STAGE_RETURN_WOLF)
                ? XMFLOAT4(0.30f, 1.00f, 0.42f, 0.0f)
                : XMFLOAT4(1.00f, 0.82f, 0.24f, 0.0f);
            drawCube(
                XMMatrixScaling(0.16f, 0.16f, 0.16f) * XMMatrixRotationY(spinY) * XMMatrixTranslation(0.0f, bobY, 0.0f) * root,
                questGlow,
                true);
        }
    }

    static void RenderFlashDriveMarker(FLOAT nowSec, DrawCubeCallback drawCube)
    {
        if (g_Stage != STAGE_TAKE_FLASH) return;

        FLOAT bobY = FLASH_Y + 0.10f * sinf(nowSec * 4.0f);
        FLOAT spin = nowSec * 2.4f;
        XMMATRIX base = XMMatrixRotationY(spin) * XMMatrixTranslation(FLASH_X, bobY, FLASH_Z);

        // Bright cyan-amber drive body + glowing beacon spire so it stands out on the crate
        drawCube(XMMatrixScaling(0.24f, 0.09f, 0.42f) * base, XMFLOAT4(0.22f, 0.94f, 1.00f, 0.0f), true);
        drawCube(XMMatrixScaling(0.10f, 0.06f, 0.14f) * XMMatrixTranslation(0.0f, 0.0f, 0.26f) * base, XMFLOAT4(1.00f, 0.86f, 0.28f, 0.0f), true);
        drawCube(XMMatrixScaling(0.06f, 0.52f, 0.06f) * XMMatrixTranslation(0.0f, 0.36f, 0.0f) * base, XMFLOAT4(0.28f, 0.96f, 0.88f, 0.0f), true);
    }

    void Render(FLOAT nowSec, DrawCubeCallback drawCube)
    {
        RenderWolfNPC(nowSec, drawCube);
        RenderFlashDriveMarker(nowSec, drawCube);
    }

    void FillHud(Hud360::HudState& hs, bool inCredits, const XMFLOAT3& playerPos, FLOAT playerYaw)
    {
        hs.questActive    = true;
        hs.showCredits    = inCredits || (g_Stage == STAGE_CREDITS);
        hs.creditsScrollY = g_CreditsScrollY;
        hs.showPrompt     = false;
        hs.showDialog     = false;
        hs.questTitle[0]    = '\0';
        hs.questDistText[0] = '\0';
        hs.promptText[0]    = '\0';
        hs.dialogLine1[0]   = '\0';
        hs.dialogLine2[0]   = '\0';

        if (hs.showCredits)
        {
            return;
        }

        FLOAT distWolf  = DistXZ(playerPos, WOLF_X, WOLF_Z);
        FLOAT distFlash = DistXZ(playerPos, FLASH_X, FLASH_Z);
        FLOAT distAtp   = DistXZ(playerPos, ATP_CENTER_X, ATP_CENTER_Z);

        if (g_Stage == STAGE_TALK_WOLF_START)
        {
            sprintf_s(hs.questTitle, sizeof(hs.questTitle), "ЗАДАЧА: ПОГОВОРИТЬ С ВОЛКОМ");
            sprintf_s(hs.questDistText, sizeof(hs.questDistText), "%dМ - %s (КОСТЁР)",
                (int)(distWolf + 0.5f), GetRelDirection(playerPos, playerYaw, WOLF_X, WOLF_Z));
            if (distWolf <= WOLF_INTERACT_RANGE)
            {
                hs.showPrompt = true;
                sprintf_s(hs.promptText, sizeof(hs.promptText), "[X] ПОГОВОРИТЬ С ВОЛКОМ");
            }
        }
        else if (g_Stage == STAGE_CLEAR_ATP)
        {
            sprintf_s(hs.questTitle, sizeof(hs.questTitle), "ЗАДАЧА: ЗАЧИСТИТЬ АТП (ОСТАЛОСЬ: %d)", g_AtpLeft);
            sprintf_s(hs.questDistText, sizeof(hs.questDistText), "%dМ - %s (АТП)",
                (int)(distAtp + 0.5f), GetRelDirection(playerPos, playerYaw, ATP_CENTER_X, ATP_CENTER_Z));
        }
        else if (g_Stage == STAGE_TAKE_FLASH)
        {
            sprintf_s(hs.questTitle, sizeof(hs.questTitle), "ЗАДАЧА: ЗАБРАТЬ ФЛЕШКУ ШУСТРОГО");
            sprintf_s(hs.questDistText, sizeof(hs.questDistText), "%dМ - %s (ЯЩИК НА АТП)",
                (int)(distFlash + 0.5f), GetRelDirection(playerPos, playerYaw, FLASH_X, FLASH_Z));
            if (distFlash <= FLASH_PICKUP_RANGE)
            {
                hs.showPrompt = true;
                sprintf_s(hs.promptText, sizeof(hs.promptText), "[X] ВЗЯТЬ ФЛЕШКУ");
            }
        }
        else if (g_Stage == STAGE_RETURN_WOLF)
        {
            sprintf_s(hs.questTitle, sizeof(hs.questTitle), "ЗАДАЧА: ВЕРНУТЬСЯ К ВОЛКУ");
            sprintf_s(hs.questDistText, sizeof(hs.questDistText), "%dМ - %s (КОСТЁР)",
                (int)(distWolf + 0.5f), GetRelDirection(playerPos, playerYaw, WOLF_X, WOLF_Z));
            if (distWolf <= WOLF_INTERACT_RANGE)
            {
                hs.showPrompt = true;
                sprintf_s(hs.promptText, sizeof(hs.promptText), "[X] СДАТЬ ЗАДАНИЕ");
            }
        }

        if (g_DialogTimer > 0.0f && g_DialogId > 0)
        {
            hs.showDialog = true;
            if (g_DialogId == 1)
            {
                sprintf_s(hs.dialogLine1, sizeof(hs.dialogLine1), "ВОЛК: БАНДИТЫ ЗАНЯЛИ АТП И СХВАТИЛИ ШУСТРОГО.");
                sprintf_s(hs.dialogLine2, sizeof(hs.dialogLine2), "ЗАЧИСТЬ ДВОР И ЗАБЕРИ ФЛЕШКУ, В ДОЛГУ НЕ ОСТАНУСЬ!");
            }
            else if (g_DialogId == 2)
            {
                sprintf_s(hs.dialogLine1, sizeof(hs.dialogLine1), "КПК: АТП ЗАЧИЩЕНО! БАНДИТЫ ЛИКВИДИРОВАНЫ.");
                sprintf_s(hs.dialogLine2, sizeof(hs.dialogLine2), "ЗАБЕРИ ФЛЕШКУ ШУСТРОГО С ЯЩИКА ВО ДВОРЕ.");
            }
            else if (g_DialogId == 3)
            {
                sprintf_s(hs.dialogLine1, sizeof(hs.dialogLine1), "КПК: ФЛЕШКА ШУСТРОГО ПОЛУЧЕНА.");
                sprintf_s(hs.dialogLine2, sizeof(hs.dialogLine2), "ВЕРНИСЬ К ВОЛКУ У КОСТРА ЗА НАГРАДОЙ.");
            }
        }
    }
}
