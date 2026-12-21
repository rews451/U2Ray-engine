#pragma once
#include <xtl.h>
#include <xboxmath.h>

namespace CordonReal360
{
    static const int MAX_REAL_CHUNKS = 256;

    bool Init(IDirect3DDevice9* dev);
    void Shutdown();
    bool IsActive();

    FLOAT GetTerrainHeight(FLOAT x, FLOAT z);
    void  GetBounds(FLOAT& outMinX, FLOAT& outMaxX, FLOAT& outMinZ, FLOAT& outMaxZ);
    XMFLOAT3 GetSafeSpawnPos(FLOAT eyeY);

    void RenderShadow(IDirect3DDevice9* dev, const XMMATRIX& lightViewProj, const XMFLOAT3& camPos);
    void RenderMain(
        IDirect3DDevice9* dev,
        const XMMATRIX& viewProj,
        const XMMATRIX& lightViewProj,
        const XMFLOAT3& camPos,
        IDirect3DTexture9* fallbackTex);

    // Additive (sector system): draws the chunks that intersect the given world AABB
    // but were rejected by RenderMain's frustum / distance culling, so an interior
    // (e.g. the bunker) is never culled by outdoor tests while the camera is inside it.
    void RenderInterior(
        IDirect3DDevice9* dev,
        const XMMATRIX& viewProj,
        const XMMATRIX& lightViewProj,
        const XMFLOAT3& camPos,
        IDirect3DTexture9* fallbackTex,
        const XMFLOAT3& boxMin,
        const XMFLOAT3& boxMax);

    int  GetChunkCount();
    int  GetLastVisibleChunks();
    UINT GetTotalTriangles();
}
