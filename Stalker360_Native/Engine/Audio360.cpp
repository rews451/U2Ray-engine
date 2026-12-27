// ============================================================================
// Audio360.cpp — Native Xbox 360 XAudio2 Engine (Authentic SoC WAV + Fallback)
// - Loads all 15 PCM 16-bit 22050 Hz Mono .wav clips from game:\Data\Sounds\
//   once during Init() into a fixed static arena (zero heap allocs in loop)
// - Explicit Little-Endian RIFF/fmt/data parsing + LE->BE int16 PCM byte-swap
//   for PowerPC Big-Endian XAudio2 (prevents white-noise corruption!)
// - Automatic fallback to built-in procedural clips if any .wav is missing
// - Pool of 12 one-shot SourceVoices + 2 looping ambient SourceVoices
//   with distance attenuation and equal-power stereo L/R panning
// ============================================================================

#include <xtl.h>
#include <xaudio2.h>
#include <math.h>
#include "Audio360.h"
#include "Log360.h"

namespace Audio360
{
    static const UINT32 SAMPLE_RATE     = 22050;
    static const int    VOICE_POOL_SIZE = 12;

    // Fallback procedural clip lengths
    static const UINT32 GUNSHOT_SAMPLES    = (SAMPLE_RATE * 42) / 100;
    static const UINT32 RELOAD_SAMPLES     = (SAMPLE_RATE * 72) / 100;
    static const UINT32 FOOTSTEP_SAMPLES   = (SAMPLE_RATE * 14) / 100;
    static const UINT32 FLASHCLICK_SAMPLES = (SAMPLE_RATE * 5) / 100;
    static const UINT32 WIND_SAMPLES       = (SAMPLE_RATE * 35) / 10;
    static const UINT32 CAMPFIRE_SAMPLES   = SAMPLE_RATE * 3;
    static const UINT32 ENEMY_SHOT_SAMPLES = (SAMPLE_RATE * 28) / 100;
    static const UINT32 HITMARKER_SAMPLES  = (SAMPLE_RATE * 6) / 100;
    static const UINT32 DOGBARK_SAMPLES    = (SAMPLE_RATE * 22) / 100;
    static const UINT32 DRYFIRE_SAMPLES    = (SAMPLE_RATE * 5) / 100;
    static const UINT32 HEADSHOT_SAMPLES   = (SAMPLE_RATE * 9) / 100;
    static const UINT32 SHOTGUN_SAMPLES    = (SAMPLE_RATE * 58) / 100;
    static const UINT32 PICKUP_SAMPLES     = (SAMPLE_RATE * 14) / 100;

    // Static fallback procedural PCM buffers (Big-Endian native short)
    static short g_PcmGunshot[GUNSHOT_SAMPLES];
    static short g_PcmReload[RELOAD_SAMPLES];
    static short g_PcmFootstep[FOOTSTEP_SAMPLES];
    static short g_PcmFlashClick[FLASHCLICK_SAMPLES];
    static short g_PcmWind[WIND_SAMPLES];
    static short g_PcmCampfire[CAMPFIRE_SAMPLES];
    static short g_PcmEnemyShot[ENEMY_SHOT_SAMPLES];
    static short g_PcmHitMarker[HITMARKER_SAMPLES];
    static short g_PcmDogBark[DOGBARK_SAMPLES];
    static short g_PcmDryFire[DRYFIRE_SAMPLES];
    static short g_PcmHeadshot[HEADSHOT_SAMPLES];
    static short g_PcmShotgun[SHOTGUN_SAMPLES];
    static short g_PcmPickup[PICKUP_SAMPLES];

    // Static WAV arena & file read buffer (zero-alloc, ~2.0 MB static BSS total)
    static const UINT32 WAV_POOL_SAMPLES = 768 * 1024;  // 1.5 MB for all 14 WAV PCM clips (~0.87 MB used)
    static const DWORD  WAV_READ_BUF_SZ  = 512 * 1024;  // 512 KB temp read buffer (Init only)
    static short        g_WavPool[WAV_POOL_SAMPLES];
    static UINT32       g_WavPoolCursor  = 0;
    static BYTE         g_WavReadBuf[WAV_READ_BUF_SZ];

    struct SoundClip
    {
        const short* pcm;
        UINT32       sampleCount;
        bool         fromWav;
    };

    static SoundClip g_Clips[SND_COUNT];

    static const char* const g_WavPaths[SND_COUNT] =
    {
        "game:\\Data\\Sounds\\ambient_cordon.wav", // SND_AMBIENT_CORDON
        "game:\\Data\\Sounds\\campfire.wav",       // SND_CAMPFIRE
        "game:\\Data\\Sounds\\ak74_shoot.wav",     // SND_AK74_SHOOT
        "game:\\Data\\Sounds\\bm16_shoot.wav",     // SND_BM16_SHOOT
        "game:\\Data\\Sounds\\reload.wav",         // SND_RELOAD
        "game:\\Data\\Sounds\\empty.wav",          // SND_EMPTY
        "game:\\Data\\Sounds\\step_1.wav",         // SND_STEP_1
        "game:\\Data\\Sounds\\step_2.wav",         // SND_STEP_2
        "game:\\Data\\Sounds\\anom_blast.wav",     // SND_ANOM_BLAST
        "game:\\Data\\Sounds\\anom_electro.wav",   // SND_ANOM_ELECTRO
        "game:\\Data\\Sounds\\detector_beep.wav",  // SND_DETECTOR_BEEP
        "game:\\Data\\Sounds\\bolt_hit.wav",       // SND_BOLT_HIT
        "game:\\Data\\Sounds\\pickup.wav",         // SND_PICKUP
        "game:\\Data\\Sounds\\hit_flesh.wav",      // SND_HIT_FLESH
        "game:\\Data\\Sounds\\splash_xenray.wav"   // SND_SPLASH (XENRAY intro sting)
    };

    static IXAudio2*               g_pXAudio2       = NULL;
    static IXAudio2MasteringVoice* g_pMasterVoice   = NULL;
    static IXAudio2SourceVoice*    g_pSfxVoices[VOICE_POOL_SIZE];
    static IXAudio2SourceVoice*    g_pWindVoice     = NULL;
    static IXAudio2SourceVoice*    g_pFireVoice     = NULL;
    static IXAudio2SourceVoice*    g_pSplashVoice   = NULL;
    static IXAudio2SourceVoice*    g_pMenuVoice     = NULL;   // menu music loop (2D, dedicated)

