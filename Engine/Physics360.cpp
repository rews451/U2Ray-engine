// ============================================================================
// Physics360.cpp — Static 3D AABB Collisions & Material-Aware Raycasting
// - Zero heap allocations (fixed static pool of 160 3D AABBs)
// - Axis-separated cylinder/AABB sliding + 3D slab ray-AABB bullet occlusion
// ============================================================================

#include <xtl.h>
#include <xboxmath.h>
#include <math.h>
#include "Physics360.h"

namespace Physics360
{
    static AABB3D    g_Boxes[MAX_WORLD_AABBS];
    static int       g_BoxCount = 0;

    static FLOAT ClampF(FLOAT v, FLOAT lo, FLOAT hi)
    {
        return (v < lo) ? lo : ((v > hi) ? hi : v);
    }

    void Clear()
    {
        ZeroMemory(g_Boxes, sizeof(g_Boxes));
        g_BoxCount = 0;
    }

    void AddBoxCollider(
        FLOAT px, FLOAT py, FLOAT pz,
        FLOAT sx, FLOAT sy, FLOAT sz,
        FLOAT rotYDeg,
        bool blocksMove,
        bool blocksBullets,
        SurfaceMat mat)
    {
        if (g_BoxCount >= MAX_WORLD_AABBS || (!blocksMove && !blocksBullets))
        {
            return;
        }

        FLOAT minY = py - sy * 0.5f;
        FLOAT maxY = py + sy * 0.5f;

        // Lintels / roofs / curbs block bullets overhead without blocking walking underneath
        if (minY >= 2.0f || maxY <= 0.20f)
        {
            blocksMove = false;
        }
        if (!blocksMove && !blocksBullets)
        {
            return;
        }

        FLOAT radY = XMConvertToRadians(rotYDeg);
        FLOAT ca   = fabsf(cosf(radY));
        FLOAT sa   = fabsf(sinf(radY));
        FLOAT hx   = 0.5f * (ca * sx + sa * sz);
        FLOAT hz   = 0.5f * (sa * sx + ca * sz);

        AABB3D& b = g_Boxes[g_BoxCount++];
        b.minX          = px - hx;
        b.maxX          = px + hx;
        b.minY          = minY;
        b.maxY          = maxY;
        b.minZ          = pz - hz;
        b.maxZ          = pz + hz;
        b.blocksMove    = blocksMove;
        b.blocksBullets = blocksBullets;
        b.mat           = mat;
    }

    int GetColliderCount()
    {
        return g_BoxCount;
    }

    void ResolveCylinderMove(
        XMFLOAT3& pos,
        FLOAT dx,
        FLOAT dz,
        FLOAT radius,
        FLOAT minX,
        FLOAT maxX,
        FLOAT minZ,
        FLOAT maxZ)
    {
        // 1. Resolve X axis
        FLOAT nextX = ClampF(pos.x + dx, minX, maxX);
        for (int i = 0; i < g_BoxCount; ++i)
        {
            const AABB3D& c = g_Boxes[i];
            if (!c.blocksMove || c.maxY <= 0.22f) continue;

            if ((pos.z + radius > c.minZ) && (pos.z - radius < c.maxZ) &&
                (nextX + radius > c.minX) && (nextX - radius < c.maxX))
            {
                if (dx > 0.0f)      nextX = c.minX - radius;
                else if (dx < 0.0f) nextX = c.maxX + radius;
                else
                {
                    FLOAT pl = fabsf((c.minX - radius) - nextX);
                    FLOAT pr = fabsf((c.maxX + radius) - nextX);
                    nextX = (pl < pr) ? (c.minX - radius) : (c.maxX + radius);
                }
            }
        }
        pos.x = ClampF(nextX, minX, maxX);

        // 2. Resolve Z axis (allows smooth wall sliding along X)
        FLOAT nextZ = ClampF(pos.z + dz, minZ, maxZ);
        for (int i = 0; i < g_BoxCount; ++i)
        {
            const AABB3D& c = g_Boxes[i];
            if (!c.blocksMove || c.maxY <= 0.22f) continue;

            if ((pos.x + radius > c.minX) && (pos.x - radius < c.maxX) &&
                (nextZ + radius > c.minZ) && (nextZ - radius < c.maxZ))
            {
                if (dz > 0.0f)      nextZ = c.minZ - radius;
                else if (dz < 0.0f) nextZ = c.maxZ + radius;
                else
                {
                    FLOAT pb = fabsf((c.minZ - radius) - nextZ);
                    FLOAT pf = fabsf((c.maxZ + radius) - nextZ);
                    nextZ = (pb < pf) ? (c.minZ - radius) : (c.maxZ + radius);
                }
            }
        }
        pos.z = ClampF(nextZ, minZ, maxZ);
    }

