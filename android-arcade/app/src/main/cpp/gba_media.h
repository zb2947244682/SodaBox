#pragma once
#include <mgba/internal/gba/gba.h>
#include <mgba/internal/gba/serialize.h>

// Use the core override first. Ambiguous SDK signatures cannot establish a layout.
static unsigned gbaMediaTags(const uint8_t *rom, size_t size) {
    const uint8_t *end = rom + size;
    unsigned mask = 0;
    for (const uint8_t *at = rom; end - at >= 5; ++at) {
        at = memchr(at, '_', end - at - 4);
        if (!at) break;
        if (at - rom < 4 || at[1] != 'V' ||
            at[2] < '0' || at[2] > '9' || at[3] < '0' || at[3] > '9' ||
            at[4] < '0' || at[4] > '9') continue;
        if (at - rom >= 7 && !memcmp(at - 7, "FLASH1M", 7)) mask |= 1;
        if ((at - rom >= 8 && !memcmp(at - 8, "FLASH512", 8)) ||
            (at - rom >= 5 && !memcmp(at - 5, "FLASH", 5))) mask |= 2;
        if (!memcmp(at - 4, "SRAM", 4) ||
            (at - rom >= 6 && !memcmp(at - 6, "SRAM_F", 6))) mask |= 4;
        if (at - rom >= 6 && !memcmp(at - 6, "EEPROM", 6)) mask |= 8;
    }
    return mask;
}

static bool compatibleBattery(const struct GBA *gba, int bytes, unsigned mask) {
    switch (gba->memory.savedata.type) {
    case SAVEDATA_FLASH1M: return bytes == 131072;
    case SAVEDATA_FLASH512: return bytes == 65536;
    case SAVEDATA_SRAM: return bytes == 32768;
    case SAVEDATA_SRAM512: return bytes == 65536;
    case SAVEDATA_EEPROM:
    case SAVEDATA_EEPROM512: return bytes == 512 || bytes == 8192;
    default: break;
    }
    switch (mask) {
    case 1: return bytes == 131072;
    case 2: return bytes == 65536;
    case 4: return bytes == 32768 || bytes == 65536;
    case 8: return bytes == 512 || bytes == 8192;
    default: return mask == 0; // conflicting SDK tags require manual verification
    }
}

static bool gbaCheckMedia(struct mCore *core, struct VFile *file, int bytes) {
    struct GBA *gba = core->board;
    struct GBASavedata *storage = &gba->memory.savedata;
    unsigned tags = storage->type == SAVEDATA_AUTODETECT ? gbaMediaTags((const uint8_t *)gba->memory.rom, gba->memory.romSize) : 0;
    if (bytes % 256 == 16 && bytes > 16)
        bytes -= 16; // Optional mGBA RTC trailer.
    if (bytes && !compatibleBattery(gba, bytes, tags))
        return false;
    // A 1 Mbit Flash cartridge must expose both banks even before the first bank switch.
    if (tags == 1)
        GBASavedataForceType(storage, SAVEDATA_FLASH1M);
    return storage->type != SAVEDATA_FLASH1M || (storage->data && file->size(file) >= 131072);
}

static bool gbaCompatibleState(struct mCore *core, const void *buffer) {
    const struct GBA *gba = core->board;
    if (gba->memory.savedata.type != SAVEDATA_FLASH1M)
        return true;
    const struct GBASerializedState *state = buffer;
    return state->romCrc32 == gba->romCrc32 && state->savedata.type == SAVEDATA_FLASH1M;
}

// Observe mGBA's own dirty/clean transition. Never advance the guest clock here.
// Defer periodic snapshots during sector writes, but bound the delay for games
// that continuously update SRAM. The caller polls once per display interval.
static bool gbaBatteryDue(struct mCore *core, unsigned *busyTicks, bool periodic) {
    const struct GBA *gba = core->board;
    if (gba->memory.savedata.dirty) {
        if (++*busyTicks < 300)
            return false;
        *busyTicks = 1;
        return true;
    }
    bool settled = *busyTicks != 0;
    *busyTicks = 0;
    return settled || periodic;
}
