// Both boards share one emulation thread. All serial deadlines use GBA cycles.
#include <mgba/core/core.h>
#include <mgba/internal/gba/gba.h>
#include <mgba/internal/gba/io.h>
#include <mgba/internal/gba/sio.h>

#include <mgba-util/vfs.h>
#include "../../android-arcade/app/src/main/cpp/gba_media.h"

bool pcCheckMedia(struct mCore* core, struct VFile* file, int bytes) {
    return gbaCheckMedia(core, file, bytes);
}
bool pcBatteryDue(struct mCore* core, unsigned* busyTicks, bool periodic) {
    return gbaBatteryDue(core, busyTicks, periodic);
}
bool pcCompatibleState(struct mCore* core, const void* buffer) {
    return gbaCompatibleState(core, buffer);
}

struct Radio {
    uint16_t last;
    unsigned cmd, count, index, size, state;
    uint32_t params[32], reply[32], beacon[6], inbox[32];
    unsigned received;
    bool connected, reversing, advertised;
    unsigned phase, wait;
};
struct Pair;
struct Port {
    struct GBASIODriver driver;
    struct Pair* pair;
    int id;
    struct mTimingEvent event, slice;
    uint16_t data[4];
    uint32_t origin;
    bool pending;
    struct Radio radio;
};
struct Pair {
    struct Port port[2];
    struct mCore* core[2];
    unsigned transfers;
    bool wireless;
};

