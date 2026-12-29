#pragma once
#include <xtl.h>

// ============================================================================
// SaveSystem360.h — 3-slot save games (fixed POD record, zero heap allocations)
// - Storage: game:\Saves\slot1.sav .. slot3.sav (created on demand)
// - Record: SaveHeader { magic 'S360', version, payloadSize, checksum } + SavePayload
// - Safe write: slotN.tmp -> verified byte count -> close -> replace slotN.sav
// - Safe read: magic / version / payload size / FNV-1a checksum are all validated
//   before the caller touches any game state (saved_game_wrapper spirit)
// ============================================================================

namespace SaveSystem360
{
    static const int   SLOT_COUNT = 3;
    static const int   PATH_BYTES = 64;

    enum SlotState
    {
        SLOT_EMPTY   = 0,   // no file
        SLOT_VALID   = 1,   // header + payload verified
        SLOT_CORRUPT = 2    // file exists but failed validation
    };

    // Result codes shared by ReadSlot / WriteSlot
    enum IoResult
    {
        IO_OK            = 0,
        IO_EMPTY         = 1,   // slot has no file
        IO_CORRUPT       = 2,   // bad magic / version / size / checksum
        IO_READ_FAILED   = 3,   // file cannot be opened or read
        IO_WRITE_FAILED  = 4    // directory / temp / replace failure
    };

    #pragma pack(push, 1)
    struct SaveHeader
    {
        UINT32 magic;         // 0x53333630 'S360'
        UINT32 version;       // SAVE_VERSION
        UINT32 payloadSize;   // sizeof(SavePayload)
        UINT32 checksum;      // FNV-1a over the payload bytes
    };

    struct SavePayload
    {
        FLOAT  posX, posY, posZ;       // player eye position
        FLOAT  yaw, pitch;
        INT32  sector;                 // CordonSectors360::SectorId
        INT32  taskStage;              // CordonSectors360::QuestStage
        INT32  questFlags;             // CordonSectors360::QUEST_FLAG_* (Wolf aid, flash drive, done)
        UINT32 banditMask;             // bit i = bandit i still alive
        INT32  flags;                  // bit0 flashlight, bit1 medusa, bit2 vyvert
        FLOAT  health;
        FLOAT  stamina;
        INT32  weapon;                 // 0 = AK-74, 1 = BM-16
        INT32  akAmmoInMag, akAmmoReserve;
        INT32  bmAmmoInMag, bmAmmoReserve;
        INT32  medkits;
        INT32  rubles;
        WORD   year, month, dayOfWeek, day, hour, minute, second, milliseconds;
    };

    struct SaveGame
    {
        SaveHeader  header;
        SavePayload payload;
    };
    #pragma pack(pop)

    static const UINT32 SAVE_MAGIC   = 0x53333630u;
    static const UINT32 SAVE_VERSION = 2u;   // v2: quest flags + living bandits

    // Full path of a slot file (or its temp twin); caller owns the buffer.
    void GetSlotPath(int slot, bool tempFile, char* outPath, int cap);

    // Save storage device selection ("game:\\", "Usb0:\\", "Hdd1:\\").
    const char* GetSaveDevice();
    void        SetSaveDevice(const char* devPath);
    void        LoadSaveDeviceFromConfig();

    // Fills header (magic / version / size / checksum) and the local time stamp.
    void Finalize(SaveGame& ioSave);

    // Writes through the temp file + verified byte count + replace sequence.
    int  WriteSlot(int slot, const SaveGame& save);

    // Reads and fully validates a slot; the payload is copied out only when IO_OK.
    int  ReadSlot(int slot, SaveGame& outSave);

    // Slot list cache: refreshed when the pause menu opens / after a write, so the
    // menu never touches the USB stick every frame.
    void RefreshSlots();
    int  GetSlotState(int slot);
    bool GetSlotStamp(int slot, SavePayload& outPayload);   // false unless SLOT_VALID
}
