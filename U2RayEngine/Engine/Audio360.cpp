// ============================================================================
// Audio360.cpp — Native Xbox 360 XAudio2 Engine (U2Ray Engine)
// - Loads optional PCM 16-bit 22050 Hz Mono WAV clips from game:\Data\Sounds\
//   once during Init() into a fixed static arena (zero heap allocs in loop)
// - Explicit Little-Endian RIFF/fmt/data parsing + LE->BE int16 PCM byte-swap
//   for PowerPC Big-Endian XAudio2
// - Automatic fallback to built-in procedural SFX when WAV files are absent
// ============================================================================

#include <xtl.h>
#include <xaudio2.h>
#include <math.h>
#include "Engine/Audio360.h"
#include "Engine/Log360.h"

namespace Audio360
{
    static const UINT32 SAMPLE_RATE     = 22050;
    static const int    VOICE_POOL_SIZE = 12;

    static const UINT32 WAV_POOL_SAMPLES = 512 * 1024;  // 1 MB static PCM pool (Init only)
    static const DWORD  WAV_READ_BUF_SZ  = 512 * 1024;  // 512 KB temp file buffer (Init only)
    static short        g_WavPool[WAV_POOL_SAMPLES];
    static UINT32       g_WavPoolCursor  = 0;
    static BYTE         g_WavReadBuf[WAV_READ_BUF_SZ];

    // Procedural fallback buffers (native Big-Endian short)
    static short g_SfxThunder[26460];
    static short g_SfxShot[3969];
    static short g_SfxReload[7718];
    static short g_SfxHit[2205];
    static short g_SfxPickup[4410];
    static short g_SfxStep[1985];
    static short g_SfxClick[1103];
    static short g_PcmWind[SAMPLE_RATE * 2];

    struct SoundClip
    {
        const short* pcm;
        UINT32       sampleCount;
        bool         fromWav;
    };

    static SoundClip g_Clips[SND_COUNT];

    static const char* const g_WavPaths[SND_COUNT] =
    {
        "game:\\Data\\Sounds\\ambient.wav",
        "game:\\Data\\Sounds\\emitter.wav",
        "game:\\Data\\Sounds\\shot.wav",
        "game:\\Data\\Sounds\\shot_heavy.wav",
        "game:\\Data\\Sounds\\reload.wav",
        "game:\\Data\\Sounds\\empty.wav",
        "game:\\Data\\Sounds\\step_1.wav",
        "game:\\Data\\Sounds\\step_2.wav",
        "game:\\Data\\Sounds\\blast.wav",
        "game:\\Data\\Sounds\\pulse.wav",
        "game:\\Data\\Sounds\\beep.wav",
        "game:\\Data\\Sounds\\impact.wav",
        "game:\\Data\\Sounds\\pickup.wav",
        "game:\\Data\\Sounds\\hit.wav",
        "game:\\Data\\Sounds\\splash.wav"
    };

    static IXAudio2*               g_pXAudio2       = NULL;
    static IXAudio2MasteringVoice* g_pMasterVoice   = NULL;
    static IXAudio2SourceVoice*    g_pSfxVoices[VOICE_POOL_SIZE];
    static IXAudio2SourceVoice*    g_pWindVoice     = NULL;
    static IXAudio2SourceVoice*    g_pEmitterVoice  = NULL;
    static IXAudio2SourceVoice*    g_pSplashVoice   = NULL;
    static IXAudio2SourceVoice*    g_pMenuVoice     = NULL;

    static const UINT32 MENU_MUSIC_MAX_SAMPLES = WAV_READ_BUF_SZ / 2u;
    static short        g_MenuMusicPcm[MENU_MUSIC_MAX_SAMPLES];
    static UINT32       g_MenuMusicSamples  = 0;
    static bool         g_MenuMusicLoadDone = false;

