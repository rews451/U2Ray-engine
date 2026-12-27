#pragma once

#include <xtl.h>
#include <xboxmath.h>

namespace Audio360
{
    enum SoundId
    {
        SND_AMBIENT_CORDON = 0,
        SND_CAMPFIRE       = 1,
        SND_AK74_SHOOT     = 2,
        SND_BM16_SHOOT     = 3,
        SND_RELOAD         = 4,
        SND_EMPTY          = 5,
        SND_STEP_1         = 6,
        SND_STEP_2         = 7,
        SND_ANOM_BLAST     = 8,
        SND_ANOM_ELECTRO   = 9,
        SND_DETECTOR_BEEP  = 10,
        SND_BOLT_HIT       = 11,
        SND_PICKUP         = 12,
        SND_HIT_FLESH      = 13,
        SND_SPLASH        = 14,   // XENRAY intro sting (silent if the .wav is absent)
        SND_COUNT          = 15
    };

    bool Init();
    void Shutdown();

    void SetListener(const XMFLOAT3& pos, FLOAT yaw);
    void Update(const XMFLOAT3& playerPos, const XMFLOAT3& campfirePos);

    void PlaySound3D(
        SoundId id,
        const XMFLOAT3& worldPos,
        FLOAT maxDist = 55.0f,
        FLOAT baseVol = 0.85f,
        FLOAT pitch = 1.0f
    );

    void PlayGunshot();
    void PlayShotgunShot();
    void PlayPickup();
    void SetAmbientWindGain(FLOAT gain);
    void PlayDryFire();
    void PlayReload();
    void PlayFootstep(bool sprinting);
    void PlayFlashlightClick();
    void PlayDetectorBeep();
    void PlayBoltHit(const XMFLOAT3& worldPos);
    void PlayEnemyShot(FLOAT distance);
    void PlayHitMarker();
    void PlayHeadshot();
    void PlayDogBark(FLOAT distance);

    // XENRAY splash intro sting (2D, dedicated voice so it can be stopped on skip)
    void PlaySplash();
    void StopSplash();

    // Main menu music: loops game:\Data\Sounds\menu_music.wav while STATE_MAIN_MENU
    // is active. Missing/broken file -> logs "[AUDIO] Missing menu music", stays silent.
    void PlayMenuMusic();
    void StopMenuMusic();

    // Procedural zero-dependency SFX (always available even without .wav files)
    enum SfxId
    {
        SFX_THUNDER = 0,
        SFX_SHOT    = 1,
        SFX_RELOAD  = 2,
        SFX_HIT     = 3,
        SFX_PICKUP  = 4,
        SFX_COUNT   = 5
    };
    void Play(SfxId id);
}
