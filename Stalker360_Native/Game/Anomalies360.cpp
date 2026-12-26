// ============================================================================
// Anomalies360.cpp — Zone Anomalies (Electro, Springboard, Vortex)
// - Static fixed-size pool of 24 slots (18 placed across 4 Cordon fields)
// - Real vertical launch (Springboard), lift+fling (Vortex), shock burst (Electro)
// - Orbital ambient particles & expanding shockwaves culled at 65m
// - Enemy/Bandit damage & discharge via public Enemies360 helpers
// - Bolt discharge (RB) puts anomaly to sleep for 4.0s with full idle burst
// ============================================================================

#include <xtl.h>
#include <xboxmath.h>
#include <math.h>
#include "Game/Anomalies360.h"
#include "Game/Enemies360.h"
#include "Engine/Particles360.h"
#include "Engine/Audio360.h"
#include "Engine/Log360.h"

namespace Anomalies360
{
    enum AnomState
    {
        STATE_IDLE        = 0,
        STATE_ARMED       = 1,
        STATE_VORTEX_PULL = 2,
        STATE_COOLDOWN    = 3,
        STATE_DISCHARGED  = 4
    };

    static const FLOAT BOLT_DISCHARGE_RADIUS = 2.50f;
    static const FLOAT BOLT_SLEEP_TIME       = 4.00f;
    static const FLOAT CULL_DIST             = 65.0f;
    static const FLOAT CULL_DIST_SQ          = 65.0f * 65.0f;
    static const FLOAT WARN_RADIUS           = 8.00f;

    struct AnomalyInstance
    {
        bool        active;
        AnomalyType type;
        AnomState   state;
        XMFLOAT3    pos;
        FLOAT       warnRadius;
        FLOAT       triggerRadius;
        FLOAT       damage;
        FLOAT       timer;
        FLOAT       flashTimer;
        FLOAT       phase;
        FLOAT       ambientAccum;
        FLOAT       enemyScanTimer;
    };

    static AnomalyInstance g_Anomalies[MAX_ANOMALIES];
    static int             g_Count     = 0;
    static FLOAT           g_BeepTimer = 0.0f;
    static UINT32          g_AnomRng   = 0x9E3779B9u;

    static FLOAT RandSigned()
    {
        g_AnomRng = g_AnomRng * 1664525u + 1013904223u;
        return ((FLOAT)((g_AnomRng >> 8) & 0xFFFFu) / 32767.5f) - 1.0f;
    }

    static FLOAT Rand01()
    {
        return (RandSigned() + 1.0f) * 0.5f;
    }

    static void AddAnomaly(AnomalyType type, FLOAT x, FLOAT z, FLOAT phase)
    {
        if (g_Count >= MAX_ANOMALIES) return;
        AnomalyInstance& a = g_Anomalies[g_Count++];
        ZeroMemory(&a, sizeof(a));
        a.active         = true;
        a.type           = type;
        a.state          = STATE_IDLE;
        a.pos            = XMFLOAT3(x, 0.0f, z);
        a.warnRadius     = WARN_RADIUS;
        a.triggerRadius  = (type == ANOM_VORTEX) ? 2.4f : 2.2f;
        a.damage         = (type == ANOM_VORTEX) ? 38.0f : ((type == ANOM_ELECTRO) ? 30.0f : 28.0f);
        a.timer          = 0.0f;
        a.flashTimer     = 0.0f;
        a.phase          = phase;
        a.ambientAccum   = (FLOAT)(g_Count % 4) * 0.03f;
        a.enemyScanTimer = 0.04f * (FLOAT)(g_Count % 6);
    }

