#include <jni.h>
#include "speed_audio.h"
#include <mgba-util/vfs.h>
#include <mgba/core/blip_buf.h>
#include <mgba/core/core.h>
#include <mgba/gba/core.h>
#include "gba_media.h"
#define JNI(name) Java_com_jdjy_rapidgba_Engine_##name
void gbaWireless(void *);
void *gbaConnect(struct mCore *, struct mCore *, int64_t);
void gbaDisconnect(void *);
unsigned gbaTransfers(void *);
bool gbaLinkFrame(void *, unsigned, unsigned);

struct RumbleState {
    struct mRumble device;
    bool on, pulse;
};
static void setRumble(struct mRumble *device, int enable) {
    struct RumbleState *state = (struct RumbleState *)device;
    state->on = enable != 0;
    state->pulse |= state->on;
}
struct Player {
    struct RumbleState rumble;
    void *link;
    struct Player *peer;
    bool host;
    bool flash1m;
    bool forceFlash;
    unsigned mediaTags;
    unsigned busyTicks;
    struct mCore *c;
    struct SpeedAudio mix;
    struct VFile *save;
    uint32_t pixels[240 * 160];
};
static struct VFile *memory(JNIEnv *env, jbyteArray data) {
    jsize n = (*env)->GetArrayLength(env, data);
    if (!n)
        return VFileMemChunk(NULL, 0);
    jbyte *bytes = (*env)->GetByteArrayElements(env, data, NULL);
    if (!bytes)
        return NULL;
    struct VFile *f = VFileMemChunk(bytes, n);
    (*env)->ReleaseByteArrayElements(env, data, bytes, JNI_ABORT);
    return f;
}
JNIEXPORT void JNICALL JNI(close)(JNIEnv *e, jobject obj, jlong handle) {
    struct Player *p = (void *)(intptr_t)handle;
    if (!p)
        return;
    if (p->link) gbaDisconnect(p->link);
    struct mCore *c = p->c;
    c->unloadROM(c);
    mCoreConfigDeinit(&c->config);
    c->deinit(c);
    free(p);
}
JNIEXPORT jint JNICALL JNI(mediaTags)(JNIEnv *e, jobject obj, jbyteArray rom) {
    jsize size = (*e)->GetArrayLength(e, rom);
    jbyte *bytes = (*e)->GetByteArrayElements(e, rom, NULL);
    if (!bytes) return 0;
    unsigned tags = gbaMediaTags((const uint8_t *)bytes, size);
    (*e)->ReleaseByteArrayElements(e, rom, bytes, JNI_ABORT);
    return tags;
}

JNIEXPORT jlong JNICALL JNI(openCore)(JNIEnv *e, jobject obj, jbyteArray rom, jbyteArray save, jboolean forceFlash, jboolean expectSram) {
    int n = (*e)->GetArrayLength(e, rom);
    if (n < 192 || (n > 33554432 && n != 67108864) || (*e)->GetArrayLength(e, save) > 131088)
        return 0;
    struct Player *p = calloc(1, sizeof *p);
    if (!p)
        return 0;
    struct mCore *c = p->c = GBACoreCreate();
    if (!c) {
        free(p);
        return 0;
    }
    mCoreInitConfig(c, NULL);
    if (!c->init(c)) {
        mCoreConfigDeinit(&c->config);
        free(c);
        free(p);
        return 0;
    }
    struct mCoreOptions opt = {.volume = 256, .skipBios = true};
    mCoreConfigLoadDefaults(&c->config, &opt);
    mCoreLoadConfig(c);
    c->setVideoBuffer(c, p->pixels, 240);
    c->setAudioBufferSize(c, 2048);
    for (int i = 0; i < 2; i++)
        blip_set_rates(c->getAudioChannel(c, i), c->frequency(c), 48000);
    struct VFile *f = memory(e, rom);
    if (!f || !c->isROM(f) || !c->loadROM(c, f))
        goto fail;
    f = memory(e, save);
    if (!f || !c->loadSave(c, f))
        goto fail;
    p->rumble.device.setRumble = setRumble;
    c->setPeripheral(c, mPERIPH_RUMBLE, &p->rumble.device);
    p->save = f;
    c->reset(c);
    // A verified patched cartridge may share the original SRAM game's ID.
    struct GBA *gba = c->board;
    if (forceFlash)
        GBASavedataForceType(&gba->memory.savedata, SAVEDATA_FLASH1M);
    if (!gbaCheckMedia(c, f, (*e)->GetArrayLength(e, save))) {
        JNI(close)(e, obj, (jlong)(intptr_t)p);
        return 0;
    }
    p->flash1m = gba->memory.savedata.type == SAVEDATA_FLASH1M;
    p->forceFlash = forceFlash;
    // Prefer database overrides. Otherwise bind an unambiguous SDK signature once
    // per open, even when the save is still blank and no chip access has occurred.
    if (expectSram) p->mediaTags = 4;
    else if (gba->memory.savedata.type == SAVEDATA_AUTODETECT)
        p->mediaTags = gbaMediaTags((const uint8_t *)gba->memory.rom, gba->memory.romSize);
    return (jlong)(intptr_t)p;
fail:
    if (f)
        f->close(f);
    JNI(close)(e, obj, (jlong)(intptr_t)p);
    return 0;
}
// Close the local player before freeing its remote replica.
JNIEXPORT jboolean JNICALL JNI(connect)(JNIEnv *env, jobject obj, jlong h, jlong other,
                                        jboolean host, jlong epoch, jboolean wireless) {
    struct Player *p = (void *)(intptr_t)h;
    struct Player *q = (void *)(intptr_t)other;
    if (!p || !q || p == q || p->link) return JNI_FALSE;
    p->peer = q;
    p->host = host;
    p->link = gbaConnect(host ? p->c : q->c, host ? q->c : p->c, epoch);
    if (wireless && p->link) gbaWireless(p->link);
    return p->link != NULL;
}

