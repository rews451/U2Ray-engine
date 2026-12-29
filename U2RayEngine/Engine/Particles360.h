#pragma once

#include <xtl.h>
#include <xboxmath.h>
#include "Physics360.h"

namespace Particles360
{
    void Clear();

    void SpawnCampfireStep(FLOAT dt, const XMFLOAT3& campfirePos);
    void SpawnTracer(const XMFLOAT3& start, const XMFLOAT3& end, bool isPlayer);
    void SpawnImpact(const XMFLOAT3& pos, SurfaceMat mat);
    void SpawnMuzzleSmoke(const XMFLOAT3& pos, const XMFLOAT3& forward);
    void SpawnCustomParticle(
        const XMFLOAT3& pos,
        const XMFLOAT3& vel,
        FLOAT gravity,
        FLOAT sizeStart,
        FLOAT sizeEnd,
        FLOAT lifetime,
        const XMFLOAT4& color,
        bool additive
    );

    void Update(FLOAT dt);

    void Render(
        IDirect3DDevice9* dev,
        IDirect3DVertexDeclaration9* decl,
        IDirect3DVertexShader9* vs,
        IDirect3DPixelShader9* ps,
        const XMMATRIX& viewProj,
        const XMFLOAT3& camRight,
        const XMFLOAT3& camUp,
        const XMFLOAT3& camPos
    );
}