    static FLOAT IntersectRayAABB3D(
        const XMFLOAT3& orig,
        const XMFLOAT3& dir,
        const AABB3D& box,
        FLOAT maxRange)
    {
        FLOAT tmin = 0.0f;
        FLOAT tmax = maxRange;

        const FLOAT o[3]    = { orig.x, orig.y, orig.z };
        const FLOAT d[3]    = { dir.x, dir.y, dir.z };
        const FLOAT bmin[3] = { box.minX, box.minY, box.minZ };
        const FLOAT bmax[3] = { box.maxX, box.maxY, box.maxZ };

        for (int axis = 0; axis < 3; ++axis)
        {
            if (fabsf(d[axis]) < 1e-6f)
            {
                if (o[axis] < bmin[axis] || o[axis] > bmax[axis])
                {
                    return -1.0f;
                }
            }
            else
            {
                FLOAT inv = 1.0f / d[axis];
                FLOAT t1  = (bmin[axis] - o[axis]) * inv;
                FLOAT t2  = (bmax[axis] - o[axis]) * inv;
                if (t1 > t2) { FLOAT tmp = t1; t1 = t2; t2 = tmp; }
                if (t1 > tmin) tmin = t1;
                if (t2 < tmax) tmax = t2;
                if (tmin > tmax) return -1.0f;
            }
        }
        return (tmin <= tmax && tmin >= 0.0f) ? tmin : -1.0f;
    }

    bool RaycastWorld(
        const XMFLOAT3& origin,
        const XMFLOAT3& dir,
        FLOAT maxRange,
        FLOAT& outHitDist,
        XMFLOAT3& outHitPos,
        SurfaceMat* outMat)
    {
        FLOAT      bestDist = maxRange;
        bool       hitAny   = false;
        SurfaceMat bestMat  = MAT_CONCRETE;

        // Ground plane (y = 0.0f)
        if (dir.y < -1e-5f && origin.y > 0.0f)
        {
            FLOAT tGround = -origin.y / dir.y;
            if (tGround >= 0.0f && tGround < bestDist)
            {
                bestDist = tGround;
                hitAny   = true;
                bestMat  = MAT_GROUND;
            }
        }

        // World architecture & cover AABBs
        for (int i = 0; i < g_BoxCount; ++i)
        {
            const AABB3D& b = g_Boxes[i];
            if (!b.blocksBullets) continue;

            FLOAT t = IntersectRayAABB3D(origin, dir, b, bestDist);
            if (t >= 0.0f && t < bestDist)
            {
                bestDist = t;
                hitAny   = true;
                bestMat  = b.mat;
            }
        }

        outHitDist = bestDist;
        outHitPos  = XMFLOAT3(
            origin.x + dir.x * bestDist,
            origin.y + dir.y * bestDist,
            origin.z + dir.z * bestDist
        );
        if (outMat != NULL)
        {
            *outMat = bestMat;
        }
        return hitAny;
    }