    // Main menu music: loaded lazily on the first PlayMenuMusic() call from
    // game:\Data\Sounds\menu_music.wav (capped by the shared 512 KB read buffer).
    static const UINT32 MENU_MUSIC_MAX_SAMPLES = WAV_READ_BUF_SZ / 2u;
    static short        g_MenuMusicPcm[MENU_MUSIC_MAX_SAMPLES];
    static UINT32       g_MenuMusicSamples   = 0;
    static bool         g_MenuMusicLoadDone = false;   // tried once, success or not
    static UINT32                  g_MasterChannels = 2;
    static int                     g_VoiceCursor    = 0;
    static bool                    g_Initialized    = false;
    static bool                    g_StepToggle     = false;
    static XMFLOAT3                g_ListenerPos    = XMFLOAT3(0.0f, 1.7f, 0.0f);
    static FLOAT                   g_ListenerYaw    = 0.0f;
    static UINT32                  g_RngState       = 0x19860426u;

    static FLOAT NextRandSigned()
    {
        g_RngState = g_RngState * 1664525u + 1013904223u;
        return ((FLOAT)((g_RngState >> 8) & 0xFFFFu) / 32767.5f) - 1.0f;
    }

    static FLOAT ClampF(FLOAT v, FLOAT lo, FLOAT hi)
    {
        return (v < lo) ? lo : ((v > hi) ? hi : v);
    }

    static short FloatToPcm16(FLOAT s)
    {
        if (s >  0.98f) s =  0.98f;
        if (s < -0.98f) s = -0.98f;
        return (short)(s * 32760.0f);
    }

    // Explicit Little-Endian readers (safe on Big-Endian PowerPC)
    static UINT16 ReadLE16(const BYTE* p)
    {
        return (UINT16)((UINT16)p[0] | ((UINT16)p[1] << 8));
    }

    static UINT32 ReadLE32(const BYTE* p)
    {
        return ((UINT32)p[0])
             | ((UINT32)p[1] << 8)
             | ((UINT32)p[2] << 16)
             | ((UINT32)p[3] << 24);
    }

    static bool FourCCEq(const BYTE* p, const char* tag)
    {
        return p[0] == (BYTE)tag[0]
            && p[1] == (BYTE)tag[1]
            && p[2] == (BYTE)tag[2]
            && p[3] == (BYTE)tag[3];
    }