    static UINT32   g_MasterChannels = 2;
    static int      g_VoiceCursor    = 0;
    static bool     g_Initialized    = false;
    static bool     g_StepToggle     = false;
    static FLOAT    g_WindCurVol     = -1.0f;
    static XMFLOAT3 g_ListenerPos    = XMFLOAT3(0.0f, 1.7f, 0.0f);
    static FLOAT    g_ListenerYaw    = 0.0f;
    static UINT32   g_RngState       = 0x9E3779B9u;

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

    static void SynthesizeFallbacks()
    {
        const FLOAT twoPi = 6.2831853f;
        FLOAT lp = 0.0f;

        g_RngState = 0x13579BDFu;
        for (int i = 0; i < 26460; ++i)
        {
            FLOAT t = (FLOAT)i / 26460.0f;
            FLOAT n = NextRandSigned();
            lp = lp * 0.92f + n * 0.08f;
            FLOAT env = (t < 0.06f) ? (t / 0.06f) : expf(-(t - 0.06f) * 3.2f);
            g_SfxThunder[i] = FloatToPcm16((lp * 1.4f + sinf((FLOAT)i * 0.015f) * 0.30f) * env);
        }

        for (int i = 0; i < 3969; ++i)
        {
            FLOAT t = (FLOAT)i / 3969.0f;
            FLOAT n = NextRandSigned();
            FLOAT env = expf(-t * 9.5f);
            FLOAT punch = sinf((FLOAT)i * 0.14f) * expf(-t * 24.0f) * 0.75f;
            g_SfxShot[i] = FloatToPcm16((n * 0.80f + punch) * env);
        }

        for (int i = 0; i < 7718; ++i)
        {
            FLOAT t = (FLOAT)i / (FLOAT)SAMPLE_RATE;
            FLOAT c1 = (t < 0.06f) ? expf(-t * 90.0f) * sinf(t * 2600.0f) : 0.0f;
            FLOAT c2 = (t >= 0.18f && t < 0.28f) ? expf(-(t - 0.18f) * 75.0f) * sinf((t - 0.18f) * 3400.0f) : 0.0f;
            g_SfxReload[i] = FloatToPcm16((c1 + c2 * 0.9f) * 0.70f);
        }

        for (int i = 0; i < 2205; ++i)
        {
            FLOAT t = (FLOAT)i / 2205.0f;
            g_SfxHit[i] = FloatToPcm16(sinf((FLOAT)i * 0.045f) * expf(-t * 11.0f) * 0.80f);
        }

        for (int i = 0; i < 4410; ++i)
        {
            FLOAT t = (FLOAT)i / (FLOAT)SAMPLE_RATE;
            FLOAT freq = (t < 0.09f) ? 660.0f : 990.0f;
            FLOAT env = (t < 0.09f) ? (1.0f - t / 0.09f * 0.3f) : expf(-(t - 0.09f) * 22.0f);
            g_SfxPickup[i] = FloatToPcm16(sinf(twoPi * freq * t) * env * 0.55f);
        }

        lp = 0.0f;
        for (int i = 0; i < 1985; ++i)
        {
            FLOAT t = (FLOAT)i / 1985.0f;
            FLOAT n = NextRandSigned();
            lp = lp * 0.72f + n * 0.28f;
            FLOAT env = (t < 0.08f) ? (t / 0.08f) : expf(-(t - 0.08f) * 8.5f);
            g_SfxStep[i] = FloatToPcm16((lp * 0.85f + sinf((FLOAT)i * 0.06f) * expf(-t * 14.0f) * 0.50f) * env * 0.65f);
        }

        for (int i = 0; i < 1103; ++i)
        {
            FLOAT t = (FLOAT)i / (FLOAT)SAMPLE_RATE;
            g_SfxClick[i] = FloatToPcm16((sinf(twoPi * 2400.0f * t) * 0.55f + NextRandSigned() * 0.25f) * expf(-t * 150.0f));
        }

        FLOAT lp1 = 0.0f, lp2 = 0.0f;
        for (UINT32 i = 0; i < SAMPLE_RATE * 2; ++i)
        {
            FLOAT norm = (FLOAT)i / (FLOAT)(SAMPLE_RATE * 2);
            FLOAT gust = 0.55f + 0.35f * sinf(norm * twoPi);
            lp1 = lp1 * 0.95f + NextRandSigned() * 0.05f;
            lp2 = lp2 * 0.92f + lp1 * 0.08f;
            FLOAT edge = 1.0f;
            if (norm < 0.05f) edge = norm / 0.05f;
            else if (norm > 0.95f) edge = (1.0f - norm) / 0.05f;
            g_PcmWind[i] = FloatToPcm16(lp2 * 2.4f * gust * edge);
        }

        for (int i = 0; i < SND_COUNT; ++i)
        {
            g_Clips[i].pcm         = NULL;
            g_Clips[i].sampleCount = 0;
            g_Clips[i].fromWav     = false;
        }
        g_Clips[SND_AMBIENT].pcm = g_PcmWind;      g_Clips[SND_AMBIENT].sampleCount = SAMPLE_RATE * 2;
        g_Clips[SND_SHOT].pcm    = g_SfxShot;      g_Clips[SND_SHOT].sampleCount    = 3969;
        g_Clips[SND_RELOAD].pcm  = g_SfxReload;    g_Clips[SND_RELOAD].sampleCount  = 7718;
        g_Clips[SND_EMPTY].pcm   = g_SfxClick;     g_Clips[SND_EMPTY].sampleCount   = 1103;
        g_Clips[SND_STEP_1].pcm  = g_SfxStep;      g_Clips[SND_STEP_1].sampleCount  = 1985;
        g_Clips[SND_STEP_2].pcm  = g_SfxStep;      g_Clips[SND_STEP_2].sampleCount  = 1985;
        g_Clips[SND_BEEP].pcm    = g_SfxClick;     g_Clips[SND_BEEP].sampleCount    = 1103;
        g_Clips[SND_PICKUP].pcm  = g_SfxPickup;    g_Clips[SND_PICKUP].sampleCount  = 4410;
        g_Clips[SND_HIT].pcm     = g_SfxHit;       g_Clips[SND_HIT].sampleCount     = 2205;
    }

