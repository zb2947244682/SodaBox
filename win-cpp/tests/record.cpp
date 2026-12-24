#include "../src/gba_movie.cpp"
#include "../src/record.cpp"
#include <cstdio>
using namespace recording;
int main() {
    Apartment com(COINIT_MULTITHREADED);
    auto dir = fs::temp_directory_path() / (L"LiteBox-video-" + to_wstring(GetCurrentProcessId()));
    need(fs::create_directory(dir));
    Finally clean{[&] {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }};
    try {
        Foundation foundation;
        {
            GameMovie game;
            need(game.scale == 4);
            game.scale = 2; // Exercise the optional 2x key strip layout.
            game.keyStyle = 2;
            GameKeyBar pad;
            Bytes idle(720 * 480 * 4), active = idle;
            pad.compact(idle.data(), 0, 0);
            pad.compact(active.data(), 0x41, 0);
            auto redAt = [](const Bytes& image, int x, int y) {
                return image[4 * ((388 + y) * 720 + x + 10) + 2];
            };
            for (auto x : {34, 187}) {
                int y = x == 34 ? 12 : 24;
                need(redAt(active, x, y) > 180 && redAt(idle, x, y) < 100);
            }
            need(redAt(active, 160, 45) == redAt(idle, 160, 45));
            need(GameMovie::limit == 7200);
            auto image = std::make_shared<Pixels>(gba::screenW, gba::screenH);
            vector<short> audio(1600, 200);
            auto red = std::make_shared<Pixels>(720, 480);
            for (size_t i = 0; i < red->data.size(); i += 4)
                red->data[i + 2] = red->data[i + 3] = 255;
            game.overlay.store(red);
            for (int n = 0; n < 60; ++n) {
                if (n == 30)
                    game.overlay.store(nullptr);
                game.submit(image, n < 30 ? audio.data() : nullptr, 800, n < 15 ? 0x41u : 0u,
                            n < 15 ? 1u : 0u);
            }
            game.stop();
            auto result = game.write(dir, dir / L"cache");
            need(!result.recovered && !result.interrupted && result.file.parent_path() == dir);
            ComPtr<IMFSourceReader> reader;
            check(MFCreateSourceReaderFromURL(result.file.c_str(), nullptr, &reader));
            ComPtr<IMFMediaType> type;
            GUID codec{};
            check(reader->GetNativeMediaType(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, &type));
            check(type->GetGUID(MF_MT_SUBTYPE, &codec));
            UINT32 w{}, h{};
            check(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &w, &h));
            need(w == 480 && h == 384 && codec == MFVideoFormat_H264);
            type.Reset();
            check(reader->GetNativeMediaType(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0, &type));
            check(type->GetGUID(MF_MT_SUBTYPE, &codec));
            need(codec == MFAudioFormat_AAC);
            PROPVARIANT length{};
            check(reader->GetPresentationAttribute(DWORD(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION,
                                                   &length));
            need(length.uhVal.QuadPart >= second && length.uhVal.QuadPart < second * 11 / 10);
            type.Reset();
            check(MFCreateMediaType(&type));
            check(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
            check(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12));
            constexpr DWORD video = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
            check(reader->SetCurrentMediaType(video, nullptr, type.Get()));
            int frames = 0;
            for (;;) {
                ComPtr<IMFSample> sample;
                DWORD flags{};
                check(reader->ReadSample(video, 0, nullptr, &flags, nullptr, &sample));
                if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                    break;
                need(!(flags & MF_SOURCE_READERF_ERROR));
                if (!sample)
                    continue;
                ComPtr<IMFMediaBuffer> buffer;
                check(sample->ConvertToContiguousBuffer(&buffer));
                BYTE* data{};
                DWORD size{};
                check(buffer->Lock(&data, nullptr, &size));
                Finally unlock{[&] { buffer->Unlock(); }};
                need(size >= w * h * 3 / 2);
                LONGLONG time{};
                check(sample->GetSampleTime(&time));
                const auto tick = (time * 60 + second / 2) / second;
                need(tick < 30 ? data[w * h + 1] > 200 : data[w * h + 1] < 150);
                // Sample away from glyphs. Up and A light together, linger briefly, then go dark.
                for (int x : {90, 654}) {
                    auto luma = data[352 * w + x * 2 / 3];
                    need(tick < 15 ? luma > 145 : tick < 22 ? luma > 72 && luma < 140 : luma < 72);
                }
                need(data[352 * w + 397] < 72);
                need((data[377 * w + 445] > 120) == (tick < 15));
                ++frames;
            }
            need(frames >= 5 && frames < 30);
            puts("GBA MP4 red overlay and clear decoded OK");
            puts("GBA 480x384 key combinations, release, turbo, H264 + AAC, one second OK");
        }
        for (bool standalone : {false, true}) {
            gba::standalone = standalone;
            GameMovie game;
            game.paired = true;
            game.gameName = L"test-link";
            auto image = std::make_shared<Pixels>(480, 160);
            for (int row = 0; row < 160; ++row)
                memset(image->data.data() + (row * 480 + 240) * 4, 255, 240 * 4);
            vector<short> audio(1600, 200);
            for (int frame = 0; frame < 30; ++frame)
                game.submit(image, audio.data(), 800);
            game.stop();
            auto result = game.write(dir, dir);
            ComPtr<IMFSourceReader> reader;
            check(MFCreateSourceReaderFromURL(result.file.c_str(), nullptr, &reader));
            constexpr DWORD video = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
            ComPtr<IMFMediaType> type;
            check(reader->GetNativeMediaType(video, 0, &type));
            UINT32 w{}, h{};
            GUID codec{};
            check(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &w, &h));
            check(type->GetGUID(MF_MT_SUBTYPE, &codec));
            need(w == 1920 && h == 640 && codec == MFVideoFormat_H264);
            type.Reset();
            check(reader->GetNativeMediaType(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0, &type));
            check(type->GetGUID(MF_MT_SUBTYPE, &codec));
            need(codec == MFAudioFormat_AAC);
            type.Reset();
            check(MFCreateMediaType(&type));
            check(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
            check(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12));
            check(reader->SetCurrentMediaType(video, nullptr, type.Get()));
            ComPtr<IMFSample> sample;
            for (int i = 0; i < 10 && !sample; ++i) {
                DWORD flags{};
                check(reader->ReadSample(video, 0, nullptr, &flags, nullptr, &sample));
            }
            need(bool(sample));
            ComPtr<IMFMediaBuffer> buffer;
            check(sample->ConvertToContiguousBuffer(&buffer));
            BYTE* data{};
            DWORD size{};
            check(buffer->Lock(&data, nullptr, &size));
            Finally unlock{[&] { buffer->Unlock(); }};
            need(size >= w * h && data[320 * w + 480] < 40 && data[320 * w + 1440] > 200);
            puts("Linked 1920x640 H264 + AAC both screens decoded OK");
        }
        // Same two seconds of tiled scenery and movement for both encoding profiles.
        for (bool moving : {false, true})
            for (int factor : {3, 1, 2, 4}) {
                bool standalone = factor == 3;
                gba::standalone = standalone;
                GameMovie game;
                need(game.keyStyle == 0);
                game.keyStyle = standalone ? 1 : 0;
                game.scale = factor;
                for (int n = 0; n < 120; ++n) {
                    auto image = std::make_shared<Pixels>(240, 160);
                    for (int y = 0; y < 160; ++y)
                        for (int x = 0; x < 240; ++x) {
                            int u = x + (moving ? std::max(0, n - 60) : 0);
                            auto p = &image->data[4 * (240 * y + x)];
                            p[0] = BYTE(u * 7 + y * 3);
                            p[1] = BYTE((u / 8 ^ y / 8) * 13);
                            p[2] = BYTE((u ^ y) * 5);
                            p[3] = 255;
                        }
                    game.submit(image, nullptr, 800, 0, 0);
                }
                game.stop();
                auto result = game.write(dir, dir / L"cache");
                need(!result.interrupted);
                ComPtr<IMFSourceReader> decoder;
                check(MFCreateSourceReaderFromURL(result.file.c_str(), nullptr, &decoder));
                constexpr auto stream = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
                ComPtr<IMFMediaType> native;
                check(decoder->GetNativeMediaType(stream, 0, &native));
                UINT32 w{}, h{};
                check(MFGetAttributeSize(native.Get(), MF_MT_FRAME_SIZE, &w, &h));
                need(int(w) == 240 * factor && int(h) == 160 * factor);
                auto raw = media(MFMediaType_Video, MFVideoFormat_NV12);
                check(decoder->SetCurrentMediaType(stream, nullptr, raw.Get()));
                double error = 0;
                int compared = 0;
                for (;;) {
                    ComPtr<IMFSample> sample;
                    DWORD flags{};
                    LONGLONG time{};
                    check(decoder->ReadSample(stream, 0, nullptr, &flags, &time, &sample));
                    if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                        break;
                    if (!sample || time < second)
                        continue;
                    ComPtr<IMFMediaBuffer> buf;
                    check(sample->ConvertToContiguousBuffer(&buf));
                    BYTE* data{};
                    DWORD size{};
                    check(buf->Lock(&data, nullptr, &size));
                    Finally unlock{[&] { buf->Unlock(); }};
                    need(size >= w * h * 3 / 2);
                    int tick = int((time * 60 + second / 2) / second);
                    // Compare luma in moving scenery above the input overlay.
                    for (int y = 0; y < 120; y += 2)
                        for (int x = 0; x < 240; x += 2) {
                            int u = x + (moving ? tick - 60 : 0);
                            int ref = 16 + ((25 * BYTE(u * 7 + y * 3) + 129 * BYTE((u / 8 ^ y / 8) * 13) +
                                             66 * BYTE((u ^ y) * 5) + 128) >>
                                            8);
                            int diff = data[(y * factor + factor / 2) * w + x * factor + factor / 2] - ref;
                            error += diff * diff;
                            ++compared;
                        }
                }
                need(compared > 0 && std::sqrt(error / compared) < 8.0);
                printf("GBA %s %dx luma RMS %.2f: %llu bytes\n", moving ? "scroll" : "still", factor,
                       std::sqrt(error / compared), (unsigned long long)fs::file_size(result.file));
            }
        Options opts{{-200, 10, 121, 191}, 25, 2, false, false, dir};
        opts.cache = dir / L"cache";
        auto r = evenArea(opts.area);
        need(r.right == 120 && r.bottom == 190);
        AudioMix test;
        test.microphone.mic = true;
        test.system.packets.push_back({0, {800, -800, 32000, -32000}});
        test.microphone.packets.push_back({1, {1000, -500}});
        short result[6]{};
        test.system.mix(result, 0, 2);
        test.microphone.mix(result, 0, 2);
        test.microphone.mix(result + 4, 2, 1);
        need(result[0] == 800 && result[1] == -800 && result[2] == 32767 && result[3] == -31000 &&
             result[4] == -500 && result[5] == -500 && test.microphone.packets.empty());
        for (int mode : {0, 2, 3, 1}) {
            opts.audio = (mode & 1) != 0;
            opts.microphone = (mode & 2) != 0;
            bool sound = mode != 0;
            AudioMix mix;
            mix.microphone.mic = true;
            auto file = encode(opts, [&](Movie& m) {
                Bytes pixels(320 * 180 * 4);
                vector<short> wave(1920 * 2);
                for (int i = 0; i < 25; ++i) {
                    for (int y = 0; y < 180; ++y)
                        for (int x = 0; x < 320; ++x) {
                            auto p = (y * 320 + x) * 4;
                            pixels[p] = BYTE(i * 10);
                            pixels[p + 1] = BYTE(y);
                            pixels[p + 2] = BYTE(x);
                        }
                    m.frame(pixels.data(), i * 400000LL, (i + 1) * 400000LL);
                    if (sound) {
                        for (int j = 0; j < 1920; ++j)
                            wave[2 * j] = wave[2 * j + 1] = short(5000 * sin(j * 6.283185307 / 48));
                        if (opts.audio)
                            mix.system.packets.push_back({i * 1920, wave});
                        if (opts.microphone)
                            mix.microphone.packets.push_back(
                                {i * 1920, vector<short>(wave.begin(), wave.begin() + 1920)});
                        mix.write(m, (i + 1) * 1920);
                    }
                }
            });
            need(fs::file_size(file) > 1024);
            ComPtr<IMFSourceReader> reader;
            check(MFCreateSourceReaderFromURL(file.c_str(), nullptr, &reader));
            ComPtr<IMFMediaType> type;
            GUID codec{};
            check(reader->GetNativeMediaType(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, &type));
            check(type->GetGUID(MF_MT_SUBTYPE, &codec));
            need(codec == MFVideoFormat_H264);
            UINT32 w{}, h{}, num{}, den{};
            check(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &w, &h));
            need(w == 320 && h == 180);
            check(MFGetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, &num, &den));
            need(num == 25 * den);
            type.Reset();
            auto hr = reader->GetNativeMediaType(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0, &type);
            need(SUCCEEDED(hr) == sound);
            if (sound) {
                check(type->GetGUID(MF_MT_SUBTYPE, &codec));
                need(codec == MFAudioFormat_AAC);
            }
            int count = 0;
            for (;;) {
                DWORD flags{};
                ComPtr<IMFSample> sample;
                check(reader->ReadSample(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr, &flags,
                                         nullptr, &sample));
                if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                    break;
                if (sample)
                    ++count;
            }
            need(count == 25);
            printf("MP4 H264 320x180 25 fps 25 frames AAC=%d OK\n", int(sound));
        }
        need(fs::is_empty(opts.cache));
        auto size = outputSize({0, 0, 3840, 2160}, 720);
        need(size.cx == 1280 && size.cy == 720);
        size = outputSize({0, 0, 1080, 1920}, 720);
        need(size.cx == 720 && size.cy == 1280);
        size = outputSize({0, 0, 640, 480}, 720);
        need(size.cx == 640 && size.cy == 480);
        opts.area = {0, 0, 1920, 1080};
        opts.fps = 30;
        opts.folder = dir / L"missing";
        auto fallback = encode(opts, [&](Movie& m) {
            need(m.width == 1280 && m.height == 720);
            need(!fs::is_empty(opts.cache) && !fs::exists(opts.folder));
            Bytes still(1920 * 1080 * 4);
            for (int i = 0; i < 30; ++i) {
                if (i == 15)
                    std::fill(still.begin(), still.end(), BYTE(255));
                m.push(still.data(), i * second / 30, true);
                AudioMix{}.write(m, i * rate / 30);
            }
            m.flushFrame(second);
            AudioMix{}.write(m, rate);
        });
        need(fallback.parent_path() == opts.cache && fs::file_size(fallback) > 1024);
        ComPtr<IMFSourceReader> dynamic;
        check(MFCreateSourceReaderFromURL(fallback.c_str(), nullptr, &dynamic));
        int samples = 0;
        for (;;) {
            DWORD flags{};
            ComPtr<IMFSample> sample;
            check(dynamic->ReadSample(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr, &flags,
                                      nullptr, &sample));
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                break;
            if (sample)
                ++samples;
        }
        printf("dynamic 720p samples %d\n", samples);
        need(samples == 6);
        dynamic.Reset();
        opts.folder = dir;
        auto saved = publish(fallback, dir, L"record");
        need(saved.parent_path() == dir && fs::is_empty(opts.cache));
        opts.audio = false;
        opts.area = {0, 0, 320, 180};
        opts.resolution = 144;
        auto file = encode(opts, [&](Movie& m) {
            Bytes still(320 * 180 * 4);
            for (int i = 0; i < 1440; i += 10) {
                still[0] = BYTE(i);
                m.push(still.data(), duration(i), true);
            }
            m.flushFrame(duration(1440));
        });
        ComPtr<IMFSourceReader> reader;
        check(MFCreateSourceReaderFromURL(file.c_str(), nullptr, &reader));
        PROPVARIANT length{};
        check(
            reader->GetPresentationAttribute(DWORD(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &length));
        printf("long recording %llu ticks expected %lld\n", length.uhVal.QuadPart, duration(1440));
        need(length.uhVal.QuadPart == UINT64(duration(1440)));
        return 0;
    } catch (...) {
        puts("recording test failed");
        return 1;
    }
}