    static void SynthesizeAllClips()
    {
        const FLOAT twoPi = 6.2831853f;

        // 1. AK-74 Gunshot
        {
            g_RngState = 10101u;
            FLOAT lp = 0.0f, tailLp = 0.0f;
            for (UINT32 i = 0; i < GUNSHOT_SAMPLES; ++i)
            {
                FLOAT t = (FLOAT)i / (FLOAT)SAMPLE_RATE;
                FLOAT n = NextRandSigned();
                FLOAT crack = n * expf(-t * 95.0f) * 0.95f;
                FLOAT freq = 150.0f + (52.0f - 150.0f) * (t * 16.0f > 1.0f ? 1.0f : t * 16.0f);
                FLOAT body = sinf(twoPi * freq * t) * expf(-t * 28.0f) * 0.65f;
                lp = lp * 0.78f + n * 0.22f;
                tailLp = tailLp * 0.90f + lp * 0.10f;
                FLOAT tail = tailLp * expf(-t * 7.5f) * 0.50f;
                g_PcmGunshot[i] = FloatToPcm16(crack + body + tail);
            }
        }

        // 2. AK-74 Reload
        {
            g_RngState = 20202u;
            FLOAT bp = 0.0f;
            for (UINT32 i = 0; i < RELOAD_SAMPLES; ++i)
            {
                FLOAT t = (FLOAT)i / (FLOAT)SAMPLE_RATE;
                FLOAT n = NextRandSigned();
                bp = bp * 0.65f + n * 0.35f;
                FLOAT s = 0.0f;
                if (t > 0.05f && t < 0.18f)
                {
                    FLOAT lt = t - 0.05f;
                    s += (bp * 0.6f + sinf(twoPi * 1150.0f * lt) * 0.4f) * expf(-lt * 45.0f);
                }
                if (t > 0.25f && t < 0.44f)
                {
                    FLOAT lt = t - 0.25f;
                    s += bp * sinf((lt / 0.19f) * 3.1415926f) * 0.38f;
                }
                if (t > 0.50f)
                {
                    FLOAT lt = t - 0.50f;
                    s += (bp * 0.55f + sinf(twoPi * 1850.0f * lt) * 0.5f) * expf(-lt * 65.0f);
                }
                g_PcmReload[i] = FloatToPcm16(s);
            }
        }

        // 3. Boot Footstep
        {
            g_RngState = 30303u;
            FLOAT lp = 0.0f;
            for (UINT32 i = 0; i < FOOTSTEP_SAMPLES; ++i)
            {
                FLOAT t = (FLOAT)i / (FLOAT)SAMPLE_RATE;
                FLOAT n = NextRandSigned();
                lp = lp * 0.84f + n * 0.16f;
                FLOAT thud = sinf(twoPi * 95.0f * t) * expf(-t * 36.0f) * 0.55f;
                FLOAT grit = lp * expf(-t * 24.0f) * 0.65f;
                g_PcmFootstep[i] = FloatToPcm16((thud + grit) * 0.80f);
            }
        }

        // 4. Flashlight Switch Click
        {
            g_RngState = 40404u;
            for (UINT32 i = 0; i < FLASHCLICK_SAMPLES; ++i)
            {
                FLOAT t = (FLOAT)i / (FLOAT)SAMPLE_RATE;
                FLOAT env = expf(-t * 165.0f);
                FLOAT s = (sinf(twoPi * 3100.0f * t) * 0.40f + NextRandSigned() * 0.45f) * env;
                g_PcmFlashClick[i] = FloatToPcm16(s);
            }
        }

        // 5. Looping Overcast Wind
        {
            g_RngState = 50505u;
            FLOAT lp1 = 0.0f, lp2 = 0.0f;
            for (UINT32 i = 0; i < WIND_SAMPLES; ++i)
            {
                FLOAT norm = (FLOAT)i / (FLOAT)WIND_SAMPLES;
                FLOAT gust = 0.55f + 0.35f * sinf(norm * twoPi) + 0.15f * sinf(norm * twoPi * 2.0f + 1.1f);
                FLOAT n = NextRandSigned();
                lp1 = lp1 * 0.95f + n * 0.05f;
                lp2 = lp2 * 0.92f + lp1 * 0.08f;
                FLOAT edge = 1.0f;
                if (norm < 0.04f) edge = norm / 0.04f;
                else if (norm > 0.96f) edge = (1.0f - norm) / 0.04f;
                g_PcmWind[i] = FloatToPcm16(lp2 * 2.6f * gust * edge);
            }
        }

        // 6. Looping Campfire Crackle
        {
            g_RngState = 60606u;
            FLOAT lp = 0.0f, popEnv = 0.0f;
            for (UINT32 i = 0; i < CAMPFIRE_SAMPLES; ++i)
            {
                FLOAT norm = (FLOAT)i / (FLOAT)CAMPFIRE_SAMPLES;
                FLOAT n = NextRandSigned();
                lp = lp * 0.91f + n * 0.09f;
                if (NextRandSigned() > 0.9965f) popEnv = 0.78f;
                else popEnv *= 0.975f;
                FLOAT edge = 1.0f;
                if (norm < 0.03f) edge = norm / 0.03f;
                else if (norm > 0.97f) edge = (1.0f - norm) / 0.03f;
                g_PcmCampfire[i] = FloatToPcm16((lp * 1.35f + n * popEnv * 0.80f) * edge * 0.78f);
            }
        }

        // 7. Distant Enemy Shot
        {
            g_RngState = 70707u;
            FLOAT lp = 0.0f, tailLp = 0.0f;
            for (UINT32 i = 0; i < ENEMY_SHOT_SAMPLES; ++i)
            {
                FLOAT t = (FLOAT)i / (FLOAT)SAMPLE_RATE;
                FLOAT n = NextRandSigned();
                lp = lp * 0.72f + n * 0.28f;
                tailLp = tailLp * 0.88f + lp * 0.12f;
                FLOAT snap = lp * expf(-t * 58.0f) * 0.85f;
                FLOAT punch = sinf(twoPi * 115.0f * t) * expf(-t * 30.0f) * 0.45f;
                FLOAT tail = tailLp * expf(-t * 11.0f) * 0.42f;
                g_PcmEnemyShot[i] = FloatToPcm16(snap + punch + tail);
            }
        }

        // 8. HitMarker tick
        {
            g_RngState = 80808u;
            for (UINT32 i = 0; i < HITMARKER_SAMPLES; ++i)
            {
                FLOAT t = (FLOAT)i / (FLOAT)SAMPLE_RATE;
                FLOAT env = expf(-t * 110.0f);
                FLOAT tick = sinf(twoPi * 1950.0f * t) * 0.55f + sinf(twoPi * 920.0f * t) * 0.35f;
                FLOAT thud = NextRandSigned() * 0.25f;
                g_PcmHitMarker[i] = FloatToPcm16((tick + thud) * env);
            }
        }

        // 9. Blind Dog bark
        {
            g_RngState = 90909u;
            FLOAT lp = 0.0f;
            for (UINT32 i = 0; i < DOGBARK_SAMPLES; ++i)
            {
                FLOAT t = (FLOAT)i / (FLOAT)SAMPLE_RATE;
                FLOAT n = NextRandSigned();
                lp = lp * 0.80f + n * 0.20f;
                FLOAT f = 260.0f - 110.0f * (t / 0.22f);
                FLOAT env = sinf((t / 0.22f) * 3.1415926f);
                FLOAT voice = (sinf(twoPi * f * t) * 0.55f + sinf(twoPi * f * 1.9f * t) * 0.28f + lp * 0.65f);
                g_PcmDogBark[i] = FloatToPcm16(voice * env * 0.85f);
            }
        }

        // 10. Dry fire click
        {
            g_RngState = 10010u;
            for (UINT32 i = 0; i < DRYFIRE_SAMPLES; ++i)
            {
                FLOAT t = (FLOAT)i / (FLOAT)SAMPLE_RATE;
                FLOAT env = expf(-t * 175.0f);
                FLOAT ping = sinf(twoPi * 2400.0f * t) * 0.45f + sinf(twoPi * 4100.0f * t) * 0.25f;
                FLOAT click = NextRandSigned() * 0.40f;
                g_PcmDryFire[i] = FloatToPcm16((ping + click) * env);
            }
        }

        // 11. Headshot crunch/ping
        {
            g_RngState = 11011u;
            for (UINT32 i = 0; i < HEADSHOT_SAMPLES; ++i)
            {
                FLOAT t = (FLOAT)i / (FLOAT)SAMPLE_RATE;
                FLOAT env = expf(-t * 68.0f);
                FLOAT ring = sinf(twoPi * 2900.0f * t) * 0.52f + sinf(twoPi * 1450.0f * t) * 0.30f;
                FLOAT crunch = NextRandSigned() * expf(-t * 110.0f) * 0.55f;
                g_PcmHeadshot[i] = FloatToPcm16((ring + crunch) * env);
            }
        }

        // 12. BM-16 Shotgun blast
        {
            g_RngState = 12012u;
            FLOAT lp = 0.0f, tailLp = 0.0f;
            for (UINT32 i = 0; i < SHOTGUN_SAMPLES; ++i)
            {
                FLOAT t = (FLOAT)i / (FLOAT)SAMPLE_RATE;
                FLOAT n = NextRandSigned();
                FLOAT sweep = t * 11.0f;
                if (sweep > 1.0f) sweep = 1.0f;
                FLOAT freq = 120.0f + (34.0f - 120.0f) * sweep;
                FLOAT boom = sinf(twoPi * freq * t) * expf(-t * 14.5f) * 0.88f;
                FLOAT crack = n * expf(-t * 42.0f) * 0.90f;
                lp = lp * 0.84f + n * 0.16f;
                tailLp = tailLp * 0.93f + lp * 0.07f;
                FLOAT roar = lp * expf(-t * 12.0f) * 0.82f;
                FLOAT tail = tailLp * expf(-t * 5.2f) * 0.55f;
                g_PcmShotgun[i] = FloatToPcm16((boom + crack * 0.65f + roar + tail) * 0.92f);
            }
        }

        // 13. Pickup chime
        {
            g_RngState = 13013u;
            FLOAT lp = 0.0f;
            for (UINT32 i = 0; i < PICKUP_SAMPLES; ++i)
            {
                FLOAT t = (FLOAT)i / (FLOAT)SAMPLE_RATE;
                FLOAT n = NextRandSigned();
                lp = lp * 0.78f + n * 0.22f;
                FLOAT rustle = lp * expf(-t * 28.0f) * 0.24f;
                FLOAT tone = 0.0f;
                if (t < 0.065f) tone = sinf(twoPi * 660.0f * t) * expf(-t * 36.0f) * 0.42f;
                else
                {
                    FLOAT lt = t - 0.065f;
                    tone = sinf(twoPi * 990.0f * lt) * expf(-lt * 32.0f) * 0.46f;
                }
                g_PcmPickup[i] = FloatToPcm16(rustle + tone);
            }
        }

        // Bind built-in procedural fallback clips to every SoundId slot
        g_Clips[SND_AMBIENT_CORDON].pcm = g_PcmWind;       g_Clips[SND_AMBIENT_CORDON].sampleCount = WIND_SAMPLES;
        g_Clips[SND_CAMPFIRE].pcm       = g_PcmCampfire;   g_Clips[SND_CAMPFIRE].sampleCount       = CAMPFIRE_SAMPLES;
        g_Clips[SND_AK74_SHOOT].pcm     = g_PcmGunshot;    g_Clips[SND_AK74_SHOOT].sampleCount     = GUNSHOT_SAMPLES;
        g_Clips[SND_BM16_SHOOT].pcm     = g_PcmShotgun;    g_Clips[SND_BM16_SHOOT].sampleCount     = SHOTGUN_SAMPLES;
        g_Clips[SND_RELOAD].pcm         = g_PcmReload;     g_Clips[SND_RELOAD].sampleCount         = RELOAD_SAMPLES;
        g_Clips[SND_EMPTY].pcm          = g_PcmDryFire;    g_Clips[SND_EMPTY].sampleCount          = DRYFIRE_SAMPLES;
        g_Clips[SND_STEP_1].pcm         = g_PcmFootstep;   g_Clips[SND_STEP_1].sampleCount         = FOOTSTEP_SAMPLES;
        g_Clips[SND_STEP_2].pcm         = g_PcmFootstep;   g_Clips[SND_STEP_2].sampleCount         = FOOTSTEP_SAMPLES;
        g_Clips[SND_ANOM_BLAST].pcm     = g_PcmShotgun;    g_Clips[SND_ANOM_BLAST].sampleCount     = SHOTGUN_SAMPLES;
        g_Clips[SND_ANOM_ELECTRO].pcm   = g_PcmHitMarker;  g_Clips[SND_ANOM_ELECTRO].sampleCount   = HITMARKER_SAMPLES;
        g_Clips[SND_DETECTOR_BEEP].pcm  = g_PcmFlashClick; g_Clips[SND_DETECTOR_BEEP].sampleCount  = FLASHCLICK_SAMPLES;
        g_Clips[SND_BOLT_HIT].pcm       = g_PcmDryFire;    g_Clips[SND_BOLT_HIT].sampleCount       = DRYFIRE_SAMPLES;
        g_Clips[SND_PICKUP].pcm         = g_PcmPickup;     g_Clips[SND_PICKUP].sampleCount         = PICKUP_SAMPLES;
        g_Clips[SND_HIT_FLESH].pcm      = g_PcmHitMarker;  g_Clips[SND_HIT_FLESH].sampleCount      = HITMARKER_SAMPLES;
        // SND_SPLASH has no procedural fallback: a missing .wav simply stays silent
        g_Clips[SND_SPLASH].pcm        = NULL;            g_Clips[SND_SPLASH].sampleCount          = 0;
        for (int i = 0; i < SND_COUNT; ++i)
        {
            g_Clips[i].fromWav = false;
        }
    }

