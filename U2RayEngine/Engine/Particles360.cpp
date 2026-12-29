// ============================================================================
// Particles360.cpp — Zero-Alloc Batched Billboards & Bullet Tracers
// - Static fixed pools: 128 particles + 24 tracers (zero dynamic allocs)
// - Renders in at most 2 batched DrawPrimitiveUP calls (Additive + Alpha)
// - Supports campfire flame/smoke/sparks, bullet tracers, AK-74 muzzle smoke,
//   and material-aware bullet impacts (concrete dust, metal sparks, wood, flesh)
// ============================================================================

#include <xtl.h>
#include <xboxmath.h>
#include <math.h>
#include "Particles360.h"

namespace Particles360
{
    struct Particle
    {
        bool     active;
        bool     additive;
        XMFLOAT3 pos;
        XMFLOAT3 vel;
        FLOAT    gravity;
        FLOAT    sizeStart;
        FLOAT    sizeEnd;
        FLOAT    age;
        FLOAT    lifetime;
        XMFLOAT4 color;
    };

    struct Tracer
    {
        bool     active;
        XMFLOAT3 start;
        XMFLOAT3 end;
        FLOAT    age;
        FLOAT    lifetime;
        FLOAT    halfWidth;
        XMFLOAT4 color;
    };

    struct ParticleVertex
    {
        FLOAT x, y, z;
        FLOAT u, v;
        FLOAT r, g, b, a;
    };

    static const int MAX_PARTICLES = 256;
    static const int MAX_TRACERS   = 24;
    static const int MAX_BATCH_VERTS = (MAX_PARTICLES + MAX_TRACERS) * 6;

    static Particle       g_Particles[MAX_PARTICLES];
    static int            g_ParticleCursor = 0;
    static Tracer         g_Tracers[MAX_TRACERS];
    static int            g_TracerCursor   = 0;
    static ParticleVertex g_VertBatch[MAX_BATCH_VERTS];
    static UINT32         g_RngState       = 0x7F4A7C15u;
    static FLOAT          g_FireAccum      = 0.0f;

    static FLOAT RandSigned()
    {
        g_RngState = g_RngState * 1664525u + 1013904223u;
        return ((FLOAT)((g_RngState >> 8) & 0xFFFFu) / 32767.5f) - 1.0f;
    }

    static FLOAT Rand01()
    {
        return (RandSigned() + 1.0f) * 0.5f;
    }

    static FLOAT LerpF(FLOAT a, FLOAT b, FLOAT t)
    {
        return a + (b - a) * t;
    }

    static void EmitParticle(
        const XMFLOAT3& pos,
        const XMFLOAT3& vel,
        FLOAT gravity,
        FLOAT sizeStart,
        FLOAT sizeEnd,
        FLOAT lifetime,
        const XMFLOAT4& color,
        bool additive)
    {
        Particle& p = g_Particles[g_ParticleCursor];
        g_ParticleCursor = (g_ParticleCursor + 1) % MAX_PARTICLES;
        p.active    = true;
        p.additive  = additive;
        p.pos       = pos;
        p.vel       = vel;
        p.gravity   = gravity;
        p.sizeStart = sizeStart;
        p.sizeEnd   = sizeEnd;
        p.age       = 0.0f;
        p.lifetime  = lifetime;
        p.color     = color;
    }

    void Clear()
    {
        ZeroMemory(g_Particles, sizeof(g_Particles));
        ZeroMemory(g_Tracers, sizeof(g_Tracers));
        g_ParticleCursor = 0;
        g_TracerCursor   = 0;
        g_FireAccum      = 0.0f;
    }

