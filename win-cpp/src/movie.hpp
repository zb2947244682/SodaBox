#pragma once
#include "record.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <libyuv.h>
#include <format>
#include <chrono>
#include <deque>
#include <codecapi.h>
namespace recording {
namespace {
constexpr LONGLONG second = 10000000, rate = 48000;
struct Foundation {
    Foundation() { check(MFStartup(MF_VERSION)); }
    ~Foundation() { MFShutdown(); }
};
ComPtr<IMFMediaType> media(GUID kind, GUID subtype) {
    ComPtr<IMFMediaType> type;
    check(MFCreateMediaType(&type));
    check(type->SetGUID(MF_MT_MAJOR_TYPE, kind));
    check(type->SetGUID(MF_MT_SUBTYPE, subtype));
    return type;
}
struct Movie {
    ComPtr<IMFSinkWriter> writer;
    DWORD videoId{}, audioId{};
    int width, height, srcWidth, srcHeight;
    Bytes scaled, pending;
    LONGLONG pendingTime = 0;
    LONGLONG written = 0;
    Movie(const Options& opts, IMFByteStream* stream)
        : srcWidth(opts.area.right - opts.area.left), srcHeight(opts.area.bottom - opts.area.top) {
        auto size = outputSize(opts.area, opts.resolution);
        width = size.cx;
        height = size.cy;
        if (width > 4096 || height > 4096 || int64_t(width) * height > 4096LL * 2304)
            throw L"编码尺寸过大，请选择较低的输出分辨率";
        if (width != srcWidth || height != srcHeight)
            scaled.resize(width * height * 4);
        ComPtr<IMFAttributes> attrs;
        check(MFCreateAttributes(&attrs, 3));
        check(attrs->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4));
        check(attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE));
        check(MFCreateSinkWriterFromURL(nullptr, stream, attrs.Get(), &writer));
        auto video = [&](GUID codec) {
            auto t = media(MFMediaType_Video, codec);
            check(t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
            check(MFSetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, width, height));
            check(MFSetAttributeRatio(t.Get(), MF_MT_FRAME_RATE, opts.fps, 1));
            check(MFSetAttributeRatio(t.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
            return t;
        };
        auto output = video(MFVideoFormat_H264);
        const auto bitrate = opts.mbps * 1000000;
        check(output->SetUINT32(MF_MT_AVG_BITRATE, bitrate));
        check(writer->AddStream(output.Get(), &videoId));
        auto input = video(MFVideoFormat_NV12);
        check(input->SetUINT32(MF_MT_DEFAULT_STRIDE, width));
        ComPtr<IMFAttributes> params;
        bool configured = false;
        if (opts.compactGame) {
            ComPtr<IMFAttributes> quality;
            check(MFCreateAttributes(&quality, 2));
            check(quality->SetUINT32(CODECAPI_AVEncCommonRateControlMode,
                                     eAVEncCommonRateControlMode_Quality));
            check(quality->SetUINT32(CODECAPI_AVEncCommonQuality, 88));
            configured = SUCCEEDED(writer->SetInputMediaType(videoId, input.Get(), quality.Get()));
        }
        if (!configured && opts.dynamicRate) {
            check(MFCreateAttributes(&params, 2));
            check(params->SetUINT32(CODECAPI_AVEncCommonRateControlMode,
                                    eAVEncCommonRateControlMode_UnconstrainedVBR));
            check(params->SetUINT32(CODECAPI_AVEncCommonMeanBitRate, bitrate));
        }
        if (!configured &&
            (!params || FAILED(writer->SetInputMediaType(videoId, input.Get(), params.Get()))))
            check(writer->SetInputMediaType(videoId, input.Get(), nullptr));
        if (opts.hasAudio()) {
            auto audio = [&](bool compressed) {
                auto t = media(MFMediaType_Audio, compressed ? MFAudioFormat_AAC : MFAudioFormat_PCM);
                check(t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2));
                check(t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16));
                check(t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, rate));
                check(t->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND,
                                   compressed ? (opts.compactGame ? 12000 : 20000) : rate * 4));
                check(t->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, compressed ? 1 : 4));
                return t;
            };
            check(writer->AddStream(audio(true).Get(), &audioId));
            check(writer->SetInputMediaType(audioId, audio(false).Get(), nullptr));
        }
        check(writer->BeginWriting());
    }
    template <class Fill> void sample(DWORD id, DWORD size, LONGLONG time, LONGLONG duration, Fill fill) {
        ComPtr<IMFMediaBuffer> buf;
        check(MFCreateMemoryBuffer(size, &buf));
        BYTE* p{};
        check(buf->Lock(&p, nullptr, nullptr));
        {
            Finally unlock{[&] { buf->Unlock(); }};
            fill(p);
        }
        check(buf->SetCurrentLength(size));
        ComPtr<IMFSample> s;
        check(MFCreateSample(&s));
        check(s->AddBuffer(buf.Get()));
        check(s->SetSampleTime(time));
        check(s->SetSampleDuration(duration));
        check(writer->WriteSample(id, s.Get()));
    }
    void push(const BYTE* pixels, LONGLONG start, bool dynamic) {
        if (!scaled.empty()) {
            need(libyuv::ARGBScale(pixels, srcWidth * 4, srcWidth, srcHeight, scaled.data(), width * 4,
                                   width, height, libyuv::kFilterBilinear) == 0);
            pixels = scaled.data();
        }
        const size_t bytes = width * height * 4;
        if (!pending.empty()) {
            if (dynamic && start - pendingTime < second / 5 && !memcmp(pending.data(), pixels, bytes))
                return;
            frame(pending.data(), pendingTime, start);
        }
        pending.assign(pixels, pixels + bytes);
        pendingTime = start;
    }
    void flushFrame(LONGLONG end) {
        if (!pending.empty())
            frame(pending.data(), pendingTime, std::max(pendingTime + 1, end));
        pending.clear();
    }
    void frame(const BYTE* pixels, LONGLONG start, LONGLONG end) {
        sample(videoId, width * height * 3 / 2, start, end - start, [&](BYTE* p) {
            need(libyuv::ARGBToNV12(pixels, width * 4, p, width, p + width * height, width, width,
                                    height) == 0);
        });
    }
    void pcm(const BYTE* data, int count) {
        auto time = written * second / rate;
        sample(audioId, count * 4, time, (written + count) * second / rate - time, [&](BYTE* p) {
            if (data)
                memcpy(p, data, count * 4);
            else
                memset(p, 0, count * 4);
        });
        written += count;
    }
    void finish() {
        check(writer->Finalize());
        writer.Reset();
    }
};
struct AudioSource {
    struct Packet {
        LONGLONG start;
        vector<short> samples;
    };
    std::deque<Packet> packets;
    LONGLONG next = 0;
    bool mic = false;
    ComPtr<IAudioClient> device;
    ComPtr<IAudioCaptureClient> input;
    void open(bool microphone) {
        mic = microphone;
        ComPtr<IMMDeviceEnumerator> devices;
        check(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices)));
        ComPtr<IMMDevice> endpoint;
        check(devices->GetDefaultAudioEndpoint(mic ? eCapture : eRender, eConsole, &endpoint));
        check(endpoint->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                 reinterpret_cast<void**>(device.GetAddressOf())));
        WORD channels = mic ? 1 : 2;
        WAVEFORMATEX format{WAVE_FORMAT_PCM,    channels, 48000, DWORD(96000 * channels),
                            WORD(2 * channels), 16,       0};
        check(device->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                 (mic ? 0 : AUDCLNT_STREAMFLAGS_LOOPBACK) |
                                     AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                     AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                 second, 0, &format, nullptr));
        check(device->GetService(IID_PPV_ARGS(&input)));
        check(device->Start());
    }
    ~AudioSource() {
        if (device)
            device->Stop();
    }
    // WASAPI timestamps and QueryPerformanceCounter share the same time base.
    void drain(LONGLONG origin, LONGLONG until) {
        if (!input)
            return;
        UINT32 frames{};
        for (;;) {
            check(input->GetNextPacketSize(&frames));
            if (!frames)
                break;
            BYTE* data{};
            DWORD flags{};
            UINT64 stamp{};
            check(input->GetBuffer(&data, &frames, &flags, nullptr, &stamp));
            Finally release{[&] { input->ReleaseBuffer(frames); }};
            auto start = (LONGLONG(stamp) - origin) * rate / second;
            if ((flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) || start > until + rate)
                start = std::max(next, until - frames);
            if (std::abs(start - next) <= 48)
                start = next;
            next = start + frames;
            if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT) && next > 0) {
                auto& packet = packets.emplace_back(Packet{start, vector<short>(frames * (mic ? 1 : 2))});
                memcpy(packet.samples.data(), data, packet.samples.size() * sizeof(short));
            }
        }
    }
    void mix(short* out, LONGLONG from, int count) {
        int channels = mic ? 1 : 2;
        while (!packets.empty()) {
            auto& packet = packets.front();
            if (packet.start >= from + count)
                break;
            auto end = packet.start + LONGLONG(packet.samples.size()) / channels;
            for (auto t = std::max(from, packet.start); t < std::min(end, from + count); ++t) {
                for (int c = 0; c < 2; ++c) {
                    auto& dest = out[(t - from) * 2 + c];
                    int value = packet.samples[(t - packet.start) * channels + (mic ? 0 : c)];
                    dest = short(std::clamp(dest + value, -32768, 32767));
                }
            }
            if (end > from + count)
                break;
            packets.pop_front();
        }
    }
};
struct AudioMix {
    AudioSource system, microphone;
    void drain(LONGLONG origin, LONGLONG until) {
        system.drain(origin, until);
        microphone.drain(origin, until);
    }
    void write(Movie& movie, LONGLONG until) {
        while (movie.written < until) {
            short samples[4800 * 2]{};
            int count = int(std::min<LONGLONG>(4800, until - movie.written));
            system.mix(samples, movie.written, count);
            microphone.mix(samples, movie.written, count);
            movie.pcm(reinterpret_cast<const BYTE*>(samples), count);
        }
    }
};
struct Surface {
    HDC screenDC{}, memory{};
    HBITMAP bitmap{};
    HGDIOBJ previous{};
    BYTE* pixels{};
    RECT area{};
    int width{}, height{};
    ~Surface() {
        if (previous)
            SelectObject(memory, previous);
        if (bitmap)
            DeleteObject(bitmap);
        if (memory)
            DeleteDC(memory);
        if (screenDC)
            ReleaseDC(nullptr, screenDC);
    }
    void open(RECT r) {
        area = r;
        width = r.right - r.left;
        height = r.bottom - r.top;
        screenDC = GetDC(nullptr);
        need(screenDC != nullptr);
        memory = CreateCompatibleDC(screenDC);
        need(memory != nullptr);
        BITMAPINFO bi{};
        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
        bitmap =
            CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, reinterpret_cast<void**>(&pixels), nullptr, 0);
        need(bitmap && pixels);
        previous = SelectObject(memory, bitmap);
        need(previous != nullptr);
    }
    const BYTE* capture(bool cursor) {
        if (!BitBlt(memory, 0, 0, width, height, screenDC, area.left, area.top, SRCCOPY | CAPTUREBLT))
            throw L"无法读取录制区域，请检查屏幕连接和当前桌面";
        CURSORINFO ci{sizeof(ci)};
        ICONINFO icon{};
        if (cursor && GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) && GetIconInfo(ci.hCursor, &icon)) {
            DrawIconEx(memory, ci.ptScreenPos.x - area.left - int(icon.xHotspot),
                       ci.ptScreenPos.y - area.top - int(icon.yHotspot), ci.hCursor, 0, 0, 0, nullptr,
                       DI_NORMAL);
            if (icon.hbmColor)
                DeleteObject(icon.hbmColor);
            if (icon.hbmMask)
                DeleteObject(icon.hbmMask);
        }
        GdiFlush();
        return pixels;
    }
};
LONGLONG clockTime() {
    LARGE_INTEGER n{}, freq{};
    QueryPerformanceCounter(&n);
    QueryPerformanceFrequency(&freq);
    return n.QuadPart / freq.QuadPart * second + n.QuadPart % freq.QuadPart * second / freq.QuadPart;
}
constexpr LONGLONG duration(int minutes) {
    return LONGLONG(minutes) * 60 * second;
}
bool shortOnSpace(const fs::path& cache) {
    std::error_code ec;
    auto space = fs::space(cache, ec);
    return !ec && space.available < 256ULL * 1024 * 1024;
}
// Publish only closed files. Never replace a previous recording.
fs::path publish(const fs::path& path, const fs::path& folder, const wstring& base) {
    for (int n = 0; n < 10000; ++n) {
        auto out = folder / (base + (n ? L" (" + to_wstring(n) + L")" : L"") + L".mp4");
        if (path.parent_path() == folder && fs::exists(folder / (out.stem().wstring() + L".start.state")))
            continue;
        if (MoveFileExW(path.c_str(), out.c_str(), MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH))
            return out;
        auto error = GetLastError();
        if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS)
            break;
    }
    return path;
}
template <class Produce>
fs::path encode(Options opts, Produce produce, const wchar_t* prefix = L"汽水盒子录屏",
                const wstring& gameName = {}) {
    opts.area = evenArea(opts.area);
    need(opts.fps >= 1 && opts.fps <= 60 && opts.mbps > 0 && opts.mbps <= 100);
    Foundation mf;
    fs::create_directories(opts.cache);
    if (shortOnSpace(opts.cache))
        throw L"缓存磁盘空间不足，请先释放空间";
    SYSTEMTIME t{};
    GetLocalTime(&t);
    auto base = std::format(L"{} {:04}-{:02}-{:02} {:02}-{:02}-{:02}", prefix, t.wYear, t.wMonth, t.wDay,
                            t.wHour, t.wMinute, t.wSecond);
    if (!gameName.empty())
        base = std::format(L"{}-{:04}{:02}{:02}-{:02}{:02}{:02}-{:03}", gameName, t.wYear, t.wMonth, t.wDay,
                           t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    auto path = opts.cache / (base + std::format(L"-{}-{}.mp4", GetCurrentProcessId(), GetTickCount64()));
    ComPtr<IMFByteStream> stream;
    check(MFCreateFile(MF_ACCESSMODE_WRITE, MF_OPENMODE_FAIL_IF_EXIST, MF_FILEFLAGS_NONE, path.c_str(),
                       &stream));
    bool keep = false;
    Finally cleanup{[&] {
        stream.Reset();
        if (!keep)
            DeleteFileW(path.c_str());
    }};
    {
        Movie movie(opts, stream.Get());
        // Preserve an already started recording if a device or encoder fails during finalization.
        try {
            produce(movie);
            movie.finish();
        } catch (...) {
            if (!movie.pending.empty() || movie.written > 0 || movie.pendingTime > 0) {
                keep = true;
                if (!gameName.empty())
                    throw L"录制中断，未完成的录像保留在游戏目录";
                throw L"录制中断，未完成的文件保留在 Recordings 缓存";
            }
            throw;
        }
        keep = true;
    }
    stream.Reset();
    return publish(path, opts.folder, base);
}
} // namespace
} // namespace recording
