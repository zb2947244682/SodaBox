#include "base.hpp"
#include "gba_hall.hpp"
#include "gba_audio.hpp"
#include "record.h"
#include "qrcodegen.hpp"
#include <chrono>

namespace gba {
namespace {
struct JoinRoom final : Panel {
    bool online = false;
    wstring address;
    void paint(Canvas& g) override {
        g.text(online ? L"加入在线房间" : L"加入局域网联机", box(22, 10, w - 44, 36), pal.ink, 18, true);
        g.text(online ? L"输入房主的 9 位房间号，双方需打开相同游戏。"
                      : L"输入房主的完整房间地址，例如 192.168.1.5:52100:123456",
               box(22, 56, w - 44, 28), pal.sub, 14);
        g.fill(box(22, 90, w - 44, 40), pal.panel, 7);
        bool focus = !edit;
        field(box(32, 94, w - 64, 32), 15);
        if (focus)
            SetFocus(edit);
        g.text(online ? L"双方通过服务器交换存档，请仅加入可信房间。"
                      : L"会明文交换 .sav 和最新即时存档，仅连接可信玩家。",
               box(22, 137, w - 44, 30), pal.sub, 13);
        button(g, 2, box(w - 225, 178, 90, 36), 0, false, L"取消");
        button(g, 1, box(w - 126, 178, 104, 36), 0, false, L"加入房间", true);
    }
    void action(int id) override {
        if (id == 2)
            hide();
        if (id == 1 && !(address = input()).empty()) {
            if (online) {
                std::erase(address, L' ');
                if (address.size() != 9 || address[0] == L'0' ||
                    address.find_first_not_of(L"0123456789") != wstring::npos) {
                    confirm(h, L"请输入 9 位在线房间号。", L"知道了", true);
                    return;
                }
            }
            end(1);
        }
    }
    bool key(UINT vk) override {
        if (vk != VK_RETURN)
            return false;
        action(1);
        return true;
    }
};
struct NetworkGame final : RoomSession {
    HWND h{};
    std::shared_ptr<GameControls> input;
    Hall hall;
    link::Roster members;
    std::atomic_uint command{};
    std::atomic_bool stream{}, allowReplay{};
    void peopleMenu() override {
        MemberPanel panel;
        panel.current = [this] {
            std::lock_guard lock(mutex);
            return done ? link::Roster{} : members;
        };
        panel.caption = L"房间成员 · " + rom.stem().wstring();
        panel.ownerRole = host;
        panel.streaming = stream;
        panel.replay = allowReplay;
        auto choice = panel.show(h);
        if (choice == 9)
            allowReplay = !allowReplay;
        if (choice == 7) {
            stream = !stream;
            allowReplay = false;
        }
        if (choice == 5 || choice == 6)
            command = choice - 4;
        if (choice >= 100 && host)
            command = choice - 100;
    }
    std::future<Bytes> handoff;
    explicit NetworkGame(const fs::path& root) : hall(root) {
        WSADATA wsa{};
        need(WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    }
    bool wireless = false;
    std::optional<qrcodegen::QrCode> roomQr;
    wstring qrAddress, address;
    std::string roomFiles;
    std::atomic_bool done{}, repaintQueued{};
    std::mutex mutex;
    RoomView state;
    std::jthread task;
    void cancel() override { task.request_stop(); }
    ~NetworkGame() override {
        cancel();
        if (task.joinable())
            task.join();
        WSACleanup();
    }
    void start(HWND owner, std::shared_ptr<GameControls> controls) override {
        h = owner;
        input = std::move(controls);
        task = std::jthread([this](std::stop_token token) { play(token); });
    }
    RoomView view() override {
        std::lock_guard lock(mutex);
        repaintQueued = false;
        auto snapshot = state;
        if (host)
            for (auto& p : members.people)
                if (p.ticket)
                    ++snapshot.invitations;
        snapshot.streaming = stream;
        snapshot.finished = done;
        if (online && !snapshot.code.empty() && !hall.password.empty())
            snapshot.code += L" · 密码 " + link::decode(hall.password);
        return snapshot;
    }
    void waiting(Canvas& g, R dest, float dpi) override {
        wstring code, line;
        std::string offer;
        {
            std::lock_guard lock(mutex);
            code = state.code;
            line = state.status;
            offer = roomFiles;
        }
        g.fill(dest, 0x101422);
        if (code.empty()) {
            g.text(line, dest, 0xffffff, 16, true, true);
            return;
        }
        if (qrAddress != code) {
            auto payload = (online ? "litegba-online://" : "litegba-link://") + link::encode(code) + offer;
            roomQr.emplace(qrcodegen::QrCode::encodeText(payload.c_str(), qrcodegen::QrCode::Ecc::MEDIUM));
            qrAddress = code;
        }
        int n = roomQr->getSize();
        float unit = floorf(std::min(240.f, height(dest) - 65) * dpi / (n + 8)) / dpi;
        float edge = unit * (n + 8), cx = (dest.left + dest.right) * .5f;
        float x = roundf((cx - edge / 2) * dpi) / dpi,
              y = roundf((dest.top + dest.bottom - edge - 52) * .5f * dpi) / dpi;
        if (unit > 0) {
            g.fill(box(x, y, edge, edge), 0xffffff);
            for (int r = 0; r < n; r++)
                for (int c = 0; c < n; c++)
                    if (roomQr->getModule(c, r))
                        g.fill(box(x + (c + 4) * unit, y + (r + 4) * unit, unit, unit), 0);
        }
        g.text(code, box(dest.left, dest.bottom - 56, width(dest), 25), 0xffffff, 15, true, true);
        g.text(online ? L"扫码进房 · 在成员列表接受邀请" : L"手机扫码加入局域网",
               box(dest.left, dest.bottom - 30, width(dest), 24), 0xb3bed6, 13, false, true);
    }
    static void recordPair(recording::GameMovie& movie, const Pic& left, const Pic& right,
                           const Machine& own) {
        auto image = std::make_shared<Pixels>(screenW * 2, screenH);
        constexpr size_t row = screenW * 4;
        for (int y = 0; y < screenH; ++y) {
            auto dst = image->data.data() + 2 * y * row;
            memcpy(dst, left->data.data() + y * row, row);
            memcpy(dst + row, right->data.data() + y * row, row);
        }
        movie.submit(image, own.audio.data(), own.samples);
    }
    void refreshPanel() {
        if (!repaintQueued.exchange(true))
            PostMessage(h, refresh, 0, 0);
    }
    void message(wstring text) {
        std::lock_guard lock(mutex);
        state.status = std::move(text);
        refreshPanel();
    }
    void play(std::stop_token stop) {
        using Clock = std::chrono::steady_clock;
        using namespace std::chrono_literals;
        bool guest = !host;
        Turbo turbo;
        std::unique_ptr<Machine> own, partner;
        auto flush = [&] {
            if (own)
                own->flush();
        };
        Finally finished{[&] {
            done = true;
            if (auto movie = input->capture.load())
                movie->stop();
            refreshPanel();
        }};
        bool started = false;
        try {
            for (int i = 0; !stop.stop_requested(); i++) {
                try {
                    own = std::make_unique<Machine>(rom, rom.parent_path());
                    break;
                } catch (const SaveInUse&) {
                    if (i >= 25)
                        throw L"当前存档正在使用，请先关闭其他游戏窗口。";
                    std::this_thread::sleep_for(80ms);
                }
            }
            if (!own)
                return;
            int64_t epoch = int64_t(std::time(nullptr)) * 1000;
            link::LiveFrames liveFeed;
            std::unique_ptr<link::ReplaySource> replay;
            link::Wire wire(!guest, stop);
            wire.wireless = wireless;
            stream = hall.spectate && !guest;
            allowReplay = stream && hall.activity != 0 && hall.replayAtStart;
            bool sending = false;
            auto updateStream = [&](const Pic& pic) {
                if (!online)
                    return;
                if (stream != sending) {
                    sending = stream;
                    if (sending)
                        liveFeed.start(wire);
                    else
                        liveFeed.sender.request_stop();
                }
                if (sending)
                    liveFeed.image.store(pic);
            };
            int firstSlot = 0;
            {
                message(guest ? L"正在连接房主…" : L"正在创建房间…");
                std::jthread files;
                std::exception_ptr failure;
                std::jthread playing;
                if (hall.activity) {
                    auto current = handoff.get();
                    if (current.empty()) {
                        Bytes tmp;
                        own->resumeLatest(&tmp);
                    } else
                        own->restoreLink(current);
                }
                auto publish = [&](wstring text) {
                    std::string suffix;
                    if (online) {
                        suffix = std::format("?size={}&hash=", fs::file_size(rom));
                        for (auto b : own->romHash())
                            suffix += std::format("{:02x}", b);
                    } else
                        files = serveRoomFiles(rom, own->romHash(), address, suffix);
                    if (hall.activity) {

                        playing = std::jthread([&](std::stop_token end) {
                            try {
                                Audio sound;
                                auto next = Clock::now();
                                for (unsigned i = 0; !end.stop_requested() && !stop.stop_requested(); ++i) {
                                    auto rapid = input->rapid.load();
                                    auto pressed = turbo.next(input->keys, rapid);
                                    own->run(pressed);
                                    started = true;
                                    auto pic = own->picture();
                                    updateStream(pic);
                                    if (allowReplay && sending && liveFeed.connected) {
                                        if (!replay) {
                                            replay = std::make_unique<link::ReplaySource>();
                                            replay->start(wire);
                                        }
                                        replay->frame(*own, pressed, pic);
                                    } else
                                        replay.reset();
                                    if (auto movie = input->capture.load())
                                        movie->submit(pic, own->audio.data(), own->samples, pressed, rapid);
                                    {
                                        std::lock_guard lock(mutex);
                                        state.frame = pic;
                                    }
                                    refreshPanel();
                                    if (!input->muted)
                                        sound.submit(*own, true);
                                    else
                                        sound.silence();
                                    if (i % 120 == 119)
                                        own->flush(true);
                                    next += 16743us;
                                    std::this_thread::sleep_until(next);
                                    if (next + 100ms < Clock::now())
                                        next = Clock::now();
                                }
                            } catch (...) {
                                failure = std::current_exception();
                                shutdown(wire.peer.value, SD_BOTH);
                            }
                        });
                    }
                    std::lock_guard lock(mutex);
                    state.status = hall.activity ? (hall.activity == 16 ? L"房间内 · 可接受联机邀请"
                                                    : guest             ? L"自己玩 · 点房间成员邀请房主"
                                                                        : L"边玩边等 · 等待队友")
                                   : online      ? L"请在房间成员中接受联机邀请"
                                                 : L"等待玩家加入 · 房间 3 分钟内有效";
                    roomFiles = std::move(suffix);
                    state.code = std::move(text);
                    refreshPanel();
                };
                if (online) {
                    wire.activity = hall.activity;
                    wire.lobby = hall.endpoint;
                    wire.password = hall.password;
                    wire.gameHash = own->romHash();
                    wire.update = [this](const link::Roster& list) {
                        std::lock_guard lock(mutex);
                        if (members != list) {
                            members = list;
                            refreshPanel();
                        }
                        return command.exchange(0);
                    };
                    if (!guest)
                        link::offer(wire, rom, own->romHash(), hall.title, hall.share);
                    wire.openOnline(address, publish);
                    playing = {};
                    replay.reset();
                    allowReplay = false;
                    if (failure)
                        std::rethrow_exception(failure);
                    if (hall.activity) {
                        own->flush();
                        epoch = int64_t(std::time(nullptr)) * 1000;
                    }
                    wire.deliver = {};
                } else
                    wire.open(address, publish);
                files = {};
                {
                    std::lock_guard lock(mutex);
                    if (!online)
                        state.code.clear();
                    roomFiles.clear();
                }
                message(L"正在核对 ROM 并同步游戏内存档…");
                auto peer = wire.exchange(*own, epoch);
                partner =
                    std::make_unique<Machine>(rom, rom.parent_path(), fs::path{}, nullptr, false, &peer);
                if (own->romHash() != partner->romHash())
                    throw L"游戏文件发生变化，请重新联机。";
                Bytes startup;
                if (hall.activity)
                    startup = own->portableState();
                else
                    firstSlot = own->resumeLatest(&startup).slot;
                auto remote = wire.exchangeState(startup, own->portableState().size());
                partner->restoreLink(remote);
                if (online) {
                    message(L"正在测量网络延迟…");
                    wire.calibrate();
                }
            }
            auto backup = [](Machine& machine) {
                if (!machine.initialSave().empty()) {
                    auto file = machine.savePath;
                    file.replace_extension(L".before-link.sav");
                    saveFile(file, machine.initialSave());
                }
            };
            if (stop.stop_requested())
                return;
            backup(*own);
            {
                std::lock_guard lock(mutex);
                state.paired = true;
            }
            Machine& a = guest ? *partner : *own;
            Machine& b = guest ? *own : *partner;
            Cable cable(a, b, epoch, wire.wireless);

            Audio audio;
            auto source = [](int n) -> wstring {
                return n ? L"槽位 " + std::to_wstring(n) : L"游戏内存档";
            };
            message(wstring(wire.wireless ? L"无线 · " : L"") +
                    (online ? std::format(L"在线 {}P · 缓冲 {} 帧 · ", guest ? 2 : 1, wire.delay)
                            : wstring(guest ? L"局域网 2P · " : L"局域网 1P · ")) +
                    source(firstSlot));
            auto next = Clock::now();
            auto period =
                std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(a.seconds));
            auto timer = CreateWaitableTimerEx(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                               TIMER_ALL_ACCESS);
            Finally closeTimer{[&] {
                if (timer)
                    CloseHandle(timer);
            }};
            unsigned sum = 0, index = 0;
            while (!stop.stop_requested()) {
                auto rapid = input->rapid.load();
                unsigned mine = turbo.next(input->keys, rapid);
                unsigned other = wire.step(mine, sum, &mine);
                cable.run(guest ? other : mine, guest ? mine : other);
                started = true;
                auto left = a.picture(), right = b.picture();
                updateStream(guest ? right : left);
                if (auto movie = input->capture.load()) {
                    try {
                        if (movie->paired)
                            recordPair(*movie, left, right, *own);
                        else
                            movie->submit(guest ? right : left, own->audio.data(), own->samples, mine,
                                          rapid);
                    } catch (...) {
                        movie->stop();
                    }
                }
                sum =
                    index % 30 == 0 ? link::fingerprint(left, right, cable.transfers()) : cable.transfers();
                {
                    std::lock_guard lock(mutex);
                    state.frame = guest ? right : left;
                }
                refreshPanel();
                if (!input->muted)
                    audio.submit(*own, true);
                else
                    audio.silence();
                if (++index % 120 == 0)
                    own->flush(true);
                next += period;
                if (next + 100ms < Clock::now())
                    next = Clock::now();
                auto now = Clock::now();
                if (now < next) {
                    LARGE_INTEGER due{};
                    due.QuadPart = -std::max<long long>(
                        1, std::chrono::duration_cast<std::chrono::nanoseconds>(next - now).count() / 100);
                    if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE))
                        WaitForSingleObject(timer, 50);
                    else
                        std::this_thread::sleep_until(next);
                }
            }
        } catch (const wchar_t* reason) {
            message(reason);
        } catch (const SaveInUse&) {
            message(L"存档被占用，请关闭其他游戏后再试。");
        } catch (...) {
            message(L"联机失败，请检查游戏文件、存档权限和局域网连接。");
        }
        try {
            if (started)
                flush();
        } catch (...) {
            {
                std::lock_guard lock(mutex);
                state.failed = true;
            }
            message(L"存档写入失败，请检查游戏目录的权限与空间。");
        }
    }
};
} // namespace
std::unique_ptr<RoomSession> linkGames(HWND owner, const fs::path& initial,
                                       const std::function<bool(std::promise<Bytes>*)>& prepare,
                                       const fs::path& root, bool lobby) {
    auto rom = initial;
    int choice = lobby ? 6
                       : popupMenu(owner,
                                   {{7, L"我要直播", Icon::Capture, L"自己开播"},
                                    {8, L"边玩边等", Icon::Grid, L"游戏中等队友"},
                                    {5, L"创建联机房", Icon::Monitor, L"接受邀请后开始"},
                                    {6, L"联机大厅", Icon::Monitor, L"找队友 / 看直播"},
                                    {2, L"局域网开房", Icon::Monitor, L"1P"},
                                    {3, L"局域网加入", Icon::Monitor, L"2P"}},
                                   L"联机与直播");
    if (!choice)
        return {};
    auto result = std::make_unique<NetworkGame>(root);
    auto& panel = *result;
    if (choice == 6) {
        choice = panel.hall.browse(owner, rom, panel.address);
        if (!choice)
            return {};
    }
    if (rom.empty() && (rom = pick(owner, false)).empty())
        return {};
    panel.online = choice >= 5;
    if (panel.online) {
        if (choice != 6 && !panel.hall.create(owner, rom, choice))
            return {};
        choice = choice == 6 ? 3 : 2;
    }
    if (choice != 3 && panel.hall.activity != 16) {
        int accessory = popupMenu(
            owner,
            {{1, L"通信电缆", Icon::Monitor, L"默认"}, {2, L"无线适配器", Icon::Grid, L"RFU · 测试版"}},
            L"选择通信方式");
        if (!accessory)
            return {};
        panel.wireless = accessory == 2;
    }
    if (panel.online && choice == 3)
        panel.hall.activity = 32;
    panel.rom = rom;
    panel.host = choice == 2;
    if (choice == 2 && !panel.online) {
        vector<Option> options;
        vector<wstring> ips;
        for (auto& nic : fc::interfaces()) {
            in_addr ip{};
            if (InetPtonA(AF_INET, nic.ip.c_str(), &ip) == 1 && link::localIp(ip) &&
                nic.ip != "127.0.0.1") {
                ips.emplace_back(nic.ip.begin(), nic.ip.end());
                options.push_back({int(ips.size()), nic.name + L" · " + ips.back(), Icon::Monitor});
            }
        }
        if (ips.empty()) {
            confirm(owner, L"请连接局域网后再创建房间。", L"知道了", true);
            return {};
        }
        int i = ips.size() == 1 ? 1 : popupMenu(owner, options, L"选择局域网");
        if (!i || !confirm(owner,
                           L"扫码者可接收 ROM、.sav 和即时存档。联机会明文交换双方进度，"
                           L"请只向可信玩家展示二维码。",
                           L"创建房间"))
            return {};
        panel.address = ips[i - 1];
    } else if (choice == 3 && !panel.online) {
        JoinRoom join;
        join.online = panel.online;
        if (!join.run(owner, L"加入房间", 500, 236))
            return {};
        panel.address = join.address;
    }
    std::promise<Bytes> transfer;
    if (panel.hall.activity)
        panel.handoff = transfer.get_future();
    if (panel.hall.activity && initial != rom)
        transfer.set_value({});
    if (!prepare(panel.hall.activity && initial == rom ? &transfer : nullptr))
        return {};
    return result;
}
} // namespace gba