    // Shared mono-22050-16bit PCM WAV loader: reads the file into the static read
    // buffer, validates the RIFF/WAVE layout and byte-swaps into dst (LE file ->
    // Big-Endian XAudio2). Used by both the SFX pool and the menu music buffer.
    static bool ParseWavFileLE(const char* path, short* dst, UINT32 dstSamples, UINT32& outSamples)
    {
        outSamples = 0;
        HANDLE hFile = CreateFileA(
            path,
            GENERIC_READ,
            FILE_SHARE_READ,
            NULL,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            Log360::Write("[AUDIO] Fallback (missing): %s", path);
            return false;
        }

        DWORD fileSize = GetFileSize(hFile, NULL);
        if (fileSize == INVALID_FILE_SIZE || fileSize < 44 || fileSize > WAV_READ_BUF_SZ)
        {
            CloseHandle(hFile);
            Log360::Write("[AUDIO] Fallback (bad size %lu): %s", (unsigned long)fileSize, path);
            return false;
        }

        DWORD bytesRead = 0;
        BOOL ok = ReadFile(hFile, g_WavReadBuf, fileSize, &bytesRead, NULL);
        CloseHandle(hFile);
        if (!ok || bytesRead < 44)
        {
            Log360::Write("[AUDIO] Fallback (read failed): %s", path);
            return false;
        }

        if (!FourCCEq(g_WavReadBuf, "RIFF") || !FourCCEq(g_WavReadBuf + 8, "WAVE"))
        {
            Log360::Write("[AUDIO] Fallback (not RIFF/WAVE): %s", path);
            return false;
        }

        bool   hasFmt        = false;
        UINT16 audioFormat   = 0;
        UINT16 numChannels   = 0;
        UINT32 sampleRate    = 0;
        UINT16 bitsPerSample = 0;
        const BYTE* pcmBytes = NULL;
        UINT32 dataSize      = 0;

        UINT32 pos = 12;
        while (pos + 8 <= bytesRead)
        {
            const BYTE* chunkHdr = g_WavReadBuf + pos;
            UINT32 chunkSize = ReadLE32(chunkHdr + 4);
            pos += 8;
            if (pos + chunkSize > bytesRead)
            {
                break;
            }

            if (FourCCEq(chunkHdr, "fmt ") && chunkSize >= 16)
            {
                audioFormat   = ReadLE16(g_WavReadBuf + pos + 0);
                numChannels   = ReadLE16(g_WavReadBuf + pos + 2);
                sampleRate    = ReadLE32(g_WavReadBuf + pos + 4);
                bitsPerSample = ReadLE16(g_WavReadBuf + pos + 14);
                hasFmt        = true;
            }
            else if (FourCCEq(chunkHdr, "data"))
            {
                pcmBytes = g_WavReadBuf + pos;
                dataSize = chunkSize;
            }

            pos += chunkSize;
            if (chunkSize & 1u) pos++; // RIFF chunks are word-aligned
        }

        if (!hasFmt || pcmBytes == NULL || dataSize < 2)
        {
            Log360::Write("[AUDIO] Fallback (missing fmt/data): %s", path);
            return false;
        }
        if (audioFormat != 1 || numChannels != 1 || bitsPerSample != 16 || sampleRate != SAMPLE_RATE)
        {
            Log360::Write("[AUDIO] Fallback (fmt=%u ch=%u bits=%u sr=%u): %s",
                (unsigned)audioFormat, (unsigned)numChannels, (unsigned)bitsPerSample,
                (unsigned)sampleRate, path);
            return false;
        }

        UINT32 sampleCount = dataSize / 2;
        if (sampleCount > dstSamples)
        {
            Log360::Write("[AUDIO] Fallback (destination too small): %s", path);
            return false;
        }

        // CRITICAL Xbox 360 PowerPC Big-Endian conversion:
        // .wav stores 16-bit PCM in Little-Endian (lo, hi); XAudio2 on Xbox 360 expects Big-Endian.
        for (UINT32 i = 0; i < sampleCount; ++i)
        {
            UINT16 lo = (UINT16)pcmBytes[i * 2 + 0];
            UINT16 hi = (UINT16)pcmBytes[i * 2 + 1];
            dst[i] = (short)((hi << 8) | lo);
        }

        outSamples = sampleCount;
        return true;
    }

