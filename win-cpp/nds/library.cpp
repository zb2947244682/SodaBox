#include "soda.h"
#include "gba.h"
#include "gamepad.h"
#include "game_ink.h"
#include "file_offer.hpp"
#include "version.h"
#include "support.h"
#include "qrcodegen.hpp"
#include <shlobj.h>
#include <regex>
namespace sodaUpdate {
fs::path downloadProduct(const wstring&, const fs::path&, std::atomic<int>&);
}
namespace soda {
namespace {
struct Prompt : Panel {
    wstring title, value, guide;
    bool key(UINT k) override {
        if (k == VK_RETURN) {
            action(1);
            return true;
        }
        return false;
    }
    void action(int id) override {
        if (id == 1) {
            value = input();
            end(1);
        } else
            hide();
    }
    void paint(Canvas& g) override {
        g.text(title, box(22, 12, w - 44, 34), pal.ink, 18, true);
        g.text(guide, box(22, 48, w - 44, 28), pal.sub, 13);
        g.fill(box(22, 86, w - 44, 42), pal.panel, 8);
        bool first = !edit;
        field(box(31, 91, w - 62, 32), 15);
        if (first) {
            SetWindowTextW(edit, value.c_str());
            SetFocus(edit);
            SendMessage(edit, EM_SETSEL, 0, -1);
        }
        button(g, 2, box(w - 232, 150, 92, 38), 0, false, L"取消");
        button(g, 1, box(w - 122, 150, 100, 38), Icon::Check, false, L"确定", true);
    }
};
std::optional<wstring> ask(HWND h, wstring title, wstring help, wstring text = L"") {
    Prompt p;
    p.title = title;
    p.guide = help;
    p.value = text;
    if (p.run(h, title.c_str(), 546, 210) != 1)
        return {};
    return p.value;
}
wstring keyName(UINT vk) {
    auto sc = MapVirtualKey(vk, MAPVK_VK_TO_VSC_EX);
    wchar_t text[80]{};
    LONG code = LONG((sc & 255) << 16);
    if ((sc & 0xff00) == 0xe000)
        code |= 1 << 24;
    if (sc && GetKeyNameText(code, text, 80))
        return text;
    return L"VK " + to_wstring(vk);
}
using Keys = std::array<BYTE, 16>;
constexpr Keys defaults{'Z', 'A', VK_SHIFT, VK_RETURN, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT,
                        'X', 'S', 'Q',      'W',       'D',   'F',     'C',     'V'};
constexpr const wchar_t* padNames[]{L"B", L"Y", L"选择", L"开始", L"上", L"下", L"左", L"右",
                                    L"A", L"X", L"L",    L"R",    L"L2", L"R2", L"L3", L"R3"};
constexpr auto& effects = gba::filters;
bool assignable(UINT vk) {
    return vk >= VK_BACK && vk < 255 && vk != VK_ESCAPE && vk != VK_SPACE && vk != VK_MENU &&
           vk != VK_LWIN && vk != VK_RWIN && !(vk >= VK_F1 && vk <= VK_F12) &&
           MapVirtualKey(vk, MAPVK_VK_TO_VSC_EX);
}
struct KeyEditor final : Panel {
    gamepad::Bindings* pad{};
    fs::path padFile;
    Keys draft = defaults;
    int capture = -1;
    wstring hint = L"点击按钮后按下新键，重复键自动交换。Esc 取消录入。";
    void action(int id) override {
        if (id == 1 || id == 2) {
            end(id);
            return;
        }
        if (id == 3) {
            draft = defaults;
            capture = -1;
            hint = L"已恢复默认键位，保存后生效。";
        } else if (id == 4) {
            capture = -1;
            gamepad::edit(h, *pad, padFile);
            hint = L"键盘与手柄分别保存。";
        } else if (id >= 10 && id < 26) {
            capture = id - 10;
            hint = wstring(L"请按下新键 · ") + padNames[capture];
        }
        redraw();
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_KEYDOWN && capture >= 0) {
            if (b & (1LL << 30))
                return 0;
            if (a == VK_ESCAPE) {
                capture = -1;
                hint = L"已取消录入";
            } else if (!assignable(UINT(a))) {
                hint = L"此键为系统键或保留快捷键，请换一个键。";
            } else {
                auto other = std::find(draft.begin(), draft.end(), BYTE(a));
                if (other != draft.end())
                    std::swap(draft[capture], *other);
                draft[capture] = BYTE(a);
                capture = -1;
                hint = L"NDS 的键位将在保存后生效。";
            }
            redraw();
            return 0;
        }
        return Panel::event(m, a, b);
    }
    void paint(Canvas& g) override {
        button(g, 4, box(w - 166, 12, 138, 36), 0, false, L"手柄映射", true);
        g.text(L"按键映射", box(24, 12, w - 48, 37), pal.ink, 19, true);
        g.text(hint, box(24, 51, w - 48, 28), pal.sub, 14);
        for (int i = 0; i < 16; ++i)
            button(g, 10 + i, box(24 + (i % 4) * 148.f, 88 + (i / 4) * 54.f, 138, 44), 0, capture == i,
                   wstring(padNames[i]) + L"  ·  " + (capture == i ? L"…" : keyName(draft[i])));
        g.text(L"F1 菜单    F2 快存    F3 滤镜    F4 快读    F5 外壳    F11 沉浸    空格 暂停",
               box(24, 308, w - 48, 28), pal.sub, 13);
        button(g, 3, box(24, 354, 132, 40), Icon::Refresh, false, L"恢复默认");
        button(g, 2, box(w - 244, 354, 104, 40), 0, false, L"取消");
        button(g, 1, box(w - 128, 354, 104, 40), Icon::Check, false, L"保存", true);
    }
};
struct Library final : ToolWindow {
    gamepad::Bindings pad{false};
    gamepad::Reader controller;
    bool padReady{};
    fs::path padFile() const { return data / (current().id + L"-gamepad.bin"); }
    void pollPad() {
        if (!game) return;
        if (GetForegroundWindow() != h || qr || game->paused) {
            game->physical = 0;
            game->port = XUSER_MAX_COUNT;
            padReady = false;
            return;
        }
        auto raw = controller.read();
        game->port = controller.port;
        unsigned next = pad.map(raw);
        auto old = game->physical.exchange(next);
        unsigned down = padReady ? next & ~old : 0;
        if (!raw) padReady = true;
        if (!remote && (down & (3u << 19))) action((down & (1u << 19)) ? 30 : 31);
    }
    Keys keys = defaults;
    int effect = 0;
    bool shell = true, autoLoad = true;
    fs::path settingsPath() const { return data / (current().id + L"-controls.bin"); }
    void saveSettings() {
        Bytes bytes(keys.begin(), keys.end());
        bytes.push_back(BYTE(effect));
        bytes.push_back(BYTE(shell));
        bytes.push_back(BYTE(autoLoad));
        bytes.push_back(1);
        if (game)
            game->setEffect(effect);
        write(settingsPath(), bytes);
    }
    void loadSettings() {
        pad = gamepad::Bindings(false);
        pad.load(padFile());
        keys = defaults;
        effect = 0;
        shell = autoLoad = true;
        try {
            auto bytes = read(settingsPath(), 20);
            if ((bytes.size() < 18 || bytes.size() > 20) || bytes[16] >= std::size(effects) ||
                bytes[17] > 1)
                return;
            for (int i = 0; i < 16; ++i)
                if (!assignable(bytes[i]) || std::count(bytes.begin(), bytes.begin() + 16, bytes[i]) != 1)
                    return;
            std::copy_n(bytes.begin(), 16, keys.begin());
            effect = bytes.size() < 20 && bytes[16] == 2   ? int(gba::Filter::CRT)
                     : bytes.size() < 20 && bytes[16] == 3 ? int(gba::Filter::LCD)
                                                           : bytes[16];
            shell = bytes[17] != 0;
            autoLoad = bytes.size() == 18 || bytes[18] != 0;
        } catch (...) {
        }
    }
    int selected = -1, offset = 0;
    vector<fs::path> games;
    vector<wstring> names;
    wstring status = L"添加 NDS 游戏，或直接拖入 .nds 或 ZIP 文件", notice;
    Worker runner, files;
    std::shared_ptr<Task> game, job;
    fs::path playing;
    bool remote = false, full = false, exiting = false;
    WINDOWPLACEMENT normal{sizeof(WINDOWPLACEMENT)};
    R display{};
    Pic shown;
    gba::GameInk ink;
    ComPtr<ID2D1Bitmap> bitmap;
    std::optional<qrcodegen::QrCode> qr;
    std::atomic<int> percent{-1};
    System current() const { return systems.front(); }
    fs::path choice() const {
        return selected >= 0 && selected < int(games.size()) ? games[selected] : fs::path{};
    }
    void refresh(fs::path focus = {}) {
        if (focus.empty())
            focus = choice();
        games.clear();
        names.clear();
        selected = -1;
        auto c = current();
        std::error_code ec;
        for (auto& f : fs::directory_iterator(c.folder(), ec)) {
            if (f.is_regular_file(ec) && c.accepts(f.path()))
                games.push_back(f.path());
        }
        std::sort(games.begin(), games.end());
        for (auto& p : games) {
            try {
                names.push_back(alias(p));
            } catch (...) {
                names.push_back(p.stem().wstring());
            }
            if (p == focus)
                selected = int(names.size() - 1);
        }
        if (selected < 0 && !games.empty())
            selected = 0;
        offset = std::clamp(offset, 0, std::max(0, int(games.size()) - rows()));
        redraw();
    }
    int rows() const { return std::max(1, int((v - 242) / 54)); }