    static FLOAT IntersectRayAABB3DNormal(
        const XMFLOAT3& orig,
        const XMFLOAT3& dir,
        const AABB3D& box,
        FLOAT maxRange,
        XMFLOAT3& outNormal)
    {
        FLOAT tmin    = 0.0f;
        FLOAT tmax    = maxRange;
        int   hitAxis = -1;
        FLOAT hitSign = 0.0f;

        const FLOAT o[3]    = { orig.x, orig.y, orig.z };
        const FLOAT d[3]    = { dir.x, dir.y, dir.z };
        const FLOAT bmin[3] = { box.minX, box.minY, box.minZ };
        const FLOAT bmax[3] = { box.maxX, box.maxY, box.maxZ };

        for (int axis = 0; axis < 3; ++axis)
        {
            if (fabsf(d[axis]) < 1e-6f)
            {
                if (o[axis] < bmin[axis] || o[axis] > bmax[axis])
                {
                    return -1.0f;
                }
            }
            else
            {
                FLOAT inv = 1.0f / d[axis];
                FLOAT t1  = (bmin[axis] - o[axis]) * inv;
                FLOAT t2  = (bmax[axis] - o[axis]) * inv;
                FLOAT sgn = (d[axis] >= 0.0f) ? -1.0f : 1.0f;
                if (t1 > t2) { FLOAT tmp = t1; t1 = t2; t2 = tmp; }
                if (t1 > tmin)
                {
                    tmin    = t1;
                    hitAxis = axis;
                    hitSign = sgn;
                }
                if (t2 < tmax) tmax = t2;
                if (tmin > tmax) return -1.0f;
            }
        }
        if (tmin > tmax || tmin < 0.0f) return -1.0f;

        if (hitAxis == 0)      outNormal = XMFLOAT3(hitSign, 0.0f, 0.0f);
        else if (hitAxis == 1) outNormal = XMFLOAT3(0.0f, hitSign, 0.0f);
        else if (hitAxis == 2) outNormal = XMFLOAT3(0.0f, 0.0f, hitSign);
        else                   outNormal = XMFLOAT3(0.0f, 1.0f, 0.0f);
        return tmin;
    }

    bool RaycastWorldNormal(
        const XMFLOAT3& origin,
        const XMFLOAT3& dir,
        FLOAT maxRange,
        FLOAT& outHitDist,
        XMFLOAT3& outHitPos,
        XMFLOAT3& outNormal,
        SurfaceMat* outMat)
    {
        FLOAT      bestDist   = maxRange;
        bool       hitAny     = false;
        SurfaceMat bestMat    = MAT_CONCRETE;
        XMFLOAT3   bestNormal(0.0f, 1.0f, 0.0f);

        // Ground plane (y = 0.0f)
        if (dir.y < -1e-5f && origin.y > 0.0f)
        {
            FLOAT tGround = -origin.y / dir.y;
            if (tGround >= 0.0f && tGround < bestDist)
            {
                bestDist   = tGround;
                hitAny     = true;
                bestMat    = MAT_GROUND;
                bestNormal = XMFLOAT3(0.0f, 1.0f, 0.0f);
            }
        }

        // World architecture & cover AABBs
        for (int i = 0; i < g_BoxCount; ++i)
        {
            const AABB3D& b = g_Boxes[i];
            if (!b.blocksBullets) continue;

            XMFLOAT3 nrm(0.0f, 1.0f, 0.0f);
            FLOAT t = IntersectRayAABB3DNormal(origin, dir, b, bestDist, nrm);
            if (t >= 0.0f && t < bestDist)
            {
                bestDist   = t;
                hitAny     = true;
                bestMat    = b.mat;
                bestNormal = nrm;
            }
        }

        outHitDist = bestDist;
        outNormal  = bestNormal;
        outHitPos  = XMFLOAT3(
            origin.x + dir.x * bestDist,
            origin.y + dir.y * bestDist,
            origin.z + dir.z * bestDist
        );
        if (outMat != NULL)
        {
            *outMat = bestMat;
        }
        return hitAny;
    }

    bool HasLineOfSight(const XMFLOAT3& from, const XMFLOAT3& to)
    {
        FLOAT dx = to.x - from.x;
        FLOAT dy = to.y - from.y;
        FLOAT dz = to.z - from.z;
        FLOAT dist = sqrtf(dx * dx + dy * dy + dz * dz);
        if (dist <= 0.25f)
        {
            return true;
        }
        XMFLOAT3 dir(dx / dist, dy / dist, dz / dist);
        FLOAT hitDist = 0.0f;
        XMFLOAT3 hitPos(0.0f, 0.0f, 0.0f);
        return !RaycastWorld(from, dir, dist - 0.15f, hitDist, hitPos, NULL);
    }
}