    static void SpawnBurstEffect(const AnomalyInstance& a, FLOAT distToPlayer)
    {
        if (a.type == ANOM_SPRINGBOARD)
        {
            // Expanding 12-particle shockwave ring + upward dust plume
            for (int k = 0; k < 12; ++k)
            {
                FLOAT ang = (FLOAT)k * (6.2831853f / 12.0f);
                FLOAT cx = cosf(ang);
                FLOAT cz = sinf(ang);
                Particles360::SpawnCustomParticle(
                    XMFLOAT3(a.pos.x + cx * 0.35f, 0.25f, a.pos.z + cz * 0.35f),
                    XMFLOAT3(cx * 7.2f, 1.4f + Rand01() * 1.2f, cz * 7.2f),
                    1.5f,
                    0.34f, 0.72f,
                    0.42f + Rand01() * 0.14f,
                    XMFLOAT4(0.84f, 0.76f, 0.56f, 0.75f),
                    false);
            }
            for (int k = 0; k < 6; ++k)
            {
                Particles360::SpawnCustomParticle(
                    XMFLOAT3(a.pos.x + RandSigned() * 0.5f, 0.2f, a.pos.z + RandSigned() * 0.5f),
                    XMFLOAT3(RandSigned() * 1.8f, 6.5f + Rand01() * 3.5f, RandSigned() * 1.8f),
                    4.0f,
                    0.24f, 0.56f,
                    0.50f,
                    XMFLOAT4(0.95f, 0.88f, 0.68f, 0.65f),
                    true);
            }
            Audio360::PlaySound3D(Audio360::SND_ANOM_BLAST, a.pos, 55.0f, 0.95f, 1.04f);
        }
        else if (a.type == ANOM_VORTEX)
        {
            // Explosive 14-particle swirling dark blast ring + bright flash core
            for (int k = 0; k < 14; ++k)
            {
                FLOAT ang = (FLOAT)k * (6.2831853f / 14.0f);
                FLOAT cx = cosf(ang);
                FLOAT cz = sinf(ang);
                Particles360::SpawnCustomParticle(
                    XMFLOAT3(a.pos.x + cx * 0.45f, 0.7f + Rand01() * 0.9f, a.pos.z + cz * 0.45f),
                    XMFLOAT3(cx * 8.4f, 2.2f + Rand01() * 2.4f, cz * 8.4f),
                    3.0f,
                    0.36f, 0.80f,
                    0.52f + Rand01() * 0.16f,
                    XMFLOAT4(0.32f, 0.28f, 0.24f, 0.80f),
                    false);
            }
            Particles360::SpawnCustomParticle(
                XMFLOAT3(a.pos.x, 1.0f, a.pos.z),
                XMFLOAT3(0.0f, 0.8f, 0.0f),
                0.0f,
                0.85f, 2.60f,
                0.28f,
                XMFLOAT4(0.82f, 0.88f, 0.96f, 0.85f),
                true);
            Audio360::PlaySound3D(Audio360::SND_ANOM_BLAST, a.pos, 58.0f, 0.98f, 0.86f);
        }
        else // ANOM_ELECTRO
        {
            // 16-particle upward cyan-blue additive electric spark swarm
            for (int k = 0; k < 16; ++k)
            {
                FLOAT ang = (FLOAT)k * (6.2831853f / 16.0f) + RandSigned() * 0.2f;
                FLOAT spd = 1.6f + Rand01() * 4.2f;
                Particles360::SpawnCustomParticle(
                    XMFLOAT3(a.pos.x + cosf(ang) * 0.45f, 0.2f + Rand01() * 0.6f, a.pos.z + sinf(ang) * 0.45f),
                    XMFLOAT3(cosf(ang) * spd, 3.8f + Rand01() * 4.8f, sinf(ang) * spd),
                    5.5f,
                    0.18f + Rand01() * 0.12f, 0.03f,
                    0.32f + Rand01() * 0.20f,
                    XMFLOAT4(0.34f, 0.84f, 1.00f, 0.95f),
                    true);
            }
            Particles360::SpawnCustomParticle(
                XMFLOAT3(a.pos.x, 0.9f, a.pos.z),
                XMFLOAT3(0.0f, 0.4f, 0.0f),
                0.0f,
                0.75f, 2.30f,
                0.22f,
                XMFLOAT4(0.72f, 0.94f, 1.00f, 0.95f),
                true);
            Audio360::PlaySound3D(Audio360::SND_ANOM_ELECTRO, a.pos, 55.0f, 0.92f, 1.00f);
        }
        (void)distToPlayer;
    }