// Windows hashes unfiltered BGRA frames in player order every 30 frames.
JNIEXPORT jint JNICALL JNI(checksum)(JNIEnv *env, jobject obj, jlong h, jboolean full) {
    struct Player *p = (void *)(intptr_t)h;
    uint32_t hash = gbaTransfers(p->link);
    if (full) {
        for (int side = 0; side < 2; ++side) {
            struct Player *player = (side == 0) == p->host ? p : p->peer;
            for (int i = 0; i < 240 * 160; ++i) {
                uint32_t v = player->pixels[i];
                for (int shift = 16; shift >= 0; shift -= 8)
                    hash = (hash ^ ((v >> shift) & 255)) * 16777619u;
                hash = (hash ^ 255) * 16777619u;
            }
        }
    }
    return (jint)hash;
}

JNIEXPORT jint JNICALL JNI(frame)(JNIEnv *e, jobject obj, jlong h, jint keys, jint count,
                                  jintArray pixels, jshortArray sound) {
    struct Player *p = (void *)(intptr_t)h;
    struct mCore *c = p->c;
    if (count < 1 || count > 8) return 0;
    p->rumble.pulse = false;
    int frames = 0;
    short pcm[4096];
    int n = 0;
    for (int i = 0; i < count; i++) {
        if (p->link) {
            unsigned peer = (unsigned)keys >> 10;
            if (count != 1 || !gbaLinkFrame(p->link, p->host ? keys : peer, p->host ? peer : keys))
                return -1;
            struct mCore *q = p->peer->c;
            for (int ch = 0; ch < 2; ++ch)
                blip_read_samples(q->getAudioChannel(q, ch), pcm, 2048, 0);
        } else {
            c->setKeys(c, keys & 1023);
            c->runFrame(c);
        }
        n = blip_read_samples(c->getAudioChannel(c, 0), pcm, 2048, 1);
        int r = blip_read_samples(c->getAudioChannel(c, 1), pcm + 1, 2048, 1);
        if (r < n)
            n = r;
        frames = speedAudioPush(&p->mix, count, frames, pcm, n);
    }
    (*e)->SetShortArrayRegion(e, sound, 0, frames * 2, p->mix.pcm);
    jint out[240 * 160];
    for (int i = 0; i < 240 * 160; i++) {
        uint32_t v = p->pixels[i];
        out[i] = 0xff000000 | ((v & 255) << 16) | (v & 0xff00) | ((v >> 16) & 255);
    }
    (*e)->SetIntArrayRegion(e, pixels, 0, 240 * 160, out);
    return frames * 2;
}
JNIEXPORT jboolean JNICALL JNI(batteryDue)(JNIEnv *e, jobject obj, jlong h, jboolean periodic) {
    struct Player *p = (void *)(intptr_t)h;
    return gbaBatteryDue(p->c, &p->busyTicks, periodic);
}
// Called on the emulation thread. Preserve pulses shorter than a displayed frame.
JNIEXPORT jboolean JNICALL JNI(rumble)(JNIEnv *env, jobject obj, jlong handle) {
    struct Player *p = (void *)(intptr_t)handle;
    return p && (p->rumble.on || p->rumble.pulse);
}
JNIEXPORT jbyteArray JNICALL JNI(dump)(JNIEnv *e, jobject obj, jlong h, jboolean instant) {
    struct Player *p = (void *)(intptr_t)h;
    struct mCore *c = p->c;
    const struct GBA *gba = c->board;
    if (p->flash1m && gba->memory.savedata.type != SAVEDATA_FLASH1M) return NULL;
    // Keep ordinary mGBA states binary-compatible. Append only expanded EWRAM.
    const size_t extra = instant && gba->memory.romSize > SIZE_CART0 ? SIZE_WORKING_RAM : 0;
    size_t n = instant ? c->stateSize(c) + extra : p->save->size(p->save);
    if (!n || n > 4194304)
        return NULL;
    void *ptr = instant ? malloc(n) : p->save->map(p->save, n, MAP_READ);
    if (!ptr)
        return NULL;
    jbyteArray result = NULL;
    if (!instant || c->saveState(c, ptr)) {
        if (extra) memcpy((uint8_t *)ptr + c->stateSize(c),
                          (uint8_t *)gba->memory.wram + SIZE_WORKING_RAM, extra);
        result = (*e)->NewByteArray(e, n);
        if (result)
            (*e)->SetByteArrayRegion(e, result, 0, n, ptr);
    }
    if (instant)
        free(ptr);
    else
        p->save->unmap(p->save, ptr, n);
    return result;
}
// Manual recovery only. Never let mGBA deserialize SRAM into a Flash board.
// Accept only the adapter-approved ROM and this core's idle SRAM serialization.
JNIEXPORT jbyteArray JNICALL JNI(idleFlashCopy)(JNIEnv *e, jobject obj, jlong h, jbyteArray source, jint expectedCrc) {
    struct Player *p = (void *)(intptr_t)h;
    const struct GBA *gba = p->c->board;
    if (!p->forceFlash || gba->romCrc32 != (uint32_t)expectedCrc || !source ||
        gba->memory.savedata.type != SAVEDATA_FLASH1M ||
        p->c->stateSize(p->c) != sizeof(struct GBASerializedState) ||
        (*e)->GetArrayLength(e, source) != sizeof(struct GBASerializedState))
        return NULL;
    struct GBASerializedState *s = malloc(sizeof(*s));
    if (!s) return NULL;
    (*e)->GetByteArrayRegion(e, source, 0, sizeof(*s), (jbyte *)s);
    jbyteArray result = NULL;
    if (!(*e)->ExceptionCheck(e) && s->versionMagic == GBASavestateMagic + GBASavestateVersion &&
        s->romCrc32 == gba->romCrc32 && s->savedata.type == SAVEDATA_SRAM) {
        static const uint8_t idle[sizeof(s->savedata)] = { SAVEDATA_SRAM };
        if (!memcmp(&s->savedata, idle, sizeof(idle))) {
            s->savedata.type = SAVEDATA_FLASH1M;
            result = (*e)->NewByteArray(e, sizeof(*s));
            if (result) (*e)->SetByteArrayRegion(e, result, 0, sizeof(*s), (const jbyte *)s);
        }
    }
    free(s);
    return result;
}

