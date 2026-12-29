#pragma once

#include <xtl.h>
#include <xboxmath.h>

// ============================================================================
// Audio360.h — Native Xbox 360 XAudio2 Engine (U2Ray Engine)
// - Init-only PCM 16-bit 22050 Hz mono WAV loader (RIFF/fmt/data, LE->BE swap)
// - Zero heap allocations in game loop
// - Built-in procedural SFX fallback when external WAV files are absent
// ============================================================================

namespace Audio360
{
    enum SoundId
    {
        SND_AMBIENT       = 0,
        SND_LOOP_EMITTER  = 1,
        SND_SHOT          = 2,
        SND_SHOT_HEAVY    = 3,
        SND_RELOAD        = 4,
        SND_EMPTY         = 5,
        SND_STEP_1        = 6,
        SND_STEP_2        = 7,
        SND_BLAST         = 8,
        SND_PULSE         = 9,
        SND_BEEP          = 10,
        SND_IMPACT        = 11,
        SND_PICKUP        = 12,
        SND_HIT           = 13,
        SND_SPLASH        = 14,
        SND_COUNT         = 15
    };

    enum SfxId
    {
        SFX_THUNDER = 0,
        SFX_SHOT    = 1,
        SFX_RELOAD  = 2,
        SFX_HIT     = 3,
        SFX_PICKUP  = 4,
        SFX_STEP    = 5,
        SFX_NOTIFY  = 6,
        SFX_UI_BEEP = 7,
        SFX_COUNT   = 8
    };

    bool Init();
    void Shutdown();

    void SetListener(const XMFLOAT3& pos, FLOAT yaw);
    void Update(const XMFLOAT3& listenerPos, const XMFLOAT3& emitterPos);

    void PlaySound3D(
        SoundId id,
        const XMFLOAT3& worldPos,
        FLOAT maxDist = 55.0f,
        FLOAT baseVol = 0.85f,
        FLOAT pitch = 1.0f
    );

    void SetAmbientGain(FLOAT gain);
    void SetOutdoorAmbient(bool outdoors);
    void Play(SfxId id);
    void PlayShot();
    void PlayReload();
    void PlayFootstep(bool sprinting);
    void PlayClick();
    void PlayPickup();
    void PlaySplash();
    void StopSplash();
    void PlayMenuMusic();
    void StopMenuMusic();
}
