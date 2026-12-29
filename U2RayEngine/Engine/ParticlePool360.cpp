// ============================================================================
// ParticlePool360.cpp — Zero-Alloc Fixed Particle Pool (U2Ray Engine)
// Sparks obey gravity, bounce softly on the floor plane, and fade over time.
// ============================================================================

#include <xtl.h>
#include <math.h>
#include "Engine/ParticlePool360.h"

namespace ParticlePool360
{
    struct Particle
    {
        bool     active;
        XMFLOAT3 pos;
        XMFLOAT3 vel;
        XMFLOAT3 color;
        FLOAT    size;
        FLOAT    life;
        FLOAT    maxLife;
    };

    static Particle g_Particles[MAX_PARTICLES];
    static int      g_Cursor = 0;
    static UINT32   g_Rng    = 0x2468ACE1u;

    static FLOAT NextRand01()
    {
        g_Rng = g_Rng * 1664525u + 1013904223u;
        return (FLOAT)((g_Rng >> 16) & 0xFFFFu) / 65536.0f;
    }

    static FLOAT NextRandSigned()
    {
        return NextRand01() * 2.0f - 1.0f;
    }

    static void AllocParticle(
        const XMFLOAT3& pos,
        const XMFLOAT3& vel,
        const XMFLOAT3& color,
        FLOAT size,
        FLOAT life)
    {
        Particle& p = g_Particles[g_Cursor];
        g_Cursor = (g_Cursor + 1) % MAX_PARTICLES;
        p.active  = true;
        p.pos     = pos;
        p.vel     = vel;
        p.color   = color;
        p.size    = size;
        p.life    = life;
        p.maxLife = (life > 0.01f) ? life : 0.01f;
    }

    void Init()
    {
        Clear();
    }

    void Clear()
    {
        ZeroMemory(g_Particles, sizeof(g_Particles));
        g_Cursor = 0;
    }

    void SpawnImpactSparks(const XMFLOAT3& hitPos, const XMFLOAT3& hitNormal, int sparkCount)
    {
        // Build safe normal
        FLOAT len = sqrtf(hitNormal.x * hitNormal.x + hitNormal.y * hitNormal.y + hitNormal.z * hitNormal.z);
        XMFLOAT3 n = (len > 1e-4f)
            ? XMFLOAT3(hitNormal.x / len, hitNormal.y / len, hitNormal.z / len)
            : XMFLOAT3(0.0f, 1.0f, 0.0f);

        XMFLOAT3 origin(hitPos.x + n.x * 0.05f, hitPos.y + n.y * 0.05f, hitPos.z + n.z * 0.05f);

        // Central bright flash core
        AllocParticle(origin, XMFLOAT3(0.0f, 0.2f, 0.0f), XMFLOAT3(1.00f, 0.96f, 0.72f), 0.24f, 0.11f);

        if (sparkCount > 24) sparkCount = 24;
        for (int i = 0; i < sparkCount; ++i)
        {
            FLOAT spd = 2.5f + NextRand01() * 5.2f;
            XMFLOAT3 vel(
                n.x * spd + NextRandSigned() * 3.4f,
                n.y * spd + 1.2f + NextRand01() * 2.8f,
                n.z * spd + NextRandSigned() * 3.4f);
            FLOAT gCol = 0.52f + NextRand01() * 0.42f;
            FLOAT bCol = 0.10f + NextRand01() * 0.22f;
            AllocParticle(
                origin,
                vel,
                XMFLOAT3(1.00f, gCol, bCol),
                0.055f + NextRand01() * 0.045f,
                0.28f + NextRand01() * 0.42f);
        }
    }

    void Update(FLOAT dt, FLOAT groundY)
    {
        static const FLOAT GRAVITY = -14.0f;
        for (int i = 0; i < MAX_PARTICLES; ++i)
        {
            Particle& p = g_Particles[i];
            if (!p.active) continue;

            p.life -= dt;
            if (p.life <= 0.0f)
            {
                p.active = false;
                continue;
            }

            p.vel.y += GRAVITY * dt;
            p.pos.x += p.vel.x * dt;
            p.pos.y += p.vel.y * dt;
            p.pos.z += p.vel.z * dt;

            // Soft ground bounce
            if (p.pos.y < groundY + 0.03f)
            {
                p.pos.y = groundY + 0.03f;
                if (p.vel.y < 0.0f) p.vel.y = -p.vel.y * 0.35f;
                p.vel.x *= 0.72f;
                p.vel.z *= 0.72f;
            }
        }
    }

    void Render(DrawCubeCallback drawCube)
    {
        if (!drawCube) return;
        for (int i = 0; i < MAX_PARTICLES; ++i)
        {
            const Particle& p = g_Particles[i];
            if (!p.active) continue;

            FLOAT t = p.life / p.maxLife;
            if (t < 0.0f) t = 0.0f;
            FLOAT sz = p.size * (0.45f + 0.55f * t);
            XMMATRIX world = XMMatrixScaling(sz, sz, sz) *
                             XMMatrixTranslation(p.pos.x, p.pos.y, p.pos.z);
            XMFLOAT4 col(p.color.x * t, p.color.y * t, p.color.z * t, 1.0f);
            drawCube(world, col, true);
        }
    }

    int GetActiveCount()
    {
        int cnt = 0;
        for (int i = 0; i < MAX_PARTICLES; ++i)
        {
            if (g_Particles[i].active) cnt++;
        }
        return cnt;
    }
}