    void drop() override {
        bitmap.Reset();
        shown.reset();
    }
    void fit(bool on) {
        if (on == full)
            return;
        full = on;
        if (on) {
            GetWindowPlacement(h, &normal);
            MONITORINFO mi{sizeof(mi)};
            GetMonitorInfo(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
            auto r = mi.rcMonitor;
            ShowWindow(h, SW_RESTORE);
            SetWindowPos(h, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_SHOWWINDOW);
        } else
            SetWindowPlacement(h, &normal);
        redraw();
    }
    void hide() override {
        if (game)
            game->stop = true;
        if (job)
            job->stop = true;
        exiting = true;
        Window::hide();
    }
    void finish() {
        exiting = true;
        if (game)
            game->stop = true;
        if (job)
            job->stop = true;
        runner.finish();
        files.finish();
        deliver();
        dispose();
    }
    void busy(bool forGame, std::function<void(Task&)> fn) {
        require(!(forGame ? game : job), L"请先完成当前操作");
        auto task = std::make_shared<Task>();
        if (forGame) {
            task->setEffect(effect);
            ink = {};
        }
        (forGame ? game : job) = task;
        SetTimer(h, 38, forGame || game ? 16 : 120, nullptr);
        (forGame ? runner : files).run([this, task, fn = std::move(fn), forGame] {
            bool failed = false;
            try {
                Apartment apartment(COINIT_MULTITHREADED);
                fn(*task);
            } catch (const wstring& e) {
                failed = true;
                task->report(e);
            } catch (...) {
                failed = true;
                task->report(L"操作失败，请检查文件、权限和网络");
            }
            post([this, task, forGame, failed] {
                if (exiting)
                    return;
                if (forGame) {
                    fit(false);
                    game.reset();
                    remote = false;
                    playing.clear();
                    drop();
                    status = failed ? task->status : L"已返回游戏库";
                } else {
                    job.reset();
                    qr.reset();
                    percent = -1;
                    status = task->stop ? L"已取消" : task->status;
                }
                if (!game && !job)
                    KillTimer(h, 38);
                if (!game)
                    refresh();
                else
                    redraw();
            });
        });
        redraw();
    }
    void paintGame(Canvas& g, R r) {
        Pic pic;
        int angle;
        {
            std::lock_guard lock(game->mutex);
            pic = game->frame;
            angle = game->rotation;
        }
        if (shell && !full && width(r) > 500 && height(r) > 210) {
            float grip = std::clamp(width(r) * .12f, 70.f, 146.f);
            float y = (r.top + r.bottom) / 2;
            g.fill(r, 0x54558d, 42);
            auto left = r.left + grip / 2, right = r.right - grip / 2, d = grip * .15f;
            g.fill(box(left - 2 * d, y - d * .65f, 4 * d, 1.3f * d), 0x191b34, 4);
            g.fill(box(left - d * .65f, y - 2 * d, 1.3f * d, 4 * d), 0x191b34, 4);
            for (int i = 0; i < 4; ++i) {
                float x = right + (i < 2 ? (i ? 1 : -1) * d * 1.28f : 0),
                      cy = y + (i >= 2 ? (i == 2 ? 1 : -1) * d * 1.28f : 0);
                g.fill(box(x - d * .8f, cy - d * .8f, d * 1.6f, d * 1.6f), 0x292a50, d);
                g.text(i == 0   ? L"B"
                       : i == 1 ? L"A"
                       : i == 2 ? L"Y"
                                : L"X",
                       box(x - d, cy - d, 2 * d, 2 * d), 0xe6e5ff, 12, true, true);
            }
            g.text(current().title, box(r.left, r.top, width(r), 27), 0xe6e5ff, 12, true, true);
            r = box(r.left + grip, r.top + 28, width(r) - 2 * grip, height(r) - 56);
        }
        g.fill(r, 0x060810, full ? 0.f : 12.f);
        if (!pic) {
            g.text(L"正在准备游戏…", r, 0xe7eaff, 18, true, true);
            return;
        }
        bool side = angle % 2 != 0;
        float scale = std::min(width(r) / (side ? pic->h : pic->w), height(r) / (side ? pic->w : pic->h));
        float x = (r.left + r.right) / 2, y = (r.top + r.bottom) / 2, ww = scale * pic->w,
              hh = scale * pic->h;
        display = box(x - ww / 2, y - hh / 2, ww, hh);
        if (shown != pic) {
            if (!shown || pic->w != shown->w || pic->h != shown->h)
                bitmap.Reset();
            if (bitmap)
                check(bitmap->CopyFromMemory(nullptr, pic->data.data(), pic->w * 4));
            shown = pic;
        }
        D2D1_MATRIX_3X2_F prev;
        g.t->GetTransform(&prev);
        if (angle)
            g.t->SetTransform(Matrix3x2F::Rotation(-90.f * angle, {x, y}));
        if (!bitmap)
            check(g.t->CreateBitmap(
                SizeU(pic->w, pic->h), pic->data.data(), pic->w * 4,
                BitmapProperties(PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)),
                &bitmap));
        g.t->DrawBitmap(bitmap.Get(), display, 1.f,
                        effect == 1 || effect == int(gba::Filter::Sharp)
                            ? D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
                            : D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
        if (game->recording) {
            auto dims = game->canvas.load();
            if (dims) {
                ink.cx = LOWORD(dims);
                ink.cy = HIWORD(dims);
                ink.area = display;
                if (ink.preview)
                    g.bitmap(*ink.preview, ink.bitmap, display);
            }
        } else
            ink = {};
        g.t->SetTransform(prev);
    }
    void paintLibrary(Canvas& g) {
        auto c = current();
        auto scroll = [&](float x, float y, float length, int total, int visible, int at) {
            if (total > visible)
                g.fill(box(x, y + length * at / total, 4, length * visible / total), pal.line, 2);
        };
        g.fill(box(18, 118, w - 36, v - 177), pal.panel, 14);
        g.text(c.title + L" 游戏库", box(40, 124, w - 346, 44), pal.ink, 18, true);
        g.text(std::format(L"{} 款游戏", games.size()), box(w - 253, 125, 100, 42), pal.sub, 13, false,
               true);
        button(g, 19, box(w - 157, 127, 123, 36), Icon::Folder, false, L"打开目录");
        if (games.empty()) {
            float mid = (v + 60) / 2;
            g.glyph(Icon::Grid, box(w / 2 - 24, mid - 76, 48, 48), pal.accent, 38);
            g.text(L"添加第一款 " + c.title + L" 游戏", box(32, mid - 13, w - 64, 38), pal.ink, 20, true,
                   true);
            g.text(L"拖入文件，或从电脑和下载链接添加", box(32, mid + 26, w - 64, 34), pal.sub, 14, false,
                   true);
            button(g, 1, box(w / 2 - 72, mid + 80, 144, 42), Icon::Open, false, L"添加游戏", true);
        } else {
            for (int i = offset; i < std::min(int(games.size()), offset + rows()); i++) {
                float y = 172 + 54.f * (i - offset);
                R row = box(30, y, w - 64, 51);
                auto hit = row;
                if (i == selected)
                    hit.right = w - 201;
                buttons.emplace_back(1000 + i, hit);
                if (i == selected || hot == 1000 + i)
                    g.fill(row, i == selected ? pal.soft : pal.hover, 9);
                g.glyph(Icon::Document, box(40, y + 7, 34, 36), i == selected ? pal.accent : pal.sub, 20);
                g.text(names[i], box(84, y + 2, w - 292, 26), pal.ink, 15, true);
                g.text(games[i].filename().wstring(), box(84, y + 26, w - 292, 20), pal.sub, 12);
                if (i == selected) {
                    button(g, 2, box(w - 196, y + 7, 96, 37), Icon::Launch, false, L"启动", true);
                    button(g, 17, box(w - 89, y + 7, 44, 37), Icon::More);
                }
            }
            scroll(w - 29, 172, v - 243, int(games.size()), rows(), offset);
        }
    }
    void paint(Canvas& g) override {
        if (full && game) {
            paintGame(g, box(0, 0, w, v));
            if (auto info = game->codes.status(); !info.empty()) {
                auto badge = box((w - 256) / 2, v - 37, 256, 32);
                g.fill(badge, 0, 8, .65f);
                g.text(info, badge, 0xffffff, 14, true, true);
            }
            return;
        }
        header(g, Icon::Grid, brand);
        button(g, 88, box(206, 10, 86, 38), Icon::Info, false, L"关于");
        supportButton(*this, g, 89, box(298, 10, 84, 38));
        if (w > 830)
            g.text(game ? playing.filename().wstring() : L"游戏库", box(395, 0, w - 690, 58), pal.sub, 13,
                   false, true);
        button(g, 52, box(w - 268, 10, 118, 38), Icon::Document, false, L"发送文件");
        button(g, 14, box(w - 134, 10, 38, 38), IsZoomed(h) ? Icon::Restore : Icon::Maximize);
        float unit = std::min(108.f, (w - 178) / 7);
        auto control = [&](int n) { return box(152 + n * unit, 68, unit - 3, 38); };
        float x = w - 18 - unit * 4;
        auto tool = [&](int n) { return box(x + n * unit, 68, unit - 3, 38); };
        if (!game) {
            button(g, 1, box(18, 68, 128, 38), Icon::Open, false, L"添加游戏", true);
            button(g, 53, control(0), Icon::Download, false, L"导入");
            button(g, 6, control(1), Icon::Grid, false, L"加入观战");
            button(g, 7, tool(3), Icon::More, false, L"更多");
            paintLibrary(g);
        } else {
            button(g, 8, box(18, 68, 128, 38), Icon::Prev, false, L"返回游戏库", true);
            button(g, 9, control(0), 0, game->paused, game->paused ? L"继续游戏" : L"暂停游戏");
            button(g, 10, control(1), 0, game->speed > 1, to_wstring(game->speed.load()) + L" 倍速");
            button(g, 11, control(2), 0, game->mute, game->mute ? L"已静音" : L"声音开");
            button(g, 12, tool(2), Icon::More, false, game->recording ? L"录制中" : L"游戏菜单");
            button(g, 15, tool(3), Icon::Fit, false, L"沉浸 F11");
            paintGame(g, box(18, 118, w - 36, v - 177));
        }
        g.line({x - 8, 76}, {x - 8, 98}, pal.line);
        if (!remote || !game) {
            button(g, 50, tool(0), Icon::Star, false, L"金手指");
            button(g, 51, tool(1), Icon::Keyboard, false, L"按键宏");
        }
        if (!game || remote)
            button(g, 13, tool(game ? 1 : 2), 0, false, L"按键映射");
        auto active = job ? job : game;
        wstring line = status;
        if (active) {
            std::lock_guard lock(active->mutex);
            line = active->status;
            auto info = active->codes.status();
            if (!info.empty())
                line = info;
            if (active->recording) {
                auto seconds = active->seconds.load();
                line = std::format(L"● {:02}:{:02}    {}", seconds / 60, seconds % 60, line);
            }
        }
        if (percent >= 0)
            line = L"下载最新版 · " + to_wstring(percent) + L"%";
        g.text(line, box(24, v - 53, w - (job ? 164 : 48), 44), pal.sub, 14);
        if (job)
            button(g, 16, box(w - 126, v - 50, 105, 38), Icon::Close, false, L"取消");
        if (qr) {
            g.fill(box(0, 0, w, v), 0, 0, .5f);
            buttons.clear();
            float x = (w - 412) / 2, y = (v - 470) / 2;
            g.fill(box(x, y, 412, 470), pal.panel, 16);
            g.text(L"手机传输 · " + current().title, box(x + 20, y + 12, 320, 40), pal.ink, 18, true);
            button(g, 16, box(x + 354, y + 14, 38, 38), Icon::Close);
            int n = qr->getSize();
            float unit = floorf(292 * dpi / (n + 8)) / dpi;
            float start = roundf((w - n * unit) * dpi / 2) / dpi,
                  top = roundf((y + 200 - n * unit / 2) * dpi) / dpi;
            g.fill(box(start - 4 * unit, top - 4 * unit, (n + 8) * unit, (n + 8) * unit), 0xffffff);
            for (int j = 0; j < n; j++)
                for (int i = 0; i < n; i++)
                    if (qr->getModule(i, j))
                        g.fill(box(start + i * unit, top + j * unit, unit, unit), 0);
            g.text(L"手机打开汽水NDS模拟器 → 扫码接收数据", box(x + 10, y + 354, 392, 30), pal.ink, 14, true,
                   true);
            g.text(line, box(x + 20, y + 390, 372, 64), pal.sub, 13, false, true, true);
        }
    }
    void send(System c, fs::path path) {
        require(!job, L"请先完成当前传输");
        auto addresses = ips();
        std::wistringstream input(addresses);
        vector<Option> items;
        wstring ip;
        while (input >> ip)
            items.push_back({int(items.size() + 1), ip, Icon::Monitor});
        require(!items.empty(), L"请先连接局域网");
        int pick = items.size() == 1 ? 1 : popupMenu(h, items, L"选择手机所在的局域网");
        if (!pick)
            return;
        auto pin = std::format("{:08}", std::uniform_int_distribution<int>(0, 99999999)(rng));
        auto code = "sodagame://v2/" + utf8(items[pick - 1].name) + "/" + pin + "/" + utf8(c.id) +
                    (path.empty() ? "/put" : "/get");
        qr.emplace(qrcodegen::QrCode::encodeText(code.c_str(), qrcodegen::QrCode::Ecc::MEDIUM));
        busy(false, [=](Task& t) { transfer(t, c, path, pin); });
    }
    std::random_device rng;
    void add(vector<fs::path> paths) {
        if (paths.empty())
            return;
        if (paths.size() == 1 && gba::openApk(paths.front()))
            return;
        require(!game, L"请先返回游戏库");
        auto c = current();
        busy(false, [=](Task& t) {
            for (auto& p : paths)
                install(t, c, p, {}, {});
        });
    }
    void clear(bool all) {
        auto file = choice();
        if (!all && file.empty())
            return;
        vector<fs::path> list;
        static const std::wregex pattern(LR"(^(.+)-(?:\d{6}|\d{8})-\d{6}(?:-\d{3})?\.png$)");
        for (auto& c : systems) {
            if (!all && c.id != current().id)
                continue;
            auto folder = data / c.id / L"pictures";
            std::error_code ec;
            if (GetFileAttributesW(folder.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT)
                continue;
            for (auto& f : fs::directory_iterator(folder, ec)) {
                if (!f.is_regular_file(ec) ||
                    GetFileAttributesW(f.path().c_str()) & FILE_ATTRIBUTE_REPARSE_POINT)
                    continue;
                auto name = f.path().filename().wstring();
                std::wsmatch m;
                if (std::regex_match(name, m, pattern) &&
                    (all || lower(m[1].str()) == lower(file.stem().wstring())))
                    list.push_back(f.path());
            }
        }
        require(!list.empty(), L"没有可清除的截图");
        if (confirm(h,
                    std::format(L"清除{}的 {} 张截图？存档和录像会保留。",
                                all ? L"全部 NDS 游戏" : file.stem().wstring(), list.size()),
                    L"清除")) {
            int n = 0;
            for (auto& f : list)
                n += DeleteFileW(f.c_str()) != 0;
            status = std::format(L"已清除 {} / {} 张截图", n, list.size());
        }
    }
    void about(HWND owner) {
        int choice = popupMenu(owner, {{90, L"下载最新版", Icon::Download}, {89, L"打赏", Icon::Star}},
                               L"v" LITEBOX_VERSION_TEXT L"     制作日期  " SODA_DATE);
        if (choice == 89)
            showSupport(owner);
        if (choice == 90)
            action(90);
    }
    void execute(int id) {
        auto c = current();
        auto p = choice();
        if (id >= 1000) {
            selected = id - 1000;
            return;
        }
        switch (id) {
        case 1: {
            auto f = selectFile(h, c);
            if (!f.empty())
                add({f});
            break;
        }
        case 2:
            if (!p.empty() && !game && !job) {
                playing = p;
                remote = false;
                busy(true, [=, resume = autoLoad](Task& t) {
                    t.autoLoad = resume;
                    play(t, c, p);
                });
            }
            break;
        case 3:
        case 25: {
            auto path = id == 25 ? p : fs::path{};
            auto url = ask(h, id == 25 ? L"从原始URL更新" : L"从链接下载",
                           L"输入 " + c.title + L" 游戏或单游戏 ZIP 直链，建议使用 HTTPS。",
                           path.empty() ? L"" : original(path));
            if (url && !url->empty() &&
                (path.empty() ||
                 confirm(h, L"更新 " + p.filename().wstring() + L"？保存文件名和存档。", L"更新")))
                busy(false, [=](Task& t) { install(t, c, {}, *url, path); });
            break;
        }
        case 4: {
            auto file = selectFile(h, c.zip());
            if (!file.empty())
                add({file});
            break;
        }
        case 5:
            action(popupMenu(h,
                             {{18, L"发送 APK", Icon::Document},
                              {20, L"发送 ROM", Icon::Monitor},
                              {21, L"接收 ROM", Icon::Download},
                              {22, L"发送 ZIP", Icon::Folder},
                              {23, L"接收 ZIP", Icon::Download}},
                             L"手机传输 · " + c.title));
            break;
        case 6:
            if (auto addr =
                    ask(h, L"加入观战 · " + c.title, L"输入对方显示的局域网 IP、端口和八位邀请码")) {
                remote = true;
                playing.clear();
                busy(true, [=](Task& t) { join(t, c, *addr); });
            }
            break;
        case 7:
            action(popupMenu(h,
                             {{13, L"按键映射", Icon::Keyboard},
                              {34, L"显示滤镜", Icon::Palette},
                              {39, L"自动读取最近快存", Icon::History, L"", autoLoad},
                              {35, L"掌机外壳", Icon::Monitor, L"", shell},
                              {26, L"清空全部截图", Icon::Trash},
                              {27, L"切换明暗主题", Icon::Palette},
                              {88, L"关于", Icon::Info}},
                             brand));
            break;
        case 8:
            if (game)
                game->stop = true;
            break;
        case 9:
            if (game && !remote)
                game->paused = !game->paused;
            break;
        case 10:
            if (game && !remote && !game->recording)
                game->speed = game->speed == 8 ? 1 : game->speed * 2;
            break;
        case 11:
            if (game)
                game->mute = !game->mute;
            break;
        case 12:
            if (game && remote) {
                action(popupMenu(h,
                                 {{13, L"按键映射", Icon::Keyboard},
                                  {34, L"显示滤镜", Icon::Palette},
                                  {35, L"掌机外壳", Icon::Monitor, L"F5", shell},
                                  {15, L"沉浸模式", Icon::Fit, L"F11", full}},
                                 L"局域网观战"));
                break;
            }
            if (game)
                action(popupMenu(
                    h,
                    {{37, L"存档槽位 · " + to_wstring(game->slot.load()), Icon::Grid},
                     {30, L"即时存档", Icon::Save, L"F2"},
                     {31, L"读取存档", Icon::History, L"F4"},
                     {32, L"保存截图", Icon::Capture},
                     {49, game->hosting ? L"管理局域网会话" : L"局域网观战", Icon::Grid},
                     {48, game->recording ? L"录像与标记 · 录制中" : L"录像与分享", Icon::Capture},
                     {13, L"按键映射", Icon::Keyboard},
                     {34, L"显示滤镜", Icon::Palette, L"F3"},
                     {35, L"掌机外壳", Icon::Monitor, L"F5", shell},
                     {15, L"沉浸模式", Icon::Fit, L"F11", full},
                     {20, L"发送当前游戏", Icon::Monitor},
                     {33, L"复位", Icon::Refresh}},
                    L"游戏菜单"));
            break;
        case 13: {
            KeyEditor editor;
            editor.pad = &pad;
            editor.padFile = padFile();
            editor.draft = keys;
            if (game)
                game->mask = 0;
            if (editor.run(h, L"按键映射", 630, 418) == 1) {
                keys = editor.draft;
                saveSettings();
                status = L"按键映射已保存";
            }
            break;
        }
        case 34: {
            vector<Option> choices;
            for (int i = 0; i < int(std::size(effects)); ++i)
                choices.push_back({i + 1, effects[i], Icon::Palette, L"", effect == i});
            int pick = popupMenu(h, choices, L"显示滤镜");
            if (pick) {
                effect = pick - 1;
                saveSettings();
            }
            break;
        }
        case 35:
            shell = !shell;
            saveSettings();
            break;
        case 36:
            effect = (effect + 1) % int(std::size(effects));
            if (game)
                game->report(wstring(L"滤镜 · ") + effects[effect]);
            saveSettings();
            break;
        case 14:
            ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE);
            break;
        case 15:
            if (game)
                fit(!full);
            break;
        case 16:
            if (job)
                job->stop = true;
            break;
        case 17:
            if (!p.empty()) {
                vector<Option> options{{2, L"启动游戏", Icon::Launch},
                                       {24, L"修改显示名", Icon::Edit, L"F2"},
                                       {20, L"发送 ROM", Icon::Document},
                                       {28, L"清除截图", Icon::Trash}};
                if (!original(p).empty())
                    options.push_back({25, L"从原始URL更新", Icon::Download});
                action(contextMenu(h, options, alias(p)));
            }
            break;
        case 18:
            gba::shareApk(h, data);
            break;
        case 19:
            ShellExecuteW(h, L"open", dir(c.folder()).c_str(), nullptr, nullptr, SW_SHOW);
            break;
        case 20:
        case 22: {
            auto channel = id == 22 ? c.zip() : c;
            auto file = id == 20 ? (game ? playing : p) : fs::path{};
            if (file.empty())
                file = selectFile(h, channel);
            if (!file.empty())
                send(channel, file);
            break;
        }
        case 21:
        case 23:
            send(id == 21 ? c : c.zip(), {});
            break;
        case 24:
            if (!p.empty())
                if (auto name =
                        ask(h, L"修改显示名", L"留空恢复文件名。游戏和存档文件不会改名。", alias(p))) {
                    renameGame(p, *name);
                    refresh(p);
                }
            break;
        case 26:
        case 28:
            clear(id == 26);
            break;
        case 27:
            theme = isDark() ? 1 : 2;
            setTheme();
            break;
        case 37:
            if (game && !remote) {
                vector<Option> choices;
                for (int i = 1; i <= 9; ++i)
                    choices.push_back({i, L"槽位 " + to_wstring(i), Icon::Save, L"", game->slot == i});
                if (int selectedSlot = popupMenu(h, choices, L"选择即时存档槽位"))
                    game->slot = selectedSlot;
            }
            break;
        case 30:
            if (game)
                game->save = game->slot.load();
            break;
        case 31:
            if (game)
                game->load = game->slot.load();
            break;
        case 52:
            action(popupMenu(h, {{18, L"发送 APK", Icon::Document}, {20, L"发送 ROM", Icon::Monitor}},
                             L"发送文件"));
            break;
        case 53:
            action(popupMenu(h,
                             {{3, L"从链接下载", Icon::Download},
                              {4, L"本地 ZIP", Icon::Folder},
                              {5, L"手机传输", Icon::Monitor}},
                             L"导入游戏"));
            break;
        case 50:
        case 51:
            if (!game) {
                showNotice(L"请先打开游戏", false);
                break;
            }
            if (auto active = game; active && !remote) {
                bool prior = active->paused.exchange(true);
                Finally restore{[&] { active->paused = prior; }};
                active->codes.show(h, nullptr, id == 51);
            }
            break;
        case 49:
            if (game && !remote) {
                if (game->hosting) {
                    wstring info;
                    {
                        std::lock_guard lock(game->mutex);
                        info = game->invitation;
                    }
                    if (popupMenu(h, {{1, L"结束会话", Icon::Close}}, info) == 1)
                        game->closeRoom();
                    break;
                }
                require(game->rate != 0, L"请等待游戏音频初始化");
                vector<Option> modes{{1, L"只允许观看", Icon::Monitor}};
                auto mode = popupMenu(h, modes, L"仅在可信局域网中使用");
                if (!mode)
                    break;
                std::wistringstream addresses(ips());
                vector<Option> options;
                wstring address;
                while (addresses >> address)
                    options.push_back({int(options.size() + 1), address, Icon::Monitor});
                require(!options.empty(), L"请连接局域网");
                int pick = options.size() == 1 ? 1 : popupMenu(h, options, L"选择局域网");
                if (!pick)
                    break;
                game->viewer = mode == 1;
                host(*game, c, options[pick - 1].name,
                     std::uniform_int_distribution<DWORD>(10000000, 99999999)(rng));
            }
            break;
        case 48:
            if (game && !remote) {
                vector<Option> options{
                    {38, game->recording ? L"停止录制" : L"录制游戏与原声", Icon::Capture, L"F6"}};
                if (game->recording)
                    options.push_back({45, L"画笔、箭头与矩形", Icon::Edit});
                else {
                    options.push_back({40, L"同时录制麦克风", Icon::Monitor, L"", game->mic.load()});
                    options.push_back(
                        {44, L"录制按键操作条", Icon::Keyboard, L"", game->showInputs.load()});
                    options.push_back({47, L"读取录像起点", Icon::History});
                }
                options.push_back({46, game->recording ? L"停止并导出 ZIP" : L"导出 ZIP · 游戏、存档与录像",
                                   Icon::Folder});
                action(popupMenu(h, options, L"录像与分享"));
            }
            break;
        case 44:
            if (game && !remote && !game->recording)
                game->showInputs = !game->showInputs;
            break;
        case 45:
            if (game && game->recording) {
                int choice = popupMenu(
                    h,
                    {{20, L"矩形"}, {21, L"箭头"}, {22, L"画笔"}, {23, L"清空标记"}, {24, L"返回游戏操作"}},
                    L"录像标记");
                if (choice == 23) {
                    ink = {};
                    game->marks.store(nullptr);
                } else if (choice)
                    ink.tool = choice == 24 ? 0 : choice;
                game->touch = UINT_MAX;
            }
            break;
        case 46:
            if (game && !remote) {
                if (game->recording)
                    game->recording = false;
                game->exportZip = true;
            }
            break;
        case 47:
            if (game && !remote && !game->recording &&
                confirm(h, L"读取最近录像起点，将替换当前进度。", L"读取"))
                game->replay = true;
            break;
        case 40:
            if (game && !remote && !game->recording)
                game->mic = !game->mic;
            break;
        case 39:
            autoLoad = !autoLoad;
            saveSettings();
            break;
        case 38:
            if (game && !remote) {
                game->speed = 1;
                ink = {};
                game->marks.store(nullptr);
                game->recording = !game->recording;
                if (game->recording)
                    game->paused = false;
            }
            break;
        case 32:
            if (game)
                game->shot = true;
            break;
        case 33:
            if (game && confirm(h, L"重新启动游戏？未保存的进度将丢失。", L"复位"))
                game->reset = true;
            break;
        case 88:
            about(h);
            break;
        case 90:
            busy(false, [this](Task& t) {
                PWSTR desktop{};
                check(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desktop));
                Finally release{[&] { CoTaskMemFree(desktop); }};
                auto f = sodaUpdate::downloadProduct(brand, desktop, percent);
                t.report(L"已下载至桌面 · " + f.filename().wstring());
            });
            break;
        default:
            ToolWindow::action(id);
        }
    }
    void action(int id) override {
        try {
            execute(id);
        } catch (const wstring& error) {
            status = error;
            showNotice(error, true);
        } catch (...) {
            status = L"操作失败，请检查文件权限";
        }
        redraw();
    }
    bool key(UINT k) override {
        if (qr) {
            if (k == VK_ESCAPE)
                action(16);
            return true;
        }
        if (game) {
            if (k == VK_ESCAPE)
                action(full ? 15 : 8);
            else if (k == VK_F1)
                action(12);
            else if (k == VK_F2)
                action(30);
            else if (k == VK_F3)
                action(36);
            else if (k == VK_F7 || k == VK_F8) {
                if (!remote)
                    game->rapid.fetch_or(k == VK_F7 ? 256u : 1u);
            } else if (k == VK_F6)
                action(38);
            else if (k == VK_F5)
                action(35);
            else if (k == VK_F11)
                action(15);
            else if (k == VK_F4)
                action(31);
            else if (k == VK_SPACE)
                action(9);
            else
                for (int i = 0; i < 16; i++)
                    if (k == unsigned(keys[i]))
                        game->mask.fetch_or(1u << i);
            return true;
        }
        if (k == VK_F2)
            action(24);
        else if (k == VK_RETURN)
            action(2);
        else if (k == VK_UP || k == VK_DOWN) {
            if (!games.empty()) {
                selected = std::clamp(selected + (k == VK_UP ? -1 : 1), 0, int(games.size()) - 1);
                offset = std::clamp(offset, std::max(0, selected - rows() + 1), selected);
                redraw();
            }
        } else
            return false;
        return true;
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_KEYDOWN && game && !remote && !qr && (GetKeyState(VK_CONTROL) & 0x8000)) {
            if (a == 'M' || a == 'G') {
                if (!(b & (1LL << 30)))
                    action(a == 'M' ? 51 : 50);
                return 0;
            }
            if (!(b & (1LL << 30)) && game->codes.shortcut(UINT(a)))
                return 0;
        }
        if (m == WM_TIMER && a == 38) {
            pollPad();
            redraw();
            return 0;
        }
        if (m == WM_CAPTURECHANGED)
            ink.dragging = false;
        if (m == WM_KILLFOCUS && game) {
            padReady = false;
            game->physical = 0;
            game->port = XUSER_MAX_COUNT;
            game->mask = 0;
            game->touch = UINT_MAX;
            game->rapid = 0;
        }
        if (m == WM_KEYUP && game && (a == VK_F7 || a == VK_F8))
            game->rapid.fetch_and(~(a == VK_F7 ? 256u : 1u));
        if (m == WM_KEYUP && game)
            for (int i = 0; i < 16; i++)
                if (a == keys[i])
                    game->mask.fetch_and(~(1u << i));
        if (m == WM_SYSKEYDOWN && a == VK_RETURN) {
            action(15);
            return 0;
        }
        if (m == WM_MOUSEWHEEL && !game && !qr) {
            int d = GET_WHEEL_DELTA_WPARAM(a) > 0 ? -3 : 3;
                offset = std::clamp(offset + d, 0, std::max(0, int(games.size()) - rows()));
            redraw();
            return 0;
        }
        P p{GET_X_LPARAM(b) / dpi, GET_Y_LPARAM(b) / dpi};
        if (m == WM_RBUTTONUP && !game && !qr && at(p) >= 1000) {
            selected = at(p) - 1000;
            action(17);
            return 0;
        }
        if (m == WM_LBUTTONDBLCLK && !game && !qr && at(p) >= 1000) {
            selected = at(p) - 1000;
            action(2);
            return 0;
        }
        if (game && !qr) {
            if (game->recording && game->canvas && ink.tool && !remote &&
                (m == WM_LBUTTONDOWN || m == WM_MOUSEMOVE || m == WM_LBUTTONUP)) {
                P point = p;
                int angle;
                {
                    std::lock_guard lock(game->mutex);
                    angle = game->rotation;
                }
                if (angle)
                    point = Matrix3x2F::Rotation(90.f * angle, {(display.left + display.right) / 2,
                                                                (display.top + display.bottom) / 2})
                                .TransformPoint(p);
                if (m == WM_LBUTTONDOWN && hit(display, point) && !at(p)) {
                    ink.start = ink.mapPoint(point);
                    ink.dragging = true;
                    SetCapture(h);
                }
                if (ink.dragging) {
                    ink.draw(ink.mapPoint(point));
                    game->marks.store(ink.preview);
                    if (m == WM_LBUTTONUP) {
                        ink.committed = ink.preview;
                        ink.dragging = false;
                        ReleaseCapture();
                    }
                    redraw();
                    return 0;
                }
            }
            if (m == WM_LBUTTONUP)
                game->touch = UINT_MAX;
            if ((m == WM_LBUTTONDOWN || (m == WM_MOUSEMOVE && (a & MK_LBUTTON))) && hit(display, p) &&
                width(display) > 0 && height(display) > 0) {
                int x = int((p.x - display.left) / width(display) * 65534) - 32767,
                    y = int((p.y - display.top) / height(display) * 65534) - 32767;
                game->touch = MAKELONG(short(x), short(y));
            }
        }
        if (m == WM_DROPFILES) {
            HDROP d = (HDROP)a;
            Finally done{[&] { DragFinish(d); }};
            vector<fs::path> paths;
            for (UINT i = 0; i < DragQueryFileW(d, UINT_MAX, nullptr, 0); i++) {
                wstring path(32768, 0);
                path.resize(DragQueryFileW(d, i, path.data(), UINT(path.size())));
                paths.emplace_back(path);
            }
            try {
                add(paths);
            } catch (...) {
                status = L"无法导入文件";
            }
            return 0;
        }
        if (full && m == WM_NCHITTEST)
            return HTCLIENT;
        return ToolWindow::event(m, a, b);
    }
};
} // namespace
#ifdef SODA_CHECKS
void checkControlProfiles() {
    Library ui;
    require(!resource(102).empty() && !resource(103).empty() && !resource(111).empty());
    require(assignable('Z') && !assignable(VK_F11) && !assignable(VK_SPACE));
    ui.keys[0] = 'K';
    ui.effect = 3;
    ui.shell = false;
    ui.saveSettings();
    ui.loadSettings();
    require(ui.keys[0] == 'K' && ui.effect == 3 && !ui.shell);
    ui.game = std::make_shared<Task>();
    ui.key('K');
    require(ui.game->mask == 1);
    XINPUT_GAMEPAD input{};
    input.wButtons = XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_BACK |
                     XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB;
    auto bits = gamepad::decode(input);
    require(bits == 240);
    gamepad::Bindings gbaPad(true);
    require(gbaPad.map(bits) == 12);
    gbaPad.assign(13, 6);
    gbaPad.assign(14, 7);
    require(gbaPad.map(bits) == (12 | (3u << 13)));
    ui.game->physical = ui.pad.map(bits);
    require(ui.game->inputMask() == (13 | (3u << 14)));
    ui.event(WM_KILLFOCUS, 0, 0);
    require(ui.game->inputMask() == 0);
    ui.key('K');
    ui.key(VK_F7);
    require(ui.game->rapid == 256);
    ui.event(WM_KEYUP, VK_F7, 0);
    require(!ui.game->rapid);
    ui.event(WM_KEYUP, 'K', 0);
    require(ui.game->mask == 0);
}
#endif
int launch(int argc, LPWSTR* argv) {
    Library ui;
    try {
        migrateNames();
    } catch (...) {
    }
    ui.loadSettings();
    ui.refresh();
    ui.open(0, brand, 1100, 730);
    DragAcceptFiles(ui.h, TRUE);
    Finally finish{[&] {
        ui.finish();
    }};
    if (argc > 1) {
        vector<fs::path> paths;
        for (int i = 1; i < argc; i++)
            paths.push_back(fs::absolute(argv[i]));
        ui.add(paths);
    }
    MSG msg{};
    while (IsWindowVisible(ui.h) && GetMessage(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return 0;
}
} // namespace soda
