#pragma once

#include <xtl.h>
#include <xboxmath.h>
#include "Engine/Physics360.h"
#include "Engine/Hud360.h"

namespace Items360
{
    static const int MAX_ITEMS = 12;

    enum ItemType
    {
        ITEM_MEDKIT     = 0,
        ITEM_ART_MEDUSA = 1,
        ITEM_ART_VYVERT = 2,
        ITEM_ART_FLOWER = 3,
        ITEM_ART_FLASH  = 4
    };

    void Reset();
    void Update(FLOAT dt, FLOAT nowSec, const XMFLOAT3& playerPos, bool allowInteract);
    void Render(FLOAT nowSec, DrawCubeCallback drawCube);
    void FillHud(Hud360::HudState& hs, const XMFLOAT3& playerPos);
}