    // Init-only RIFF/fmt/data PCM 16-bit mono 22050 Hz WAV parser with LE->BE swap for PowerPC
    static bool ParseWavFileLE(const char* path, short* dst, UINT32 dstSamples, UINT32& outSamples)
    {
        outSamples = 0;
        HANDLE hFile = CreateFileA(
            path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            return false;
        }

        DWORD fileSize = GetFileSize(hFile, NULL);
        if (fileSize == INVALID_FILE_SIZE || fileSize < 44 || fileSize > WAV_READ_BUF_SZ)
        {
            CloseHandle(hFile);
            Log360::Write("[AUDIO] WAV skipped (bad size %lu): %s", (unsigned long)fileSize, path);
            return false;
        }

        DWORD bytesRead = 0;
        BOOL ok = ReadFile(hFile, g_WavReadBuf, fileSize, &bytesRead, NULL);
        CloseHandle(hFile);
        if (!ok || bytesRead < 44) return false;
        if (!FourCCEq(g_WavReadBuf, "RIFF") || !FourCCEq(g_WavReadBuf + 8, "WAVE")) return false;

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
            if (pos + chunkSize > bytesRead) break;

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
            if (chunkSize & 1u) pos++;
        }

        if (!hasFmt || pcmBytes == NULL || dataSize < 2) return false;
        if (audioFormat != 1 || numChannels != 1 || bitsPerSample != 16 || sampleRate != SAMPLE_RATE)
        {
            Log360::Write("[AUDIO] WAV skipped (fmt=%u ch=%u bits=%u sr=%u): %s",
                (unsigned)audioFormat, (unsigned)numChannels, (unsigned)bitsPerSample,
                (unsigned)sampleRate, path);
            return false;
        }

