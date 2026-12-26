// ============================================================================
// PropsBolts360.cpp — Thrown Bolts & Lightweight Dynamic Props (Zero-Alloc)
// - Static pool of 8 bolts (RB): discharge anomalies via Anomalies360
//   Inspired by OpenXRay Bolt.cpp (finite lifetime, low air drag, infinite throw)
// - Static pool of 16 dynamic props (10 barrels/crates placed in Village & ATP)
//   Gravity, ground bounce, AABB wall collisions, sliding friction, player push,
//   and bullet knockback impulses with sparks/splinters via Particles360
// ============================================================================

#include <xtl.h>
#include <xboxmath.h>
#include <math.h>
#include "Game/PropsBolts360.h"
#include "Game/Anomalies360.h"
#include "Engine/Particles360.h"
#include "Engine/Audio360.h"
#include "Engine/Log360.h"
#include "Engine/CordonSectors360.h"

namespace PropsBolts360
{
    static const FLOAT BOLT_GRAVITY       = 15.0f;
    static const FLOAT BOLT_THROW_SPEED   = 14.0f;
    static const FLOAT BOLT_THROW_UP      = 2.2f;
    static const FLOAT BOLT_RESTITUTION   = 0.40f;
    static const FLOAT BOLT_TANGENT_FRICT = 0.76f;
    static const FLOAT BOLT_LIFETIME      = 5.0f;
    static const FLOAT BOLT_THROW_CD      = 0.40f;
    static const FLOAT BOLT_AIR_DAMP      = 0.998f; // low air drag per step (Bolt.cpp ref: 0.0001)

    static const FLOAT PROP_GRAVITY       = 15.0f;
    static const FLOAT PROP_GROUND_BOUNCE = 0.25f;
    static const FLOAT PROP_FRICTION_RATE = 5.5f;

    enum PropKind
    {
        PROP_BARREL = 0,
        PROP_CRATE  = 1
    };

    struct BoltEntity
    {
        bool     active;
        bool     discharged;
        XMFLOAT3 pos;
        XMFLOAT3 vel;
        FLOAT    rotX;
        FLOAT    rotY;
        FLOAT    angVel;
        FLOAT    life;
        FLOAT    soundCd;
    };

    struct PropEntity
    {
        bool       active;
        PropKind   kind;
        XMFLOAT3   pos;
        XMFLOAT3   vel;
        FLOAT      yaw;
        FLOAT      angVelY;
        FLOAT      radius;
        FLOAT      halfH;
        FLOAT      mass;
        SurfaceMat mat;
    };

    static BoltEntity g_Bolts[MAX_BOLTS];
    static int        g_BoltCursor  = 0;
    static FLOAT      g_ThrowCd     = 0.0f;
    static bool       g_WorldRaycast = true;   // false on the real Cordon: sector volumes instead
    static int        g_BounceCount  = 0;      // audible impacts since the last take (rumble)

    static PropEntity g_Props[MAX_PROPS];
    static int        g_PropCount   = 0;

    static FLOAT ClampF(FLOAT v, FLOAT lo, FLOAT hi)
    {
        return (v < lo) ? lo : ((v > hi) ? hi : v);
    }