    static bool LoadWavIntoPool(SoundId id, const char* path)
    {
        short* dst = g_WavPool + g_WavPoolCursor;
        UINT32 sampleCount = 0;
        if (!ParseWavFileLE(path, dst, WAV_POOL_SAMPLES - g_WavPoolCursor, sampleCount))
        {
            return false;
        }

        g_WavPoolCursor          += sampleCount;
        g_Clips[id].pcm           = dst;
        g_Clips[id].sampleCount   = sampleCount;
        g_Clips[id].fromWav       = true;
        return true;
    }

    static void LoadAllWavClips()
    {
        g_WavPoolCursor = 0;
        int loadedCount = 0;
        for (int i = 0; i < SND_COUNT; ++i)
        {
            if (LoadWavIntoPool((SoundId)i, g_WavPaths[i]))
            {
                loadedCount++;
            }
        }
        Log360::Write("[AUDIO] Loaded %d/%d WAV clips from game:\\Data\\Sounds\\ (%u KB PCM, LE->BE swapped)",
            loadedCount, SND_COUNT, (unsigned)((g_WavPoolCursor * sizeof(short)) / 1024));
    }

    static void ApplyStereoPan(IXAudio2SourceVoice* voice, FLOAT pan)
    {
        if (voice == NULL || g_pMasterVoice == NULL) return;
        pan = ClampF(pan, -1.0f, 1.0f);

        FLOAT angle = (pan + 1.0f) * 0.78539816f; // [0 .. pi/2] equal-power pan
        FLOAT gainL = cosf(angle);
        FLOAT gainR = sinf(angle);

        FLOAT matrix[8];
        for (int i = 0; i < 8; ++i) matrix[i] = 0.0f;

        UINT32 dstCh = g_MasterChannels;
        if (dstCh < 1) dstCh = 2;
        if (dstCh > 8) dstCh = 8;

        if (dstCh >= 2)
        {
            matrix[0] = gainL;
            matrix[1] = gainR;
        }
        else
        {
            matrix[0] = 1.0f;
        }
        voice->SetOutputMatrix(g_pMasterVoice, 1, dstCh, matrix);
    }

    static void SubmitOneShot(const short* pcm, UINT32 sampleCount, FLOAT volume, FLOAT pitch, FLOAT pan)
    {
        if (!g_Initialized || pcm == NULL || sampleCount == 0)
        {
            return;
        }

        IXAudio2SourceVoice* voice = NULL;
        for (int i = 0; i < VOICE_POOL_SIZE; ++i)
        {
            int idx = (g_VoiceCursor + i) % VOICE_POOL_SIZE;
            IXAudio2SourceVoice* cand = g_pSfxVoices[idx];
            if (cand != NULL)
            {
                XAUDIO2_VOICE_STATE st;
                cand->GetState(&st);
                if (st.BuffersQueued == 0)
                {
                    voice = cand;
                    g_VoiceCursor = (idx + 1) % VOICE_POOL_SIZE;
                    break;
                }
            }
        }

        if (voice == NULL)
        {
            voice = g_pSfxVoices[g_VoiceCursor];
            g_VoiceCursor = (g_VoiceCursor + 1) % VOICE_POOL_SIZE;
            if (voice == NULL) return;
            voice->Stop(0);
            voice->FlushSourceBuffers();
        }

        XAUDIO2_BUFFER buf;
        ZeroMemory(&buf, sizeof(buf));
        buf.Flags      = XAUDIO2_END_OF_STREAM;
        buf.AudioBytes = sampleCount * sizeof(short);
        buf.pAudioData = (const BYTE*)pcm;

        ApplyStereoPan(voice, pan);
        voice->SetVolume(ClampF(volume, 0.0f, 1.5f));
        voice->SetFrequencyRatio(ClampF(pitch, 0.5f, 2.0f));
        voice->SubmitSourceBuffer(&buf);
        voice->Start(0);
    }

    static void ComputeDistAndPan(const XMFLOAT3& worldPos, FLOAT& outDist, FLOAT& outPan)
    {
        FLOAT dx = worldPos.x - g_ListenerPos.x;
        FLOAT dz = worldPos.z - g_ListenerPos.z;
        FLOAT dSq = dx * dx + dz * dz;
        if (dSq < 1e-4f)
        {
            outDist = 0.0f;
            outPan  = 0.0f;
            return;
        }
        outDist = sqrtf(dSq);
        // Engine forward = (sin(yaw), cos(yaw)), right = (cos(yaw), -sin(yaw))
        FLOAT rgtX =  cosf(g_ListenerYaw);
        FLOAT rgtZ = -sinf(g_ListenerYaw);
        outPan = ClampF((dx * rgtX + dz * rgtZ) / outDist, -1.0f, 1.0f);
    }

    static void SynthesizeProceduralSfx();