    void SpawnCampfireStep(FLOAT dt, const XMFLOAT3& campfirePos)
    {
        g_FireAccum += dt;
        // ~20 Hz emission rate keeps particle budget low & smooth
        while (g_FireAccum >= 0.05f)
        {
            g_FireAccum -= 0.05f;

            // 1. Flame tongue
            EmitParticle(
                XMFLOAT3(campfirePos.x + RandSigned() * 0.22f, 0.26f, campfirePos.z + RandSigned() * 0.22f),
                XMFLOAT3(RandSigned() * 0.25f, 1.05f + Rand01() * 0.65f, RandSigned() * 0.25f),
                -0.4f,
                0.28f + Rand01() * 0.14f,
                0.08f,
                0.34f + Rand01() * 0.18f,
                XMFLOAT4(1.00f, 0.56f + Rand01() * 0.26f, 0.14f, 0.85f),
                true);

            // 2. Rising smoke (every second tick, subtle natural transparency)
            if ((g_ParticleCursor & 1) == 0)
            {
                EmitParticle(
                    XMFLOAT3(campfirePos.x + RandSigned() * 0.20f, 0.60f, campfirePos.z + RandSigned() * 0.20f),
                    XMFLOAT3(0.18f + RandSigned() * 0.18f, 0.85f + Rand01() * 0.35f, RandSigned() * 0.18f),
                    0.0f,
                    0.22f,
                    0.62f,
                    1.20f + Rand01() * 0.45f,
                    XMFLOAT4(0.32f, 0.34f, 0.33f, 0.20f),
                    false);
            }

            // 3. Occasional glowing spark/ember
            if (Rand01() > 0.62f)
            {
                EmitParticle(
                    XMFLOAT3(campfirePos.x + RandSigned() * 0.18f, 0.32f, campfirePos.z + RandSigned() * 0.18f),
                    XMFLOAT3(RandSigned() * 0.65f, 1.75f + Rand01() * 1.15f, RandSigned() * 0.65f),
                    0.65f,
                    0.055f,
                    0.015f,
                    0.70f + Rand01() * 0.45f,
                    XMFLOAT4(1.00f, 0.78f, 0.28f, 0.95f),
                    true);
            }
        }
    }

    void SpawnTracer(const XMFLOAT3& start, const XMFLOAT3& end, bool isPlayer)
    {
        Tracer& tr = g_Tracers[g_TracerCursor];
        g_TracerCursor = (g_TracerCursor + 1) % MAX_TRACERS;
        tr.active    = true;
        tr.start     = start;
        tr.end       = end;
        tr.age       = 0.0f;
        tr.lifetime  = isPlayer ? 0.075f : 0.095f;
        tr.halfWidth = isPlayer ? 0.014f : 0.019f;
        tr.color     = isPlayer
            ? XMFLOAT4(1.00f, 0.90f, 0.48f, 0.90f)
            : XMFLOAT4(1.00f, 0.62f, 0.22f, 0.95f);
    }

    void SpawnImpact(const XMFLOAT3& pos, SurfaceMat mat)
    {
        if (mat == MAT_METAL)
        {
            // Bright orange/gold ricochet sparks with gravity
            for (int i = 0; i < 6; ++i)
            {
                EmitParticle(
                    pos,
                    XMFLOAT3(RandSigned() * 2.8f, 1.2f + Rand01() * 2.6f, RandSigned() * 2.8f),
                    9.0f,
                    0.06f, 0.02f,
                    0.22f + Rand01() * 0.14f,
                    XMFLOAT4(1.00f, 0.82f, 0.34f, 0.95f),
                    true);
            }
        }
        else if (mat == MAT_FLESH)
        {
            // Crimson hit burst
            for (int i = 0; i < 5; ++i)
            {
                EmitParticle(
                    pos,
                    XMFLOAT3(RandSigned() * 1.4f, 0.4f + Rand01() * 1.2f, RandSigned() * 1.4f),
                    6.5f,
                    0.11f, 0.22f,
                    0.24f + Rand01() * 0.10f,
                    XMFLOAT4(0.75f, 0.10f, 0.08f, 0.88f),
                    false);
            }
        }
        else if (mat == MAT_WOOD)
        {
            // Tan wood splinters + light dust
            for (int i = 0; i < 4; ++i)
            {
                EmitParticle(
                    pos,
                    XMFLOAT3(RandSigned() * 1.6f, 0.6f + Rand01() * 1.5f, RandSigned() * 1.6f),
                    7.5f,
                    0.07f, 0.03f,
                    0.26f,
                    XMFLOAT4(0.68f, 0.50f, 0.30f, 0.88f),
                    false);
            }
        }
        else
        {
            // Concrete / brick / ground dust cloud + dark debris chips
            XMFLOAT4 dustCol = (mat == MAT_BRICK)
                ? XMFLOAT4(0.64f, 0.40f, 0.32f, 0.65f)
                : ((mat == MAT_GROUND) ? XMFLOAT4(0.40f, 0.37f, 0.26f, 0.65f) : XMFLOAT4(0.62f, 0.64f, 0.60f, 0.65f));

            for (int i = 0; i < 3; ++i)
            {
                EmitParticle(
                    pos,
                    XMFLOAT3(RandSigned() * 0.85f, 0.45f + Rand01() * 0.90f, RandSigned() * 0.85f),
                    1.2f,
                    0.14f, 0.36f,
                    0.34f + Rand01() * 0.14f,
                    dustCol,
                    false);
            }
            for (int i = 0; i < 3; ++i)
            {
                EmitParticle(
                    pos,
                    XMFLOAT3(RandSigned() * 2.0f, 1.0f + Rand01() * 1.8f, RandSigned() * 2.0f),
                    8.5f,
                    0.05f, 0.02f,
                    0.26f,
                    XMFLOAT4(0.32f, 0.30f, 0.28f, 0.90f),
                    false);
            }
        }
    }