    static FLOAT IntersectRayAABB(
        const XMFLOAT3& orig,
        const XMFLOAT3& dir,
        const XMFLOAT3& bminV,
        const XMFLOAT3& bmaxV,
        FLOAT maxRange)
    {
        FLOAT tmin = 0.0f;
        FLOAT tmax = maxRange;

        const FLOAT o[3]    = { orig.x, orig.y, orig.z };
        const FLOAT d[3]    = { dir.x, dir.y, dir.z };
        const FLOAT bmin[3] = { bminV.x, bminV.y, bminV.z };
        const FLOAT bmax[3] = { bmaxV.x, bmaxV.y, bmaxV.z };

        for (int axis = 0; axis < 3; ++axis)
        {
            if (fabsf(d[axis]) < 1e-6f)
            {
                if (o[axis] < bmin[axis] || o[axis] > bmax[axis]) return -1.0f;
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

    static void SpawnProp(PropKind kind, FLOAT x, FLOAT z, FLOAT yawDeg)
    {
        if (g_PropCount >= MAX_PROPS) return;
        PropEntity& p = g_Props[g_PropCount++];
        ZeroMemory(&p, sizeof(p));
        p.active = true;
        p.kind   = kind;
        p.yaw    = XMConvertToRadians(yawDeg);
        if (kind == PROP_BARREL)
        {
            p.radius = 0.38f;
            p.halfH  = 0.525f;
            p.mass   = 1.2f;
            p.mat    = MAT_METAL;
        }
        else
        {
            p.radius = 0.42f;
            p.halfH  = 0.34f;
            p.mass   = 0.9f;
            p.mat    = MAT_WOOD;
        }
        p.pos = XMFLOAT3(x, p.halfH, z);
    }

    void Reset()
    {
        ZeroMemory(g_Bolts, sizeof(g_Bolts));
        g_BoltCursor = 0;
        g_ThrowCd    = 0.0f;

        ZeroMemory(g_Props, sizeof(g_Props));
        g_PropCount = 0;

        // 4 interactive props around Rookie Village courtyard (clear of Wolf, campfire, and street lane)
        SpawnProp(PROP_CRATE,  -57.0f, -27.2f,  15.0f);
        SpawnProp(PROP_BARREL, -58.5f, -27.0f, -35.0f);
        SpawnProp(PROP_BARREL, -62.5f, -27.2f,  60.0f);
        SpawnProp(PROP_CRATE,  -61.0f, -27.0f, -18.0f);

        // 2 interactive props flanking highway-to-ATP dirt turnoff
        SpawnProp(PROP_BARREL,  24.5f,  22.0f,  25.0f);
        SpawnProp(PROP_CRATE,   30.0f,  32.5f, -40.0f);

        // 4 interactive props inside East ATP courtyard (clear of gate (62.4,28.0) & flash drive (79.5,17.5))
        SpawnProp(PROP_BARREL,  66.5f,  23.0f,  12.0f);
        SpawnProp(PROP_CRATE,   84.0f,  23.5f,  28.0f);
        SpawnProp(PROP_BARREL,  85.0f,  33.0f, -55.0f);
        SpawnProp(PROP_CRATE,   67.0f,  33.5f,  42.0f);

        Log360::Write("[PROPS] Initialized bolt pool (%d) and %d/%d dynamic props",
            MAX_BOLTS, g_PropCount, MAX_PROPS);
    }

    void ClearBolts()
    {
        ZeroMemory(g_Bolts, sizeof(g_Bolts));
        g_BoltCursor = 0;
        g_ThrowCd    = 0.0f;
    }

    int TakeBounceCount()
    {
        int n = g_BounceCount;
        g_BounceCount = 0;
        return n;
    }

    void SetWorldRaycast(bool enabled)
    {
        g_WorldRaycast = enabled;
    }

    void ThrowBolt(const XMFLOAT3& eyePos, FLOAT yaw, FLOAT pitch)
    {
        if (g_ThrowCd > 0.0f) return;
        g_ThrowCd = BOLT_THROW_CD;

        FLOAT cp     = cosf(pitch);
        FLOAT fwdX   = sinf(yaw) * cp;
        FLOAT fwdY   = -sinf(pitch);
        FLOAT fwdZ   = cosf(yaw) * cp;
        FLOAT rightX = cosf(yaw);
        FLOAT rightZ = -sinf(yaw);

        BoltEntity& b = g_Bolts[g_BoltCursor];
        g_BoltCursor = (g_BoltCursor + 1) % MAX_BOLTS;

        b.active     = true;
        b.discharged = false;
        b.pos = XMFLOAT3(
            eyePos.x + fwdX * 0.45f + rightX * 0.14f,
            eyePos.y + fwdY * 0.45f - 0.08f,
            eyePos.z + fwdZ * 0.45f + rightZ * 0.14f
        );
        b.vel = XMFLOAT3(
            fwdX * BOLT_THROW_SPEED,
            fwdY * BOLT_THROW_SPEED + BOLT_THROW_UP,
            fwdZ * BOLT_THROW_SPEED
        );
        b.rotX    = 0.0f;
        b.rotY    = yaw;
        b.angVel  = 11.5f;
        b.life    = BOLT_LIFETIME;
        b.soundCd = 0.0f;

        Audio360::PlayFlashlightClick();
    }

    static void UpdateBolts(FLOAT dt)
    {
        for (int i = 0; i < MAX_BOLTS; ++i)
        {
            BoltEntity& b = g_Bolts[i];
            if (!b.active) continue;

            b.life -= dt;
            if (b.life <= 0.0f)
            {
                b.active = false;
                continue;
            }
            if (b.soundCd > 0.0f) b.soundCd = (b.soundCd > dt) ? (b.soundCd - dt) : 0.0f;

            // Gravity & tiny air resistance
            b.vel.y -= BOLT_GRAVITY * dt;
            b.vel.x *= BOLT_AIR_DAMP;
            b.vel.z *= BOLT_AIR_DAMP;

            FLOAT stepX = b.vel.x * dt;
            FLOAT stepY = b.vel.y * dt;
            FLOAT stepZ = b.vel.z * dt;
            FLOAT stepLen = sqrtf(stepX * stepX + stepY * stepY + stepZ * stepZ);

            if (stepLen > 0.0005f)
            {
                XMFLOAT3 dir(stepX / stepLen, stepY / stepLen, stepZ / stepLen);
                FLOAT hitDist = stepLen;
                XMFLOAT3 hitPos(0.0f, 0.0f, 0.0f);
                XMFLOAT3 hitNrm(0.0f, 1.0f, 0.0f);
                SurfaceMat hitMat = MAT_CONCRETE;

                if (Physics360::RaycastWorldNormal(b.pos, dir, stepLen + 0.05f, hitDist, hitPos, hitNrm, &hitMat))
                {
                    FLOAT backOff = (hitDist > 0.04f) ? (hitDist - 0.04f) : 0.0f;
                    b.pos.x += dir.x * backOff;
                    b.pos.y += dir.y * backOff;
                    b.pos.z += dir.z * backOff;

                    FLOAT vn = b.vel.x * hitNrm.x + b.vel.y * hitNrm.y + b.vel.z * hitNrm.z;
                    if (vn < 0.0f)
                    {
                        FLOAT impactSpd = -vn;
                        FLOAT vtx = b.vel.x - vn * hitNrm.x;
                        FLOAT vty = b.vel.y - vn * hitNrm.y;
                        FLOAT vtz = b.vel.z - vn * hitNrm.z;

                        b.vel.x = vtx * BOLT_TANGENT_FRICT - hitNrm.x * vn * BOLT_RESTITUTION;
                        b.vel.y = vty * BOLT_TANGENT_FRICT - hitNrm.y * vn * BOLT_RESTITUTION;
                        b.vel.z = vtz * BOLT_TANGENT_FRICT - hitNrm.z * vn * BOLT_RESTITUTION;
                        b.angVel *= 0.60f;

                        if (impactSpd > 1.6f && b.soundCd <= 0.0f)
                        {
                            Audio360::PlayBoltHit(hitPos);
                            g_BounceCount++;
                            b.soundCd = 0.08f;
                        }
                        if (impactSpd > 4.5f)
                        {
                            Particles360::SpawnImpact(hitPos, MAT_METAL);
                        }
                    }
                }
                else
                {
                    b.pos.x += stepX;
                    b.pos.y += stepY;
                    b.pos.z += stepZ;
                }
            }

            if (!g_WorldRaycast)
            {
                // Real Cordon: the Physics360 boxes do not describe the bunker, so the
                // bolt flies its arc and bounces off the current sector's floor / walls
                FLOAT impact = CordonSectors360::ConstrainProp(b.pos, b.vel, 0.04f);
                if (impact > 1.6f && b.soundCd <= 0.0f)
                {
                    Audio360::PlayBoltHit(b.pos);
                    g_BounceCount++;
                    b.soundCd = 0.10f;
                }
                if (impact > 4.5f)
                {
                    Particles360::SpawnImpact(b.pos, MAT_CONCRETE);
                }
                b.rotX += b.angVel * dt;
                b.rotY += b.angVel * 0.65f * dt;
                continue;
            }

            if (b.pos.y < 0.04f)
            {
                b.pos.y = 0.04f;
                if (b.vel.y < -1.6f && b.soundCd <= 0.0f)
                {
                    Audio360::PlayBoltHit(b.pos);
                    g_BounceCount++;
                    b.soundCd = 0.10f;
                }
                if (b.vel.y < 0.0f) b.vel.y = -b.vel.y * BOLT_RESTITUTION;
                b.vel.x *= BOLT_TANGENT_FRICT;
                b.vel.z *= BOLT_TANGENT_FRICT;
                b.angVel *= 0.72f;
            }

            b.rotX += b.angVel * dt;
            b.rotY += b.angVel * 0.65f * dt;

            // Discharge nearby anomaly ONCE per bolt (CustomZone.cpp: small object ignore after trigger)
            if (!b.discharged)
            {
                if (Anomalies360::TryDischargeByBolt(b.pos))
                {
                    b.discharged = true;
                }
            }
        }
    }

    static void UpdateProps(FLOAT dt, const XMFLOAT3& playerPos, FLOAT playerRadius)
    {        FLOAT friction = expf(-PROP_FRICTION_RATE * dt);

        for (int i = 0; i < g_PropCount; ++i)
        {
            PropEntity& p = g_Props[i];
            if (!p.active) continue;

            // Player walk-into push impulse
            FLOAT pdx   = p.pos.x - playerPos.x;
            FLOAT pdz   = p.pos.z - playerPos.z;
            FLOAT pDist = sqrtf(pdx * pdx + pdz * pdz);
            FLOAT minD  = playerRadius + p.radius + 0.12f;
            if (pDist < minD && pDist > 0.001f && p.pos.y < 2.2f)
            {
                FLOAT nx      = pdx / pDist;
                FLOAT nz      = pdz / pDist;
                FLOAT overlap = minD - pDist;
                p.vel.x += nx * (overlap * 9.0f + 1.8f);
                p.vel.z += nz * (overlap * 9.0f + 1.8f);
                p.angVelY += (nx * 0.5f - nz * 0.5f) * 2.5f * dt;
            }

            // Gravity & vertical bounce
            p.vel.y -= PROP_GRAVITY * dt;
            p.pos.y += p.vel.y * dt;
            if (p.pos.y < p.halfH)
            {
                p.pos.y = p.halfH;
                if (p.vel.y < -1.2f)
                {
                    p.vel.y = -p.vel.y * PROP_GROUND_BOUNCE;
                }
                else
                {
                    p.vel.y = 0.0f;
                }
            }

            // Horizontal move with AABB wall collision detection
            FLOAT tryDX = p.vel.x * dt;
            FLOAT tryDZ = p.vel.z * dt;
            FLOAT oldX  = p.pos.x;
            FLOAT oldZ  = p.pos.z;
            Physics360::ResolveCylinderMove(p.pos, tryDX, tryDZ, p.radius, -145.0f, 145.0f, -105.0f, 335.0f);

            if (fabsf(tryDX) > 0.0005f && fabsf((p.pos.x - oldX) - tryDX) > 0.001f)
            {
                p.vel.x = -p.vel.x * 0.32f;
            }
            if (fabsf(tryDZ) > 0.0005f && fabsf((p.pos.z - oldZ) - tryDZ) > 0.001f)
            {
                p.vel.z = -p.vel.z * 0.32f;
            }

            // Ground sliding friction & angular damping
            if (p.pos.y <= p.halfH + 0.02f)
            {
                p.vel.x *= friction;
                p.vel.z *= friction;
                p.angVelY *= friction;
            }
            if (fabsf(p.vel.x) < 0.02f) p.vel.x = 0.0f;
            if (fabsf(p.vel.z) < 0.02f) p.vel.z = 0.0f;
            p.yaw += p.angVelY * dt;
        }

        // Prop-to-prop simple elastic separation
        for (int i = 0; i < g_PropCount; ++i)
        {
            PropEntity& a = g_Props[i];
            if (!a.active) continue;
            for (int j = i + 1; j < g_PropCount; ++j)
            {
                PropEntity& b = g_Props[j];
                if (!b.active) continue;
                FLOAT dx = b.pos.x - a.pos.x;
                FLOAT dz = b.pos.z - a.pos.z;
                FLOAT minSep = a.radius + b.radius;
                FLOAT dSq = dx * dx + dz * dz;
                if (dSq < minSep * minSep && dSq > 0.0001f)
                {
                    FLOAT d = sqrtf(dSq);
                    FLOAT nx = dx / d;
                    FLOAT nz = dz / d;
                    FLOAT push = 0.5f * (minSep - d);
                    a.pos.x -= nx * push;
                    a.pos.z -= nz * push;
                    b.pos.x += nx * push;
                    b.pos.z += nz * push;

                    FLOAT rvx = b.vel.x - a.vel.x;
                    FLOAT rvz = b.vel.z - a.vel.z;
                    FLOAT vn  = rvx * nx + rvz * nz;
                    if (vn < 0.0f)
                    {
                        FLOAT imp = -0.65f * vn;
                        a.vel.x -= nx * imp;
                        a.vel.z -= nz * imp;
                        b.vel.x += nx * imp;
                        b.vel.z += nz * imp;
                    }
                }
            }
        }
    }

    void Update(FLOAT dt, const XMFLOAT3& playerPos, FLOAT playerRadius)
    {
        if (g_ThrowCd > 0.0f) g_ThrowCd = (g_ThrowCd > dt) ? (g_ThrowCd - dt) : 0.0f;
        UpdateBolts(dt);
        UpdateProps(dt, playerPos, playerRadius);
    }

    bool CheckPlayerShot(
        const XMFLOAT3& rayOrigin,
        const XMFLOAT3& rayDir,
        FLOAT maxRange,
        XMFLOAT3& outHitPos,
        SurfaceMat& outMat)
    {
        int   bestIdx  = -1;
        FLOAT bestDist = maxRange;

        for (int i = 0; i < g_PropCount; ++i)
        {
            const PropEntity& p = g_Props[i];
            if (!p.active) continue;

            XMFLOAT3 bmin(p.pos.x - p.radius, p.pos.y - p.halfH, p.pos.z - p.radius);
            XMFLOAT3 bmax(p.pos.x + p.radius, p.pos.y + p.halfH, p.pos.z + p.radius);
            FLOAT t = IntersectRayAABB(rayOrigin, rayDir, bmin, bmax, bestDist);
            if (t >= 0.0f && t < bestDist)
            {
                bestDist = t;
                bestIdx  = i;
            }
        }

        if (bestIdx < 0) return false;

        PropEntity& hit = g_Props[bestIdx];
        FLOAT invMass = 1.0f / hit.mass;
        hit.vel.x += rayDir.x * 7.5f * invMass;
        hit.vel.z += rayDir.z * 7.5f * invMass;
        hit.vel.y += ClampF(rayDir.y * 2.5f + 2.2f, 0.8f, 4.5f) * invMass;
        hit.angVelY += ((bestIdx % 2) == 0 ? 1.0f : -1.0f) * 3.8f;

        outHitPos = XMFLOAT3(
            rayOrigin.x + rayDir.x * bestDist,
            rayOrigin.y + rayDir.y * bestDist,
            rayOrigin.z + rayDir.z * bestDist
        );
        outMat = hit.mat;
        Particles360::SpawnImpact(outHitPos, hit.mat);
        Audio360::PlayDryFire();
        return true;
    }

    void RenderBolts(DrawCubeCallback drawCube)
    {
        // 1. Render tumbling metallic hex bolts
        const XMFLOAT4 boltSteel(0.76f, 0.80f, 0.84f, 0.25f);
        const XMFLOAT4 boltHead(0.92f, 0.82f, 0.56f, 0.0f);
        for (int i = 0; i < MAX_BOLTS; ++i)
        {
            const BoltEntity& b = g_Bolts[i];
            if (!b.active) continue;
            XMMATRIX root = XMMatrixRotationX(b.rotX) * XMMatrixRotationY(b.rotY)
                * XMMatrixTranslation(b.pos.x, b.pos.y, b.pos.z);
            drawCube(XMMatrixScaling(0.055f, 0.055f, 0.22f) * root, boltSteel, false);
            drawCube(XMMatrixScaling(0.11f, 0.11f, 0.06f) * XMMatrixTranslation(0.0f, 0.0f, -0.11f) * root, boltHead, true);
        }
    }

    void Render(DrawCubeCallback drawCube)
    {
        RenderBolts(drawCube);

        // 2. Render interactive dynamic barrels & wooden crates
        const XMFLOAT4 barrelRust(0.56f, 0.30f, 0.22f, 0.55f);
        const XMFLOAT4 barrelHoop(0.22f, 0.22f, 0.24f, 0.35f);
        const XMFLOAT4 crateWood(0.66f, 0.52f, 0.34f, 0.50f);
        const XMFLOAT4 crateTrim(0.38f, 0.30f, 0.22f, 0.50f);

        for (int i = 0; i < g_PropCount; ++i)
        {
            const PropEntity& p = g_Props[i];
            if (!p.active) continue;
            XMMATRIX root = XMMatrixRotationY(p.yaw) * XMMatrixTranslation(p.pos.x, p.pos.y, p.pos.z);

            if (p.kind == PROP_BARREL)
            {
                drawCube(XMMatrixScaling(0.68f, 1.05f, 0.68f) * root, barrelRust, false);
                drawCube(XMMatrixScaling(0.73f, 0.07f, 0.73f) * XMMatrixTranslation(0.0f,  0.34f, 0.0f) * root, barrelHoop, false);
                drawCube(XMMatrixScaling(0.73f, 0.07f, 0.73f) * XMMatrixTranslation(0.0f, -0.34f, 0.0f) * root, barrelHoop, false);
            }
            else
            {
                drawCube(XMMatrixScaling(0.78f, 0.68f, 0.78f) * root, crateWood, false);
                drawCube(XMMatrixScaling(0.83f, 0.09f, 0.83f) * XMMatrixTranslation(0.0f,  0.29f, 0.0f) * root, crateTrim, false);
                drawCube(XMMatrixScaling(0.83f, 0.09f, 0.83f) * XMMatrixTranslation(0.0f, -0.29f, 0.0f) * root, crateTrim, false);
            }
        }
    }

    int GetMaxBolts()        { return MAX_BOLTS; }
    int GetMaxProps()        { return MAX_PROPS; }
    int GetActivePropCount() { return g_PropCount; }
}