    static void SpawnAmbientParticles(AnomalyInstance& a, FLOAT dt, FLOAT nowSec)
    {
        a.ambientAccum += dt;
        const FLOAT step = (a.type == ANOM_VORTEX) ? 0.09f : 0.12f;
        if (a.ambientAccum < step) return;
        a.ambientAccum -= step;

        FLOAT ang = nowSec * 2.2f + a.phase * 3.1f + RandSigned() * 1.4f;
        if (a.type == ANOM_SPRINGBOARD)
        {
            // Swirling ground dust & dry leaves orbiting low
            FLOAT rad = 1.15f + Rand01() * 0.85f;
            FLOAT cx  = cosf(ang);
            FLOAT cz  = sinf(ang);
            Particles360::SpawnCustomParticle(
                XMFLOAT3(a.pos.x + cx * rad, 0.08f + Rand01() * 0.20f, a.pos.z + cz * rad),
                XMFLOAT3(-cz * 1.85f, 0.45f + Rand01() * 0.45f, cx * 1.85f),
                0.35f,
                0.13f + Rand01() * 0.08f, 0.28f,
                0.80f + Rand01() * 0.35f,
                XMFLOAT4(0.62f, 0.54f, 0.36f, 0.48f),
                false);
        }
        else if (a.type == ANOM_VORTEX)
        {
            // Dark rising spiral of leaves and dust visible from afar
            FLOAT rad = 1.35f + Rand01() * 1.10f;
            FLOAT cx  = cosf(ang);
            FLOAT cz  = sinf(ang);
            Particles360::SpawnCustomParticle(
                XMFLOAT3(a.pos.x + cx * rad, 0.15f + Rand01() * 0.35f, a.pos.z + cz * rad),
                XMFLOAT3(-cz * 2.6f - cx * 0.9f, 1.45f + Rand01() * 1.10f, cx * 2.6f - cz * 0.9f),
                -0.2f,
                0.18f + Rand01() * 0.10f, 0.36f,
                0.95f + Rand01() * 0.40f,
                XMFLOAT4(0.24f, 0.22f, 0.19f, 0.62f),
                false);
        }
        else // ANOM_ELECTRO
        {
            // Floating cyan-blue additive sparks
            FLOAT rad = Rand01() * 1.65f;
            FLOAT cx  = cosf(ang);
            FLOAT cz  = sinf(ang);
            Particles360::SpawnCustomParticle(
                XMFLOAT3(a.pos.x + cx * rad, 0.18f + Rand01() * 0.55f, a.pos.z + cz * rad),
                XMFLOAT3(RandSigned() * 0.35f, 0.65f + Rand01() * 0.85f, RandSigned() * 0.35f),
                0.0f,
                0.10f + Rand01() * 0.06f, 0.02f,
                0.50f + Rand01() * 0.30f,
                XMFLOAT4(0.32f, 0.82f, 1.00f, 0.85f),
                true);
        }
    }