    void SpawnMuzzleSmoke(const XMFLOAT3& pos, const XMFLOAT3& forward)
    {
        for (int i = 0; i < 2; ++i)
        {
            EmitParticle(
                pos,
                XMFLOAT3(
                    forward.x * 1.3f + RandSigned() * 0.22f,
                    forward.y * 1.3f + 0.32f + Rand01() * 0.18f,
                    forward.z * 1.3f + RandSigned() * 0.22f),
                -0.25f,
                0.08f,
                0.28f,
                0.30f + Rand01() * 0.12f,
                XMFLOAT4(0.62f, 0.64f, 0.62f, 0.34f),
                false);
        }
    }

    void SpawnCustomParticle(
        const XMFLOAT3& pos,
        const XMFLOAT3& vel,
        FLOAT gravity,
        FLOAT sizeStart,
        FLOAT sizeEnd,
        FLOAT lifetime,
        const XMFLOAT4& color,
        bool additive)
    {
        EmitParticle(pos, vel, gravity, sizeStart, sizeEnd, lifetime, color, additive);
    }

    void Update(FLOAT dt)
    {
        for (int i = 0; i < MAX_PARTICLES; ++i)
        {
            Particle& p = g_Particles[i];
            if (!p.active) continue;
            p.age += dt;
            if (p.age >= p.lifetime)
            {
                p.active = false;
                continue;
            }
            p.vel.y -= p.gravity * dt;
            p.pos.x += p.vel.x * dt;
            p.pos.y += p.vel.y * dt;
            p.pos.z += p.vel.z * dt;
            if (p.pos.y < 0.02f) p.pos.y = 0.02f;
        }

        for (int i = 0; i < MAX_TRACERS; ++i)
        {
            Tracer& t = g_Tracers[i];
            if (!t.active) continue;
            t.age += dt;
            if (t.age >= t.lifetime)
            {
                t.active = false;
            }
        }
    }

    static void PushQuad(
        int& vertCount,
        const XMFLOAT3& p0, const XMFLOAT3& p1, const XMFLOAT3& p2, const XMFLOAT3& p3,
        FLOAT u0, FLOAT v0, FLOAT u1, FLOAT v1,
        FLOAT r, FLOAT g, FLOAT b, FLOAT a)
    {
        if (vertCount + 6 > MAX_BATCH_VERTS) return;
        ParticleVertex* v = g_VertBatch + vertCount;

        v[0].x = p0.x; v[0].y = p0.y; v[0].z = p0.z; v[0].u = u0; v[0].v = v0; v[0].r = r; v[0].g = g; v[0].b = b; v[0].a = a;
        v[1].x = p1.x; v[1].y = p1.y; v[1].z = p1.z; v[1].u = u1; v[1].v = v0; v[1].r = r; v[1].g = g; v[1].b = b; v[1].a = a;
        v[2].x = p2.x; v[2].y = p2.y; v[2].z = p2.z; v[2].u = u1; v[2].v = v1; v[2].r = r; v[2].g = g; v[2].b = b; v[2].a = a;

        v[3].x = p0.x; v[3].y = p0.y; v[3].z = p0.z; v[3].u = u0; v[3].v = v0; v[3].r = r; v[3].g = g; v[3].b = b; v[3].a = a;
        v[4].x = p2.x; v[4].y = p2.y; v[4].z = p2.z; v[4].u = u1; v[4].v = v1; v[4].r = r; v[4].g = g; v[4].b = b; v[4].a = a;
        v[5].x = p3.x; v[5].y = p3.y; v[5].z = p3.z; v[5].u = u0; v[5].v = v1; v[5].r = r; v[5].g = g; v[5].b = b; v[5].a = a;
        vertCount += 6;
    }

