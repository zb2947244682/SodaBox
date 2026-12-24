#include "gba_replay.hpp"
#include "gba_fixture.h"
#include "qrcodegen.hpp"
#include <future>
#include <cstdio>
static void network(const fs::path& file, const fs::path& dir, int argc, wchar_t** argv) {
    WSADATA wsa{};
    need(!WSAStartup(MAKEWORD(2, 2), &wsa));
    Finally cleanup{[] { WSACleanup(); }};
    std::promise<wstring> room;
    auto address = room.get_future();
    auto play = [&](bool host) {
        gba::link::Wire wire(host, {});
        wire.wireless = host && !argc;
        wire.open(host ? L"127.0.0.1" : address.get(), [&](wstring code) { room.set_value(code); });
        need(wire.wireless == !argc);
        gba::Machine machine(file, dir, {}, nullptr, !host);
        int64_t epoch = host ? 1700000000000LL : 0;
        auto data = wire.exchange(machine, epoch);
        need(epoch == 1700000000000LL);
        gba::Machine replica(file, dir, {}, nullptr, false, &data);
        need(replica.savePath.empty());
        if (!argc && host) {
            machine.snapshot(3);
            saveFile(machine.statePath(4), Bytes{0});
            fs::last_write_time(machine.statePath(4),
                                fs::last_write_time(machine.statePath(3)) + std::chrono::seconds(1));
        }
        Bytes state;
        auto loaded = machine.resumeLatest(&state);
        if (!argc && host)
            need(loaded.skipped && loaded.slot == 3 && !state.empty());
        auto remote = wire.exchangeState(state, machine.portableState().size());
        if (!argc)
            need(remote.empty() == host);
        replica.restoreLink(remote);
        if (argc == 0) {
            need(!data.empty() && data != machine.initialSave());
            need(data[0] == (host ? 0xfd : 0xfe));
        }
        auto& a = host ? machine : replica;
        auto& b = host ? replica : machine;
        gba::Cable c(a, b, epoch, wire.wireless);
        unsigned digest = 0;
        int n = 0;
        for (int i = 2; i < argc || i == 2; i++) {
            int frames = 90;
            unsigned k = 1, j = 2;
            if (argc > 2) {
                k = j = 0;
                swscanf_s(argv[i], L"%d:%x:%x", &frames, &k, &j);
            }
            for (int f = 0; f < frames; f++) {
                need(wire.step(host ? k : j, digest) == (host ? j : k));
                c.run(k, j);
                digest = n++ % 30 == 0 ? gba::link::fingerprint(a.picture(), b.picture(), c.transfers())
                                       : c.transfers();
            }
            if (host && argc > 2 && frames > 12) {
                saveFile(L"lanA" + to_wstring(n) + L".png", png(*a.picture()));
                saveFile(L"lanB" + to_wstring(n) + L".png", png(*b.picture()));
            }
        }
        machine.flush();
        need(wire.step(0, gba::link::fingerprint(a.picture(), b.picture(), c.transfers())) == 0);
        if (host)
            printf("TCP loopback %d frames %u transfers OK\n", n, c.transfers());
    };
    auto server = std::async(std::launch::async, [&] {
        try {
            play(true);
        } catch (...) {
            try {
                room.set_exception(std::current_exception());
            } catch (...) {
            }
            throw;
        }
    });
    play(false);
    server.get();
}
int wmain(int argc, wchar_t** argv) {
    Apartment com(COINIT_MULTITHREADED);
    auto dir = fs::temp_directory_path() / (L"LiteBox-Link-" + to_wstring(GetCurrentProcessId()));
    need(fs::create_directory(dir));
    Finally cleanup{[&] {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }};
    auto file = dir / L"game.gba";
    saveFile(file, testCartridge());
    if (argc == 3 && wstring(argv[1]) == L"--watch-android") {
        WSADATA sockets{};
        need(!WSAStartup(MAKEWORD(2, 2), &sockets));
        Finally release{[] { WSACleanup(); }};
        try {
            gba::link::Wire wire(false, {});
            auto info =
                gba::link::Browser(wire.lobby, {}).enter("LBI1", gba::link::encode(argv[2]), "0421");
            std::stop_source stop;
            int seen = 0;
            gba::link::watchReplay(wire.lobby, info, "0421", 0, file, stop.get_token(), [&](Pic) {
                if (++seen == 60)
                    stop.request_stop();
            });
            need(seen == 60);
            puts("Android to Windows ROM replay: 60 verified frames");
            return 0;
        } catch (...) {
            return 1;
        }
    }
    if (argc == 2 && (wstring(argv[1]) == L"--online" || wstring(argv[1]) == L"--online-android")) {
        WSADATA wsa{};
        need(!WSAStartup(MAKEWORD(2, 2), &wsa));
        Finally cleanupNetwork{[] { WSACleanup(); }};
        try {
            std::promise<wstring> invitation;
            auto code = invitation.get_future();
            auto play = [&](bool host) {
                gba::Machine local(file, dir, {}, nullptr, !host);
                for (int n = 0; n < 10; n++)
                    local.run(3);
                local.flush();
                gba::link::Wire wire(host, {});
                wire.wireless = host;
                wire.password = "0281";
                wire.activity = host ? 32 : 0;
                wstring number;
                if (host) {
                    local.snapshot(2);
                    gba::link::offer(wire, file, local.romHash(), L"联机验证", true);
                } else {
                    number = code.get();
                    auto id = gba::link::encode(number);
                    auto listing = gba::link::Browser(wire.lobby, {}).list();
                    auto found =
                        std::find_if(listing.begin(), listing.end(), [&](auto& r) { return r.id == id; });
                    need(found != listing.end() && found->locked() && found->available());
                    auto info = gba::link::Browser(wire.lobby, {}).enter("LBI1", id, wire.password);
                    need(info == *found);
                    auto downloaded = gba::link::Browser(wire.lobby, {})
                                          .download(info, wire.password, true, dir / L"ROM");
                    need(gba::link::readGame(downloaded) == testCartridge());
                    need(fs::exists(dir / L"ROM/game/game.slot-2.state"));
                }
                wire.gameHash = local.romHash();
                wire.update = [host](const gba::link::Roster& people) -> unsigned {
                    if (!host)
                        return 1;
                    for (auto& p : people.people)
                        if (p.ticket)
                            return p.ticket;
                    return 0;
                };
                wire.openOnline(number, [&](wstring id) {
                    if (!host)
                        return;
                    if (wstring(argv[1]) == L"--online") {
                        gba::link::LiveFrames live;
                        live.start(wire);
                        for (int i = 0; i < 100 && !live.connected; i++)
                            Sleep(30);
                        need(live.connected);
                        gba::link::ReplaySource source;
                        source.start(wire);
                        Sleep(500);
                        gba::link::Room info{};
                        info.id = wire.streamId;
                        info.digest = local.romHash();
                        std::atomic_int shown{};
                        std::jthread viewer([&](std::stop_token stop) {
                            try {
                                gba::link::watchReplay(wire.lobby, info, wire.password, 0, file, stop,
                                                       [&](Pic) { ++shown; });
                            } catch (...) {
                            }
                        });
                        for (unsigned i = 0; shown < 60 && i < 420; i++) {
                            unsigned mask = (i * 7) & 1023;
                            local.run(mask);
                            auto pic = local.picture();
                            live.image = pic;
                            source.frame(local, mask, pic);
                            Sleep(17);
                        }
                        viewer.request_stop();
                        viewer.join();
                        printf("ROM replay: %d verified frames\n", shown.load());
                        fflush(stdout);
                        need(shown >= 60);
                    }
                    invitation.set_value(id);
                    if (wstring(argv[1]) == L"--online-android") {
                        auto text = std::to_string(std::stoul(id));
                        saveFile(dir / L"room.txt", Bytes(text.begin(), text.end()));
                    }
                });
                need(wire.wireless);
                int64_t epoch = 1700000000000LL;
                auto data = wire.exchange(local, epoch);
                gba::Machine peer(file, dir, {}, nullptr, false, &data);
                auto state = local.portableState();
                peer.restoreLink(wire.exchangeState(state, state.size()));
                wire.calibrate();
                gba::link::LiveFrames preview;
                if (host)
                    preview.start(wire);
                std::atomic_int frames{};
                std::jthread viewer;
                if (host)
                    viewer = std::jthread([&](std::stop_token stop) {
                        try {
                            Apartment com(COINIT_MULTITHREADED);
                            std::this_thread::sleep_for(std::chrono::milliseconds(700));
                            auto rooms = gba::link::Browser(wire.lobby, stop).list();
                            need(std::any_of(rooms.begin(), rooms.end(), [&](auto& r) {
                                return r.id == wire.streamId && (r.flags & 8);
                            }));
                            gba::link::watch(wire.lobby, wire.streamId, wire.password, stop,
                                             [&](Pic) { ++frames; });
                        } catch (...) {
                        }
                    });
                auto& a = host ? local : peer;
                auto& b = host ? peer : local;
                gba::Cable cable(a, b, epoch, true);
                unsigned digest = 0, waits = 0;
                auto started = std::chrono::steady_clock::now();
                for (unsigned i = 0; i < 300; i++) {
                    auto before = std::chrono::steady_clock::now();
                    unsigned mine = host ? 1 : 2;
                    auto other = wire.step(mine, digest, &mine);
                    if (std::chrono::steady_clock::now() - before > std::chrono::milliseconds(16))
                        waits++;
                    need(other == (i < wire.delay ? 0u : host ? 2u : 1u));
                    cable.run(host ? mine : other, host ? other : mine);
                    if (host)
                        preview.image.store(a.picture());
                    digest = i % 30 == 0
                                 ? gba::link::fingerprint(a.picture(), b.picture(), cable.transfers())
                                 : cable.transfers();
                    std::this_thread::sleep_until(started + std::chrono::microseconds(16743 * (i + 1)));
                }
                if (host) {
                    printf("mid-game spectator frames %d\n", frames.load());
                    need(frames >= 2);
                }
                printf("online %d: 300 frames %lld ms, delay %u, waits %u\n", host,
                       (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - started)
                           .count(),
                       wire.delay, waits);
            };
            if (wstring(argv[1]) == L"--online-android")
                play(true);
            else {
                auto server = std::async(std::launch::async, [&] {
                    try {
                        play(true);
                    } catch (...) {
                        try {
                            invitation.set_exception(std::current_exception());
                        } catch (...) {
                        }
                        throw;
                    }
                });
                play(false);
                server.get();
            }
            return 0;
        } catch (const wchar_t* reason) {
            char buf[1024]{};
            WideCharToMultiByte(CP_UTF8, 0, reason, -1, buf, sizeof buf, nullptr, nullptr);
            printf("relay failure: %s\n", buf);
            return 1;
        } catch (...) {
            puts("online check failed");
            return 2;
        }
    }
    if (argc == 2 && wstring(argv[1]) == L"--android-room") {
        WSADATA wsa{};
        need(!WSAStartup(MAKEWORD(2, 2), &wsa));
        Finally sockets{[] { WSACleanup(); }};
        gba::Machine host(file, dir);
        for (int i = 0; i < 10; i++)
            host.run(3);
        host.snapshot(7);
        host.flush();
        gba::link::Wire wire(true, {});
        std::jthread files;
        auto path = dir / L"invite.png";
        wire.open(L"127.0.0.1", [&](wstring room) {
            std::string suffix;
            files = gba::serveRoomFiles(file, host.romHash(), L"127.0.0.1", suffix);
            need(suffix.find("/both/") != std::string::npos);
            auto code = "litegba-link://10.0.2.2" + std::string(room.begin() + 9, room.end()) + suffix;
            code.replace(code.find("127.0.0.1"), 9, "10.0.2.2");
            auto qr = qrcodegen::QrCode::encodeText(code.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
            int width = (qr.getSize() + 8) * 4;
            Pixels image(width, width);
            for (int y = 0; y < width; ++y)
                for (int x = 0; x < width; ++x) {
                    auto pixel = image.data.data() + 4 * (y * width + x);
                    pixel[0] = pixel[1] = pixel[2] = qr.getModule(x / 4 - 4, y / 4 - 4) ? 0 : 255;
                    pixel[3] = 255;
                }
            saveFile(path, png(image));
        });
        files = {};
        int64_t epoch = 1700000000000LL;
        auto save = wire.exchange(host, epoch);
        gba::Machine guest(file, dir, {}, nullptr, false, &save);
        auto state = host.portableState();
        guest.restoreLink(wire.exchangeState(state, state.size()));
        gba::Cable cable(host, guest, epoch, false);
        unsigned digest = 0;
        for (int n = 0; n < 90; n++) {
            need(wire.step(1, digest) == 2);
            cable.run(1, 2);
            digest = n % 30 == 0
                         ? gba::link::fingerprint(host.picture(), guest.picture(), cable.transfers())
                         : cable.transfers();
        }
        puts("Android room QR, transfer and 90 linked frames OK");
        return 0;
    }
    {
        gba::Machine a(file, dir), b(file, dir, {}, nullptr, true);
        gba::Cable c(a, b, 100000);
        c.run(0, 0);
        for (int i = 0; i < 2; i++) {
            c.reg(i, 0x134, 0);
            c.reg(i, 0x128, 0x2003);
            c.reg(i, 0x12a, 0x1234 + i);
        }
        c.reg(0, 0x128, 0x2083);
        c.run(1, 2);
        printf("transfer %u %x %x %x %x\n", c.transfers(), c.reg(0, 0x120), c.reg(1, 0x122),
               c.reg(0, 0x128), c.reg(1, 0x128));
        fflush(stdout);
        for (int i = 0; i < 2; i++) {
            need(c.reg(i, 0x120) == 0x1234 && c.reg(i, 0x122) == 0x1235);
            need((c.reg(i, 0x128) & 0xbc) == unsigned(i ? 0x1c : 8));
        }
        for (int i = 0; i < 2; i++) {
            c.reg(i, 0x128, 0x1000);
            c.reg(i, 0x120, 0x3456 + i);
            c.reg(i, 0x122, 0x7890 + i);
        }
        c.reg(1, 0x128, 0x1080);
        c.reg(0, 0x128, 0x1081);
        c.run(0, 0);
        need(c.reg(0, 0x120) == 0x3457 && c.reg(1, 0x122) == 0x7890);
        c.run(1, 2);
        a.flush();
        b.flush();
        need(a.savePath != b.savePath);
        puts("Multi + normal cable OK");
        fflush(stdout);
    }
    {
        gba::Machine a(file, dir), b(file, dir, {}, nullptr, true);
        gba::Cable radio(a, b, 100000, true);
        radio.run(0, 0);
        for (int i = 0; i < 2; i++) {
            radio.reg(i, 0x134, 0);
            radio.reg(i, 0x128, 0x1003);
        }
        auto send = [&](int i, unsigned word) {
            radio.reg(i, 0x120, word & 65535);
            radio.reg(i, 0x122, word >> 16);
            radio.reg(i, 0x128, 0x1083);
            radio.run(0, 0);
            return radio.reg(i, 0x120) | (radio.reg(i, 0x122) << 16);
        };
        constexpr unsigned ack = 0x80000000;
        send(0, 0xffff494e);
        need(send(0, 0xb6b1494e) == 0x494eb6b1);
        need(send(0, 0x99660616) == ack);
        for (unsigned i = 1; i <= 6; ++i)
            need(send(0, i) == ack);
        need(send(0, ack) == 0x99660096);
        send(0, 0x99660019);
        need(send(0, ack) == 0x99660099);
        send(1, 0x9966001d);
        need(send(1, ack) == 0x9966079d);
        auto id = send(1, ack);
        for (unsigned i = 1; i <= 6; ++i)
            need(send(1, ack) == i);
        send(1, 0x9966011f);
        send(1, id);
        send(1, ack);
        send(1, 0x99660020);
        send(1, ack);
        need(send(1, ack) != 0x01000000);
        send(0, 0x99660224);
        send(0, 4);
        send(0, 0x12345678);
        send(0, ack);
        send(1, 0x99660026);
        need(send(1, ack) == 0x996602a6);
        need(send(1, ack) == 4 && send(1, ack) == 0x12345678);
        puts("RFU discovery + transfer OK");
    }
    network(file, dir, 0, nullptr);
    {
        auto other = dir / L"seed.gba";
        fs::copy_file(file, other);
        gba::Machine a(other, dir);
        for (int i = 0; i < 10; ++i)
            a.run(1);
        a.snapshot(1);
        Bytes original = a.initialSave(), state = a.slotState(1);
        need(!original.empty());
        {
            gba::Machine b(other, dir, {}, nullptr, true, nullptr, &a);
            need(b.initialSave() == original && b.slotState(1) == state);
        }
        for (int i = 0; i < 30; ++i)
            a.run(2);
        a.snapshot(1);
        a.snapshot(9);
        gba::Machine b(other, dir, {}, nullptr, true, nullptr, &a);
        need(b.initialSave() == original && b.initialSave() != a.initialSave());
        need(b.slotState(1) == state && state != a.slotState(1) && b.slotState(9) == a.slotState(9));
        a.restore(1);
        b.restore(1);
        gba::Cable cable(a, b, 1700000000000LL);
        cable.run(1, 2);
        puts("Local P2 seed, missing slots, independent restores OK");
    }
    if (argc > 1) {
        auto rom = dir / L"sample.gba";
        fs::copy_file(argv[1], rom);
        network(rom, dir, argc, argv);
    }
    return 0;
}