    bool Init()
    {
        if (g_Initialized)
        {
            return true;
        }

        for (int i = 0; i < VOICE_POOL_SIZE; ++i)
        {
            g_pSfxVoices[i] = NULL;
        }

        HRESULT hr = XAudio2Create(&g_pXAudio2, 0);
        if (FAILED(hr))
        {
            Log360::Write("[AUDIO] Init failed, silent fallback");
            Log360::Write("[ERROR] XAudio2Create failed: 0x%08X", hr);
            return false;
        }

        hr = g_pXAudio2->CreateMasteringVoice(&g_pMasterVoice);
        if (FAILED(hr))
        {
            Log360::Write("[ERROR] CreateMasteringVoice failed: 0x%08X", hr);
            Shutdown();
            return false;
        }

        XAUDIO2_VOICE_DETAILS masterDetails;
        ZeroMemory(&masterDetails, sizeof(masterDetails));
        g_pMasterVoice->GetVoiceDetails(&masterDetails);
        g_MasterChannels = (masterDetails.InputChannels >= 1 && masterDetails.InputChannels <= 8)
            ? masterDetails.InputChannels
            : 2;

        SynthesizeProceduralSfx();
        SynthesizeAllClips();
        LoadAllWavClips();

        WAVEFORMATEX wfx;
        ZeroMemory(&wfx, sizeof(wfx));
        wfx.wFormatTag      = WAVE_FORMAT_PCM;
        wfx.nChannels       = 1;
        wfx.nSamplesPerSec  = SAMPLE_RATE;
        wfx.wBitsPerSample  = 16;
        wfx.nBlockAlign     = 2;
        wfx.nAvgBytesPerSec = SAMPLE_RATE * 2;
        wfx.cbSize          = 0;

        for (int i = 0; i < VOICE_POOL_SIZE; ++i)
        {
            hr = g_pXAudio2->CreateSourceVoice(&g_pSfxVoices[i], &wfx);
            if (FAILED(hr))
            {
                Log360::Write("[ERROR] CreateSourceVoice[%d] failed: 0x%08X", i, hr);
                Shutdown();
                return false;
            }
        }

        // Start looping Zone wind/Cordon ambient
        hr = g_pXAudio2->CreateSourceVoice(&g_pWindVoice, &wfx);
        if (SUCCEEDED(hr))
        {
            const SoundClip& clip = g_Clips[SND_AMBIENT_CORDON];
            XAUDIO2_BUFFER wb;
            ZeroMemory(&wb, sizeof(wb));
            wb.AudioBytes = clip.sampleCount * sizeof(short);
            wb.pAudioData = (const BYTE*)clip.pcm;
            wb.LoopCount  = XAUDIO2_LOOP_INFINITE;
            ApplyStereoPan(g_pWindVoice, 0.0f);
            g_pWindVoice->SetVolume(0.22f);
            g_pWindVoice->SubmitSourceBuffer(&wb);
            g_pWindVoice->Start(0);
        }

        // Start looping Campfire crackle (3D distance + stereo pan in Update)
        hr = g_pXAudio2->CreateSourceVoice(&g_pFireVoice, &wfx);
        if (SUCCEEDED(hr))
        {
            const SoundClip& clip = g_Clips[SND_CAMPFIRE];
            XAUDIO2_BUFFER fb;
            ZeroMemory(&fb, sizeof(fb));
            fb.AudioBytes = clip.sampleCount * sizeof(short);
            fb.pAudioData = (const BYTE*)clip.pcm;
            fb.LoopCount  = XAUDIO2_LOOP_INFINITE;
            ApplyStereoPan(g_pFireVoice, 0.0f);
            g_pFireVoice->SetVolume(0.0f);
            g_pFireVoice->SubmitSourceBuffer(&fb);
            g_pFireVoice->Start(0);
        }

        g_Initialized = true;
        Log360::Write("[AUDIO] XAudio2 initialized (5 procedural SFX)");
        Log360::Write("[AUDIO] XAudio2 ready (22050 Hz 16-bit BE PCM, masterCh=%u, %d SFX voices + Ambient + Campfire)",
            (unsigned)g_MasterChannels, VOICE_POOL_SIZE);
        return true;
    }

    void SetListener(const XMFLOAT3& pos, FLOAT yaw)
    {
        g_ListenerPos = pos;
        g_ListenerYaw = yaw;
    }

    void Update(const XMFLOAT3& playerPos, const XMFLOAT3& campfirePos)
    {
        g_ListenerPos = playerPos;
        if (!g_Initialized || g_pFireVoice == NULL)
        {
            return;
        }

        FLOAT dist = 0.0f, pan = 0.0f;
        ComputeDistAndPan(campfirePos, dist, pan);
        FLOAT norm = 1.0f - (dist / 20.0f);
        norm = ClampF(norm, 0.0f, 1.0f);
        ApplyStereoPan(g_pFireVoice, pan);
        g_pFireVoice->SetVolume(norm * norm * 0.80f);
    }

    void PlaySound3D(SoundId id, const XMFLOAT3& worldPos, FLOAT maxDist, FLOAT baseVol, FLOAT pitch)
    {
        if (!g_Initialized || id < 0 || id >= SND_COUNT || maxDist <= 0.1f)
        {
            return;
        }
        FLOAT dist = 0.0f, pan = 0.0f;
        ComputeDistAndPan(worldPos, dist, pan);
        if (dist >= maxDist)
        {
            return;
        }
        FLOAT norm = 1.0f - (dist / maxDist);
        FLOAT vol  = baseVol * (norm * norm);
        if (vol < 0.04f) vol = 0.04f;
        const SoundClip& clip = g_Clips[id];
        SubmitOneShot(clip.pcm, clip.sampleCount, vol, pitch, pan);
    }

    void PlayGunshot()
    {
        FLOAT pitch = 0.96f + (NextRandSigned() * 0.05f);
        const SoundClip& clip = g_Clips[SND_AK74_SHOOT];
        SubmitOneShot(clip.pcm, clip.sampleCount, 0.82f, pitch, 0.0f);
    }

    void PlayShotgunShot()
    {
        FLOAT pitch = 0.94f + (NextRandSigned() * 0.04f);
        const SoundClip& clip = g_Clips[SND_BM16_SHOOT];
        SubmitOneShot(clip.pcm, clip.sampleCount, 0.94f, pitch, 0.0f);
    }

    void PlayPickup()
    {
        FLOAT pitch = 0.98f + (NextRandSigned() * 0.03f);
        const SoundClip& clip = g_Clips[SND_PICKUP];
        SubmitOneShot(clip.pcm, clip.sampleCount, 0.72f, pitch, 0.0f);
    }

    void SetAmbientWindGain(FLOAT gain)
    {
        if (!g_Initialized || g_pWindVoice == NULL) return;
        g_pWindVoice->SetVolume(ClampF(gain, 0.05f, 0.45f));
    }

    void PlayDryFire()
    {
        const SoundClip& clip = g_Clips[SND_EMPTY];
        SubmitOneShot(clip.pcm, clip.sampleCount, 0.70f, 1.00f, 0.0f);
    }

    void PlayReload()
    {
        const SoundClip& clip = g_Clips[SND_RELOAD];
        SubmitOneShot(clip.pcm, clip.sampleCount, 0.78f, 1.00f, 0.0f);
    }

    void PlayFootstep(bool sprinting)
    {
        g_StepToggle = !g_StepToggle;
        const SoundClip& clip = g_StepToggle ? g_Clips[SND_STEP_1] : g_Clips[SND_STEP_2];
        FLOAT pitch = (sprinting ? 1.08f : 0.96f) + (NextRandSigned() * 0.06f);
        SubmitOneShot(clip.pcm, clip.sampleCount, sprinting ? 0.56f : 0.40f, pitch, 0.0f);
    }

    void PlayFlashlightClick()
    {
        SubmitOneShot(g_PcmFlashClick, FLASHCLICK_SAMPLES, 0.60f, 1.05f, 0.0f);
    }

    void PlayDetectorBeep()
    {
        const SoundClip& clip = g_Clips[SND_DETECTOR_BEEP];
        SubmitOneShot(clip.pcm, clip.sampleCount, 0.72f, 1.00f, 0.0f);
    }