    void Reset()
    {
        ZeroMemory(g_Anomalies, sizeof(g_Anomalies));
        g_Count     = 0;
        g_BeepTimer = 0.0f;
        g_AnomRng   = 0x9E3779B9u;

        // Field 1: Hollow near road between Rookie Village & East ATP (X=[24..38], Z=[-20..8])
        AddAnomaly(ANOM_SPRINGBOARD,  25.5f, -14.0f, 0.2f);
        AddAnomaly(ANOM_ELECTRO,      32.0f, -18.0f, 0.8f);
        AddAnomaly(ANOM_VORTEX,       28.0f,   4.0f, 1.4f);
        AddAnomaly(ANOM_SPRINGBOARD,  35.5f,  -4.5f, 2.1f);
        AddAnomaly(ANOM_VORTEX,       33.0f,   8.0f, 2.7f);

        // Field 2: Ravine & slope near the Elevator (X=[-34..-8], Z=[120..166])
        AddAnomaly(ANOM_SPRINGBOARD, -10.0f, 124.0f, 0.5f);
        AddAnomaly(ANOM_VORTEX,      -16.5f, 132.0f, 1.9f);
        AddAnomaly(ANOM_ELECTRO,     -32.0f, 162.0f, 3.1f);
        AddAnomaly(ANOM_SPRINGBOARD, -25.0f, 152.0f, 4.0f);

        // Field 3: East field north of the road bridge (X=[28..46], Z=[58..114])
        AddAnomaly(ANOM_ELECTRO,      30.0f,  62.0f, 1.1f);
        AddAnomaly(ANOM_SPRINGBOARD,  37.5f,  70.0f, 2.3f);
        AddAnomaly(ANOM_VORTEX,       42.0f, 108.0f, 3.6f);
        AddAnomaly(ANOM_VORTEX,       35.0f,  98.0f, 4.9f);

        // Field 4: Railway embankment & west bypass tunnel (X=[-44..-4], Z=[202..254])
        AddAnomaly(ANOM_SPRINGBOARD,  -6.0f, 206.0f, 0.7f);
        AddAnomaly(ANOM_VORTEX,      -16.0f, 214.0f, 2.0f);
        AddAnomaly(ANOM_ELECTRO,     -28.0f, 224.0f, 3.4f);
        AddAnomaly(ANOM_ELECTRO,     -42.0f, 243.5f, 4.6f);
        AddAnomaly(ANOM_VORTEX,      -42.0f, 252.5f, 5.5f);

        Log360::Write("[ANOMALY] Initialized %d/%d Zone anomalies across 4 Cordon fields", g_Count, MAX_ANOMALIES);
    }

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
        AnomalyType& outNearestType)
    {
        outPlayerDamage = 0.0f;
        outPullDX       = 0.0f;
        outPullDZ       = 0.0f;
        outImpulse      = XMFLOAT3(0.0f, 0.0f, 0.0f);
        outCamShake     = 0.0f;
        outDangerLevel  = 0.0f;
        outNearestType  = ANOM_ELECTRO;

        FLOAT bestDanger = 0.0f;

        for (int i = 0; i < g_Count; ++i)
        {
            AnomalyInstance& a = g_Anomalies[i];
            if (!a.active) continue;

            if (a.flashTimer > 0.0f)
            {
                a.flashTimer = (a.flashTimer > dt) ? (a.flashTimer - dt) : 0.0f;
            }

            FLOAT dx     = a.pos.x - playerPos.x;
            FLOAT dz     = a.pos.z - playerPos.z;
            FLOAT distSq = dx * dx + dz * dz;

            if (a.state == STATE_DISCHARGED || a.state == STATE_COOLDOWN)
            {
                a.timer -= dt;
                if (a.timer <= 0.0f)
                {
                    a.state = STATE_IDLE;
                    a.timer = 0.0f;
                }
                continue;
            }

            // Distance culling (65m) for ambient particles & enemy checks
            if (distSq > CULL_DIST_SQ && a.state == STATE_IDLE)
            {
                continue;
            }

            FLOAT dist = sqrtf(distSq);

            // Proximity warning level for detector beep & HUD (< 8.0m)
            if (dist < a.warnRadius)
            {
                FLOAT danger = 1.0f - (dist / a.warnRadius);
                if (danger > bestDanger)
                {
                    bestDanger     = danger;
                    outNearestType = a.type;
                }
            }

            // Orbital ambient particles within 65m
            SpawnAmbientParticles(a, dt, nowSec);

            // Staggered enemy/bandit hit check in STATE_IDLE
            if (a.state == STATE_IDLE)
            {
                a.enemyScanTimer -= dt;
                if (a.enemyScanTimer <= 0.0f)
                {
                    a.enemyScanTimer = 0.25f;
                    int eIdx = -1;
                    XMFLOAT3 ePos(0.0f, 0.0f, 0.0f);
                    if (Enemies360::FindNearestAliveEnemy(a.pos, a.triggerRadius, eIdx, ePos))
                    {
                        a.state      = STATE_COOLDOWN;
                        a.timer      = 2.50f;
                        a.flashTimer = 0.55f;
                        SpawnBurstEffect(a, dist);
                        Enemies360::DamageEnemyFromFriendly(eIdx, a.damage, a.pos);
                        Log360::Write("[ANOMALY] Enemy #%d hit by type=%d (-%.0f HP)", eIdx, (int)a.type, a.damage);
                        continue;
                    }
                }

                if (!playerProtected && dist <= a.triggerRadius)
                {
                    if (a.type == ANOM_VORTEX)
                    {
                        a.state = STATE_VORTEX_PULL;
                        a.timer = 1.10f; // 1.1s pull & levitation before explosive fling
                        outCamShake += 0.35f;
                    }
                    else
                    {
                        a.state = STATE_ARMED;
                        a.timer = (a.type == ANOM_SPRINGBOARD) ? 0.20f : 0.25f;
                    }
                }
            }
            else if (a.state == STATE_ARMED)
            {
                a.timer -= dt;
                if (a.timer <= 0.0f)
                {
                    a.state      = STATE_COOLDOWN;
                    a.timer      = 2.00f;
                    a.flashTimer = 0.55f;
                    SpawnBurstEffect(a, dist);

                    if (a.type == ANOM_SPRINGBOARD)
                    {
                        outCamShake += 0.65f;
                        if (!playerProtected && dist <= a.triggerRadius + 0.45f)
                        {
                            outPlayerDamage += a.damage;
                            outImpulse.x    += RandSigned() * 4.5f;
                            outImpulse.y     = (outImpulse.y > 13.5f) ? outImpulse.y : 13.5f; // ~4.5m vertical launch
                            outImpulse.z    += RandSigned() * 4.5f;
                            Log360::Write("[ANOMALY] Springboard launch (-%.0f HP, vy=13.5)", a.damage);
                        }
                    }
                    else // ANOM_ELECTRO
                    {
                        outCamShake += 0.45f;
                        if (!playerProtected && dist <= a.triggerRadius + 0.45f)
                        {
                            outPlayerDamage += a.damage;
                            Log360::Write("[ANOMALY] Electro shock (-%.0f HP)", a.damage);
                        }
                    }
                }
            }
            else if (a.state == STATE_VORTEX_PULL)
            {
                a.timer -= dt;

                // Continuous inward pull + lift up to ~2.5-3.0m above ground
                if (!playerProtected)
                {
                    if (dist > 0.20f)
                    {
                        FLOAT pullRate = 5.2f * dt;
                        outPullDX += (dx / dist) * pullRate;
                        outPullDZ += (dz / dist) * pullRate;
                    }
                    if (playerPos.y < 4.5f)
                    {
                        outImpulse.y = (outImpulse.y > 5.8f) ? outImpulse.y : 5.8f;
                    }
                    outCamShake += 0.45f * dt * 2.5f;
                }

                // Swirling debris during vortex squeeze
                FLOAT sAng = nowSec * 11.0f + a.phase;
                Particles360::SpawnCustomParticle(
                    XMFLOAT3(a.pos.x + cosf(sAng) * 1.1f, 0.3f + Rand01() * 1.4f, a.pos.z + sinf(sAng) * 1.1f),
                    XMFLOAT3(-sinf(sAng) * 5.2f, 2.8f, cosf(sAng) * 5.2f),
                    0.0f,
                    0.18f, 0.40f,
                    0.38f,
                    XMFLOAT4(0.32f, 0.28f, 0.22f, 0.72f),
                    false);

                if (a.timer <= 0.0f)
                {
                    a.state      = STATE_COOLDOWN;
                    a.timer      = 2.20f;
                    a.flashTimer = 0.60f;
                    SpawnBurstEffect(a, dist);
                    outCamShake += 0.90f;

                    if (!playerProtected)
                    {
                        FLOAT fAng = (dist > 0.1f) ? atan2f(-dz, -dx) : (nowSec * 3.1f);
                        outPlayerDamage += a.damage;
                        outImpulse.x    += cosf(fAng) * 11.5f;
                        outImpulse.y     = (outImpulse.y > 7.5f) ? outImpulse.y : 7.5f;
                        outImpulse.z    += sinf(fAng) * 11.5f;
                        Log360::Write("[ANOMALY] Vortex blast fling (-%.0f HP)", a.damage);
                    }
                }
            }
        }

        outDangerLevel = bestDanger;

        // Rhythmic detector warning beep when closer than 8.0m
        if (bestDanger > 0.02f && !playerProtected)
        {
            g_BeepTimer -= dt;
            if (g_BeepTimer <= 0.0f)
            {
                Audio360::PlayDetectorBeep();
                g_BeepTimer = 0.55f - bestDanger * 0.42f; // 0.55s -> 0.13s rapid warning ticks
                if (g_BeepTimer < 0.13f) g_BeepTimer = 0.13f;
            }
        }
        else
        {
            g_BeepTimer = 0.05f;
        }
    }

    void Render(FLOAT nowSec, const XMFLOAT3& playerPos, DrawCubeCallback drawCube)
    {
        if (drawCube == NULL) return;

        for (int i = 0; i < g_Count; ++i)
        {
            const AnomalyInstance& a = g_Anomalies[i];
            if (!a.active) continue;

            FLOAT dx = a.pos.x - playerPos.x;
            FLOAT dz = a.pos.z - playerPos.z;
            if ((dx * dx + dz * dz) > CULL_DIST_SQ) continue;

            FLOAT t      = nowSec + a.phase;
            bool  asleep = (a.state == STATE_DISCHARGED);
            FLOAT armedB = (a.state == STATE_ARMED || a.state == STATE_VORTEX_PULL) ? 1.0f : 0.0f;
            FLOAT flashB = (a.flashTimer > 0.0f) ? (a.flashTimer / 0.60f) : 0.0f;
            FLOAT boost  = armedB * 0.65f + flashB * 0.95f;

            // Dimmed/blinking indicator while sleeping after bolt discharge (last 1.0s warns of wake-up)
            if (asleep && flashB <= 0.01f)
            {
                bool wakeBlink = (a.timer < 1.0f) && (sinf(nowSec * 16.0f) > 0.0f);
                if (!wakeBlink)
                {
                    XMFLOAT4 dimCol = (a.type == ANOM_SPRINGBOARD)
                        ? XMFLOAT4(0.32f, 0.28f, 0.18f, 0.0f)
                        : ((a.type == ANOM_VORTEX)
                            ? XMFLOAT4(0.20f, 0.20f, 0.22f, 0.0f)
                            : XMFLOAT4(0.14f, 0.28f, 0.36f, 0.0f));
                    drawCube(
                        XMMatrixScaling(1.05f, 0.03f, 1.05f)
                        * XMMatrixRotationY(a.phase)
                        * XMMatrixTranslation(a.pos.x, 0.02f, a.pos.z),
                        dimCol, false);
                    continue;
                }
            }

            if (a.type == ANOM_ELECTRO)
            {
                // Glowing cyan-blue ground nodes, jagged vertical arc & additive flash core
                XMFLOAT4 arcCol(0.28f + 0.55f * boost, 0.78f + 0.22f * boost, 1.00f, 0.0f);
                XMFLOAT4 coreCol(0.75f, 0.95f, 1.00f, 0.0f);

                for (int k = 0; k < 4; ++k)
                {
                    FLOAT ang = t * 2.6f + (FLOAT)k * 1.5708f;
                    FLOAT rad = 1.40f - armedB * 0.30f + flashB * 1.60f + 0.12f * sinf(t * 5.0f + (FLOAT)k);
                    FLOAT ox  = a.pos.x + cosf(ang) * rad;
                    FLOAT oz  = a.pos.z + sinf(ang) * rad;
                    FLOAT oy  = 0.24f + 0.16f * sinf(t * 6.5f + (FLOAT)k * 1.7f);
                    drawCube(
                        XMMatrixScaling(0.24f + 0.16f * flashB, 0.12f + 0.16f * boost, 0.24f + 0.16f * flashB)
                        * XMMatrixRotationY(ang)
                        * XMMatrixTranslation(ox, oy, oz),
                        arcCol, true);
                }

                FLOAT coreH = 0.80f + 1.15f * boost + 0.22f * sinf(t * 11.0f);
                drawCube(
                    XMMatrixScaling(0.14f + 0.26f * boost, coreH, 0.14f + 0.26f * boost)
                    * XMMatrixRotationY(t * 4.8f)
                    * XMMatrixTranslation(a.pos.x, coreH * 0.5f + 0.05f, a.pos.z),
                    coreCol, true);
            }
            else if (a.type == ANOM_SPRINGBOARD)
            {
                // Pulsing translucent air ring (8 rotating arc segments) expanding sharply on burst
                FLOAT pulse   = 0.5f + 0.5f * sinf(t * 4.2f);
                FLOAT ringRad = 1.65f + 0.22f * pulse + flashB * 2.80f;
                XMFLOAT4 ringCol(0.76f + 0.24f * boost, 0.72f + 0.24f * boost, 0.56f + 0.20f * boost, 0.0f);
                XMFLOAT4 discCol(0.32f, 0.30f, 0.24f, 0.45f);

                drawCube(
                    XMMatrixScaling(2.1f, 0.02f, 2.1f)
                    * XMMatrixRotationY(a.phase)
                    * XMMatrixTranslation(a.pos.x, 0.02f, a.pos.z),
                    discCol, false);

                for (int k = 0; k < 8; ++k)
                {
                    FLOAT ang = t * 1.9f + (FLOAT)k * 0.785398f;
                    FLOAT ox  = a.pos.x + cosf(ang) * ringRad;
                    FLOAT oz  = a.pos.z + sinf(ang) * ringRad;
                    FLOAT oy  = 0.12f + 0.08f * pulse + flashB * 0.55f;
                    drawCube(
                        XMMatrixScaling(0.20f, 0.06f + 0.10f * flashB, 0.62f + 0.26f * flashB)
                        * XMMatrixRotationY(-ang)
                        * XMMatrixTranslation(ox, oy, oz),
                        ringCol, true);
                }
            }
            else // ANOM_VORTEX
            {
                // Dark swirling debris funnel + expanding shockwave ring on burst
                XMFLOAT4 dustCol(0.26f + 0.16f * boost, 0.24f + 0.14f * boost, 0.22f + 0.14f * boost, 0.45f);
                XMFLOAT4 coreCol(0.60f + 0.35f * boost, 0.66f + 0.30f * boost, 0.74f + 0.25f * boost, 0.0f);

                for (int k = 0; k < 6; ++k)
                {
                    FLOAT ang = -t * (4.0f + 2.5f * armedB) + (FLOAT)k * 1.0472f;
                    FLOAT rad = 1.35f - armedB * 0.45f + flashB * 2.40f;
                    FLOAT ox  = a.pos.x + cosf(ang) * rad;
                    FLOAT oz  = a.pos.z + sinf(ang) * rad;
                    FLOAT oy  = 0.32f + (FLOAT)k * 0.28f + 0.16f * sinf(t * 4.5f + (FLOAT)k);
                    drawCube(
                        XMMatrixScaling(0.26f + 0.14f * flashB, 0.18f, 0.26f + 0.14f * flashB)
                        * XMMatrixRotationY(ang)
                        * XMMatrixRotationX(0.35f)
                        * XMMatrixTranslation(ox, oy, oz),
                        dustCol, false);
                }

                FLOAT colH = 2.60f + 0.45f * sinf(t * 5.0f) + 1.00f * boost;
                drawCube(
                    XMMatrixScaling(0.22f + 0.22f * boost, colH, 0.22f + 0.22f * boost)
                    * XMMatrixRotationY(t * 5.8f)
                    * XMMatrixTranslation(a.pos.x, colH * 0.5f + 0.08f, a.pos.z),
                    coreCol, true);
            }
        }
    }

    bool TryDischargeByBolt(const XMFLOAT3& boltPos)
    {
        if (boltPos.y > 3.0f) return false;
        bool dischargedAny = false;
        FLOAT rSq = BOLT_DISCHARGE_RADIUS * BOLT_DISCHARGE_RADIUS;

        for (int i = 0; i < g_Count; ++i)
        {
            AnomalyInstance& a = g_Anomalies[i];
            if (!a.active) continue;
            if (a.state != STATE_IDLE && a.state != STATE_ARMED) continue;

            FLOAT dx = boltPos.x - a.pos.x;
            FLOAT dz = boltPos.z - a.pos.z;
            if ((dx * dx + dz * dz) <= rSq)
            {
                a.state      = STATE_DISCHARGED;
                a.timer      = BOLT_SLEEP_TIME;
                a.flashTimer = 0.55f;
                SpawnBurstEffect(a, sqrtf(dx * dx + dz * dz));

                Log360::Write("[ANOMALY] Discharged by bolt type=%d (sleep %.1fs)", (int)a.type, BOLT_SLEEP_TIME);
                dischargedAny = true;
            }
        }
        return dischargedAny;
    }

    int GetCount()
    {
        return g_Count;
    }

    void GetAnomalyInfo(int index, XMFLOAT3& outPos, AnomalyType& outType, bool& outArmed)
    {
        if (index < 0 || index >= g_Count)
        {
            outPos   = XMFLOAT3(0.0f, 0.0f, 0.0f);
            outType  = ANOM_ELECTRO;
            outArmed = false;
            return;
        }
        outPos   = g_Anomalies[index].pos;
        outType  = g_Anomalies[index].type;
        outArmed = (g_Anomalies[index].state == STATE_ARMED || g_Anomalies[index].state == STATE_VORTEX_PULL);
    }
}