    static void BuildBillboardBatch(bool wantAdditive, int& outVertCount, const XMFLOAT3& camRight, const XMFLOAT3& camUp, const XMFLOAT3& camPos)
    {
        outVertCount = 0;

        for (int i = 0; i < MAX_PARTICLES; ++i)
        {
            const Particle& p = g_Particles[i];
            if (!p.active || p.additive != wantAdditive) continue;

            FLOAT t = p.age / p.lifetime;
            FLOAT hs = LerpF(p.sizeStart, p.sizeEnd, t) * 0.5f;
            FLOAT alpha = p.color.w * (1.0f - t);

            XMFLOAT3 rx(camRight.x * hs, camRight.y * hs, camRight.z * hs);
            XMFLOAT3 uy(camUp.x * hs,    camUp.y * hs,    camUp.z * hs);

            XMFLOAT3 p0(p.pos.x - rx.x + uy.x, p.pos.y - rx.y + uy.y, p.pos.z - rx.z + uy.z);
            XMFLOAT3 p1(p.pos.x + rx.x + uy.x, p.pos.y + rx.y + uy.y, p.pos.z + rx.z + uy.z);
            XMFLOAT3 p2(p.pos.x + rx.x - uy.x, p.pos.y + rx.y - uy.y, p.pos.z + rx.z - uy.z);
            XMFLOAT3 p3(p.pos.x - rx.x - uy.x, p.pos.y - rx.y - uy.y, p.pos.z - rx.z - uy.z);

            PushQuad(outVertCount, p0, p1, p2, p3, 0.0f, 0.0f, 1.0f, 1.0f, p.color.x, p.color.y, p.color.z, alpha);
        }

        if (wantAdditive)
        {
            for (int i = 0; i < MAX_TRACERS; ++i)
            {
                const Tracer& tr = g_Tracers[i];
                if (!tr.active) continue;

                FLOAT dx = tr.end.x - tr.start.x;
                FLOAT dy = tr.end.y - tr.start.y;
                FLOAT dz = tr.end.z - tr.start.z;
                FLOAT len = sqrtf(dx * dx + dy * dy + dz * dz);
                if (len < 0.25f) continue;

                FLOAT mx = (tr.start.x + tr.end.x) * 0.5f;
                FLOAT my = (tr.start.y + tr.end.y) * 0.5f;
                FLOAT mz = (tr.start.z + tr.end.z) * 0.5f;

                FLOAT cx = camPos.x - mx;
                FLOAT cy = camPos.y - my;
                FLOAT cz = camPos.z - mz;

                // side = normalize(cross(dir, toCam))
                FLOAT sx = dy * cz - dz * cy;
                FLOAT sy = dz * cx - dx * cz;
                FLOAT sz = dx * cy - dy * cx;
                FLOAT sLen = sqrtf(sx * sx + sy * sy + sz * sz);
                if (sLen < 1e-4f) continue;
                FLOAT scale = tr.halfWidth / sLen;
                sx *= scale; sy *= scale; sz *= scale;

                FLOAT t = tr.age / tr.lifetime;
                FLOAT alpha = tr.color.w * (1.0f - t);

                XMFLOAT3 p0(tr.start.x - sx, tr.start.y - sy, tr.start.z - sz);
                XMFLOAT3 p1(tr.end.x   - sx, tr.end.y   - sy, tr.end.z   - sz);
                XMFLOAT3 p2(tr.end.x   + sx, tr.end.y   + sy, tr.end.z   + sz);
                XMFLOAT3 p3(tr.start.x + sx, tr.start.y + sy, tr.start.z + sz);

                // u = -1.0 signals ribbon taper in PS_Particle
                PushQuad(outVertCount, p0, p1, p2, p3, -1.0f, 0.0f, -1.0f, 1.0f,
                    tr.color.x, tr.color.y, tr.color.z, alpha);
            }
        }
    }

    void Render(
        IDirect3DDevice9* dev,
        IDirect3DVertexDeclaration9* decl,
        IDirect3DVertexShader9* vs,
        IDirect3DPixelShader9* ps,
        const XMMATRIX& viewProj,
        const XMFLOAT3& camRight,
        const XMFLOAT3& camUp,
        const XMFLOAT3& camPos)
    {
        int alphaVerts = 0;
        BuildBillboardBatch(false, alphaVerts, camRight, camUp, camPos);

        int addVerts = 0;
        if (alphaVerts == 0)
        {
            BuildBillboardBatch(true, addVerts, camRight, camUp, camPos);
            if (addVerts == 0) return;
        }

        XMMATRIX wvpT = XMMatrixTranspose(viewProj);
        dev->SetVertexDeclaration(decl);
        dev->SetVertexShader(vs);
        dev->SetPixelShader(ps);
        dev->SetVertexShaderConstantF(4, (const FLOAT*)&wvpT, 4);

        dev->SetRenderState(D3DRS_ZENABLE, TRUE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);

        // Pass A: Alpha-blended dust, smoke & blood (1 draw call)
        if (alphaVerts > 0)
        {
            dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
            dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, alphaVerts / 3, g_VertBatch, sizeof(ParticleVertex));
            BuildBillboardBatch(true, addVerts, camRight, camUp, camPos);
        }

        // Pass B: Additive glowing flames, sparks & tracers (1 draw call)
        if (addVerts > 0)
        {
            dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
            dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, addVerts / 3, g_VertBatch, sizeof(ParticleVertex));
        }

        dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_CCW);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    }
}