    void PlayBoltHit(const XMFLOAT3& worldPos)
    {
        FLOAT pitch = 0.96f + (NextRandSigned() * 0.08f);
        PlaySound3D(SND_BOLT_HIT, worldPos, 28.0f, 0.78f, pitch);
    }

    void PlayEnemyShot(FLOAT distance)
    {
        FLOAT atten = 1.0f / (1.0f + (distance > 0.0f ? distance : 0.0f) * 0.065f);
        atten = ClampF(atten, 0.06f, 0.68f);
        FLOAT pitch = 0.92f + (NextRandSigned() * 0.06f);
        const SoundClip& clip = g_Clips[SND_AK74_SHOOT];
        SubmitOneShot(clip.pcm, clip.sampleCount, atten, pitch, 0.0f);
    }

    void PlayHitMarker()
    {
        SubmitOneShot(g_PcmHitMarker, HITMARKER_SAMPLES, 0.68f, 1.0f, 0.0f);
    }

    void PlayHeadshot()
    {
        SubmitOneShot(g_PcmHeadshot, HEADSHOT_SAMPLES, 0.82f, 1.04f, 0.0f);
    }

    void PlayDogBark(FLOAT distance)
    {
        FLOAT atten = 1.0f / (1.0f + (distance > 0.0f ? distance : 0.0f) * 0.08f);
        atten = ClampF(atten, 0.06f, 0.65f);
        FLOAT pitch = 0.94f + (NextRandSigned() * 0.10f);
        SubmitOneShot(g_PcmDogBark, DOGBARK_SAMPLES, atten, pitch, 0.0f);
    }

    void PlaySplash()
    {
        if (!g_Initialized)
        {
            Log360::Write("[SPLASH] Audio load/play result: FAILED (XAudio2 not initialized)");
            return;
        }
        const SoundClip& clip = g_Clips[SND_SPLASH];
        if (clip.pcm == NULL || clip.sampleCount == 0)   // no .wav -> silent splash
        {
            Log360::Write("[SPLASH] Audio load/play result: silent (splash_xenray.wav not loaded)");
            return;
        }

        if (g_pSplashVoice == NULL)
        {
            WAVEFORMATEX wfx;
            ZeroMemory(&wfx, sizeof(wfx));
            wfx.wFormatTag      = WAVE_FORMAT_PCM;
            wfx.nChannels       = 1;
            wfx.nSamplesPerSec  = SAMPLE_RATE;
            wfx.wBitsPerSample  = 16;
            wfx.nBlockAlign     = wfx.nChannels * wfx.wBitsPerSample / 8;
            wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;
            HRESULT hr = g_pXAudio2->CreateSourceVoice(&g_pSplashVoice, &wfx);
            if (FAILED(hr))
            {
                Log360::Write("[SPLASH] Audio load/play result: FAILED (CreateSourceVoice 0x%08X)", hr);
                return;
            }
            ApplyStereoPan(g_pSplashVoice, 0.0f);
        }
        g_pSplashVoice->Stop(0);
        g_pSplashVoice->FlushSourceBuffers();

        XAUDIO2_BUFFER buf;
        ZeroMemory(&buf, sizeof(buf));
        buf.Flags      = XAUDIO2_END_OF_STREAM;
        buf.AudioBytes = clip.sampleCount * sizeof(short);
        buf.pAudioData = (const BYTE*)clip.pcm;
        g_pSplashVoice->SetVolume(0.90f);
        g_pSplashVoice->SubmitSourceBuffer(&buf);
        g_pSplashVoice->Start(0);
        Log360::Write("[SPLASH] Audio load/play result: OK (%u samples, %.2fs)",
            (unsigned)clip.sampleCount, (FLOAT)clip.sampleCount / (FLOAT)SAMPLE_RATE);
    }

    void StopSplash()
    {
        if (g_pSplashVoice == NULL) return;
        g_pSplashVoice->Stop(0);
        g_pSplashVoice->FlushSourceBuffers();
    }

    void PlayMenuMusic()
    {
        if (!g_Initialized || !g_pXAudio2)
        {
            Log360::Write("[AUDIO] Missing menu music (audio not initialized)");
            return;
        }

        // Lazy one-shot load of the original menu track (no file -> stay silent)
        if (!g_MenuMusicLoadDone)
        {
            g_MenuMusicLoadDone = true;
            if (!ParseWavFileLE("game:\\Data\\Sounds\\menu_music.wav",
                                g_MenuMusicPcm, MENU_MUSIC_MAX_SAMPLES, g_MenuMusicSamples))
            {
                Log360::Write("[AUDIO] Missing menu music");
                return;
            }
            Log360::Write("[AUDIO] Menu music loaded (%u samples, %.2fs)",
                (unsigned)g_MenuMusicSamples,
                (FLOAT)g_MenuMusicSamples / (FLOAT)SAMPLE_RATE);
        }
        if (g_MenuMusicSamples == 0)
        {
            Log360::Write("[AUDIO] Missing menu music");
            return;
        }

        if (g_pMenuVoice == NULL)
        {
            WAVEFORMATEX wfx;
            ZeroMemory(&wfx, sizeof(wfx));
            wfx.wFormatTag      = WAVE_FORMAT_PCM;
            wfx.nChannels       = 1;
            wfx.nSamplesPerSec  = SAMPLE_RATE;
            wfx.wBitsPerSample  = 16;
            wfx.nBlockAlign     = wfx.nChannels * wfx.wBitsPerSample / 8;
            wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;
            HRESULT hr = g_pXAudio2->CreateSourceVoice(&g_pMenuVoice, &wfx);
            if (FAILED(hr) || !g_pMenuVoice)
            {
                g_pMenuVoice = NULL;
                Log360::Write("[AUDIO] Missing menu music (CreateSourceVoice 0x%08X)", hr);
                return;
            }
            ApplyStereoPan(g_pMenuVoice, 0.0f);
        }
        g_pMenuVoice->Stop(0);
        g_pMenuVoice->FlushSourceBuffers();

        XAUDIO2_BUFFER buf;
        ZeroMemory(&buf, sizeof(buf));
        buf.Flags      = XAUDIO2_END_OF_STREAM;
        buf.AudioBytes = g_MenuMusicSamples * sizeof(short);
        buf.pAudioData = (const BYTE*)g_MenuMusicPcm;
        buf.LoopBegin  = 0;
        buf.LoopLength = g_MenuMusicSamples;
        buf.LoopCount  = XAUDIO2_LOOP_INFINITE;
        g_pMenuVoice->SetVolume(0.80f);
        g_pMenuVoice->SubmitSourceBuffer(&buf);
        g_pMenuVoice->Start(0);
        Log360::Write("[AUDIO] Menu music playing (looped)");
    }