static struct Port* other(struct Port* p) {
    return &p->pair->port[1 - p->id];
}
void gbaWireless(void* handle) {
    ((struct Pair*)handle)->wireless = true;
}
// GBA Wireless Adapter, two stations on the same emulated clock.
// Protocol reference: GBATEK Wireless Adapter Login and Commands.
static unsigned station(struct Port* p) {
    return 0x61f1 + p->id;
}
static void respond(struct Port* p) {
    struct Radio *r = &p->radio, *q = &other(p)->radio;
    uint32_t* out = r->reply;
    r->size = 0;
    switch (r->cmd) {
    case 0x10:
    case 0x3d:
        r->state = 0;
        r->advertised = false;
        r->connected = q->connected = false;
        r->received = q->received = 0;
        break;
    case 0x17:
        break; // A fixed two-station link needs no slot configuration.
    case 0x11:
        out[0] = r->connected ? 0xff : 0;
        r->size = 1;
        break;
    case 0x13:
        out[0] = (r->state << 24) | (r->state == 5 ? 0x10000 : 0) | station(p);
        r->size = 1;
        break;
    case 0x14:
        out[r->size++] = r->connected;
        if (r->connected)
            out[r->size++] = station(other(p));
        break;
    case 0x16:
        if (r->count == 6)
            memcpy(r->beacon, r->params, sizeof r->beacon);
        break;
    case 0x19:
        r->state = 2;
        r->advertised = true;
        break;
    case 0x1a:
    case 0x1b:
        if (r->connected)
            out[r->size++] = station(other(p));
        if (r->cmd == 0x1b)
            r->state = r->connected ? 1 : 0;
        break;
    case 0x1c:
        r->state = 3;
        break;
    case 0x1d:
    case 0x1e:
        // Identical snapshots can alternate advertising and scanning in lockstep.
        // Retain the last advertisement during the adjacent scan interval.
        if (q->state == 2 || (q->state == 3 && q->advertised)) {
            out[0] = station(other(p));
            memcpy(out + 1, q->beacon, sizeof q->beacon);
            r->size = 7;
        }
        if (r->cmd == 0x1e)
            r->state = 0;
        break;
    case 0x1f:
        r->state = 4;
        if (r->count != 1 || (uint16_t)r->params[0] != station(other(p)))
            r->state = 0;
        break;
    case 0x20:
    case 0x21:
        if (r->state == 4 && q->state == 2)
            r->connected = q->connected = true;
        out[0] = r->connected ? station(p) : 0x01000000;
        r->size = 1;
        if (r->connected)
            r->state = 5;
        break;
    case 0x24:
    case 0x25:
        if (r->connected && r->count <= 32) {
            memcpy(q->inbox, r->params, r->count * 4);
            q->received = r->count;
        }
        break;
    case 0x26:
        r->size = r->received;
        memcpy(out, r->inbox, r->size * 4);
        r->received = 0;
        break;
    case 0x30:
        r->connected = q->connected = false;
        r->received = q->received = 0;
        out[0] = 1;
        r->size = 1;
        break;
    }
}
static uint32_t radioWord(struct Port* p, uint32_t word) {
    struct Radio* r = &p->radio;
    if (r->cmd && r->index < r->count) {
        r->params[r->index++] = word;
        return 0x80000000;
    }
    // Each request consists of a header, parameters and clocked-out response.
    if ((word >> 16) == 0x9966) {
        r->cmd = word & 255;
        r->count = (word >> 8) & 255;
        r->index = 0;
        if (r->count > 32)
            r->cmd = 0;
        return 0x80000000;
    }
    if (word == 0x80000000 && r->cmd) {
        uint32_t v;
        if (r->index == r->count) {
            respond(p);
            v = 0x99660080 | (r->size << 8) | r->cmd;
        } else
            v = r->reply[r->index - r->count - 1];
        if (r->index++ == r->count + r->size) {
            r->reversing = r->cmd == 0x25 || r->cmd == 0x27 || r->cmd == 0x35 || r->cmd == 0x37;
            r->cmd = 0;
        }
        return v;
    }
    uint32_t result = (word << 16) | (uint16_t)~r->last;
    r->last = (uint16_t)word;
    return result;
}
static uint16_t radioWrite(struct Port* p, uint16_t value) {
    struct GBASIO* s = p->driver.p;
    uint16_t* io = s->p->memory.io;
    uint32_t word = io[REG_SIODATA32_LO / 2] | ((uint32_t)io[REG_SIODATA32_HI / 2] << 16);
    // During clock reversal the adapter drives the opposite handshake polarity.
    value = (value & ~4) | ((value & 8) ? 0 : 4);
    if (!(value & 1))
        value ^= 4;
    if (!(value & 128) || p->pending)
        return value;
    struct Radio* r = &p->radio;
    uint32_t result;
    if (!(value & 1) && r->reversing) {
        if (!r->phase) {
            result = 0x99660028;
            r->phase = 1;
            r->wait = 0;
        } else {
            result = 0x80000000;
            r->phase = 0;
            r->reversing = false;
        }
    } else
        result = radioWord(p, word);
    p->data[0] = (uint16_t)result;
    p->data[1] = (uint16_t)(result >> 16);
    p->pending = true;
    mTimingSchedule(&s->p->timing, &p->event, (value & 2) ? 256 : 2048);
    return value;
}

