#pragma once

#include <xtl.h>
#include <xboxmath.h>
#include "Engine/Physics360.h"
#include "Engine/Hud360.h"

namespace Trader360
{
    void Reset();
    bool IsMenuOpen();
    bool HasActivePrompt(const XMFLOAT3& playerPos);

    void UpdateWorld(FLOAT dt, FLOAT nowSec, const XMFLOAT3& playerPos, bool allowInteract);
    void UpdateMenu(FLOAT dt);
    void Render(FLOAT nowSec, DrawCubeCallback drawCube);
    void FillHud(Hud360::HudState& hs, const XMFLOAT3& playerPos);
}
