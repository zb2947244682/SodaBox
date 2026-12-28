#include "gamepad.h"
#include "cheats.h"
#include "store.h"
#include "otp.h"
#include "gba_fixture.h"
#include "speed_audio.h"
#include "pack.h"
#include "qrcodegen.hpp"
#include "batch.h"
#include "usb.h"
#include <cmath>
#include <fstream>
#include <bcrypt.h>
#include <format>
#include "snip.h"
#include "edges.h"
#include "selection.h"
#include <iostream>
#include <chrono>
#include <source_location>
#include <winrt/base.h>
using namespace std::chrono;
extern ComPtr<IWICImagingFactory> imaging();
static void fixture(const fs::path& path, const GUID& format) {
    auto f = imaging();
    ComPtr<IWICStream> stream;
    check(f->CreateStream(&stream));
    check(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE));
    ComPtr<IWICBitmapEncoder> enc;
    check(f->CreateEncoder(format, nullptr, &enc));
    check(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame;
    check(enc->CreateNewFrame(&frame, nullptr));
    check(frame->Initialize(nullptr));
    check(frame->SetSize(20, 10));
    auto fmt = GUID_WICPixelFormat24bppBGR;
    check(frame->SetPixelFormat(&fmt));
    Bytes pixels(600, 128);
    check(frame->WritePixels(10, 60, 600, pixels.data()));
    check(frame->Commit());
    check(enc->Commit());
}
static int tests;
void expect(bool pass, std::source_location loc = std::source_location::current()) {
    if (!pass) {
        std::cerr << "failure at line " << loc.line() << std::endl;
        throw std::runtime_error("expect");
    }
    ++tests;
}
template <class F> void rejects(F f) {
    bool threw = false;
    try {
        f();
    } catch (...) {
        threw = true;
    }
    expect(threw);
}
// GBA_DIARY_FIXTURES optionally points to the same private sample as Android DiaryTest.
static void checkDiary(const fs::path& dir) {
    using namespace gba;
    auto load = [](const fs::path& path) {
        Bytes data(size_t(fs::file_size(path)));
        need(bool(
            std::ifstream(path, std::ios::binary).read(reinterpret_cast<char*>(data.data()), data.size())));
        return data;
    };
    // Cold boot, continue the second diary, then use the in-game menu to
    // overwrite the first one. Use the untouched ROM for both timing runs.
    wchar_t live[1024]{};
    auto size = GetEnvironmentVariableW(L"GBA_LIVE_DIARY", live, 1024);
    expect(size < 1024);
    if (size) {
        auto path = dir / L"live.gba";
        auto folder = dir / L"live";
        fs::create_directory(folder);
        auto sav = folder / L"live.sav";
        fs::copy_file(fs::path(live) / L"live.gba", path);
        auto source = load(fs::path(live) / L"live.sav");
        expect(source.size() == 131072 && source[36] == 1);
        auto input = [](int i) -> unsigned {
            if (i == 117 || i == 217 || i == 1037)
                return 8;
            if (i == 1317)
                return 16;
            for (int n : {40, 61, 407, 677, 717, 1117, 1277, 1357, 1487})
                if (i == n)
                    return 1;
            return 0;
        };
        // In a separate 3.48.0 test copy only, silence effect 197 to identify
        // its contribution to the output, even when background music is playing.
        auto control = dir / L"control.gba";
        auto muted = load(path);
        expect(muted.size() == 0x1000000);
        std::fill_n(muted.begin() + 0x22c550, 5509, BYTE(0));
        saveFile(control, muted);
        saveFile(sav, source);
        {
            Machine player(path, dir);
            Machine reference(path, dir, {}, nullptr, false, &source);
            Machine silent(control, dir, {}, nullptr, false, &source);
            int held = 0, longest = 0, first = -1, lastSound = -1, audible = 0, queued = 0;
            Bytes previous;
            auto start = player.frameNumber();
            for (int i = 0; i <= 1760; ++i) {
                player.run(input(i));
                reference.run(input(i));
                silent.run(input(i));
                expect(player.frameNumber() == start + i + 1);
                if (player.batteryDue(i % 120 == 0)) {
                    player.flush(true);
                    if (i >= 1487 && i % 120 != 0)
                        ++queued;
                }
                expect(player.samples == reference.samples && player.samples == silent.samples);
                auto end = player.audio.begin() + player.samples * 2;
                expect(std::equal(player.audio.begin(), end, reference.audio.begin()));
                auto image = player.picture();
                expect(image->data == reference.picture()->data);
                if (i < 1487)
                    continue;
                if (!std::equal(player.audio.begin(), end, silent.audio.begin())) {
                    if (first < 0)
                        first = i;
                    lastSound = i;
                    ++audible;
                }
                expect(player.samples >= 500 && player.samples <= 1050);
                held = image->data == previous ? held + 1 : 1;
                longest = std::max(longest, held);
                previous = std::move(image->data);
            }
            std::cout << "Diary frames=1761 held=" << longest << " chime=" << first << "-" << lastSound
                      << " audible=" << audible << " settled=" << queued << std::endl;
            expect(audible >= 28 && lastSound - first + 1 == audible && queued > 0);
            player.flush();
            auto saved = load(sav);
            expect(saved == reference.battery() && saved == silent.battery());
            expect(saved.size() == 131072 && saved[32] == 3 && saved[36] == 0);
            expect(std::equal(source.begin() + 65536, source.end(), saved.begin() + 65536));
        }
        Machine restart(path, dir);
        for (int i = 0; i <= 1010; ++i)
            restart.run(input(i));
        auto state = restart.portableState();
        // mGBA raw states end with the 256 KiB EWRAM image.
        UINT farm = 0;
        memcpy(&farm, state.data() + state.size() - 0x40000 + 0x39094, sizeof farm);
        expect(farm == 0x02004e0c);
    }
    wchar_t location[1024]{};
    auto length = GetEnvironmentVariableW(L"GBA_DIARY_FIXTURES", location, 1024);
    expect(length < 1024);
    fs::path fixtures(location);
    auto rom = testCartridge();
    rom.resize(0x1000000, 0xff);
    memcpy(rom.data() + 0xa0, "BOKUMONOGBA\0A4NJ", 16);
    memcpy(rom.data() + 0xfb3000, "FLASH1M_V103", 12);
    UINT patch[] = {0x47004800, 0x08fb0001, 0x47004800, 0x08fb0401};
    memcpy(rom.data() + 0x6a4, patch, 8);
    memcpy(rom.data() + 0x6e4, patch + 2, 8);
    Bytes old(32768);
    std::copy_n(rom.begin() + 0xe7a5c, 32, old.begin());
    old[32] = 3;
    old[36] = 1;
    for (int start : {40, 0x4014}) {
        old[start] = 0xf4;
        old[start + 1] = 0x34;
        old[start + 4] = old[start + 0x34f8] = start == 40 ? 5 : 7;
    }
    Bytes expected(131072, 0xff);
    std::copy_n(old.begin(), 0x4014, expected.begin());
    std::copy(old.begin() + 0x4014, old.end(), expected.begin() + 0x10028);
    if (length) {
        rom = load(fixtures / L"game.gba");
        old = load(fixtures / L"original.sav");
        expected = load(fixtures / L"expected.sav");
        expect(rom.size() == 0x1000000 && old.size() == 32768 && expected.size() == 131072);
    }
    // A queued older snapshot must never replace the final frame. Also exercise
    // retry after a sharing violation without touching user files.
    {
        auto file = dir / L"async.gba";
        saveFile(file, testCartridge());
        Machine writer(file, dir);
        // A generic cartridge that writes every frame must still get periodic
        // checkpoints even though mGBA never reports clean storage.
        int due = 0;
        for (int i = 0; i < 320; ++i) {
            writer.run(i & 1);
            if (writer.batteryDue(i % 120 == 0))
                ++due;
        }
        expect(due == 1 && writer.battery().size() == 32768);
        writer.run(0);
        writer.flush(true);
        writer.run(1);
        writer.flush(true);
        writer.run(2);
        auto latest = writer.battery();
        writer.exportSave(dir / L"async-export.sav");
        expect(load(writer.savePath) == latest && load(dir / L"async-export.sav") == latest);
        {
            auto locked = CreateFileW(writer.savePath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            expect(locked != INVALID_HANDLE_VALUE);
            Finally close{[&] { CloseHandle(locked); }};
            writer.run(4);
            expect(writer.battery() != latest);
            writer.flush(true);
            rejects([&] { writer.flush(); });
        }
        expect(load(writer.savePath) == latest);
        writer.flush();
        expect(load(writer.savePath) == writer.battery());
    }
    auto path = dir / L"diary.gba";
    auto folder = dir / L"diary";
    fs::create_directory(folder);
    auto sav = folder / L"diary.sav";
    saveFile(path, rom);
    saveFile(sav, old);
    {
        Machine m(path, dir);
        expect(m.upgradedDiary && m.battery() == expected && load(sav) == expected);
        m.snapshot(1);
        expect(!m.resumeLatest().slot);
    }
    fs::path backup;
    for (auto& entry : fs::directory_iterator(folder))
        if (entry.path().extension() == L".bak")
            backup = entry.path();
    expect(!backup.empty() && load(backup) == old);
    {
        Machine m(path, dir);
        expect(!m.upgradedDiary && m.resumeLatest().slot == 1 && m.battery() == expected);
    }
    // A changed extension revision or a damaged active slot must not be migrated.
    if (length && old[40 + 0x34fb] >= 128) {
        auto invalid = old;
        invalid[40 + 0x3a73] = 6;
        saveFile(sav, invalid);
        rejects([&] { Machine m(path, dir); });
        expect(load(sav) == invalid);
    }
    auto bad = old;
    bad[0x4018] ^= 1;
    saveFile(sav, bad);
    rejects([&] { Machine m(path, dir); });
    expect(load(sav) == bad);
    saveFile(sav, old);
    saveFile(backup, bad);
    rejects([&] { Machine m(path, dir); });
    expect(load(sav) == old && load(backup) == bad);
    saveFile(backup, old);
    fs::remove(sav);
    {
        Machine m(path, dir, backup);
        expect(m.upgradedDiary && load(sav) == expected && load(backup) == old);
    }
    if (!length)
        return;
    // Run the real Flash driver in a private ROM copy. Copy 128 bytes of
    // each diary through its logical read port into its own extension area.
    size_t pc = 0;
    auto emit = [&](UINT v) {
        memcpy(rom.data() + pc, &v, 4);
        pc += 4;
    };
    emit(0xea00002e);
    pc = 0xc0;
    auto reg = [&](UINT r, UINT v) {
        emit(0xe59f0000 | (r << 12));
        emit(0xea000000);
        emit(v);
    };
    auto call = [&](UINT fn, UINT a, UINT b, UINT n) {
        reg(0, 0);
        reg(1, a);
        reg(2, b);
        reg(3, n);
        reg(4, fn);
        emit(0xe1a0e00f);
        emit(0xe12fff14);
    };
    reg(13, 0x03007e00);
    call(0x080006e5, 0x02000000, 40, 128);
    call(0x080006e5, 0x02000100, 0x4014, 128);
    call(0x080006a5, 0x8000, 0x02000000, 128);
    call(0x080006a5, 0x11000, 0x02000100, 128);
    call(0x080006a5, 36, 0x080000b5, 1);
    emit(0xeafffffe);
    saveFile(path, rom);
    {
        Machine m(path, dir);
        expect(!m.resumeLatest().slot);
        long long slowest = 0;
        for (int i = 0; i < 240; ++i) {
            auto start = steady_clock::now();
            m.run(0);
            auto us = duration_cast<microseconds>(steady_clock::now() - start).count();
            if (us > slowest)
                slowest = us;
        }
        auto start = steady_clock::now();
        m.flush(true);
        auto queued = steady_clock::now();
        m.flush();
        std::cout << "Flash driver max frame us " << slowest << ", queue us "
                  << duration_cast<microseconds>(queued - start).count() << ", drain us "
                  << duration_cast<microseconds>(steady_clock::now() - queued).count() << std::endl;
    }
    expected[36] = 0;
    std::copy_n(old.begin() + 40, 128, expected.begin() + 0x5000);
    std::copy_n(old.begin() + 0x4014, 128, expected.begin() + 0x15000);
    saveFile(path, load(fixtures / L"game.gba"));
    Machine reopened(path, dir);
    auto actual = reopened.battery();
    expect(actual.size() == expected.size());
    for (int start : {0, 65536})
        expect(std::equal(expected.begin() + start, expected.begin() + start + 0xe000,
                          actual.begin() + start));
    expect(load(backup) == old);
}
static void run() {
    {
        gamepad::Bindings pad(true), retro(false);
        XINPUT_GAMEPAD input{};
        input.wButtons = XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_RIGHT_SHOULDER;
        input.sThumbLX = -20000;
        input.sThumbLY = 512;
        input.bRightTrigger = 65;
        unsigned raw = gamepad::decode(input);
        expect(pad.map(raw) == (1 | 256 | 32 | 1024));
        expect(retro.map(raw) == (1 | (1u << 11) | 64 | 8192));
        pad.assign(1, 12);
        expect(pad.map(XINPUT_GAMEPAD_A) == 2);
        expect(pad.map(XINPUT_GAMEPAD_B) == 1);
        pad.assign(13, 18);
        expect(pad.map(1u << 18) == (1u << 13));
        expect(pad.map(4) == 32);
        pad.assign(13, gamepad::none);
        expect(pad.map(1u << 18) == 32);
        expect(pad.map(0) == 0);
        expect(gamepad::decode({}) == 0);
    }
    Apartment com;
    registerUI();
    expect(FindResource(GetModuleHandle(nullptr), MAKEINTRESOURCE(101), RT_GROUP_ICON) != nullptr);
    expect(LoadIcon(GetModuleHandle(nullptr), MAKEINTRESOURCE(101)) != nullptr);
    auto module = LoadLibraryEx((fs::current_path() / L"SodaBox.exe").c_str(), nullptr,
                                LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    expect(module != nullptr);
    Finally closeModule{[&] { FreeLibrary(module); }};
    expect(FindResource(module, MAKEINTRESOURCE(101), RT_GROUP_ICON) != nullptr);
    expect(FindResource(module, MAKEINTRESOURCE(1), RT_MANIFEST) != nullptr);
    expect(FindResource(module, MAKEINTRESOURCE(1), RT_VERSION) != nullptr);
    auto rapid = LoadLibraryEx((fs::current_path() / L"RapidGBA.exe").c_str(), nullptr,
                               LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    expect(rapid != nullptr);
    Finally closeRapid{[&] { FreeLibrary(rapid); }};
    expect(FindResource(rapid, MAKEINTRESOURCE(101), RT_GROUP_ICON) != nullptr);
    for (int id : {102, 103, 111})
        expect(FindResource(module, MAKEINTRESOURCE(id), RT_RCDATA) == nullptr);
    expect(FindResource(rapid, MAKEINTRESOURCE(111), RT_RCDATA) != nullptr);
    expect(FindResource(rapid, L"mint_pixel_ttf", RT_RCDATA) != nullptr);
    for (int id : {102, 103})
        expect(FindResource(rapid, MAKEINTRESOURCE(id), RT_RCDATA) == nullptr);
    for (int id : {104, 105, 106, 108})
        expect(FindResource(rapid, MAKEINTRESOURCE(id), RT_RCDATA) == nullptr);
    auto dir = fs::temp_directory_path() / (L"SodaBox-test-" + to_wstring(GetCurrentProcessId()));
    need(fs::create_directory(dir));
    Finally cleanup{[&] {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }};
    checkDiary(dir);
    {
        gamepad::Bindings pad(true), saved(true);
        pad.assign(13, 6);
        expect(pad.save(dir / L"pad.bin"));
        saved.load(dir / L"pad.bin");
        expect(saved.keys == pad.keys);
    }
    {

        {
            using namespace gba;
            Turbo turbo;
            for (unsigned i = 0; i < 32; i++)
                expect(turbo.next(16, 3) == (i % 4 < 2 ? 19u : 16u));
            expect(turbo.next(0, 1) == 1 && turbo.next(0, 3) == 3 && turbo.next(0, 3) == 2);
            expect(turbo.next(1, 3) == 1 && turbo.next(0, 0) == 0);
            Settings controls;
            expect(controls.keys == std::array<UINT, 13>{'J', 'K', VK_SPACE, VK_RETURN, 'D', 'A', 'W', 'S',
                                                         'E', 'Q', '3', 'U', 'I'});
            saveFile(dir / L"v3.bin", Bytes{3, 4, 1, 'X', 'Z', VK_BACK, VK_RETURN, VK_RIGHT, VK_LEFT, VK_UP,
                                            VK_DOWN, 'S', 'A', '3', 'V', 'C', 2, 0});
            auto migrated = Settings::load(dir / L"v3.bin");
            expect(migrated.keys == controls.keys && migrated.speed == 4 && migrated.mute &&
                   !migrated.shell && migrated.filter == Filter::Scale2);
            expect(controls.assign(turboA, 'N'));
            saveFile(dir / L"v2.bin", Bytes{2, 4, 1, 'V', 'C', VK_BACK, VK_RETURN, VK_RIGHT, VK_LEFT, VK_UP,
                                            VK_DOWN, 'S', 'A', 'T', 2, 1});
            auto old = Settings::load(dir / L"v2.bin");
            expect(old.keys[0] == 'V' && old.keys[1] == 'C' && old.keys[boostButton] == 'T' &&
                   old.speed == 4 && old.mute && old.filter == Filter::Scale2 &&
                   old.keys[turboA] != old.keys[turboB]);
            expect(controls.assign(0, 'K') && controls.keys[1] == 'J' && !controls.assign(1, VK_F7));
            expect(controls.speed == 2 && controls.keys[boostButton] == '3' &&
                   !controls.assign(1, VK_SHIFT) && !controls.assign(1, VK_OEM_3) &&
                   controls.assign(1, VK_NUMPAD3));
            expect(controls.assign(boostButton, 'K') && controls.keys[0] == '3' &&
                   controls.keys[boostButton] == 'K');
            expect(!controls.assign(boostButton, VK_F6) && !controls.assign(boostButton, VK_SHIFT));
            controls.speed = 8;
            controls.mute = true;
            controls.save(dir / L"keys.bin");
            auto saved = Settings::load(dir / L"keys.bin");
            expect(saved.keys == controls.keys && saved.speed == 8 && saved.mute);
            saveFile(dir / L"legacy.bin", Bytes{1, 1, 1, 'Z', '3', VK_BACK, VK_RETURN, VK_RIGHT, VK_LEFT,
                                                VK_UP, VK_DOWN, 'S', 'A', 0, 1});
            saved = Settings::load(dir / L"legacy.bin");
            expect(saved.speed == 2 && saved.mute && saved.keys[0] == 'Z' &&
                   saved.index('3') == boostButton);
            auto path = dir / L"测试.gba";
            auto rom = testCartridge();
            saveFile(path, rom);
            {
                auto fixturePath = dir / L"cheat-test.gba";
                saveFile(fixturePath, rom);
                Machine m(fixturePath, dir);
                cheats::Engine engine;
                auto pathCodes = dir / L"fixture.cheats.txt";
                engine.start(pathCodes, m.cheatCore());
                engine.replace({{L"工作内存", L"02001000:FF+03000010:1234", true}}, true);
                m.run(0);
                auto ram = engine.snapshot();
                expect(ram[0x1000] == 255 && ram[0x40010] == 0x34 && ram[0x40011] == 0x12);
                engine.replace({}, false);
                engine.poke({0x1000, 1, 7});
                m.run(0);
                expect(engine.snapshot()[0x1000] == 7);
                engine.start(pathCodes, m.cheatCore());
                expect(!engine.damaged && engine.groups.size() == 1 && engine.groups.front().on);
                engine.replace({}, true);
                rejects([&] { engine.replace({{L"错误", L"02001000:FFF", true}}, false); });
                cheats::Engine ds;
                Bytes mainRam(0x400000);
                ds.ram = mainRam;
                ds.replace({{L"边界", L"023FFFFC:12345678\n12000000 00001234\n22000002 000000AB", true}},
                           false);
                ds.apply();
                expect(mainRam.back() == 0x12 && mainRam[0] == 0x34 && mainRam[2] == 0xab);
                for (auto code :
                     {L"02400000:FF", L"023FFFFF:FFFF", L"32000000 00000000", L"22000000 00000100"})
                    rejects([&] { ds.replace({{L"错误", code, true}}, false); });
                cheats::Search search;
                search.filter({1, 2, 3, 4}, 1, 0);
                search.filter({1, 3, 3, 2}, 3, 0);
                expect(search.offsets == vector<unsigned>{1});
                auto& macros = engine.macros;
                macros.recording = true;
                for (auto v : {0, 3, 0, 1, 0})
                    macros.step(v);
                macros.finish();
                expect(macros.draft == vector<WORD>{3, 0, 1, 0});
                macros.save({{L"组合", macros.draft, true}});
                cheats::Macros copy;
                copy.load(macros.file);
                expect(!copy.damaged && copy.slots.size() == 1);
                copy.toggle(0);
                expect(copy.step(4) == 7 && copy.step(0) == 0 && copy.step(0) == 1 &&
                       copy.step(0) == 0 && copy.step(0) == 3);
                copy.toggle(0);
                expect(copy.step(0) == 0);
                copy.slots[0].loop = false;
                copy.toggle(0);
                for (int i = 0; i < 4; i++)
                    copy.step(0);
                expect(copy.playing == -1);
            }
            Machine m(path, dir);
            expect(!m.resumeLatest().slot);
            expect(m.seconds > 0.016 && m.seconds < 0.017);
            for (int i = 0; i < 4; i++)
                m.run(0);
            expect(m.samples > 600 && m.samples < 1000);
            SpeedAudio mix{};
            for (int rate : {1, 2, 3, 4, 5, 6, 7, 8, 1}) {
                // 440 Hz at 48 kHz, split across arbitrary video frame boundaries.
                int total = 0, crossings = 0;
                short previousSample = 0;
                for (int base = 0; base < rate * 24000;) {
                    short signal[1606];
                    int n = std::min(803, rate * 24000 - base);
                    for (int i = 0; i < n; ++i) {
                        signal[2 * i] = short(15000 * std::sin((base + i) * 6.283185307 * 440 / 48000));
                        signal[2 * i + 1] = -signal[2 * i];
                    }
                    int count = speedAudioPush(&mix, rate, 0, signal, n);
                    for (int i = 0; i < count; ++i) {
                        short sample = mix.pcm[2 * i];
                        expect(sample == -mix.pcm[2 * i + 1]);
                        if (rate == 1)
                            expect(sample == signal[2 * i]);
                        if (total >= 2400 && previousSample <= 0 && sample > 0)
                            ++crossings;
                        previousSample = sample;
                        ++total;
                    }
                    base += n;
                    expect(total == base / rate);
                }
                expect(total == 24000 && crossings >= 196 && crossings <= 200);
            }
            auto picture = m.picture();
            expect(picture->data[2] >= 240);
            expect(filterFrame(picture, Filter::Original) == picture &&
                   filterFrame(picture, Filter::Bilinear) == picture);
            for (auto mode : {Filter::Scale2, Filter::Scale3, Filter::Scale4, Filter::LCD, Filter::CRT,
                              Filter::Color}) {
                auto pic = filterFrame(picture, mode);
                UINT scale = mode == Filter::Scale2   ? 2
                             : mode == Filter::Scale4 ? 4
                             : mode == Filter::Color  ? 1
                                                      : 3;
                expect(pic->w == screenW * scale && pic->h == screenH * scale && pic->data[3] == 255);
                if (mode == Filter::LCD || mode == Filter::CRT)
                    expect(pic->data[2] > pic->data[pic->w * 8 + 2]);
            }
            for (auto mode : {Filter::Mmpx, Filter::Sharp, Filter::Xbr, Filter::Calibrated}) {
                auto filtered = filterFrame(picture, mode);
                auto factor = mode == Filter::Calibrated ? 1u : mode == Filter::Sharp ? 3u : 2u;
                expect(filtered->w == screenW * factor && filtered->h == screenH * factor &&
                       filtered->data[3] == 255);
            }
            auto black = std::make_shared<Pixels>(screenW, screenH);
            expect(filterFrame(picture, Filter::Blend, black)->data[2] == picture->data[2] / 2);
            for (auto [w, h] : {std::pair{1, 1}, std::pair{13, 17}, std::pair{256, 384}}) {
                auto sample = std::make_shared<Pixels>(w, h);
                for (int i = 0; i < int(Filter::Count); ++i) {
                    auto result = filterFrame(sample, Filter(i), sample);
                    expect(result->w * h == result->h * w &&
                           result->data.size() == result->w * result->h * 4);
                }
            }
            m.snapshot(1);
            expect(fs::file_size(m.savePath) == 32768);
            for (int i = 0; i < 8; i++)
                m.run(1);
            m.flush();
            expect(std::ifstream(m.savePath, std::ios::binary).get() == 254);
            m.snapshot(9);
            expect(m.frameNumber() == 12);
            m.restore(1);
            expect(m.frameNumber() == 4 && m.picture()->data == picture->data);
            m.run(0);
            m.run(0);
            m.exportSave(dir / L"export.sav");
            expect(std::ifstream(dir / L"export.sav", std::ios::binary).get() == 255);
            auto rejected = [](auto fn) {
                try {
                    fn();
                    return false;
                } catch (...) {
                    return true;
                }
            };
            bool locked = false;
            try {
                Machine duplicate(path, dir);
            } catch (const SaveInUse&) {
                locked = true;
            }
            expect(locked);
            Machine reopened(path, dir, {}, &m);
            reopened.restore(9);
            expect(reopened.frameNumber() == 12);
            fs::last_write_time(m.statePath(1), fs::file_time_type::clock::now() + std::chrono::minutes(1));
            expect(reopened.resumeLatest().slot == 1 && reopened.frameNumber() == 4);
            reopened.restore(9);
            expect(rejected([&] { reopened.restore(0); }));
            auto tick = [](uint64_t, uint64_t) {};
            fs::path none;
            auto currentZip = m.bundle(path, dir / L"current.zip", {}, tick);
            auto current = pack::read(currentZip, none, tick);
            expect(std::any_of(current.begin(), current.end(), [](auto& e) {
                return e.name == fs::path(L"测试") / L"测试.current.state";
            }));
            auto start = m.portableState();
            auto clips = dir / L"测试";
            expect(m.savePath == clips / L"测试.sav" && m.statePath(9) == clips / L"测试.slot-9.state");
            auto movie = clips / L"测试-20261218-193000-456.mp4";
            saveFile(movie, Bytes{1, 2, 3, 4});
            auto startFile = clips / (movie.stem().wstring() + L".start.state");
            saveFile(startFile, start);
            auto zip = m.bundle(path, dir / L"with-video.zip", movie, tick);
            auto manifest = pack::read(zip, none, tick);
            expect(manifest.size() == 8);
            for (auto& item : manifest)
                expect(item.name == path.filename() || item.name == path.stem() ||
                       item.name.parent_path() == path.stem());
            auto out = dir / L"unpacked";
            uint64_t sum = 0;
            for (auto& e : manifest)
                sum += e.size;
            pack::read(zip, out, tick, {}, sum);
            Machine recipient(out / path.filename(), dir / L"recipient");
            auto extracted = out / path.stem();
            expect(recipient.savePath == extracted / L"测试.sav" && fs::exists(recipient.savePath));
            expect(fs::exists(extracted / movie.filename()));
            expect(recipient.resumeLatest().slot == 1 && recipient.frameNumber() == 5);
            recipient.loadPortable(extracted / L"测试.slot-9.state");
            expect(recipient.frameNumber() == 13);
            recipient.loadPortable(extracted / startFile.filename());
            expect(recipient.frameNumber() == m.frameNumber() + 1);
            expect(rejected([&] { recipient.loadPortable(movie); }));
            expect(decode(extracted / L"测试.png")->w == 240);
            auto library = dir / L"library";
            fs::create_directories(library / path.stem());
            saveFile(library / path.filename(), Bytes{42});
            saveFile(library / path.stem() / L"personal.txt", Bytes{11});
            fs::copy_file(m.statePath(9), library / path.stem() / L"测试.slot-5.state");
            auto importedRom = importBundle(zip, library);
            expect(!fs::exists(library / path.stem() / movie.filename()));
            expect(fs::exists(library / path.stem() / L"personal.txt"));
            Machine importedGame(importedRom, library);
            expect(importedGame.resumeLatest().slot == 1 && importedGame.frameNumber() == 5);
            expect(rejected([&] { importBundle(zip, library); }));
            auto fresh = dir / L"新版 1.2.gba";
            saveFile(fresh, rom);
            saveFile(dir / L"新版 1.2.sav", Bytes(32768, 0x44));
            fs::copy_file(m.statePath(9), dir / L"新版 1.2.slot-9.state");
            {
                Machine isolated(fresh, dir);
                expect(!isolated.resumeLatest().slot && !fs::exists(isolated.savePath));
                auto first = isolated.bundle(fresh, dir / L"first.zip", {}, tick);
                auto unpacked = dir / L"first";
                uint64_t total = 0;
                for (auto& e : pack::read(first, none, tick))
                    total += e.size;
                pack::read(first, unpacked, tick, {}, total);
                Machine copy(unpacked / fresh.filename(), unpacked);
                expect(copy.resumeLatest().slot == 1 && !fs::exists(isolated.statePath(1)));
                isolated.snapshot(2);
                expect(fs::exists(dir / L"新版 1.2" / L"新版 1.2.slot-2.state"));
            }
            expect(!fs::exists(dir / L"新版 1.2" / L"新版 1.2.sav.lock"));
            auto badFile = m.statePath(1);
            std::fstream damaged(badFile, std::ios::binary | std::ios::in | std::ios::out);
            damaged.seekg(64);
            auto oldByte = damaged.get();
            damaged.seekp(64);
            damaged.put(char(oldByte ^ 0x55));
            damaged.flush();
            expect(damaged.good());
            damaged.close();
            expect(rejected([&] { reopened.restore(1); }) && reopened.frameNumber() == 12);
            fs::last_write_time(badFile, fs::file_time_type::clock::now() + std::chrono::minutes(1));
            auto fallback = reopened.resumeLatest();
            expect(fallback.skipped && fallback.slot == 9 && reopened.frameNumber() == 12);
            auto original = m.savePath;
            saveFile(dir / L"import.sav", Bytes(32768, 0x5a));
            Machine imported(path, dir, dir / L"import.sav", &m);
            expect(
                std::ifstream(original.parent_path() / L"测试.before-import.sav", std::ios::binary).get() ==
                255);
            imported.run(1);
            imported.flush();
            std::ifstream battery(original, std::ios::binary);
            expect(battery.get() == 254 && battery.get() == 0x5a);
            battery.close();
            saveFile(dir / L"bad.sav", Bytes(38, 0));
            expect(rejected([&] { Machine invalid(path, dir, dir / L"bad.sav", &m); }));
            rom.back() = 1;
            auto otherPath = dir / L"另一个游戏.gba";
            saveFile(otherPath, rom);
            Machine other(otherPath, dir);
            expect(other.savePath != original && !fs::exists(other.savePath));
            fs::copy_file(m.statePath(9), other.statePath(9));
            expect(rejected([&] { other.restore(9); }));
            auto invalidSlot = other.resumeLatest();
            expect(invalidSlot.skipped && !invalidSlot.slot);
            saveFile(path, Bytes(200, 0));
            expect(rejected([&] { Machine invalid(path, dir, {}, &m); }));
        }
        {
            using namespace otp;
            auto rejected = [](auto fn) {
                try {
                    fn();
                    return false;
                } catch (...) {
                    return true;
                }
            };
            Account a;
            a.secret = L"GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ";
            a.type = L"HOTP";
            a.validate();
            expect(code(a, 0) == L"755224" && code(a, 0, true) == L"287082");
            a.type = L"TOTP";
            a.digits = 8;
            expect(code(a, 59) == L"94287082");
            a.algorithm = L"SHA256";
            a.secret += L"GEZDGNBVGY3TQOJQGEZA";
            expect(code(a, 59) == L"46119246");
            a.algorithm = L"SHA512";
            a.secret = L"GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGE"
                       L"ZDGNBVGY3TQOJQGEZDGNA";
            expect(code(a, 59) == L"90693936");
            a.type = L"STEAM";
            a.secret = L"jbsw-y3dp ehpk3pxp";
            a.validate();
            expect(code(a, 59).size() == 5);
            a.issuer = L"令盾";
            a.name = L"a+b@x";
            a.note = L"中文,\n\"123\"";
            a.group = L"甲";
            a.tags = L"a|b";
            a.star = true;
            for (auto fmt : {Json, Csv, Links, Encrypted}) {
                auto encoded = encode({a}, fmt, L"test1234");
                auto restored = unpack(encoded, L"test1234");
                expect(restored.size() == 1 && restored[0].duplicate(a) && restored[0].type == a.type);
                if (fmt != Links)
                    expect(restored[0].note == a.note && restored[0].tags == a.tags && restored[0].star);
                if (fmt == Encrypted) {
                    expect(rejected([&] { unpack(encoded, L"wrong"); }));
                    encoded.back() ^= 1;
                    expect(rejected([&] { unpack(encoded, L"test1234"); }));
                }
            }
            // Independently generated with Node crypto, PBKDF2-SHA256 + AES-256-GCM.
            Bytes fixtureBytes = {84,  83,  66,  75,  1,   0,   9,   39,  192, 42,  42,  42,  42,  42,  42,
                                  42,  42,  42,  42,  42,  42,  42,  42,  42,  42,  22,  22,  22,  22,  22,
                                  22,  22,  22,  22,  22,  22,  22,  247, 145, 155, 27,  201, 12,  238, 154,
                                  221, 158, 124, 215, 244, 252, 196, 128, 38,  222, 136, 8,   168, 84,  186,
                                  224, 122, 176, 82,  73,  142, 18,  83,  227, 119, 217, 114, 57,  234, 208,
                                  53,  223, 212, 90,  102, 64,  181, 17,  209, 83,  247, 109, 113, 23,  155,
                                  83,  108, 180, 193, 237, 170, 38,  154, 90,  99,  255, 41,  239, 55,  65,
                                  79,  7,   18,  87,  206, 4,   212, 16,  10,  241, 227, 204, 140, 74,  195,
                                  176, 228, 95,  28,  17,  66,  87,  203, 14,  69,  214, 4,   194, 85,  81,
                                  248, 171, 128, 50,  177, 40,  174, 133, 204, 104, 76};
            expect(unpack(fixtureBytes, L"测试1234").at(0).secret == a.secret);
            auto list = parse(L"otpauth-migration://offline?data=CgkKA0FCQxICWFkKCQoDQUJDEgJYWg==");
            expect(list.size() == 2 && list[1].name == L"XZ");
            auto aegis = parse(
                LR"({"db":{"entries":[{"type":"totp","name":"abc","info":{"secret":"JBSWY3DPEHPK3PXP","algo":"SHA256"}}]}})");
            expect(aegis.at(0).algorithm == L"SHA256");
            auto legacy = parse(L"\ufeff \n"
                                LR"([
                {"accountName":"示例","algorithm":"SHA-1","digits":6,"id":8,"issuer":"演示","period":30,"secret":"JBSWY3DPEHPK3PXP"},
                {"accountName":"second","algorithm":"SHA256","issuer":"B","digits":8,"period":60,"secret":"MFRGGZDF"}
            ])");
            expect(legacy.size() == 2 && legacy[0].name == L"示例" && legacy[0].issuer == L"演示" &&
                   legacy[0].type == L"TOTP" && legacy[0].algorithm == L"SHA1" &&
                   legacy[0].secret == a.secret);
            expect(legacy[1].digits == 8 && legacy[1].period == 60 && legacy[1].algorithm == L"SHA256");
            expect(rejected([] { parse(L"[]"); }));
            expect(rejected(
                [] { parse(LR"([{"issuer":"A","secret":"MFRGGZDF"},{"issuer":"B","secret":"!"}])"); }));
            expect(rejected([] { parse(LR"([{"accountName":"A","secret":234567}])"); }));
            expect(rejected([&] { parse(link(a) + L"\notpauth://totp/a?secret=01!"); }));
            expect(rejected([&] { parse(L"otpauth-migration://offline?data=Cv8="); }));
            List local;
            expect(merge(local, {a, a}, 1) == 1 && local.size() == 1);
            a.note = L"replacement";
            expect(merge(local, {a}, 2) == 1 && local[0].note == a.note);
            expect(merge(local, {a}, 3) == 1 && local.size() == 2);
            local[1].deleted = 123;
            auto db = dir / L"otp.dat";
            save(db, local);
            expect(load(db).at(1).deleted == 123 && load(db)[0].duplicate(a));
            saveFile(db, Bytes{1, 2, 3});
            expect(rejected([&] { load(db); }));
            auto uri = link(a);
            std::string narrow;
            for (auto ch : uri)
                narrow += char(ch);
            auto matrix = qrcodegen::QrCode::encodeText(narrow.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
            int side = (matrix.getSize() + 8) * 5;
            Pixels px(side, side);
            for (int y = 0; y < side; y++)
                for (int x = 0; x < side; x++) {
                    auto p = px.data.data() + 4 * (y * side + x);
                    p[0] = p[1] = p[2] = matrix.getModule(x / 5 - 4, y / 5 - 4) ? 0 : 255;
                    p[3] = 255;
                }
            expect(scan(px).at(0).duplicate(a));
            auto frame = cameraFrame(side, side, px.data.data(), px.data.size(), 0, 4 * side);
            expect(scan(*frame).at(0).duplicate(a));
            auto mirrored = cameraFrame(side, side, px.data.data(), px.data.size(),
                                        size_t(side - 1) * side * 4, -4 * side);
            expect(scan(*mirrored).at(0).duplicate(a));
            expect(rejected(
                [&] { cameraFrame(side, side, px.data.data(), px.data.size() - 1, 0, 4 * side); }));
            expect(
                rejected([&] { cameraFrame(side, side, px.data.data(), px.data.size(), 0, -4 * side); }));
            expect(cameraScan(std::atomic_bool(true), [](Pic) {}).empty());
            auto image = dir / L"qr.png";
            saveFile(image, png(px));
            expect(readBackup(image, L"").at(0).duplicate(a));
        }
        using namespace bili;
        auto config = dir / L"settings";
        expect(readDirectory(config).empty());
        storeDirectory(config, dir / L"中文目录");
        expect(readDirectory(config) == dir / L"中文目录");
        storeDirectory(config, dir);
        expect(readDirectory(config) == dir);
        expect(outputName(L"bad:/name.", false) == L"bad__name.mp4");
        expect(outputName(L"CON", true) == L"_CON.mp3");
        auto dest = dir / L"video.mp4", tmp = dir / L"incoming.mp4";
        saveFile(dest, {1, 2});
        saveFile(tmp, {3});
        auto placed = placeDownload(tmp, dest, false);
        expect(placed.filename() == L"video (2).mp4" && fs::file_size(dest) == 2 &&
               fs::file_size(placed) == 1);
        vector<Stream> options = {{{}, L"1080P", 0, 0, 80}, {{}, L"480P", 0, 0, 32}};
        expect(chooseTrack(options, 64).quality == 32 && chooseTrack(options, 80).quality == 80);
        Listing list;
        list.items = {{L"一", L"av1"}, {L"二", L"av2"}};
        Selection selection;
        selection.mark(list, 1, true);
        selection.mark(list, 0, true);
        list.page = 2;
        list.items[0] = {L"三", L"av3"};
        selection.mark(list, 0, true);
        Batch batch;
        batch.items = selection.ordered();
        expect(batch.items.size() == 3 && batch.items[0].number == 1 && batch.items[2].number == 31);
        vector<Stage> states(3);
        auto record = [&](size_t i, Update state) { states[i] = state.stage; };
        auto token = std::make_shared<std::atomic_bool>();
        runBatch(batch, token, record, [](auto&, const Episode& item, auto&, auto report) -> uint64_t {
            if (item.number == 2)
                throw L"失败";
            report({Stage::Receiving, L"", .5f, 128});
            return 256;
        });
        expect(states[0] == Stage::Complete && states[1] == Stage::Failed && states[2] == Stage::Complete);
        int calls = 0;
        runBatch(batch, token, record, [&](auto&, auto&, auto&, auto) -> uint64_t {
            ++calls;
            *token = true;
            throw L"取消";
        });
        expect(calls == 1);
    }
    auto accountResult = [](std::string s) { return bili::accountResponse(Bytes(s.begin(), s.end())); };
    expect(accountResult(R"({"code":0,"data":{"isLogin":true,"uname":"test"}})") == L"test");
    expect(accountResult(R"({"code":-101})").empty());
    expect(accountResult(R"({"code":0,"data":{"isLogin":false}})").empty());
    bool unavailable = false;
    try {
        accountResult(R"({"code":-412})");
    } catch (...) {
        unavailable = true;
    }
    expect(unavailable);
    expect(bili::parse(L"https://www.bilibili.com/bangumi/play/ss33343?theme=movie&spm_id_from=333.337.0.0")
               .query == L"season_id=33343");
    expect(bili::parse(L"https://www.bilibili.com/bangumi/play/ep332658").query == L"ep_id=332658");
    expect(bili::parse(L"https://space.bilibili.com/505831454/upload/video").query == L"mid=505831454");
    expect(bili::parse(
               L"https://www.bilibili.com/video/BV1ca4y167CW/?spm_id_from=333.337.search-card.all.click")
               .query == L"bvid=BV1ca4y167CW");
    expect(bili::parse(L"https://www.bilibili.com/video/BV12kyAzjET9/"
                       L"?spm_id_from=333.337.search-card.all.click&vd_source=example")
               .query == L"bvid=BV12kyAzjET9");
    auto link = bili::parse(L"https://www.bilibili.com/video/BV1xx411c7mD/?foo=2&p=3#demo");
    expect(link.query == L"bvid=BV1xx411c7mD" && link.page == 3);
    expect(bili::parse(L"av12345").query == L"aid=12345");
    constexpr auto share =
        L"【光明之魂 2 HD2D （原版增强）技术性演示-哔哩哔哩】 https\\://bili2233.cn/FohwajL";
    expect(bili::shareTarget(share) == L"https://bili2233.cn/FohwajL");
    expect(bili::shareTarget(L"【分享】\nb23.tv/AbC123。") == L"https://b23.tv/AbC123");
    expect(bili::parse(bili::shareTarget(L"【标题】https://www.bilibili.com/video/av42?p=2 复制")).page ==
           2);
    rejects([] { bili::parse(bili::shareTarget(L"【分享】 https://bili2233.cn.invalid/abc")); });
    if (GetEnvironmentVariable(L"LITEBOX_TEST_BILI_SHARE", nullptr, 0)) {
        try {
            auto cancel = std::make_shared<std::atomic_bool>(false);
            auto video = bili::resolve(share, cancel);
            expect(video.title.starts_with(L"光明之魂 2 HD2D") && !video.video.empty());
            expect(video.list.items.size() == 3 && video.list.items.front().url == L"BV1anCiz2EMW?p=1");
            auto file = bili::download(
                video.video.back(), video.audio.empty() ? bili::Stream{} : video.audio.front(),
                dir / L"share.mp4", cancel, [](uint64_t, double, bool) {}, false);
            expect(fs::file_size(file) > 1024);
        } catch (const wchar_t* reason) {
            std::cerr << winrt::to_string(reason) << std::endl;
            expect(false);
        } catch (const winrt::hresult_error& error) {
            std::cerr << "Bilibili HRESULT " << std::hex << error.code().value << std::dec << std::endl;
            expect(false);
        }
    }
    expect(bili::parse(L"http://m.bilibili.com/video/av45?p=2").page == 2);
    for (auto bad : {L"https://www.bilibili.com.invalid/video/av1", L"BV0123", L"av1?p=0", L"av2?p=9999999",
                     L"https://evil@www.bilibili.com/video/av1", L"av1?p=x",
                     L"https://space.bilibili.com/12/upload/video/eth",
                     L"https://www.bilibili.com/bangumi/play/ssabc"}) {
        bool rejected = false;
        try {
            bili::parse(bad);
        } catch (...) {
            rejected = true;
        }
        expect(rejected);
    }
    auto src = dir / L"source", dst = dir / L"destination";
    fs::create_directories(src / L"nested");
    fs::create_directories(dst / L"nested");
    auto file = fs::path(L"nested") / L"测试.bin";
    saveFile(src / file, Bytes(128, 7));
    saveFile(src / L"zero", {});
    saveFile(dst / file, Bytes(128, 4));
    saveFile(dst / L"extra", {1, 2});
    auto cancel = std::make_shared<std::atomic_bool>();
    auto plan = usb::scan(src, cancel);
    expect(plan.total == 128 && plan.files.size() == 2);
    auto ignore = [](usb::State) {};
    auto state = usb::copy(plan, dst, true, cancel, ignore);
    expect(state.bytes == 128 && state.skipped == 1 && fs::exists(dst / L"zero"));
    expect(std::ifstream(dst / file, std::ios::binary).get() == 4);
    saveFile(dst / file, {3});
    state = usb::copy(plan, dst, true, cancel, ignore);
    expect(state.skipped == 1 && fs::file_size(dst / file) == 128 && fs::file_size(dst / L"extra") == 2);
    expect(std::ifstream(dst / file, std::ios::binary).get() == 7);
    *cancel = true;
    bool stopped = false;
    try {
        usb::copy(plan, dst, false, cancel, ignore);
    } catch (...) {
        stopped = true;
    }
    expect(stopped);
    auto db = dir / L"测试.db";
    auto path = dir / L"图.png";
    expect(hit(bounds({5, 9}, {-7, -4}), {0, 0}));
    expect(!hit(box(0, 0, 5, 9), {5, 9}));
    // The title buttons of a 568 DIP history panel can sit next to the
    // monitor edge. Test both placement directions and negative screen origins.
    for (float dpi : {1.f, 1.25f, 1.5f, 1.75f, 2.f}) {
        auto px = [&](float dip) { return lround(dpi * dip); };
        RECT work{-px(1280), -px(800), 0, 0};
        float label = textWidth(L"管理与清理", 12, false);
        RECT anchor{work.left + px(393), work.top + px(16), work.left + px(429), work.top + px(48)};
        auto below = tooltipBounds(anchor, work, dpi, label);
        expect(below.top >= anchor.bottom && below.bottom <= work.bottom);
        expect(below.right - below.left >= px(label + 24) && below.bottom - below.top == px(32));
        OffsetRect(&anchor, 0, px(100));
        auto above = tooltipBounds(anchor, work, dpi, label);
        expect(above.bottom < anchor.top && above.top >= work.top);
        auto corner = tooltipBounds({-px(36), -px(32), 0, 0}, work, dpi, 240);
        expect(corner.right <= work.right && corner.left >= work.left && corner.bottom <= -px(32));
    }
    puts("tooltip placement at 100/125/150/175/200 percent OK");
    rejects([] { Pixels p(UINT_MAX, UINT_MAX); });
    rejects([] { Pixels p(0, 4); });
    auto image = std::make_shared<Pixels>(320, 200);
    for (UINT j = 0; j < image->h; j++)
        for (UINT i = 0; i < image->w; i++) {
            auto p = image->data.data() + (j * image->w + i) * 4;
            p[0] = BYTE(i);
            p[1] = BYTE(j);
            p[2] = 100;
            p[3] = 255;
        }
    auto data = dib(*image);
    expect(fromDib(data.data(), data.size())->data == image->data);
    rejects([&] { fromDib(data.data(), 12); });
    rejects([&] { fromDib(data.data(), data.size() - 1); });
    auto bi = (BITMAPINFOHEADER*)data.data();
    bi->biHeight = LONG_MIN;
    rejects([&] { fromDib(data.data(), data.size()); });
    bi->biHeight = -2;
    bi->biWidth = 1;
    bi->biBitCount = 24;
    auto tiny = fromDib(data.data(), 48);
    expect(tiny->data[1] == 199 && tiny->data[7] == 255);
    for (int format = 0; format < 3; format++) {
        auto output = converted(*image, 80, 128, 1, format);
        auto checkImage = decode({}, &output);
        expect(checkImage->w == 80 && checkImage->h == 128);
        expect(checkImage->data[1] > 180);
        expect(format == 0 ? output[0] == 137 : format == 1 ? output[0] == 255 : output[0] == 'B');
    }
    rejects([&] { converted(*image, 0, 128, 1, 0); });
    Pixels blocks(500, 300);
    for (int y = 40; y < 200; y++)
        for (int x = 55; x < 310; x++)
            blocks.data[(y * 500 + x) * 4 + 2] = 255;
    auto found = detectEdges(blocks, {120, 150}, {0, 0, 500, 300});
    expect(found.left == 55 && found.right == 310 && found.top == 40 && found.bottom == 200);
    expect(colorLabel(sample(blocks, 100, 100), false) == L"#FF0000");
    expect(colorLabel(0x1fAB07, true) == L"rgb(31, 171, 7)");
    std::cout << "resize, rotate, PNG/JPEG/BMP, edge detection and colors OK" << std::endl;
    auto encoded = png(*image);
    expect(decode({}, &encoded)->data == image->data);
    expect(decode({}, &encoded, 96)->w == 96);
    saveFile(path, encoded);
    saveFile(path, encoded);
    expect(decode(path)->data == image->data);
    rejects([&] { decode({}, &data); });
    fixture(dir / L"test.jpg", GUID_ContainerFormatJpeg);
    fixture(dir / L"test.bmp", GUID_ContainerFormatBmp);
    expect(decode(dir / L"test.jpg")->w == 20);
    expect(decode(dir / L"test.bmp")->h == 10);
    std::cout << "WIC PNG + JPEG + BMP + DIB OK" << std::endl;
    vector<Mark> marks{{1, {20, 20}, {120, 80}, 0xff0000},
                       {2, {25, 35}, {60, 60}, 0x00ff00},
                       {3, {63, 32}, {}, 0xffffff, L"汽水盒子"}};
    RECT area{15, 15, 215, 155};
    auto plain = crop(*image, area, {}, 1.5f);
    expect(plain->data[0] == 15 && plain->data[1] == 15 && plain->w == 200 && plain->h == 140);
    auto result = crop(*image, area, marks, 1.5f);
    for (auto display : {box(-1300, -50, 1300, 780), box(0, 0, 465, 680), box(0, 0, 1600, 900)}) {
        auto bar = selection::toolbarRect(display, display);
        expect(bar.left >= display.left && bar.top >= display.top && bar.right <= display.right &&
               bar.bottom <= display.bottom);
    }
    auto fitted = selection::resize(box(30, 50, 100, 200), selection::Move, {10000, -300}, 1024, 768, 4);
    expect(fitted.top == 0 && fitted.right == 1024 && height(fitted) == 200);
    auto square = selection::constrained({0, 0}, {-21, 45}, 1);
    expect(square.x == -45 && square.y == 45);
    auto horizontal = selection::constrained({0, 0}, {100, 10}, 2);
    expect(fabsf(horizontal.y) < .001f);
    auto arrow = crop(*image, area, {{2, {24, 70}, {185, 70}, 0xff0000, L"", 10}}, 1);
    expect(sample(*arrow, 150, 55) == 0xff0000 && sample(*arrow, 142, 45) == 0xff0000);
    expect(sample(*arrow, 115, 45) == sample(*plain, 115, 45));
    std::cout << "toolbar layout, filled arrow, constrained marks and drag bounds OK" << std::endl;
    expect(result->data != plain->data);
    expect(result->data[(15 * 200 + 20) * 4 + 2] == 255);
    for (auto mark : marks)
        expect(crop(*image, area, {mark}, 1.5f)->data != plain->data);
    expect(decode({}, &encoded)->data == image->data);
    rejects([&] { crop(*image, {-1, 0, 3, 8}, {}, 1); });
    std::cout << "Direct2D/WIC marks OK" << std::endl;
    {
        Store s;
        s.open(db);
        s.put(L"测试 LiteBox %_");
        s.put(L"Second");
        s.put(L"测试 LiteBox %_");
        auto list = s.find(L"");
        expect(list.size() == 2);
        expect(list.front().title == L"测试 LiteBox %_");
        expect(s.find(L"测试 lite").size() == 1);
        expect(s.find(L"%_").size() == 1);
        s.put({}, image);
        s.put({}, image);
        list = s.find(L"");
        expect(list.size() == 3 && list.front().thumb->w == 96);
        expect(s.read(list.front().id).second->data == image->data);
    }
    {
        Store s;
        s.open(db);
        auto list = s.find(L"");
        expect(list.size() == 3);
        s.remove(list[0].id);
        expect(s.find(L"").size() == 2);
        rejects([&] { s.read(list[0].id); });
    }
    {
        Store s;
        s.open(L":memory:");
        for (int i = 0; i < 205; i++)
            s.put(to_wstring(i));
        expect(s.find(L"").size() == 200);
        expect(s.find(L"").back().title == L"5");
    }
    std::cout << "SQLite persistence OK" << std::endl;
    {
        Store st;
        st.open(L":memory:");
        st.put(L"保留");
        auto id = st.find(L"")[0].id;
        st.star(id, true);
        st.rename(id, L"名字");
        st.capacity(1);
        st.put(L"新内容");
        expect(st.find(L"").size() == 1);
        expect(st.find(L"名字", 1, true).size() == 1);
        st.clear(false);
        expect(st.find(L"").empty() && st.read(id).first == L"保留");
        st.put(L"保留");
        expect(st.find(L"")[0].star);
        st.clear(true);
        expect(st.find(L"", 0, true).empty() && !st.find(L"")[0].star);
    }
    auto legacy = dir / L"legacy.db";
    sqlite3* old{};
    expect(sqlite3_open16(legacy.c_str(), &old) == SQLITE_OK);
    expect(sqlite3_exec(old,
                        "CREATE TABLE history(id INTEGER PRIMARY KEY AUTOINCREMENT,title TEXT NOT "
                        "NULL,image BLOB,preview BLOB,stamp TEXT DEFAULT "
                        "(datetime('now','localtime')));INSERT INTO history(title) VALUES('old');",
                        nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(old);
    {
        Store st;
        st.open(legacy);
        expect(st.find(L"old", 1).size() == 1);
        st.star(1, true);
        st.bind(1, 4);
        st.clear(false);
    }
    {
        Store st;
        st.open(legacy);
        expect(st.bindings().size() == 1 && st.bindings()[0].first == 4 && st.read(1).first == L"old");
        st.put(L"new", {}, 1, {}, true);
        st.bind(2, 4);
        expect(st.bindings().size() == 1 && st.bindings()[0].second == 2);
        st.star(2, false);
        expect(st.bindings().empty());
    }
    std::cout << "legacy migration, favorite retention and key reassignment OK" << std::endl;
    Worker worker;
    int value = 0;
    for (int i = 0; i < 100; i++)
        worker.run([&, i] {
            post([&, i] {
                if (i == value)
                    value++;
            });
        });
    worker.finish();
    deliver();
    expect(value == 100);
    auto handles = []() {
        DWORD n = 0;
        GetProcessHandleCount(GetCurrentProcess(), &n);
        return n;
    };
    auto gdi = []() { return GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS); };
    auto before = gdi(), n = handles();
    auto start = steady_clock::now();
    for (int i = 0; i < 40; i++) {
        auto rendered = crop(*image, area, marks, 1.5f);
        auto bytes = png(*rendered);
        expect(decode({}, &bytes)->data == rendered->data);
    }
    std::cout << "40x crop+draw+encode+decode ms="
              << duration<double, std::milli>(steady_clock::now() - start).count() << " GDI=" << before
              << "->" << gdi() << " handles=" << n << "->" << handles() << std::endl;
    expect(gdi() <= before + 2);
    expect(handles() <= n + 4);
    try {
        bool enabled = startup();
        std::cout << "Scheduler read OK enabled=" << enabled << std::endl;
    } catch (...) {
        std::cout << "Scheduler read unavailable" << std::endl;
    }
}
static int panelStep;
static bool panelPassed;
static void CALLBACK testGamePanel(HWND, UINT, UINT_PTR id, DWORD) {
    if (!activePanel)
        return;
    auto win = reinterpret_cast<Window*>(GetWindowLongPtr(activePanel, GWLP_USERDATA));
    try {
        need(win && win->pal.bg == (theme == 2 ? night : ::day).bg);
        auto visible = [&](int key) {
            for (auto [n, r] : win->buttons)
                if (n == key)
                    return r.left >= 0 && r.top >= 0 && r.right <= win->w && r.bottom <= win->v;
            return false;
        };
        need(visible(901) && visible(904));
        if (panelStep == 0) {
            need(visible(111) && visible(102) && win->input() == L"样例");
            need(IsWindowVisible(FindWindowEx(win->h, nullptr, L"EDIT", nullptr)));
            win->action(11);
        } else if (panelStep == 1) {
            need(visible(114) && visible(124) && !IsWindowVisible(win->edit));
            win->action(115);
        } else if (panelStep == 2) {
            need(visible(1000) && visible(903));
            win->action(1000);
            win->action(10);
        } else if (panelStep == 3) {
            need(IsWindowVisible(win->edit) && win->input() == L"样例");
            panelPassed = true;
        } else {
            need(visible(208) && visible(210) && visible(211) && win->input() == L"组合键");
            win->action(211);
            panelPassed = true;
        }
        ++panelStep;
        if (!panelPassed)
            return;
    } catch (...) {
        panelPassed = false;
    }
    KillTimer(nullptr, id);
    PostMessage(activePanel, WM_CLOSE, 0, 0);
}
static void checkGamePanels() {
    Apartment com;
    registerUI();
    cheats::Channel channel;
    cheats::Engine engine;
    Bytes memory(0x400000);
    engine.file = L"示例游戏.cheats.txt";
    engine.ram = memory;
    engine.groups = {{L"样例", L"02000000:FF", false}};
    engine.macros.slots = {{L"组合键", {1, 2, 3}, false}};
    std::jthread worker([&](std::stop_token stop) {
        while (!stop.stop_requested()) {
            channel.service(engine);
            Sleep(1);
        }
    });
    for (int style : {2, 1}) {
        theme = style;
        for (bool macros : {false, true}) {
            panelStep = macros ? 4 : 0;
            panelPassed = false;
            auto timer = SetTimer(nullptr, 0, 160, testGamePanel);
            need(timer != 0);
            channel.show(nullptr, nullptr, macros);
            KillTimer(nullptr, timer);
            expect(panelPassed);
        }
    }
}
int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--game-panels")
            checkGamePanels();
        else
            run();
        std::cout << tests << " checks passed" << std::endl;
        return 0;
    } catch (std::exception& e) {
        std::cerr << e.what() << " after " << tests << " checks" << std::endl;
        return 1;
    }
}
