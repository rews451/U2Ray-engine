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

    // Universal engine primitives & raycasting API (additive, zero-alloc)
    struct AABB360
    {
        XMFLOAT3 min;
        XMFLOAT3 max;
    };

    struct Sphere360
    {
        XMFLOAT3 center;
        FLOAT    radius;
    };

    struct Ray360
    {
        XMFLOAT3 origin;
        XMFLOAT3 dir;
    };

    struct RayHit360
    {
        int      hitEntityId;
        FLOAT    distance;
        XMFLOAT3 hitPoint;
        XMFLOAT3 normal;
    };

    void Init();
    bool RaycastAABB(const Ray360& ray, const AABB360& box, FLOAT maxRange, RayHit360& outHit);
    bool RaycastSphere(const Ray360& ray, const Sphere360& sphere, FLOAT maxRange, RayHit360& outHit);
    bool RaycastScene(const Ray360& ray, FLOAT maxRange, RayHit360& outHit);
    void ResolveCharacterCapsule(
        XMFLOAT3& pos,
        FLOAT& velY,
        FLOAT dx,
        FLOAT dz,
        FLOAT dt,
        FLOAT radius,
        FLOAT groundY);
}