static void updatePins(struct Port* p, bool connected) {
    struct GBASIO* s = p->driver.p;
    if (p->pair->wireless || s->mode != SIO_MULTI)
        return;
    s->siocnt = (s->siocnt & ~0x3c) | (p->id ? 0x14 : 0) | (connected ? 8 : 0);
    s->rcnt = (s->rcnt & ~4) | (p->id ? 4 : 0);
}
static bool enter(struct GBASIODriver* d) {
    struct Port* p = (struct Port*)d;
    struct Port* q = other(p);
    bool ready = q->driver.p && q->driver.p->mode == SIO_MULTI && d->p->mode == SIO_MULTI;
    updatePins(p, ready);
    if (q->driver.p)
        updatePins(q, ready);
    return true;
}
static bool leave(struct GBASIODriver* d) {
    struct Port* p = (struct Port*)d;
    p->radio.phase = 0;
    p->radio.reversing = false;
    p->radio.cmd = 0;
    if (p->pending)
        mTimingDeschedule(&d->p->p->timing, &p->event);
    p->pending = false;
    if (other(p)->driver.p)
        updatePins(other(p), false);
    return true;
}
static void complete(struct mTiming* t, void* context, uint32_t late) {
    (void)t;
    (void)late;
    struct Port* p = context;
    struct GBASIO* s = p->driver.p;
    uint16_t* io = s->p->memory.io;
    // Keep the slave asleep until a frame arrives or issue a wait timeout.
    if (p->radio.phase && !p->radio.received && p->radio.connected) {
        if (++p->radio.wait < 2000) {
            mTimingSchedule(t, &p->event, 4096);
            return;
        }
        p->data[0] = 0x27;
    }
    p->pending = false;
    if (s->mode == SIO_MULTI) {
        for (int i = 0; i < 4; i++)
            io[(REG_SIOMULTI0 / 2) + i] = p->data[i];
        s->rcnt |= 1;
    } else if (s->mode == SIO_NORMAL_32) {
        io[REG_SIODATA32_LO / 2] = p->data[0];
        io[REG_SIODATA32_HI / 2] = p->data[1];
    } else
        io[REG_SIODATA8 / 2] = p->data[0] & 255;
    s->siocnt &= ~0x80;
    if (!p->id)
        ++p->pair->transfers;
    if (s->siocnt & 0x4000)
        GBARaiseIRQ(s->p, GBA_IRQ_SIO, 0);
}
static uint16_t writePort(struct GBASIODriver* d, uint32_t address, uint16_t value) {
    if (address != REG_SIOCNT)
        return value;
    struct Port* p = (struct Port*)d;
    struct Port* q = other(p);
    struct GBASIO* s = d->p;
    struct GBASIO* peer = q->driver.p;
    if (p->pair->wireless) {
        if (s->mode == SIO_NORMAL_32)
            return radioWrite(p, value);
        return value & ~0x80;
    }
    bool multi = s->mode == SIO_MULTI;
    bool both = peer && peer->mode == s->mode;
    if (multi)
        value = (value & 0xff03) | (s->siocnt & 0x3c) | (p->pending ? 0x80 : 0) |
                (value & 0x80 && !p->id && both ? 0x80 : 0);
    else {
        if (both)
            peer->siocnt = (peer->siocnt & ~4) | ((value & 8) >> 1);
        value = (value & ~4) | (both ? (peer->siocnt & 8) >> 1 : 4);
    }
    if (!(value & 0x80) || p->pending || (multi ? p->id : !(value & 1)))
        return value;
    int cycles = multi ? GBASIOCyclesPerTransfer[value & 3][1]
                       : ((value & 2) ? 8 : 64) * (s->mode == SIO_NORMAL_32 ? 32 : 8);
    uint32_t end = (uint32_t)mTimingCurrentTime(&s->p->timing) - p->origin + cycles;
    for (int i = 0; i < 2; i++) {
        struct Port* dst = &p->pair->port[i];
        if (dst != p && (!both || dst->pending))
            continue;
        struct GBASIO* target = dst->driver.p;
        uint16_t* src = both ? other(dst)->driver.p->p->memory.io : NULL;
        if (multi) {
            dst->data[0] = s->p->memory.io[REG_SIOMLT_SEND / 2];
            dst->data[1] = peer->p->memory.io[REG_SIOMLT_SEND / 2];
            dst->data[2] = dst->data[3] = 0xffff;
            target->rcnt &= ~1;
        } else {
            dst->data[0] =
                src ? src[(s->mode == SIO_NORMAL_32 ? REG_SIODATA32_LO : REG_SIODATA8) / 2] : 0xffff;
            dst->data[1] = src ? src[REG_SIODATA32_HI / 2] : 0xffff;
        }
        dst->pending = true;
        target->siocnt |= 0x80;
        struct mTiming* timing = &target->p->timing;
        int32_t delta = (int32_t)(end + dst->origin - (uint32_t)mTimingCurrentTime(timing));
        mTimingSchedule(timing, &dst->event, delta > 0 ? delta : 1);
    }
    return value;
}
// A halted CPU may otherwise sleep through an entire burst of serial IRQs.
static void yieldPort(struct mTiming* timing, void* context, uint32_t late) {
    struct Port* p = context;
    p->driver.p->p->earlyExit = true;
    mTimingSchedule(timing, &p->slice, 512 - (late % 512));
}
void* gbaConnect(struct mCore* a, struct mCore* b, int64_t epoch) {
    struct Pair* pair = calloc(1, sizeof *pair);
    if (!pair)
        return NULL;
    // GPIO converts the clock to local time. Use the same UTC+8 wall time on
    // both peers, even with different time zones or stale RTC save trailers.
    time_t wall = (time_t)(epoch / 1000) + 8 * 3600;
    struct tm date = {0};
#ifdef _WIN32
    gmtime_s(&date, &wall);
#else
    gmtime_r(&wall, &date);
#endif
    date.tm_isdst = -1;
    time_t offset = (time_t)(epoch / 1000) - mktime(&date);
    for (int i = 0; i < 2; i++) {
        struct mCore* c = pair->core[i] = i ? b : a;
        c->rtc.override = RTC_FAKE_EPOCH;
        c->rtc.value = epoch - (int64_t)c->frameCounter(c) * c->frameCycles(c) * 1000 / c->frequency(c);
        ((struct GBA*)c->board)->memory.hw.rtc.offset = offset;
        struct Port* p = &pair->port[i];
        // A pair of separately restored snapshots may have different cycle counters.
        p->origin = (uint32_t)mTimingCurrentTime(c->timing);
        p->pair = pair;
        p->id = i;
        p->event.context = p;
        p->event.callback = complete;
        p->event.name = "GBA cable";
        p->event.priority = 0x80;
        p->driver.load = enter;
        p->driver.unload = leave;
        p->driver.writeRegister = writePort;
        struct GBASIO* s = &((struct GBA*)c->board)->sio;
        p->driver.p = s;
        p->slice.context = p;
        p->slice.callback = yieldPort;
        p->slice.name = "Cable sync";
        p->slice.priority = 0x90;
        mTimingSchedule(c->timing, &p->slice, 512);
        s->drivers.normal = s->drivers.multiplayer = &p->driver;
        if (s->mode == SIO_MULTI || s->mode == SIO_NORMAL_8 || s->mode == SIO_NORMAL_32) {
            s->activeDriver = &p->driver;
            enter(&p->driver);
        }
    }
    return pair;
}
void gbaDisconnect(void* handle) {
    struct Pair* pair = handle;
    for (int i = 0; i < 2; i++) {
        struct Port* p = &pair->port[i];
        struct GBASIO* s = p->driver.p;
        mTimingDeschedule(&s->p->timing, &p->slice);
        leave(&p->driver);
        if (s->activeDriver == &p->driver)
            s->activeDriver = NULL;
        s->drivers.normal = s->drivers.multiplayer = NULL;
    }
    free(pair);
}
unsigned gbaTransfers(void* handle) {
    return ((struct Pair*)handle)->transfers;
}
bool gbaLinkFrame(void* handle, unsigned first, unsigned second) {
    struct Pair* pair = handle;
    struct mCore *a = pair->core[0], *b = pair->core[1];
    a->setKeys(a, first & 1023);
    b->setKeys(b, second & 1023);
    unsigned fa = a->frameCounter(a), fb = b->frameCounter(b);
    for (unsigned n = 0; n < 500000; n++) {
        bool runA = a->frameCounter(a) == fa, runB = b->frameCounter(b) == fb;
        if (!runA && !runB)
            return true;
        // Only masterCycles advances in the release core. Compare modulo 2^32
        // so a 256-second clock rollover does not stall either player.
        struct mCore* c = runA && (!runB || (int32_t)((uint32_t)mTimingCurrentTime(a->timing) -
                                                      pair->port[0].origin + pair->port[1].origin -
                                                      (uint32_t)mTimingCurrentTime(b->timing)) <= 0)
                              ? a
                              : b;
        c->runLoop(c);
    }
    return false;
}
