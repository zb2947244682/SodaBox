#pragma once
#include <mgba/internal/gba/cheats.h>
#include <string.h>

// A null handle validates an editor/import batch on a detached device.
// A live handle is passed only by the emulation loop between frames.
JNIEXPORT jint JNICALL Java_com_jdjy_feedback_GbaNative_cheats(JNIEnv *env, jobject obj, jlong handle, jobjectArray groups) {
    struct Player *p = (void *)(intptr_t)handle;
    jsize count = (*env)->GetArrayLength(env, groups);
    if (count > 128 || (p && p->link)) return -1;
    struct mCheatDevice *stage = GBACheatDeviceCreate();
    struct mCheatSet *sets[128] = {0};
    int error = 0;
    for (int i = 0; i < count; ++i) {
        error = i + 1;
        jstring text = (*env)->GetObjectArrayElement(env, groups, i);
        if (!text) goto done;
        const char *raw = (*env)->GetStringUTFChars(env, text, NULL);
        if (!raw) goto done;
        char *copy = strdup(raw);
        (*env)->ReleaseStringUTFChars(env, text, raw);
        (*env)->DeleteLocalRef(env, text);
        if (!copy) goto done;
        struct mCheatSet *set = sets[i] = stage->createSet(stage, NULL);
        struct GBACheatSet *gba = (struct GBACheatSet *)set;
        char *next = NULL;
        bool valid = false;
        for (char *line = strtok_r(copy, "\n", &next); line; line = strtok_r(NULL, "\n", &next)) {
            valid = mCheatAddLine(set, line, GBA_CHEAT_AUTODETECT);
            if (!valid) break;
        }
        free(copy);
        // No master-code breakpoints or unfinished multi-line instructions.
        if (!valid || gba->hook || gba->incompleteCheat != COMPLETE || gba->incompletePatch ||
            gba->remainingAddresses || gba->currentBlock != COMPLETE ||
            (!mCheatListSize(&set->list) && !mCheatPatchListSize(&set->romPatches))) goto done;
        error = 0;
    }
    if (p) {
        struct mCheatDevice *device = p->c->cheatDevice(p->c);
        while (mCheatSetsSize(&device->cheats)) {
            struct mCheatSet *old = *mCheatSetsGetPointer(&device->cheats, 0);
            old->enabled = false;
            mCheatRefresh(device, old); // restore patched ROM bytes
            mCheatRemoveSet(device, old);
            mCheatSetDeinit(old);
        }
        for (int i = 0; i < count; ++i) {
            mCheatAddSet(device, sets[i]);
            sets[i] = NULL;
        }
    }
done:
    for (int i = 0; i < count; ++i)
        if (sets[i]) mCheatSetDeinit(sets[i]);
    mCheatDeviceDestroy(stage);
    return error;
}

// Only the two emulated GBA work RAM banks are accessible here.
JNIEXPORT jbyteArray JNICALL Java_com_jdjy_feedback_GbaNative_ram(JNIEnv *env, jobject obj, jlong handle) {
    struct Player *p = (void *)(intptr_t)handle;
    if (!p || p->link) return NULL;
    size_t a = 0, b = 0;
    void *external = p->c->getMemoryBlock(p->c, 2, &a);
    void *internal = p->c->getMemoryBlock(p->c, 3, &b);
    if (!external || !internal || a != 0x40000 || b != 0x8000) return NULL;
    jbyteArray bytes = (*env)->NewByteArray(env, a + b);
    if (bytes) {
        (*env)->SetByteArrayRegion(env, bytes, 0, a, external);
        (*env)->SetByteArrayRegion(env, bytes, a, b, internal);
    }
    return bytes;
}

JNIEXPORT jboolean JNICALL Java_com_jdjy_feedback_GbaNative_write(JNIEnv *env, jobject obj, jlong handle,
                                                                 jint address, jint width, jlong value) {
    struct Player *p = (void *)(intptr_t)handle;
    if (!p || p->link || (width != 1 && width != 2 && width != 4) ||
        value < 0 || value >= (1LL << (8 * width)) || address % width) return JNI_FALSE;
    unsigned bank = (unsigned)address >> 24, offset = address & 0xffffff;
    if (bank != 2 && bank != 3) return JNI_FALSE;
    size_t length = 0;
    uint8_t *bytes = p->c->getMemoryBlock(p->c, bank, &length);
    if (!bytes || offset + width > length) return JNI_FALSE;
    for (int i = 0; i < width; ++i) bytes[offset + i] = (uint8_t)(value >> (8 * i));
    return JNI_TRUE;
}
