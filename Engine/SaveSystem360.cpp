// ============================================================================
// SaveSystem360.cpp — 3-slot save games on game:\Saves (fixed POD, zero-alloc)
// ============================================================================

#include <xtl.h>
#include <stdio.h>
#include <string.h>
#include "Engine/SaveSystem360.h"
#include "Engine/Log360.h"

namespace SaveSystem360
{
    static const char SAVES_DIR[] = "game:\\Saves";

    // On-disk record: 16-byte header + 92-byte payload = 108 bytes (packed).
    // A change of any field means SAVE_VERSION++ and this line must be updated.
    typedef char save_record_must_stay_108_bytes[(sizeof(SaveGame) == 108) ? 1 : -1];

    // Slot list cache (filled by RefreshSlots, read by the pause menu)
    static SaveGame    g_Cache[SLOT_COUNT];
    static int         g_CacheState[SLOT_COUNT];

    // Scratch record for file reads (never escapes this module unless valid)
    static SaveGame    g_ReadBuf;

    static UINT32 Fnv1a(const BYTE* data, UINT32 count)
    {
        UINT32 hash = 2166136261u;
        for (UINT32 i = 0; i < count; ++i)
        {
            hash ^= (UINT32)data[i];
            hash *= 16777619u;
        }
        return hash;
    }

    void GetSlotPath(int slot, bool tempFile, char* outPath, int cap)
    {
        if (!outPath || cap < 24) return;
        if (slot < 1) slot = 1;
        if (slot > SLOT_COUNT) slot = SLOT_COUNT;
        sprintf_s(outPath, cap, "%s\\slot%d.%s", SAVES_DIR, slot, tempFile ? "tmp" : "sav");
    }

    static bool EnsureSavesDir()
    {
        // Already exists is fine; anything else is reported by the open call below
        if (CreateDirectoryA(SAVES_DIR, NULL)) return true;
        return (GetLastError() == ERROR_ALREADY_EXISTS);
    }

    void Finalize(SaveGame& ioSave)
    {
        SYSTEMTIME st;
        GetLocalTime(&st);
        ioSave.payload.year             = (WORD)st.wYear;
        ioSave.payload.month            = (WORD)st.wMonth;
        ioSave.payload.dayOfWeek        = (WORD)st.wDayOfWeek;
        ioSave.payload.day              = (WORD)st.wDay;
        ioSave.payload.hour             = (WORD)st.wHour;
        ioSave.payload.minute           = (WORD)st.wMinute;
        ioSave.payload.second           = (WORD)st.wSecond;
        ioSave.payload.milliseconds     = (WORD)st.wMilliseconds;

        ioSave.header.magic       = SAVE_MAGIC;
        ioSave.header.version     = SAVE_VERSION;
        ioSave.header.payloadSize = (UINT32)sizeof(SavePayload);
        ioSave.header.checksum    = Fnv1a((const BYTE*)&ioSave.payload, (UINT32)sizeof(SavePayload));
    }

    int WriteSlot(int slot, const SaveGame& save)
    {
        if (slot < 1 || slot > SLOT_COUNT) return IO_WRITE_FAILED;
        if (!EnsureSavesDir()) return IO_WRITE_FAILED;

        char tmpPath[PATH_BYTES];
        char savPath[PATH_BYTES];
        GetSlotPath(slot, true,  tmpPath, sizeof(tmpPath));
        GetSlotPath(slot, false, savPath, sizeof(savPath));

        // 1. temp file: the previous save stays intact until the new one is complete
        HANDLE hFile = CreateFileA(
            tmpPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            Log360::Write("[SAVE] slot %d: cannot create %s (err %lu)", slot, tmpPath, (unsigned long)GetLastError());
            return IO_WRITE_FAILED;
        }

        DWORD written = 0;
        const DWORD want = (DWORD)sizeof(SaveGame);
        BOOL ok = WriteFile(hFile, &save, want, &written, NULL);
        // best effort: not every removable volume supports explicit flushes
        if (ok && written == want) FlushFileBuffers(hFile);
        CloseHandle(hFile);

        if (!ok || written != want)
        {
            Log360::Write("[SAVE] slot %d: wrote %lu of %lu bytes", slot, (unsigned long)written, (unsigned long)want);
            DeleteFileA(tmpPath);
            return IO_WRITE_FAILED;
        }

        // 2. replace the slot file
        DeleteFileA(savPath);
        if (!MoveFileA(tmpPath, savPath))
        {
            Log360::Write("[SAVE] slot %d: replace failed (err %lu)", slot, (unsigned long)GetLastError());
            DeleteFileA(tmpPath);
            return IO_WRITE_FAILED;
        }

        Log360::Write("[SAVE] slot %d: %lu bytes written", slot, (unsigned long)want);
        return IO_OK;
    }

    int ReadSlot(int slot, SaveGame& outSave)
    {
        if (slot < 1 || slot > SLOT_COUNT) return IO_CORRUPT;

        char savPath[PATH_BYTES];
        GetSlotPath(slot, false, savPath, sizeof(savPath));

        HANDLE hFile = CreateFileA(
            savPath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            return IO_EMPTY;
        }

        // Nothing is handed to the caller until every check below has passed
        int      result  = IO_CORRUPT;
        SaveGame& r      = g_ReadBuf;
        ZeroMemory(&r, sizeof(r));

        DWORD got = 0;
        if (ReadFile(hFile, &r.header, (DWORD)sizeof(SaveHeader), &got, NULL) &&
            got == (DWORD)sizeof(SaveHeader) &&
            r.header.magic       == SAVE_MAGIC &&
            r.header.version     == SAVE_VERSION &&
            r.header.payloadSize == (UINT32)sizeof(SavePayload))
        {
            if (ReadFile(hFile, &r.payload, (DWORD)sizeof(SavePayload), &got, NULL) &&
                got == (DWORD)sizeof(SavePayload))
            {
                BYTE extra[4];
                DWORD extraGot = 0;
                BOOL hasExtra = ReadFile(hFile, extra, 1, &extraGot, NULL) && extraGot > 0;

                UINT32 sum = Fnv1a((const BYTE*)&r.payload, (UINT32)sizeof(SavePayload));
                if (sum == r.header.checksum && !hasExtra)
                {
                    outSave = r;
                    result  = IO_OK;
                }
                else if (sum != r.header.checksum)
                {
                    Log360::Write("[SAVE] slot %d: checksum mismatch", slot);
                }
                else
                {
                    Log360::Write("[SAVE] slot %d: trailing bytes", slot);
                }
            }
        }
        CloseHandle(hFile);
        return result;
    }

    void RefreshSlots()
    {
        for (int i = 0; i < SLOT_COUNT; ++i)
        {
            g_CacheState[i] = ReadSlot(i + 1, g_Cache[i]);
        }
    }

    int GetSlotState(int slot)
    {
        if (slot < 1 || slot > SLOT_COUNT) return SLOT_EMPTY;
        return (g_CacheState[slot - 1] == IO_OK) ? SLOT_VALID
             : ((g_CacheState[slot - 1] == IO_EMPTY) ? SLOT_EMPTY : SLOT_CORRUPT);
    }

    bool GetSlotStamp(int slot, SavePayload& outPayload)
    {
        if (GetSlotState(slot) != SLOT_VALID) return false;
        outPayload = g_Cache[slot - 1].payload;
        return true;
    }
}
