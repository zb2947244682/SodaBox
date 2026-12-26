#include <mgba/core/core.h>
#include <mgba/internal/gba/cheats.h>
#include <string.h>

// Stage all groups before touching live ROM patches, as on Android.
bool gbaCodes(struct mCore* core, char** groups, const bool* enabled, int count) {
    struct mCheatDevice* stage = GBACheatDeviceCreate();
    struct mCheatSet* sets[128] = {0};
    bool ok = false;
    if (count > 128) {
        mCheatDeviceDestroy(stage);
        return false;
    }
    for (int i = 0; i < count; ++i) {
        struct mCheatSet* set = sets[i] = stage->createSet(stage, NULL);
        struct GBACheatSet* g = (struct GBACheatSet*)set;
        char* ctx = NULL;
        for (char* row = strtok_s(groups[i], "\n", &ctx); row; row = strtok_s(NULL, "\n", &ctx))
            if (!mCheatAddLine(set, row, GBA_CHEAT_AUTODETECT))
                goto cleanup;
        if (g->hook || g->incompleteCheat != COMPLETE || g->incompletePatch || g->remainingAddresses ||
            g->currentBlock != COMPLETE ||
            (!mCheatListSize(&set->list) && !mCheatPatchListSize(&set->romPatches)))
            goto cleanup;
    }
    if (core) {
        struct mCheatDevice* dev = core->cheatDevice(core);
        while (mCheatSetsSize(&dev->cheats)) {
            struct mCheatSet* old = *mCheatSetsGetPointer(&dev->cheats, 0);
            old->enabled = false;
            mCheatRefresh(dev, old);
            mCheatRemoveSet(dev, old);
            mCheatSetDeinit(old);
        }
        for (int i = 0; i < count; ++i)
            if (enabled[i]) {
                mCheatAddSet(dev, sets[i]);
                sets[i] = NULL;
            }
    }
    ok = true;
cleanup:
    for (int i = 0; i < count; ++i)
        if (sets[i])
            mCheatSetDeinit(sets[i]);
    mCheatDeviceDestroy(stage);
    return ok;
}