        UINT32 sampleCount = dataSize / 2;
        if (sampleCount > dstSamples) return false;

        // PowerPC Big-Endian byte-swap (Little-Endian file -> Big-Endian XAudio2)
        for (UINT32 i = 0; i < sampleCount; ++i)
        {
            UINT16 lo = (UINT16)pcmBytes[i * 2 + 0];
            UINT16 hi = (UINT16)pcmBytes[i * 2 + 1];
            dst[i] = (short)((hi << 8) | lo);
        }

        outSamples = sampleCount;
        return true;
    }

    static void LoadAllWavClips()
    {
        g_WavPoolCursor = 0;
        int loadedCount = 0;
        for (int i = 0; i < SND_COUNT; ++i)
        {
            short* dst = g_WavPool + g_WavPoolCursor;
            UINT32 sampleCount = 0;
            if (ParseWavFileLE(g_WavPaths[i], dst, WAV_POOL_SAMPLES - g_WavPoolCursor, sampleCount))
            {
                g_WavPoolCursor        += sampleCount;
                g_Clips[i].pcm          = dst;
                g_Clips[i].sampleCount  = sampleCount;
                g_Clips[i].fromWav      = true;
                loadedCount++;
            }
        }
        Log360::Write("[AUDIO] Loaded %d/%d WAV clips from game:\\Data\\Sounds\\ (%u KB PCM, LE->BE)",
            loadedCount, SND_COUNT, (unsigned)((g_WavPoolCursor * sizeof(short)) / 1024));
    }

    static void ApplyStereoPan(IXAudio2SourceVoice* voice, FLOAT pan)
    {
        if (voice == NULL || g_pMasterVoice == NULL) return;
        pan = ClampF(pan, -1.0f, 1.0f);
        FLOAT angle = (pan + 1.0f) * 0.78539816f;
        FLOAT matrix[8];
        for (int i = 0; i < 8; ++i) matrix[i] = 0.0f;
        UINT32 dstCh = (g_MasterChannels >= 1 && g_MasterChannels <= 8) ? g_MasterChannels : 2;
        if (dstCh >= 2)
        {
            matrix[0] = cosf(angle);
            matrix[1] = sinf(angle);
        }
        else
        {
            matrix[0] = 1.0f;
        }
        voice->SetOutputMatrix(g_pMasterVoice, 1, dstCh, matrix);
    }

    static void SubmitOneShot(const short* pcm, UINT32 sampleCount, FLOAT volume, FLOAT pitch, FLOAT pan)
    {
        if (!g_Initialized || pcm == NULL || sampleCount == 0) return;
        IXAudio2SourceVoice* voice = g_pSfxVoices[g_VoiceCursor];
        g_VoiceCursor = (g_VoiceCursor + 1) % VOICE_POOL_SIZE;
        if (!voice) return;

        voice->Stop(0);
        voice->FlushSourceBuffers();
        ApplyStereoPan(voice, pan);
        voice->SetVolume(ClampF(volume, 0.0f, 1.5f));
        voice->SetFrequencyRatio(ClampF(pitch, 0.5f, 2.0f));

        XAUDIO2_BUFFER buf;
        ZeroMemory(&buf, sizeof(buf));
        buf.Flags      = XAUDIO2_END_OF_STREAM;
        buf.AudioBytes = sampleCount * sizeof(short);
        buf.pAudioData = (const BYTE*)pcm;
        voice->SubmitSourceBuffer(&buf);
        voice->Start(0);
    }

    bool Init()
    {
        if (g_Initialized) return true;
        for (int i = 0; i < VOICE_POOL_SIZE; ++i) g_pSfxVoices[i] = NULL;

        HRESULT hr = XAudio2Create(&g_pXAudio2, 0);
        if (FAILED(hr))
        {
            Log360::Write("[AUDIO] XAudio2Create failed (0x%08X), silent fallback", hr);
            return false;
        }
        hr = g_pXAudio2->CreateMasteringVoice(&g_pMasterVoice);
        if (FAILED(hr))
        {
            Log360::Write("[AUDIO] CreateMasteringVoice failed (0x%08X)", hr);
            Shutdown();
            return false;
        }

        XAUDIO2_VOICE_DETAILS masterDetails;
        ZeroMemory(&masterDetails, sizeof(masterDetails));
        g_pMasterVoice->GetVoiceDetails(&masterDetails);
        g_MasterChannels = (masterDetails.InputChannels >= 1 && masterDetails.InputChannels <= 8)
            ? masterDetails.InputChannels
            : 2;

        SynthesizeFallbacks();
        LoadAllWavClips();

        WAVEFORMATEX wfx;
        ZeroMemory(&wfx, sizeof(wfx));
        wfx.wFormatTag      = WAVE_FORMAT_PCM;
        wfx.nChannels       = 1;
        wfx.nSamplesPerSec  = SAMPLE_RATE;
        wfx.wBitsPerSample  = 16;
        wfx.nBlockAlign     = 2;
        wfx.nAvgBytesPerSec = SAMPLE_RATE * 2;

        for (int i = 0; i < VOICE_POOL_SIZE; ++i)
        {
            hr = g_pXAudio2->CreateSourceVoice(&g_pSfxVoices[i], &wfx);
            if (FAILED(hr))
            {
                Shutdown();
                return false;
            }
        }

        hr = g_pXAudio2->CreateSourceVoice(&g_pWindVoice, &wfx);
        if (SUCCEEDED(hr) && g_pWindVoice != NULL)
        {
            const SoundClip& clip = g_Clips[SND_AMBIENT];
            XAUDIO2_BUFFER wb;
            ZeroMemory(&wb, sizeof(wb));
            wb.AudioBytes = clip.sampleCount * sizeof(short);
            wb.pAudioData = (const BYTE*)clip.pcm;
            wb.LoopCount  = XAUDIO2_LOOP_INFINITE;
            ApplyStereoPan(g_pWindVoice, 0.0f);
            g_pWindVoice->SetVolume(0.08f);
            g_pWindVoice->SubmitSourceBuffer(&wb);
            g_pWindVoice->Start(0);
            g_WindCurVol = 0.08f;
        }

        g_Initialized = true;
        Log360::Write("[AUDIO] XAudio2 ready (22050 Hz 16-bit BE PCM, masterCh=%u, %d voices)",
            (unsigned)g_MasterChannels, VOICE_POOL_SIZE);
        return true;
    }

    void SetListener(const XMFLOAT3& pos, FLOAT yaw)
    {
        g_ListenerPos = pos;
        g_ListenerYaw = yaw;
    }

    void Update(const XMFLOAT3& listenerPos, const XMFLOAT3& emitterPos)
    {
        g_ListenerPos = listenerPos;
        if (!g_Initialized || g_pEmitterVoice == NULL) return;
        FLOAT dx = emitterPos.x - listenerPos.x;
        FLOAT dz = emitterPos.z - listenerPos.z;
        FLOAT dist = sqrtf(dx * dx + dz * dz);
        FLOAT norm = ClampF(1.0f - (dist / 20.0f), 0.0f, 1.0f);
        g_pEmitterVoice->SetVolume(norm * norm * 0.65f);
    }

    void PlaySound3D(SoundId id, const XMFLOAT3& worldPos, FLOAT maxDist, FLOAT baseVol, FLOAT pitch)
    {
        if (!g_Initialized || id < 0 || id >= SND_COUNT || maxDist <= 0.1f) return;
        FLOAT dx = worldPos.x - g_ListenerPos.x;
        FLOAT dz = worldPos.z - g_ListenerPos.z;
        FLOAT dist = sqrtf(dx * dx + dz * dz);
        if (dist >= maxDist) return;
        FLOAT pan = (dist > 0.01f) ? ClampF((dx * cosf(g_ListenerYaw) - dz * sinf(g_ListenerYaw)) / dist, -1.0f, 1.0f) : 0.0f;
        FLOAT norm = 1.0f - (dist / maxDist);
        FLOAT vol = baseVol * norm * norm;
        if (vol < 0.04f) vol = 0.04f;
        SubmitOneShot(g_Clips[id].pcm, g_Clips[id].sampleCount, vol, pitch, pan);
    }

    void SetAmbientGain(FLOAT gain)
    {
        if (!g_Initialized || g_pWindVoice == NULL) return;
        FLOAT g = ClampF(gain, 0.0f, 0.50f);
        if (fabsf(g - g_WindCurVol) > 0.001f)
        {
            g_WindCurVol = g;
            g_pWindVoice->SetVolume(g);
        }
    }

    void SetOutdoorAmbient(bool outdoors)
    {
        SetAmbientGain(outdoors ? 0.14f : 0.02f);
    }

    void Play(SfxId id)
    {
        if (!g_Initialized) return;
        switch (id)
        {
        case SFX_THUNDER: SubmitOneShot(g_SfxThunder, 26460, 0.88f, 1.0f, 0.0f); break;
        case SFX_SHOT:    SubmitOneShot(g_Clips[SND_SHOT].pcm, g_Clips[SND_SHOT].sampleCount, 0.82f, 0.97f + NextRandSigned() * 0.04f, 0.0f); break;
        case SFX_RELOAD:  SubmitOneShot(g_Clips[SND_RELOAD].pcm, g_Clips[SND_RELOAD].sampleCount, 0.72f, 1.0f, 0.0f); break;
        case SFX_HIT:     SubmitOneShot(g_Clips[SND_HIT].pcm, g_Clips[SND_HIT].sampleCount, 0.80f, 1.0f, 0.0f); break;
        case SFX_PICKUP:
        case SFX_NOTIFY:  SubmitOneShot(g_Clips[SND_PICKUP].pcm, g_Clips[SND_PICKUP].sampleCount, 0.72f, 1.0f, 0.0f); break;
        case SFX_UI_BEEP: SubmitOneShot(g_Clips[SND_BEEP].pcm, g_Clips[SND_BEEP].sampleCount, 0.60f, 1.0f, 0.0f); break;
        case SFX_STEP:
            g_StepToggle = !g_StepToggle;
            {
                const SoundClip& c = g_StepToggle ? g_Clips[SND_STEP_1] : g_Clips[SND_STEP_2];
                SubmitOneShot(c.pcm, c.sampleCount, 0.42f, 0.92f + NextRandSigned() * 0.08f, 0.0f);
            }
            break;
        default: break;
        }
    }

    void PlayShot()                    { Play(SFX_SHOT); }
    void PlayReload()                  { Play(SFX_RELOAD); }
    void PlayFootstep(bool sprinting)  { (void)sprinting; Play(SFX_STEP); }
    void PlayClick()                   { Play(SFX_UI_BEEP); }
    void PlayPickup()                  { Play(SFX_PICKUP); }

    void PlaySplash()
    {
        if (!g_Initialized || !g_pXAudio2) return;
        const SoundClip& clip = g_Clips[SND_SPLASH];
        if (!clip.pcm || clip.sampleCount == 0) return;
        if (!g_pSplashVoice)
        {
            WAVEFORMATEX wfx;
            ZeroMemory(&wfx, sizeof(wfx));
            wfx.wFormatTag = WAVE_FORMAT_PCM; wfx.nChannels = 1;
            wfx.nSamplesPerSec = SAMPLE_RATE; wfx.wBitsPerSample = 16;
            wfx.nBlockAlign = 2; wfx.nAvgBytesPerSec = SAMPLE_RATE * 2;
            if (FAILED(g_pXAudio2->CreateSourceVoice(&g_pSplashVoice, &wfx))) return;
            ApplyStereoPan(g_pSplashVoice, 0.0f);
        }
        g_pSplashVoice->Stop(0);
        g_pSplashVoice->FlushSourceBuffers();
        XAUDIO2_BUFFER buf;
        ZeroMemory(&buf, sizeof(buf));
        buf.Flags = XAUDIO2_END_OF_STREAM;
        buf.AudioBytes = clip.sampleCount * sizeof(short);
        buf.pAudioData = (const BYTE*)clip.pcm;
        g_pSplashVoice->SetVolume(0.85f);
        g_pSplashVoice->SubmitSourceBuffer(&buf);
        g_pSplashVoice->Start(0);
    }

    void StopSplash()
    {
        if (!g_pSplashVoice) return;
        g_pSplashVoice->Stop(0);
        g_pSplashVoice->FlushSourceBuffers();
    }

    void PlayMenuMusic()
    {
        if (!g_Initialized || !g_pXAudio2) return;
        if (!g_MenuMusicLoadDone)
        {
            g_MenuMusicLoadDone = true;
            ParseWavFileLE("game:\\Data\\Sounds\\menu_music.wav",
                g_MenuMusicPcm, MENU_MUSIC_MAX_SAMPLES, g_MenuMusicSamples);
        }
        if (g_MenuMusicSamples == 0) return;
        if (!g_pMenuVoice)
        {
            WAVEFORMATEX wfx;
            ZeroMemory(&wfx, sizeof(wfx));
            wfx.wFormatTag = WAVE_FORMAT_PCM; wfx.nChannels = 1;
            wfx.nSamplesPerSec = SAMPLE_RATE; wfx.wBitsPerSample = 16;
            wfx.nBlockAlign = 2; wfx.nAvgBytesPerSec = SAMPLE_RATE * 2;
            if (FAILED(g_pXAudio2->CreateSourceVoice(&g_pMenuVoice, &wfx))) return;
            ApplyStereoPan(g_pMenuVoice, 0.0f);
        }
        g_pMenuVoice->Stop(0);
        g_pMenuVoice->FlushSourceBuffers();
        XAUDIO2_BUFFER buf;
        ZeroMemory(&buf, sizeof(buf));
        buf.Flags = XAUDIO2_END_OF_STREAM;
        buf.AudioBytes = g_MenuMusicSamples * sizeof(short);
        buf.pAudioData = (const BYTE*)g_MenuMusicPcm;
        buf.LoopLength = g_MenuMusicSamples;
        buf.LoopCount  = XAUDIO2_LOOP_INFINITE;
        g_pMenuVoice->SetVolume(0.70f);
        g_pMenuVoice->SubmitSourceBuffer(&buf);
        g_pMenuVoice->Start(0);
    }

    void StopMenuMusic()
    {
        if (!g_pMenuVoice) return;
        g_pMenuVoice->Stop(0);
        g_pMenuVoice->FlushSourceBuffers();
    }

    void Shutdown()
    {
        if (g_pSplashVoice)  { g_pSplashVoice->Stop(0);  g_pSplashVoice->DestroyVoice();  g_pSplashVoice  = NULL; }
        if (g_pMenuVoice)    { g_pMenuVoice->Stop(0);    g_pMenuVoice->DestroyVoice();    g_pMenuVoice    = NULL; }
        if (g_pEmitterVoice) { g_pEmitterVoice->Stop(0); g_pEmitterVoice->DestroyVoice(); g_pEmitterVoice = NULL; }
        if (g_pWindVoice)    { g_pWindVoice->Stop(0);    g_pWindVoice->DestroyVoice();    g_pWindVoice    = NULL; }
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
        if (g_pXAudio2)     { g_pXAudio2->Release();          g_pXAudio2     = NULL; }
        g_Initialized = false;
    }
}
