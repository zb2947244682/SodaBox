#include "base.h"
#include "support.h"
#include "app_update.h"
#include "support_codes.h"
#include "../release.h"
namespace sodaUpdate {
wstring downloadToDesktop(bool rapid, std::atomic<int>& percent);
}
const wchar_t* panelBrand = L"汽水盒子";

int Panel::run(HWND parent, const wchar_t* title, float cx, float cy, bool isMenu) {
    owner = parent;
    transient = isMenu;
    const bool floating = isMenu || (owner && (GetWindowLongPtr(owner, GWL_EXSTYLE) & WS_EX_TOPMOST));
    auto order = floating ? HWND_TOPMOST : HWND_TOP;
    create(title, WS_POPUP | WS_CLIPCHILDREN, WS_EX_TOOLWINDOW | (floating ? WS_EX_TOPMOST : 0));
    if (owner)
        SetWindowLongPtr(h, GWLP_HWNDPARENT, LONG_PTR(owner));
    POINT anchor{};
    GetCursorPos(&anchor);
    RECT hostRect{};
    // A transient choice list still belongs in the application window. Only
    // context menus and tray popups without a visible owner follow the pointer.
    bool center = !anchorAtCursor && owner && IsWindowVisible(owner) && !IsIconic(owner) &&
                  GetWindowRect(owner, &hostRect) && !IsRectEmpty(&hostRect);
    MONITORINFO mi{sizeof(mi)};
    auto monitor = center ? MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST)
                          : MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    GetMonitorInfo(monitor, &mi);
    auto r = mi.rcWork;
    if (center) {
        RECT visible{};
        if (!IntersectRect(&visible, &r, &hostRect))
            visible = r;
        anchor = {(visible.left + visible.right) / 2, (visible.top + visible.bottom) / 2};
    }
    SetWindowPos(h, order, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    dpi = GetDpiForWindow(h) / 96.f;
    LONG px = std::min(lround(cx * dpi), r.right - r.left),
         py = std::min(lround(cy * dpi), r.bottom - r.top);
    auto x = std::clamp(anchor.x - (isMenu && !center ? 0 : px / 2), r.left, r.right - px);
    auto y = std::clamp(anchor.y - (isMenu && !center ? 0 : py / 2), r.top, r.bottom - py);
    SetWindowPos(h, order, x, y, px, py, SWP_NOACTIVATE);
    DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(h, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    auto earlier = std::exchange(activePanel, h);
    bool disable = parent && !isMenu && IsWindowEnabled(parent);
    HWND focus = GetFocus();
    Finally restore{[&] {
        bool foreground = GetForegroundWindow() == h;
        activePanel = earlier;
        if (disable && IsWindow(parent))
            EnableWindow(parent, TRUE);
        Window::hide();
        if (foreground && parent && IsWindowVisible(parent)) {
            SetForegroundWindow(parent);
            SetFocus(IsWindowVisible(focus) ? focus : parent);
        }
    }};
    if (disable)
        EnableWindow(parent, FALSE);
    if (isMenu) {
        BOOL disableTransitions = TRUE;
        DwmSetWindowAttribute(h, DWMWA_TRANSITIONS_FORCEDISABLED, &disableTransitions,
                              sizeof(disableTransitions));
        setTheme();
        fade = 1;
        ShowWindow(h, SW_SHOW);
        SetForegroundWindow(h);
        SetFocus(h);
    } else
        present();
    UpdateWindow(h);
    MSG msg{};
    while (!finished) {
        int status = GetMessage(&msg, nullptr, 0, 0);
        if (status <= 0) {
            if (!status)
                PostQuitMessage(int(msg.wParam));
            break;
        }
        if (isMenu && !snipOverlay && msg.hwnd != h &&
            (msg.message == WM_LBUTTONDOWN || msg.message == WM_RBUTTONDOWN ||
             msg.message == WM_NCLBUTTONDOWN))
            break;
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return result;
}
LRESULT Panel::event(UINT m, WPARAM a, LPARAM b) {
    if (m == switchShortcut) {
        // Some panels can decline WM_CLOSE. Never replay into the same modal loop.
        if (!finished && activePanel == h && !snipOverlay) {
            SendMessage(h, WM_CLOSE, 0, 0);
            if (finished)
                PostMessage(hub, WM_HOTKEY, a, b);
        }
        return 0;
    }
    if (m == WM_ACTIVATE && LOWORD(a) == WA_INACTIVE && transient && !snipOverlay) {
        hide();
        return 0;
    }
    if (m == WM_KEYDOWN && a == VK_ESCAPE) {
        hide();
        return 0;
    }
    if (!transient && m == WM_NCHITTEST) {
        POINT pt{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
        ScreenToClient(h, &pt);
        if (pt.y < 52 * dpi && pt.x < (w - 60) * dpi && !at({pt.x / dpi, pt.y / dpi}))
            return HTCAPTION;
    }
    if (m == WM_NCRBUTTONUP || m == WM_NCRBUTTONDOWN)
        return 0;
    return Window::event(m, a, b);
}
namespace {
struct Menu final : Panel {
    const vector<Option>& items;
    wstring title;
    int current = -1;
    float scroll = 0;
    float top() const { return title.empty() ? 8.f : 40.f; }
    float offset(int index) const {
        float y = 0;
        for (int i = 0; i < index; ++i)
            y += items[i].id ? 36.f : 11.f;
        return y;
    }
    float extent() const { return std::max(0.f, offset(int(items.size())) - (v - top() - 8)); }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_MOUSEWHEEL) {
            scroll = std::clamp(scroll - GET_WHEEL_DELTA_WPARAM(a) * .6f, 0.f, extent());
            hot = 0;
            redraw();
            return 0;
        }
        return Panel::event(m, a, b);
    }
    Menu(const vector<Option>& values, const wstring& heading) : items(values), title(heading) {}
    void paint(Canvas& g) override {
        g.fill(box(0, 0, w, v), pal.panel);
        float y = 8;
        if (!title.empty()) {
            g.text(title, box(19, y, w - 38, 30), pal.sub, 12, true);
            y += 32;
        }
        scroll = std::min(scroll, extent());
        y -= scroll;
        g.t->PushAxisAlignedClip({0, top(), w, v - 8}, D2D1_ANTIALIAS_MODE_ALIASED);
        for (int i = 0; i < int(items.size()); ++i) {
            auto& row = items[i];
            if (!row.id) {
                g.fill(box(18, y + 5, w - 36, 1), pal.line);
                y += 11;
                continue;
            }
            R area = box(7, y, w - 14, 36);
            bool active = hot ? hot == i + 1 : current == i;
            if (y + 36 > top() && y < v - 8)
                buttons.emplace_back(
                    i + 1, R{area.left, std::max(y, top()), area.right, std::min(v - 8, area.bottom)});
            if (active || down == i + 1)
                g.fill(area, down == i + 1 ? pal.soft : pal.hover, 8);
            auto ink = row.danger   ? (pal.bg == day.bg ? 0xc7324d : 0xff8496)
                       : row.chosen ? pal.accent
                                    : pal.ink;
            if (row.icon || row.chosen)
                g.glyph(row.chosen ? Icon::Check : row.icon, box(13, y, 30, 36), ink);
            g.text(row.name, box(48, y, w - (row.shortcut.empty() && !row.submenu ? 66 : 161), 36), ink, 13,
                   row.chosen);
            if (row.submenu) {
                g.text(row.shortcut, box(w - 118, y, 88, 36), pal.sub, 12, false, true);
                g.glyph(Icon::Next, box(w - 39, y, 24, 36), pal.sub);
            } else
                g.text(row.shortcut, box(w - 117, y, 106, 36), pal.sub, 12, false, true);
            y += 36;
        }
        g.t->PopAxisAlignedClip();
        if (extent() > 0) {
            float track = v - top() - 8, thumb = track * track / (extent() + track);
            g.fill(box(w - 6, top() + (track - thumb) * scroll / extent(), 3, thumb), pal.sub, 1.5f, .55f);
        }
        g.stroke(box(.5f, .5f, w - 1, v - 1), pal.line, 10);
    }
    void action(int id) override {
        if (id > 0 && id <= int(items.size()))
            end(items[id - 1].id);
    }
    bool key(UINT k) override {
        if (k == VK_RETURN || k == VK_RIGHT) {
            int i = hot ? hot - 1 : current;
            if (i >= 0 && (k == VK_RETURN || items[i].submenu))
                action(i + 1);
            return true;
        }
        if (k == VK_LEFT) {
            hide();
            return true;
        }
        if (k != VK_UP && k != VK_DOWN)
            return false;
        int n = int(items.size());
        if (current < 0 && k == VK_UP)
            current = 0;
        do {
            current = (current + (k == VK_DOWN ? 1 : -1) + n) % n;
        } while (!items[current].id);
        auto pos = offset(current);
        scroll = std::clamp(scroll, std::max(0.f, std::min(pos, pos + 36 - (v - top() - 8))), pos);
        hot = 0;
        redraw();
        return true;
    }
};
struct Support final : Panel {
    void paint(Canvas& g) override {
        g.fill(box(0, 0, w, v), pal.panel);
        g.text(L"请作者喝杯咖啡", box(24, 14, w - 82, 36), pal.ink, 19, true);
        button(g, 3, box(w - 49, 17, 32, 32), Icon::Close);
        g.text(L"如果你喜欢这款软件，欢迎请苏打汽水喝杯咖啡。谢谢你的支持！",
               box(24, 54, w - 48, 30), pal.sub, 14);
        auto draw = [&](float x, const auto& code, const wchar_t* label) {
            g.fill(box(x, 100, 225, 225), 0xffffff);
            g.t->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
            for (int y = 0; y < 45; ++y)
                for (int col = 0; col < 45; ++col)
                    if (code[y][col] == '1')
                        g.fill(box(x + col * 5, 100.f + y * 5, 5, 5), 0x000000);
            g.t->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            g.text(label, box(x, 332, 225, 32), pal.ink, 16, true, true);
        };
        draw(32, alipayCode, L"支付宝");
        draw(287, wechatCode, L"微信支付");
        g.text(L"打赏完全自愿，不影响任何功能。付款前请核对收款人。",
               box(16, 374, w - 32, 30), pal.sub, 13, false, true);
    }
    void action(int) override { end(0); }
};
struct Question final : Panel {
    wstring body, accept, heading = panelBrand;
    ComPtr<IDWriteTextLayout> layout;
    float measuredWidth{}, extent{}, scroll{}, limit{};
    void measure(float span) {
        span = std::max(1.f, span);
        if (layout && span == measuredWidth)
            return;
        ComPtr<IDWriteTextFormat> format;
        check(writing()->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                          DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 15,
                                          L"zh-CN", &format));
        check(format->SetWordWrapping(DWRITE_WORD_WRAPPING_EMERGENCY_BREAK));
        check(writing()->CreateTextLayout(body.data(), UINT32(body.size()), format.Get(), span, 1000000,
                                          layout.ReleaseAndGetAddressOf()));
        DWRITE_TEXT_METRICS metrics{};
        check(layout->GetMetrics(&metrics));
        measuredWidth = span;
        extent = ceilf(metrics.height);
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_TIMER && a == 715) {
            if (!downloading)
                KillTimer(h, 715);
            redraw();
            return 0;
        }
        if (m == WM_MOUSEWHEEL || (m == WM_KEYDOWN && (a == VK_NEXT || a == VK_PRIOR))) {
            float delta = m == WM_MOUSEWHEEL ? -GET_WHEEL_DELTA_WPARAM(a) * .5f
                                             : (a == VK_NEXT ? 1.f : -1.f) * std::max(20.f, v - 170);
            scroll = std::clamp(scroll + delta, 0.f, limit);
            redraw();
            return 0;
        }
        return Panel::event(m, a, b);
    }
    bool only = false, affirm = false, about = false, rapid = false;
    std::shared_ptr<int> lifetime;
    inline static bool downloading = false;
    inline static std::atomic<int> percent{};
    void paint(Canvas& g) override {
        g.fill(box(0, 0, w, v), pal.panel);
        g.fill(box(22, 22, 38, 38), pal.soft, 12);
        g.glyph(Icon::Info, box(22, 22, 38, 38), pal.accent);
        g.text(heading, box(74, 20, w - 134, 40), pal.ink, 18, true);
        button(g, 3, box(w - 49, 17, 32, 32), Icon::Close);
        measure(w - 52);
        float space = std::max(1.f, v - 152);
        limit = std::max(0.f, extent - space);
        scroll = std::min(scroll, limit);
        g.t->PushAxisAlignedClip(box(22, 68, w - 40, space), D2D1_ANTIALIAS_MODE_ALIASED);
        g.t->DrawTextLayout({24, 68 - scroll}, layout.Get(), g.color(pal.ink));
        g.t->PopAxisAlignedClip();
        if (limit > 0) {
            float thumb = std::max(12.f, space * space / extent);
            g.fill(box(w - 12, 68 + (space - thumb) * scroll / limit, 4, thumb), pal.sub, 2);
        }
        g.fill(box(0, v - 70, w, 70), pal.bg);
        if (about) {
            if (downloading)
                SetTimer(h, 715, 200, nullptr);
            supportButton(*this, g, 4, box(22, v - 54, 96, 38));
            button(g, 5, box(132, v - 54, 174, 38), Icon::Download, false,
                   downloading ? std::format(L"下载中  {}%", percent.load()) : L"下载最新版");
        }
        if (!only)
            button(g, 2, box(w - 222, v - 54, 94, 38), 0, !affirm, L"取消");
        button(g, 1, box(w - 116, v - 54, 94, 38), 0, false, accept, true);
        if (affirm && !only)
            g.stroke(box(w - 119, v - 57, 100, 44), pal.accent, 11);
    }
    void action(int id) override {
        if (about && id == 5) {
            if (downloading)
                return;
            static Worker updates;
            percent = 0;
            downloading = true;
            redraw();
            updates.run([this, game = rapid, ownerWindow = h, alive = std::weak_ptr<int>(lifetime)] {
                fs::path download;
                try {
                    download = sodaUpdate::downloadToDesktop(game, percent);
                } catch (...) {
                }
                post([this, ownerWindow, alive, download] {
                    downloading = false;
                    if (alive.expired()) {
                        warn(download.empty() ? L"下载失败" : L"已下载到桌面");
                        return;
                    }
                    redraw();
                    if (download.empty()) {
                        confirm(ownerWindow, L"下载失败，请检查网络、桌面写入权限和可用空间。", L"知道了", true);
                        return;
                    }
                    try {
                        auto exe = appUpdate::runningFile();
                        auto current = appUpdate::inspect(exe);
                        auto next = appUpdate::inspect(download);
                        need(current.name == next.name);
                        auto status = L"桌面已保存 " + download.filename().wstring() + L"。\n当前版本 " +
                                      current.label + L"  ·  下载版本 " + next.label;
                        if (next.number <= current.number) {
                            confirm(ownerWindow, status + L"\n没有更高版本，已保留当前程序。", L"知道了", true);
                            return;
                        }
                        if (!confirm(ownerWindow, status +
                            L"\n将关闭应用并替换当前程序，请先保存进度。HTTP 下载未验证来源，确认可信后再更新。",
                            L"更新并重启"))
                            return;
                        auto staged = exe;
                        staged += std::format(L".{}.update", GetTickCount64());
                        need(CopyFileW(download.c_str(), staged.c_str(), TRUE));
                        Finally discard{[&] { if (appUpdate::pending.empty()) DeleteFileW(staged.c_str()); }};
                        auto copy = appUpdate::inspect(staged);
                        need(copy.name == current.name && copy.number == next.number);
                        appUpdate::pending = staged;
                        end(8);
                    } catch (...) {
                        confirm(ownerWindow, L"无法更新，请检查程序版本及目录写入权限。文件已保留在桌面。",
                                L"知道了", true);
                    }
                });
            });
            return;
        }
        if (about && id == 4) {
            showSupport(h);
            return;
        }
        end(id == 1 ? 1 : 0);
    }
    bool key(UINT k) override {
        if (k == VK_RETURN) {
            end(affirm || only ? 1 : 0);
            return true;
        }
        if (k == VK_TAB || k == VK_LEFT || k == VK_RIGHT) {
            affirm = !affirm;
            redraw();
            return true;
        }
        return false;
    }
};
} // namespace
static int showOptions(HWND parent, const vector<Option>& items, const wstring& title, bool atCursor) {
    if (std::none_of(items.begin(), items.end(), [](const Option& item) { return item.id != 0; }))
        return 0;
    float height = title.empty() ? 16.f : 48.f;
    for (auto& row : items)
        height += row.id ? 36.f : 11.f;
    Menu m(items, title);
    m.anchorAtCursor = atCursor;
    return m.run(parent, (wstring(panelBrand) + L" · 操作").c_str(), 312, height, true);
}
int popupMenu(HWND parent, const vector<Option>& items, const wstring& title) {
    return showOptions(parent, items, title, false);
}
int contextMenu(HWND parent, const vector<Option>& items, const wstring& title) {
    return showOptions(parent, items, title, true);
}
bool confirm(HWND parent, const wstring& text, const wstring& accept, bool only) {
    Question q;
    q.body = text;
    q.only = only;
    q.accept = accept;
    q.measure(356);
    return q.run(parent, panelBrand, 408, std::clamp(q.extent + 156, 218.f, 520.f)) == 1;
}
void showDetails(HWND parent, const wchar_t* title, const wstring& body) {
    Question q;
    q.heading = title;
    q.body = body;
    q.only = true;
    q.accept = L"关闭";
    q.measure(628);
    q.run(parent, title, 680, std::clamp(q.extent + 156, 300.f, 580.f));
}
void showSupport(HWND parent) {
    Support dialog;
    dialog.run(parent, L"打赏作者", 544, 420);
}
void showAbout(HWND parent, bool rapid) {
    const wchar_t* intro = rapid ? L"汽水GBA模拟器支持本地游戏、即时存档、录像和联机。"
                                 : L"汽水盒子整合了截图、剪贴板、文件管理、视频下载和投屏等工具。";
    const wchar_t* rights = rapid
        ? L"请仅使用有权使用的 ROM、存档和素材。分享游戏、录像或直播前，请确认已获相应授权。"
        : L"本软件与哔哩哔哩无隶属关系。请遵守平台规则，仅下载自有或获准下载的内容。"
          L"未经授权，请勿转载、传播视频。";
    Question q;
    q.about = q.only = true;
    q.rapid = rapid;
    q.lifetime = std::make_shared<int>(0);
    q.accept = L"关闭";
    q.heading = rapid ? L"关于汽水GBA模拟器" : L"关于汽水盒子";
    q.body = std::format(L"{}  ·  v{}\n制作日期    {}\n\n作者    苏打汽水\n邮箱    2947244682@qq.com\n\n"
                            L"使用声明\n本软件仅供个人使用，禁止商业用途。\n{}\n"
                            L"请遵守适用法律法规，使用者应依法承担自身行为产生的责任。",
                            intro, L"" LITEBOX_VERSION_TEXT, L"" LITEBOX_MADE_ON, rights);
    q.measure(628);
    if (q.run(parent, q.heading.c_str(), 680, std::clamp(q.extent + 156, 300.f, 580.f)) == 8) {
        SendMessage(rapid ? parent : hub, WM_CLOSE, 0, 0);
        if (rapid && IsWindowVisible(parent)) {
            DeleteFileW(appUpdate::pending.c_str());
            appUpdate::pending.clear();
            confirm(parent, L"当前游戏尚未关闭，更新已取消。", L"知道了", true);
        }
    }
}
namespace {
// Feedback for a global shortcut must not take keyboard focus from another application.
struct Notice final : Window {
    wstring text;
    bool failed{};
    void paint(Canvas& g) override {
        g.fill(box(0, 0, w, v), pal.panel);
        g.stroke(box(.5f, .5f, w - 1, v - 1), pal.line, 10);
        g.fill(box(12, 10, 30, 30), pal.soft, 9);
        g.glyph(failed ? Icon::Info : Icon::Check, box(12, 10, 30, 30), failed ? 0xf25666 : pal.accent);
        g.text(text, box(54, 0, w - 66, v), pal.ink, 13, true);
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_TIMER && a == 61) {
            KillTimer(h, a);
            hide();
            return 0;
        }
        if (m == WM_NCHITTEST)
            return HTTRANSPARENT;
        return Window::event(m, a, b);
    }
} notice;
} // namespace
void showNotice(const wstring& text, bool failed) {
    notice.create((wstring(panelBrand) + L" · 提示").c_str(), WS_POPUP,
                  WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT);
    auto h = notice.h;
    notice.text = text;
    notice.failed = failed;
    notice.setTheme();
    POINT pt{};
    GetCursorPos(&pt);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfo(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi);
    auto r = mi.rcWork;
    SetWindowPos(h, HWND_TOPMOST, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    notice.dpi = GetDpiForWindow(h) / 96.f;
    LONG cx = lround(346 * notice.dpi), cy = lround(50 * notice.dpi);
    DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(h, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    SetWindowPos(h, HWND_TOPMOST, (r.left + r.right - cx) / 2, r.bottom - cy * 2, cx, cy,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if (!SetTimer(h, 61, failed ? 3000 : 1550, nullptr))
        notice.hide();
}
void closeNotice() {
    if (notice.h) {
        notice.hide();
        notice.dispose();
    }
}
