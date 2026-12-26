#pragma once

#include <xtl.h>
#include <xboxmath.h>
#include "Engine/Physics360.h"

namespace FriendlyNPC360
{
    static const int MAX_FRIENDLIES = 4;

    enum FriendlyState
    {
        FNPC_IDLE   = 0,
        FNPC_PATROL = 1,
        FNPC_ALERT  = 2,
        FNPC_COMBAT = 3
    };

    void Reset();

    void Update(
        FLOAT dt,
        FLOAT nowSec,
        const XMFLOAT3& playerPos,
        bool playerJustFired
    );

    void Render(FLOAT nowSec, DrawCubeCallback drawCube);
    int  GetCount();
}
