#pragma once

#include <xtl.h>
#include <xboxmath.h>
#include "Engine/Physics360.h"

namespace Anomalies360
{
    static const int MAX_ANOMALIES = 24;

    enum AnomalyType
    {
        ANOM_ELECTRO     = 0,
        ANOM_SPRINGBOARD = 1,
        ANOM_VORTEX      = 2
    };

    void Reset();
    void Update(
        FLOAT dt,
        FLOAT nowSec,
        const XMFLOAT3& playerPos,
        bool playerProtected,
        FLOAT& outPlayerDamage,
        FLOAT& outPullDX,
        FLOAT& outPullDZ,
        XMFLOAT3& outImpulse,
        FLOAT& outCamShake,
        FLOAT& outDangerLevel,
        AnomalyType& outNearestType
    );
    void Render(FLOAT nowSec, const XMFLOAT3& playerPos, DrawCubeCallback drawCube);
    bool TryDischargeByBolt(const XMFLOAT3& boltPos);

    int  GetCount();
    void GetAnomalyInfo(int index, XMFLOAT3& outPos, AnomalyType& outType, bool& outArmed);
}
