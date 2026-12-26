#include <jni.h>
#include <ctime>
#include <sstream>
#include <charconv>
#include <cstring>
#include <unistd.h>
#include "NDS.h"
#include "Args.h"
using namespace melonDS;

#define DS(method) Java_com_jdjy_litebox_DsCore_##method
struct Write { unsigned offset, width, value; };
struct Session {
    std::vector<Write> locks;
    bool dirty = false;
    bool touched = false;
    int factor = 1, accumulated = 0, left = 0, right = 0;
    void resetAudio(int speed) {
        factor = speed;
        accumulated = left = right = 0;
    }
    std::unique_ptr<NDS> nds;
};

namespace melonDS::Platform {
void WriteNDSSave(const u8*, u32, u32, u32, void* user) {
    if (user) static_cast<Session*>(user)->dirty = true;
}
}

static void boot(NDS& ds) {
    ds.Reset();
    time_t now = time(nullptr);
    tm date{};
    localtime_r(&now, &date);
    ds.RTC.SetDateTime(date.tm_year+1900, date.tm_mon+1, date.tm_mday,
                       date.tm_hour, date.tm_min, date.tm_sec);
    ds.SetupDirectBoot("game.nds");
    ds.Start();
}

extern "C" JNIEXPORT jlong JNICALL DS(open)(JNIEnv* env, jobject, jint fd, jlong size, jbyteArray save, jbyteArray gba, jbyteArray gbaSave) {
    if (size < 512 || size > 512LL*1024*1024) return 0;
    auto data = std::make_unique<u8[]>(size);
    for (size_t offset = 0; offset < size;) {
        ssize_t n = read(fd, data.get()+offset, size-offset);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return 0;
        offset += n;
    }
    // Direct boot loads the ARM9 and ARM7 sections from these offsets.
    auto word = [&](int offset) -> u32 {
        u32 value;
        memcpy(&value, data.get()+offset, sizeof(value));
        return value;
    };
    for (int offset : {0x20, 0x30}) {
        const u32 start = word(offset), length = word(offset+12);
        if (start < 0x160 || !length || (uint64_t)start + length > (uint64_t)size) return 0;
    }
    auto session = std::make_unique<Session>();
    auto cart = NDSCart::ParseROM(std::move(data), size, session.get());
    if (!cart) return 0;
    NDSArgs args;
    args.Interpolation = AudioInterpolation::Cubic;
    args.BitDepth = AudioBitDepth::_16Bit;
    args.OutputSampleRate = 48000.0;  // DsSpeaker and the AAC recorder consume this exact rate.
    if (args.JIT) args.JIT->FastMemory = false;
    session->nds = std::make_unique<NDS>(std::move(args), session.get());
    auto& ds = *session->nds;
    ds.SetNDSCart(std::move(cart));
    int length = env->GetArrayLength(save);
    if (length) {
        if (length != ds.GetNDSSaveLength()) return 0;
        auto bytes = env->GetByteArrayElements(save, nullptr);
        if (!bytes) return 0;
        ds.SetNDSSave(reinterpret_cast<u8*>(bytes), length);
        env->ReleaseByteArrayElements(save, bytes, JNI_ABORT);
    }
    if (gba) {
        int len = env->GetArrayLength(gba);
        int savelen = gbaSave ? env->GetArrayLength(gbaSave) : 0;
        if (len < 192 || len > 33554432 || savelen > 131088) return 0;
        auto slot = std::make_unique<u8[]>(len);
        env->GetByteArrayRegion(gba, 0, len, reinterpret_cast<jbyte*>(slot.get()));
        auto battery = savelen ? std::make_unique<u8[]>(savelen) : nullptr;
        if (savelen) env->GetByteArrayRegion(gbaSave, 0, savelen, reinterpret_cast<jbyte*>(battery.get()));
        auto second = GBACart::ParseROM(std::move(slot), len, std::move(battery), savelen, session.get());
        if (!second) return 0;
        ds.SetGBACart(std::move(second));
        if (!ds.GetGBACart()) return 0;
    }
    boot(ds);
    return reinterpret_cast<jlong>(session.release());
}

extern "C" JNIEXPORT jint JNICALL DS(frame)(JNIEnv* env, jobject, jlong ptr, jint keys,
        jint touch, jint speed, jintArray pixels, jshortArray pcm) {
    auto& s = *reinterpret_cast<Session*>(ptr);
    auto& ds = *s.nds;
    ds.SetKeyMask(~keys);
    if (touch >= 0) ds.TouchScreen(touch & 255, touch >> 8);
    else if (s.touched) ds.ReleaseScreen();
    s.touched = touch >= 0;
    if (speed != 1 && speed != 2 && speed != 4 && speed != 8) return -1;
    if (s.factor != speed) s.resetAudio(speed);
    s16 audio[4096], frame[4096];
    int samples = 0;
    for (int i = 0; i < speed; i++) {
        for(const auto& w:s.locks) std::memcpy(ds.MainRAM+w.offset,&w.value,w.width);
        ds.RunFrame();
        if (!ds.IsRunning()) return -1;
        if (speed == 1) {
            samples = ds.SPU.ReadOutput(audio, 2048);
            break;
        }
        // Keep every accelerated frame, carrying partial stereo groups between calls.
        const int n = ds.SPU.ReadOutput(frame, 2048);
        for (int j = 0; j < n; ++j) {
            s.left += frame[2*j];
            s.right += frame[2*j+1];
            if (++s.accumulated == speed) {
                audio[2*samples] = s.left / speed;
                audio[2*samples+1] = s.right / speed;
                ++samples;
                s.accumulated = s.left = s.right = 0;
            }
        }
    }
    env->SetShortArrayRegion(pcm, 0, samples*2, audio);
    for (int i=0; i<2; i++) {
        auto* src = ds.GPU.Framebuffer[ds.GPU.FrontBuffer][i].get();
        if (src) env->SetIntArrayRegion(pixels, i*49152, 49152, reinterpret_cast<jint*>(src));
    }
    return samples*2;
}