    // Procedural fallback SFX buffers (16-bit mono 22050 Hz, zero-alloc in frame loop)
    static short g_SfxThunder[26460]; // 1.20 s
    static short g_SfxShot[3969];     // 0.18 s
    static short g_SfxReload[7718];   // 0.35 s
    static short g_SfxHit[2205];      // 0.10 s
    static short g_SfxPickup[4410];   // 0.20 s
    static bool  g_ProcSfxReady = false;

    static void SynthesizeProceduralSfx()
    {
        if (g_ProcSfxReady) return;
        g_ProcSfxReady = true;

        unsigned int rng = 0x13579BDFu;
        // SFX_THUNDER: rolling low-pass noise + sub rumble
        FLOAT lp = 0.0f;
        for (int i = 0; i < 26460; ++i)
        {
            FLOAT t = (FLOAT)i / 26460.0f;
            rng = rng * 1664525u + 1013904223u;
            FLOAT n = ((FLOAT)((rng >> 16) & 0xFFFFu) / 32768.0f) - 1.0f;
            lp = lp * 0.92f + n * 0.08f;
            FLOAT env = (t < 0.06f) ? (t / 0.06f) : expf(-(t - 0.06f) * 3.2f);
            FLOAT sub = sinf((FLOAT)i * 0.015f) * 0.35f;
            FLOAT s = (lp * 1.6f + sub) * env * 26000.0f;
            if (s >  32000.0f) s =  32000.0f;
            if (s < -32000.0f) s = -32000.0f;
            g_SfxThunder[i] = (short)s;
        }
        // SFX_SHOT: crisp transient + decaying noise
        for (int i = 0; i < 3969; ++i)
        {
            FLOAT t = (FLOAT)i / 3969.0f;
            rng = rng * 1664525u + 1013904223u;
            FLOAT n = ((FLOAT)((rng >> 16) & 0xFFFFu) / 32768.0f) - 1.0f;
            FLOAT env = expf(-t * 9.5f);
            FLOAT punch = sinf((FLOAT)i * 0.14f) * expf(-t * 24.0f) * 0.8f;
            FLOAT s = (n * 0.85f + punch) * env * 29000.0f;
            if (s >  32000.0f) s =  32000.0f;
            if (s < -32000.0f) s = -32000.0f;
            g_SfxShot[i] = (short)s;
        }
        // SFX_RELOAD: double metallic bolt click
        for (int i = 0; i < 7718; ++i)
        {
            FLOAT t = (FLOAT)i / 22050.0f;
            FLOAT c1 = (t < 0.06f) ? expf(-t * 90.0f) * sinf(t * 2600.0f) : 0.0f;
            FLOAT c2 = (t >= 0.18f && t < 0.28f) ? expf(-(t - 0.18f) * 75.0f) * sinf((t - 0.18f) * 3400.0f) : 0.0f;
            g_SfxReload[i] = (short)((c1 + c2 * 0.9f) * 22000.0f);
        }
        // SFX_HIT: short dull thud
        for (int i = 0; i < 2205; ++i)
        {
            FLOAT t = (FLOAT)i / 2205.0f;
            FLOAT env = expf(-t * 11.0f);
            g_SfxHit[i] = (short)(sinf((FLOAT)i * 0.045f) * env * 26000.0f);
        }
        // SFX_PICKUP: pleasant two-tone chime
        for (int i = 0; i < 4410; ++i)
        {
            FLOAT t = (FLOAT)i / 22050.0f;
            FLOAT freq = (t < 0.09f) ? 660.0f : 990.0f;
            FLOAT env = (t < 0.09f) ? (1.0f - t / 0.09f * 0.3f) : expf(-(t - 0.09f) * 22.0f);
            g_SfxPickup[i] = (short)(sinf(6.2831853f * freq * t) * env * 18000.0f);
        }
    }

    void Play(SfxId id)
    {
        if (!g_Initialized || !g_pXAudio2) return;
        const short* pcm = NULL;
        UINT32 count = 0;
        FLOAT vol = 0.85f;
        switch (id)
        {
        case SFX_THUNDER: pcm = g_SfxThunder; count = 26460; vol = 0.90f; break;
        case SFX_SHOT:    pcm = g_SfxShot;    count = 3969;  vol = 0.88f; break;
        case SFX_RELOAD:  pcm = g_SfxReload;  count = 7718;  vol = 0.72f; break;
        case SFX_HIT:     pcm = g_SfxHit;     count = 2205;  vol = 0.82f; break;
        case SFX_PICKUP:  pcm = g_SfxPickup;  count = 4410;  vol = 0.75f; break;
        default: return;
        }
        IXAudio2SourceVoice* voice = g_pSfxVoices[g_VoiceCursor];
        g_VoiceCursor = (g_VoiceCursor + 1) % VOICE_POOL_SIZE;
        if (!voice) return;
        voice->Stop(0);
        voice->FlushSourceBuffers();
        ApplyStereoPan(voice, 0.0f);
        voice->SetVolume(vol);
        voice->SetFrequencyRatio(1.0f);
        XAUDIO2_BUFFER buf;
        ZeroMemory(&buf, sizeof(buf));
        buf.Flags      = XAUDIO2_END_OF_STREAM;
        buf.AudioBytes = count * sizeof(short);
        buf.pAudioData = (const BYTE*)pcm;
        voice->SubmitSourceBuffer(&buf);
        voice->Start(0);
    }

    void StopMenuMusic()
    {
        if (g_pMenuVoice == NULL) return;
        g_pMenuVoice->Stop(0);
        g_pMenuVoice->FlushSourceBuffers();
    }

    void Shutdown()
    {
        if (g_pSplashVoice) { g_pSplashVoice->Stop(0); g_pSplashVoice->DestroyVoice(); g_pSplashVoice = NULL; }
        if (g_pMenuVoice)   { g_pMenuVoice->Stop(0);   g_pMenuVoice->DestroyVoice();   g_pMenuVoice = NULL; }
        if (g_pWindVoice) { g_pWindVoice->Stop(0); g_pWindVoice->DestroyVoice(); g_pWindVoice = NULL; }
        if (g_pFireVoice) { g_pFireVoice->Stop(0); g_pFireVoice->DestroyVoice(); g_pFireVoice = NULL; }
        for (int i = 0; i < VOICE_POOL_SIZE; ++i)
        {
            if (g_pSfxVoices[i])
            {
                g_pSfxVoices[i]->Stop(0);
                g_pSfxVoices[i]->DestroyVoice();
                g_pSfxVoices[i] = NULL;
            }
        }
        if (g_pMasterVoice) { g_pMasterVoice->DestroyVoice(); g_pMasterVoice = NULL; }
        if (g_pXAudio2) { g_pXAudio2->Release(); g_pXAudio2 = NULL; }
        g_Initialized = false;
    }
}
