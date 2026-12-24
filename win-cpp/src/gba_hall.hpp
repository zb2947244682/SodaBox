#pragma once
#include "gba_replay.hpp"
namespace gba {
namespace {
struct HallInput final : Panel {
    wstring label, note, value;
    bool numeric = false;
    void paint(Canvas& g) override {
        g.text(label, box(22, 12, w - 44, 34), pal.ink, 18, true);
        g.text(note, box(22, 50, w - 44, 32), pal.sub, 13);
        g.fill(box(22, 88, w - 44, 42), pal.panel, 7);
        bool init = !edit;
        field(box(32, 92, w - 64, 34), 15);
        if (init) {
            SetWindowTextW(edit, value.c_str());
            SetFocus(edit);
        }
        button(g, 2, box(w - 230, 150, 94, 36), 0, false, L"取消");
        button(g, 1, box(w - 124, 150, 102, 36), 0, false, L"确定", true);
    }
    void action(int id) override {
        if (id == 2)
            hide();
        if (id == 1) {
            value = input();
            if (numeric && (value.size() != 4 || value.find_first_not_of(L"0123456789") != wstring::npos)) {
                confirm(h, L"请输入四位数字。", L"知道了", true);
                return;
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
struct HallTask final : Panel {
    std::atomic_bool done{};
    wstring message, error;
    std::jthread worker;
    bool execute(HWND parent, const wstring& text, std::function<void(std::stop_token)> job) {
        message = text;
        worker = std::jthread([this, job = std::move(job)](std::stop_token token) {
            try {
                job(token);
            } catch (const wchar_t* reason) {
                error = reason;
            } catch (...) {
                error = L"操作失败，请检查大厅地址、网络、游戏文件和目录权限。";
            }
            done = true;
        });
        int resultCode = run(parent, L"联机大厅", 460, 146);
        worker.request_stop();
        worker.join();
        if (resultCode && !error.empty())
            confirm(parent, error, L"知道了", true);
        return resultCode && error.empty();
    }
    void paint(Canvas& g) override {
        g.text(message, box(18, 15, w - 36, 50), pal.ink, 16, true, true);
        button(g, 2, box(w / 2 - 54, 84, 108, 36), 0, false, L"取消");
        SetTimer(h, 802, 80, nullptr);
    }
    void action(int) override { hide(); }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_TIMER && a == 802) {
            if (done) {
                KillTimer(h, 802);
                end(1);
            }
            return 0;
        }
        return Panel::event(m, a, b);
    }
};
struct MemberPanel final : Panel {
    std::function<link::Roster()> current;
    link::Roster list;
    wstring caption;
    bool replay = false, prefer = false;
    bool visiting = false, ownerRole = false, streaming = false;
    int offset = 0;
    void updateList() {
        auto next = current();
        if (next == list)
            return;
        list = std::move(next);
        if (offset >= int(list.people.size()))
            offset = 0;
        redraw();
    }
    int show(HWND parent) {
        list = current();
        return run(parent, L"房间成员", 530, 410);
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_TIMER && a == 817) {
            updateList();
            return 0;
        }
        return Panel::event(m, a, b);
    }
    void action(int id) override {
        if (id == 1) {
            hide();
            return;
        }
        if (id == 8) {
            prefer = !prefer;
            redraw();
            return;
        }
        if (id == 2 || id == 3) {
            offset += id == 2 ? -5 : 5;
            offset = std::max(0, offset);
            redraw();
            return;
        }
        end(id);
    }
    void paint(Canvas& g) override {
        SetTimer(h, 817, 320, nullptr);
        g.text(caption, box(20, 10, w - 136, 32), pal.ink, 17, true);
        button(g, 1, box(w - 109, 10, 90, 32), 0, false, visiting ? L"离开房间" : L"返回");
        if (list.people.empty()) {
            g.text(L"房间已关闭或连接中断", box(20, 64, w - 40, 36), pal.sub, 15);
            return;
        }
        bool linked = (list.people.front().state & 127) == 2;
        bool invited = false;
        for (auto& p : list.people)
            if (p.id == list.me)
                invited = p.ticket != 0;
        g.text(visiting ? L"观看无需 ROM · 自己玩需相同版本的游戏"
                        : L"接受邀请会立即联机，同步双方游戏进度。",
               box(20, 48, w - 40, 24), pal.sub, 13);
        for (int i = offset; i < std::min<int>(offset + 5, int(list.people.size())); ++i) {
            auto& p = list.people[i];
            float y = 82 + (i - offset) * 48.f;
            g.fill(box(16, y, w - 32, 42), pal.panel, 7);
            g.text(p.name() + (p.id == list.me ? L"（我）" : L""), box(28, y, 115, 42), pal.ink, 14, true);
            g.text(p.status(), box(145, y, 217, 42), p.live() ? pal.accent : pal.sub, 14);
            if (visiting && p.live())
                button(g, 100 + int(p.id), box(w - 146, y + 4, 120, 34), Icon::Monitor, false, L"观看");
            if (ownerRole && p.ticket)
                button(g, 100 + int(p.ticket), box(w - 146, y + 4, 120, 34), 0, true, L"接受邀请");
        }
        if (offset)
            button(g, 2, box(16, 336, 74, 34), 0, false, L"上一页");
        if (offset + 5 < int(list.people.size()))
            button(g, 3, box(94, 336, 74, 34), 0, false, L"下一页");
        if (visiting)
            button(g, 4, box(w - 152, 336, 134, 36), Icon::Grid, true, L"自己玩");
        else {
            if (!ownerRole && !linked)
                button(g, invited ? 6 : 5, box(174, 336, 160, 36), 0, true,
                       invited ? L"取消邀请" : L"邀请房主联机");
            if (!ownerRole || (list.people.front().state & 127) != 0)
                button(g, 7, box(w - 188, 336, 170, 36), Icon::Capture, streaming,
                       streaming ? L"停止我的直播" : L"直播我的画面");
        }
        if (visiting)
            button(g, 8, box(w - 270, 375, 252, 30), 0, prefer,
                   prefer ? L"优先 ROM 重放 · 已开启" : L"优先 ROM 重放 · 需同版游戏");
        else if (!linked && streaming)
            button(g, 9, box(w - 337, 375, 320, 30), 0, replay,
                   replay ? L"关闭 ROM 重放" : L"允许 ROM 重放 · 向观众发送存档");
        g.text(std::format(L"共 {} 人", list.people.size()), box(20, 375, 150, 24), pal.sub, 12);
    }
};
struct Viewer final : Panel {
    std::atomic<Pic> image;
    Pic previous;
    ComPtr<ID2D1Bitmap> texture;
    std::atomic_bool ended{}, replaying{}, fallback{};
    std::jthread task;
    void show(HWND parent, const link::LobbyEndpoint& url, const link::Room& room,
              const std::string& password, unsigned playerId, fs::path rom = {}) {
        task = std::jthread([this, url, room, id = room.id, password, playerId, rom](std::stop_token stop) {
            try {
                Apartment com(COINIT_MULTITHREADED);
                if (!rom.empty()) {
                    try {
                        link::watchReplay(url, room, password, playerId, rom, stop, [this](Pic frame) {
                            replaying = true;
                            image.store(frame);
                        });
                    } catch (...) {
                        replaying = false;
                        fallback = true;
                    }
                }
                if (!stop.stop_requested())
                    link::watch(
                        url, id, password, stop, [this](Pic frame) { image.store(frame); }, playerId);
            } catch (...) {
            }
            ended = true;
        });
        run(parent, L"实时观看", 700, 516);
        task.request_stop();
        task.join();
    }
    void drop() override { texture.Reset(); }
    void action(int) override { hide(); }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_TIMER && a == 804) {
            if (ended)
                KillTimer(h, 804);
            if (ended || image.load() != previous)
                redraw();
            return 0;
        }
        return Panel::event(m, a, b);
    }
    void paint(Canvas& g) override {
        auto pic = image.load();
        if (!ended)
            SetTimer(h, 804, replaying ? 16 : 32, nullptr);
        g.text(ended       ? L"观战已结束或人数已满"
               : replaying ? L"正在观看 · ROM 重放"
               : fallback  ? L"重放不可用 · 已切换画面直播"
               : pic       ? L"正在观看 · 玩家画面"
                           : L"正在连接玩家画面…",
               box(18, 10, w - 180, 34), pal.ink, 16, true);
        button(g, 1, box(w - 134, 10, 116, 34), 0, false, L"退出观看");
        if (pic) {
            if (pic != previous)
                texture.Reset();
            previous = pic;
            float sw = std::min(w - 24, (v - 68) * 1.5f);
            g.bitmap(*pic, texture, box((w - sw) / 2, 54, sw, sw / 1.5f));
        }
    }
};
struct Hall {
    fs::path setting;
    link::LobbyEndpoint endpoint;
    std::string url = link::defaultLobby, password;
    wstring title;
    BYTE activity = 0;
    bool share = false, spectate = false, replayAtStart = false;
    explicit Hall(const fs::path& root) : setting(root / L"lobby-url.txt") {
        std::ifstream file(setting);
        std::string saved;
        if (std::getline(file, saved) && !saved.empty()) {
            try {
                endpoint = link::LobbyEndpoint(saved);
                url = saved;
            } catch (...) {
            }
        }
    }
    void configure(HWND owner) {
        HallInput editBox;
        editBox.label = L"联机大厅 URL";
        editBox.note = L"tls://主机:端口  ·  自建可附加 #公钥SHA256  ·  留空恢复默认";
        editBox.value = link::decode(url);
        if (editBox.run(owner, L"设置", 550, 206)) {
            auto value = editBox.value.empty() ? link::defaultLobby : link::encode(editBox.value);
            try {
                link::LobbyEndpoint next(value);
                saveFile(setting, Bytes(value.begin(), value.end()));
                endpoint = next;
                url = value;
            } catch (...) {
                confirm(owner, L"无法保存，请检查地址、端口和公钥指纹。", L"知道了", true);
            }
        }
    }
    bool create(HWND owner, const fs::path& file, int choice) {
        activity = choice == 7 ? 16 : choice == 8 ? 32 : 0;
        spectate = true;
        replayAtStart = true;
        share = activity == 32;
        HallInput editBox;
        editBox.label = activity == 16 ? L"直播标题" : L"联机房标题";
        editBox.note = L"默认显示游戏名 · 标题和游戏名对大厅所有人可见";
        editBox.value = file.stem().wstring().substr(0, 24);
        if (!editBox.run(owner,
                         activity == 16   ? L"我要直播"
                         : activity == 32 ? L"边玩边等"
                                          : L"创建联机房",
                         510, 206))
            return false;
        title = editBox.value;
        if (link::encode(title).size() > 96) {
            confirm(owner, L"标题过长，请缩短到 24 个汉字以内。", L"知道了", true);
            return false;
        }
        password.clear();
        bool locked = false;
        for (;;) {
            int id =
                activity == 16
                    ? popupMenu(
                          owner,
                          {{1, L"四位随机密码", Icon::Keyboard, locked ? L"已开启" : L"无密码", locked},
                           {5, L"允许 ROM 重放", Icon::Document,
                            replayAtStart ? L"向观众发送存档" : L"关闭 · 不发存档", replayAtStart},
                           {3, L"开始直播", Icon::Monitor, L"直播我的游戏画面"}},
                          L"开播 · 重放会分享当前进度，请仅向可信观众开放")
                    : popupMenu(
                          owner,
                          {{1, L"四位随机密码", Icon::Keyboard, locked ? L"已开启" : L"无密码", locked},
                           {2, L"允许下载存档", Icon::Document, share ? L"已开启" : L"已关闭", share},
                           {4, L"开局直播自己", Icon::Monitor, spectate ? L"已开启" : L"已关闭", spectate},
                           {5, L"允许 ROM 重放", Icon::Document,
                            replayAtStart ? L"向观众发送存档" : L"已关闭", replayAtStart},
                           {3, L"创建房间", Icon::Monitor,
                            (activity == 32 || replayAtStart) ? L"边玩边等" : L"等待联机"}},
                          L"无密码时任何人可进房下载已开放的文件");
            if (!id)
                return false;
            if (id == 1)
                locked = !locked;
            if (id == 2)
                share = !share;
            if (id == 5) {
                replayAtStart = !replayAtStart;
                if (replayAtStart)
                    spectate = true;
            }
            if (id == 4) {
                spectate = !spectate;
                if (!spectate)
                    replayAtStart = false;
            }
            if (id == 3)
                break;
        }
        if (activity == 0 && replayAtStart)
            activity = 32;
        if (locked) {
            unsigned value{};
            need(BCryptGenRandom(nullptr, (BYTE*)&value, 4, BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0);
            password = std::format("{:04}", value % 10000);
        }
        return true;
    }
    int browse(HWND owner, fs::path& file, wstring& address) {
        vector<link::Room> rooms;
        int filter = 0;
        bool refresh = true;
        size_t page = 0;
        for (;;) {
            if (refresh) {
                rooms.clear();
                page = 0;
                refresh = false;
                HallTask{}.execute(owner, L"正在加载联机大厅…",
                                   [&](auto t) { rooms = link::Browser(endpoint, t).list(); });
            }
            auto visible = rooms;
            std::erase_if(visible, [&](auto& r) {
                return filter == 1   ? (r.flags & 8) != 0
                       : filter == 2 ? !r.liveCount
                       : filter == 3 ? (r.flags & 8) == 0
                                     : false;
            });
            vector<Option> items{{10, L"我要直播", Icon::Capture, L"不分发游戏"},
                                 {11, L"边玩边等", Icon::Grid, L"游戏中等队友"},
                                 {2, L"创建联机房", Icon::Monitor, L"接受邀请后开始"}};
            for (auto i = page; i < std::min(page + 3, visible.size()); i++) {
                auto& r = visible[i];
                auto name = r.title.empty() ? r.name : r.title;
                name =
                    std::format(L"{}人直播 · {}{}", r.liveCount, (r.flags & 8) ? L"联机中 · " : L"", name);
                items.push_back({int(100 + i), name, Icon::Monitor,
                                 (r.locked() ? L"密码 · " : L"开放 · ") + link::decode(r.id)});
            }
            if (page)
                items.push_back({7, L"上一页", Icon::Grid});
            if (page + 3 < visible.size())
                items.push_back({8, L"下一页", Icon::Grid});
            const wchar_t* tabs[] = {L"随便看看", L"找队友", L"有直播", L"联机中"};
            items.push_back({9, L"切换分类", Icon::Grid, tabs[filter]});
            items.push_back({1, L"刷新房间", Icon::Refresh});

            items.push_back({3, L"大厅 URL", Icon::Document, L"设置"});
            int id =
                popupMenu(owner, items,
                          visible.empty() ? L"联机大厅 · 此分类暂无房间"
                                          : std::format(L"联机大厅 · {} 个房间", visible.size()).c_str());
            if (!id)
                return 0;
            if (id == 1) {
                refresh = true;
                continue;
            }
            if (id == 2 || id == 10 || id == 11) {
                if (file.empty() && (file = pick(owner, false)).empty())
                    continue;
                return id == 10 ? 7 : id == 11 ? 8 : 5;
            }
            if (id == 3) {
                configure(owner);
                refresh = true;
                continue;
            }
            if (id == 7) {
                page -= 3;
                continue;
            }
            if (id == 8) {
                page += 3;
                continue;
            }
            if (id == 9) {
                vector<Option> choices;
                for (int i = 0; i < 4; i++)
                    choices.push_back({i + 1, tabs[i], Icon::Grid, L"", filter == i});
                int pickTab = popupMenu(owner, choices, L"联机大厅");
                if (pickTab) {
                    filter = pickTab - 1;
                    page = 0;
                    refresh = true;
                }
                continue;
            }
            auto r = visible.at(id - 100);
            password.clear();
            if (r.locked()) {
                HallInput pass;
                pass.numeric = true;
                pass.label = L"输入四位房间密码";
                pass.note = r.name;
                if (!pass.run(owner, L"密码房", 480, 206))
                    continue;
                password = link::encode(pass.value);
            }
            link::Roster members;
            auto inspection = std::make_unique<link::Browser>(endpoint, std::stop_token{});
            if (!HallTask{}.execute(owner, L"正在进入房间…", [&](auto stop) {
                    auto info = link::Browser(endpoint, stop).enter("LBI1", r.id, password);
                    need(info.digest == r.digest);
                    r = info;
                    inspection->dial();
                    auto req = "LBT1" + r.id + (password.empty() ? "----" : password);
                    inspection->transfer(true, req.data(), req.size());
                    need(inspection->one() == 4);
                    members = inspection->roster();
                }))
                continue;
            std::mutex guard;
            std::jthread presence([&](std::stop_token stop) {
                try {
                    while (!stop.stop_requested()) {
                        BYTE ack = 1;
                        inspection->transfer(true, &ack, 1);
                        need(inspection->one() == 4);
                        auto current = inspection->roster();
                        std::lock_guard lock(guard);
                        members = std::move(current);
                    }
                } catch (...) {
                    std::lock_guard lock(guard);
                    members = {};
                }
            });
            MemberPanel panel;
            panel.visiting = true;
            panel.caption = r.name;
            panel.current = [&] {
                std::lock_guard lock(guard);
                return members;
            };
            int result = panel.show(owner);
            presence.request_stop();
            shutdown(inspection->peer.value, SD_BOTH);
            presence.join();
            if (result >= 100) {
                fs::path replayRom;
                if (panel.prefer) {
                    replayRom = file;
                    if (replayRom.empty()) {
                        wstring exe(32768, 0);
                        exe.resize(GetModuleFileNameW(nullptr, exe.data(), DWORD(exe.size())));
                        auto candidate = fs::path(exe).parent_path() / L"ROM" / r.name;
                        std::error_code ec;
                        replayRom = fs::is_regular_file(candidate, ec) ? candidate : pick(owner, false);
                    }
                }
                Viewer{}.show(owner, endpoint, r, password, unsigned(result - 100), replayRom);
            }
            if (result != 4) {
                refresh = true;
                continue;
            }
            bool include = false;
            auto selected = file;
            wstring path(32768, 0);
            auto n = GetModuleFileNameW(nullptr, path.data(), DWORD(path.size()));
            need(n && n < path.size());
            path.resize(n);
            auto dir = fs::path(path).parent_path() / L"ROM";
            if (selected.empty() && fs::is_regular_file(dir / r.name))
                selected = dir / r.name;
            for (;;) {
                vector<Option> actions{
                    {1, L"下载 ROM", Icon::Download, L"保存至 ROM 目录"},
                    {2, L"自己玩", Icon::Monitor, (r.flags & 2) ? L"无线 RFU" : L"通信电缆"},
                    {3, L"选择本机游戏", Icon::Open,
                     selected.empty() ? L"未选择" : selected.filename().wstring()}};
                if (r.flags & 24)
                    actions.erase(actions.begin());
                if (r.available())
                    actions.push_back(
                        {4, L"同时下载存档", Icon::Document, include ? L"已开启" : L"已关闭", include});
                int act = popupMenu(owner, actions, r.name.c_str());
                if (!act)
                    break;
                if (act == 4)
                    include = !include;
                if (act == 3) {
                    auto chosen = pick(owner, false);
                    if (!chosen.empty())
                        selected = chosen;
                }
                if (act == 1) {
                    fs::path downloaded;
                    if (HallTask{}.execute(owner, L"正在下载并校验游戏，请稍候…", [&](auto t) {
                            downloaded = link::Browser(endpoint, t).download(r, password, include, dir);
                        })) {
                        selected = downloaded;
                        confirm(owner, L"下载完成，点击「自己玩」进入游戏。", L"知道了", true);
                    }
                }
                if (act == 2) {
                    if (selected.empty()) {
                        confirm(owner, L"请先下载 ROM 或选择本机游戏。", L"知道了", true);
                        continue;
                    }
                    if (!HallTask{}.execute(owner, L"正在核对游戏…", [&](auto) {
                            if (link::checksum(link::readGame(selected)) != r.digest)
                                throw L"游戏不匹配，请下载或选择相同 ROM。";
                        }))
                        continue;
                    file = selected;
                    address = link::decode(r.id);
                    return 6;
                }
            }
        }
    }
};
} // namespace
} // namespace gba