extern "C" JNIEXPORT jbyteArray JNICALL DS(dump)(JNIEnv* env, jobject, jlong ptr, jboolean state) {
    auto& s = *reinterpret_cast<Session*>(ptr);
    auto& ds = *s.nds;
    auto copy = [&](const void* bytes, int n) -> jbyteArray {
        if (!bytes || !n) return nullptr;
        auto out = env->NewByteArray(n);
        if (out) env->SetByteArrayRegion(out, 0, n, static_cast<const jbyte*>(bytes));
        return out;
    };
    if (!state) {
        if (!s.dirty) return nullptr;
        s.dirty = false;
        return copy(ds.GetNDSSave(), ds.GetNDSSaveLength());
    }
    Savestate file;
    if (!ds.DoSavestate(&file) || file.Error) return nullptr;
    return copy(file.Buffer(), file.Length());
}

extern "C" JNIEXPORT jboolean JNICALL DS(restore)(JNIEnv* env, jobject, jlong ptr, jbyteArray data) {
    auto& s = *reinterpret_cast<Session*>(ptr);
    auto& ds = *s.nds;
    reinterpret_cast<Session*>(ptr)->resetAudio(1);
    ds.SPU.DrainOutput();
    s.touched = false;
    if (!data) { boot(ds); return true; }
    int n = env->GetArrayLength(data);
    if (n < 32 || n > 32*1024*1024) return false;
    auto bytes = env->GetByteArrayElements(data, nullptr);
    if (!bytes) return false;
    bool ok;
    {
        Savestate file(bytes, n, false);
        ok = !file.Error && ds.DoSavestate(&file) && !file.Error;
    }
    env->ReleaseByteArrayElements(data, bytes, JNI_ABORT);
    if (!ok) boot(ds);
    ds.ReleaseScreen();
    return ok;
}

extern "C" JNIEXPORT void JNICALL DS(close)(JNIEnv*, jobject, jlong ptr) {
    delete reinterpret_cast<Session*>(ptr);
}

// NDS mode exposes only the 4 MiB main RAM, never MMIO or native addresses.
#define TOOL(method) Java_com_jdjy_feedback_GbaNative_##method
static bool validWrite(unsigned offset, unsigned width, uint64_t value) {
    return (width == 1 || width == 2 || width == 4) && offset <= 0x400000 - width &&
           value < (uint64_t(1) << (8 * width));
}
extern "C" JNIEXPORT jbyteArray JNICALL TOOL(ram)(JNIEnv* env, jobject, jlong ptr) {
    if (!ptr) return nullptr;
    auto out = env->NewByteArray(0x400000);
    if (out) env->SetByteArrayRegion(out,0,0x400000,
        reinterpret_cast<jbyte*>(reinterpret_cast<Session*>(ptr)->nds->MainRAM));
    return out;
}
extern "C" JNIEXPORT jboolean JNICALL TOOL(write)(JNIEnv*, jobject, jlong ptr, jint address, jint width, jlong value) {
    unsigned offset = unsigned(address) - 0x02000000;
    if (!ptr || !validWrite(offset,width,value)) return false;
    std::memcpy(reinterpret_cast<Session*>(ptr)->nds->MainRAM+offset,&value,width);
    return true;
}
extern "C" JNIEXPORT jint JNICALL TOOL(cheats)(JNIEnv* env, jobject, jlong ptr, jobjectArray groups) {
    std::vector<Write> writes;
    auto parse=[](std::string_view part,unsigned& n) {
        auto r=std::from_chars(part.data(),part.data()+part.size(),n,16);
        return r.ec==std::errc() && r.ptr==part.data()+part.size();
    };
    for (int i=0; i<env->GetArrayLength(groups); ++i) {
        auto item=static_cast<jstring>(env->GetObjectArrayElement(groups,i));
        const char* text=env->GetStringUTFChars(item,nullptr);
        if(!text) return i+1;
        std::istringstream input(text);
        env->ReleaseStringUTFChars(item,text);
        env->DeleteLocalRef(item);
        std::string row;
        while(std::getline(input,row)) {
            unsigned address=0, value=0;
            if(row.size()<11 || row.size()>17 || !parse(row.substr(0,8),address) || !parse(row.substr(9),value))return i+1;
            unsigned width=(row.size()-9)/2;
            if(row[8]==' ' && row.size()==17 && (address>>28)<=2) {
                width=4u>>(address>>28);
                address&=0x0fffffff;
            } else if(row[8]!=':' || row.size()!=9+width*2) return i+1;
            unsigned offset=address-0x02000000;
            if(!validWrite(offset,width,value))return i+1;
            writes.push_back({offset,width,value});
        }
    }
    if(ptr) reinterpret_cast<Session*>(ptr)->locks=std::move(writes);
    return 0;
}
