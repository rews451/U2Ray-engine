#pragma once

#include <xtl.h>
#include <xboxmath.h>
#include "Engine/Physics360.h"
#include "Engine/Hud360.h"

namespace Quest360
{
    enum QuestStage
    {
        STAGE_TALK_WOLF_START = 0,
        STAGE_CLEAR_ATP       = 1,
        STAGE_TAKE_FLASH      = 2,
        STAGE_RETURN_WOLF     = 3,
        STAGE_CREDITS         = 4
    };

    void       Reset();
    QuestStage GetStage();
    bool       IsDialogActive();
    bool       HasActivePrompt(const XMFLOAT3& playerPos);

    void Update(FLOAT dt, FLOAT nowSec, const XMFLOAT3& playerPos, bool interactPressed);
    void UpdateCredits(FLOAT dt);
    void Render(FLOAT nowSec, DrawCubeCallback drawCube);
    void FillHud(Hud360::HudState& hs, bool inCredits, const XMFLOAT3& playerPos, FLOAT playerYaw);
}