static bool stateMediaMatches(const struct Player *p, const struct GBASerializedState *s) {
    const struct GBA *gba = p->c->board;
    const uint8_t type = s->savedata.type;
    if (s->romCrc32 != gba->romCrc32) return false;
    if (p->flash1m) return type == SAVEDATA_FLASH1M;
    // A snapshot from before the first access is valid on auto-detected media.
    if (type == (uint8_t)SAVEDATA_AUTODETECT) return true;
    switch (p->mediaTags) {
    case 2: return type == SAVEDATA_FLASH512;
    case 4: return type == SAVEDATA_SRAM || type == SAVEDATA_SRAM512;
    case 8: return type == SAVEDATA_EEPROM || type == SAVEDATA_EEPROM512;
    default: return true;
    }
}

JNIEXPORT jboolean JNICALL JNI(restore)(JNIEnv *e, jobject obj, jlong h, jbyteArray state) {
    struct Player *p = (void *)(intptr_t)h;
    struct mCore *c = p->c;
    if (!state) {
        p->busyTicks = 0;
        c->reset(c);
        if (p->flash1m) {
            struct GBA *gba = c->board;
            GBASavedataForceType(&gba->memory.savedata, SAVEDATA_FLASH1M);
            return gba->memory.savedata.data != NULL;
        }
        return JNI_TRUE;
    }
    struct GBA *gba = c->board;
    const size_t extra = gba->memory.romSize > SIZE_CART0 ? SIZE_WORKING_RAM : 0;
    if ((*e)->GetArrayLength(e, state) != c->stateSize(c) + extra)
        return JNI_FALSE;
    jbyte *ptr = (*e)->GetByteArrayElements(e, state, NULL);
    if (!ptr)
        return JNI_FALSE;
    // mGBA otherwise only warns about a mismatched ROM CRC.
    const struct GBASerializedState *snapshot = (const void *)ptr;
    bool compatible = stateMediaMatches(p, snapshot) && gbaCompatibleState(c, ptr);
    if (p->forceFlash)
        compatible = compatible && snapshot->versionMagic == GBASavestateMagic + GBASavestateVersion;
    bool ok = compatible && c->loadState(c, ptr);
    if (ok && extra) memcpy((uint8_t *)gba->memory.wram + SIZE_WORKING_RAM,
                            ptr + c->stateSize(c), extra);
    if (ok) p->busyTicks = 0;
    (*e)->ReleaseByteArrayElements(e, state, ptr, JNI_ABORT);
    return ok;
}

#include "gba_cheats.h"
