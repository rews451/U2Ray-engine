#pragma once

#include <xtl.h>
#include <xboxmath.h>

enum SurfaceMat
{
    MAT_GROUND = 0,
    MAT_CONCRETE,
    MAT_METAL,
    MAT_WOOD,
    MAT_BRICK,
    MAT_FLESH
};

struct AABB3D
{
    FLOAT      minX;
    FLOAT      maxX;
    FLOAT      minY;
    FLOAT      maxY;
    FLOAT      minZ;
    FLOAT      maxZ;
    bool       blocksMove;
    bool       blocksBullets;
    SurfaceMat mat;
};

typedef void (*DrawCubeCallback)(const XMMATRIX& world, const XMFLOAT4& color, bool emissive);

namespace Physics360
{
    static const int MAX_WORLD_AABBS = 512;

    void Clear();
    void AddBoxCollider(
        FLOAT px, FLOAT py, FLOAT pz,
        FLOAT sx, FLOAT sy, FLOAT sz,
        FLOAT rotYDeg,
        bool blocksMove,
        bool blocksBullets,
        SurfaceMat mat = MAT_CONCRETE
    );
    int  GetColliderCount();

    void ResolveCylinderMove(
        XMFLOAT3& pos,
        FLOAT dx,
        FLOAT dz,
        FLOAT radius,
        FLOAT minX,
        FLOAT maxX,
        FLOAT minZ,
        FLOAT maxZ
    );

    bool RaycastWorld(
        const XMFLOAT3& origin,
        const XMFLOAT3& dir,
        FLOAT maxRange,
        FLOAT& outHitDist,
        XMFLOAT3& outHitPos,
        SurfaceMat* outMat = NULL
    );

    bool RaycastWorldNormal(
        const XMFLOAT3& origin,
        const XMFLOAT3& dir,
        FLOAT maxRange,
        FLOAT& outHitDist,
        XMFLOAT3& outHitPos,
        XMFLOAT3& outNormal,
        SurfaceMat* outMat = NULL
    );

    bool HasLineOfSight(const XMFLOAT3& from, const XMFLOAT3& to);
}
