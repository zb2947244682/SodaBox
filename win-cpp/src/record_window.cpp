#include "record.h"
#include "tools.h"
#include "bindings.h"
#include <shlobj.h>
#include <shellscalingapi.h>
#include <format>
#include <fstream>
extern fs::path dataDir();
namespace recording {
namespace {
wstring dimensions(RECT r) {
    return to_wstring(r.right - r.left) + L" × " + to_wstring(r.bottom - r.top);
}
struct Display {
    RECT bounds;
    wstring name;
};
vector<Display> displays() {
    vector<Display> list;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR m, HDC, LPRECT, LPARAM data) -> BOOL {
            MONITORINFOEX mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfo(m, &mi)) {
                auto& result = *reinterpret_cast<vector<Display>*>(data);
                wstring name = mi.szDevice;
                if (name.starts_with(L"\\\\.\\DISPLAY"))
                    name = L"显示器 " + name.substr(11);
                if (mi.dwFlags & MONITORINFOF_PRIMARY)
                    name += L" · 主屏";
                result.push_back({mi.rcMonitor, name});
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&list));
    need(!list.empty());
    return list;
}
struct Picker final : Window {
    Pic image;
    ComPtr<ID2D1Bitmap> texture;
    RECT monitor{}, area{};
    POINT anchor{};
    bool dragging = false;
    std::function<void(RECT)> done;
    void drop() override { texture.Reset(); }
    void begin(RECT bounds, Pic shot, std::function<void(RECT)> callback) {
        create(L"汽水盒子 · 选择录制区域", WS_POPUP, WS_EX_TOPMOST | WS_EX_TOOLWINDOW);
        monitor = bounds;
        area = {};
        dragging = false;
        need(SetWindowPos(h, HWND_TOPMOST, bounds.left, bounds.top, bounds.right - bounds.left,
                          bounds.bottom - bounds.top, SWP_NOACTIVATE) != 0);
        dpi = GetDpiForWindow(h) / 96.f;
        image = std::move(shot);
        done = std::move(callback);
        present();
        fade = 1;
        KillTimer(h, 44);
    }
    void finish(RECT r) {
        dragging = false;
        if (GetCapture() == h)
            ReleaseCapture();
        Window::hide();
        image.reset();
        auto callback = std::move(done);
        done = {};
        if (callback)
            callback(r);
    }
    void hide() override { finish({}); }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_SETCURSOR) {
            SetCursor(LoadCursor(nullptr, IDC_CROSS));
            return TRUE;
        }
        if (m == WM_RBUTTONDOWN || (m == WM_KEYDOWN && a == VK_ESCAPE) || m == WM_DISPLAYCHANGE) {
            hide();
            return 0;
        }
        POINT p{std::clamp<LONG>(GET_X_LPARAM(b), 0, monitor.right - monitor.left),
                std::clamp<LONG>(GET_Y_LPARAM(b), 0, monitor.bottom - monitor.top)};
        if (m == WM_LBUTTONDOWN) {
            anchor = p;
            dragging = true;
            SetCapture(h);
            return 0;
        }
        if (m == WM_CAPTURECHANGED && dragging) {
            hide();
            return 0;
        }
        if (dragging && (m == WM_MOUSEMOVE || m == WM_LBUTTONUP)) {
            area = {std::min(anchor.x, p.x), std::min(anchor.y, p.y), std::max(anchor.x, p.x),
                    std::max(anchor.y, p.y)};
            if (m == WM_LBUTTONUP) {
                dragging = false;
                ReleaseCapture();
                if (area.right - area.left >= 64 && area.bottom - area.top >= 64) {
                    auto r = area;
                    OffsetRect(&r, monitor.left, monitor.top);
                    finish(r);
                    return 0;
                }
                area = {};
            }
            redraw();
            return 0;
        }
        return Window::event(m, a, b);
    }
    void paint(Canvas& g) override {
        if (!image)
            return;
        auto full = box(0, 0, w, v);
        g.bitmap(*image, texture, full);
        g.fill(full, 0x000000, 0, .46f);
        if (!IsRectEmpty(&area)) {
            R r{area.left / dpi, area.top / dpi, area.right / dpi, area.bottom / dpi};
            g.t->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_ALIASED);
            g.bitmap(*image, texture, full);
            g.t->PopAxisAlignedClip();
            g.stroke(r, 0x818bff, 0, 2);
        }
        auto label = box((w - 416) / 2, 18, 416, 42);
        g.fill(label, pal.panel, 10);
        g.text(dragging ? dimensions(area) + L"    松开确定    Esc 取消"
                        : L"拖动选择录制区域   ·   最小 64 × 64   ·   Esc 取消",
               label, pal.ink, 14, true, true);
    }
};
enum class Phase { Idle, Countdown, Recording, Finishing };
// Thin strips avoid allocating a full-monitor transparent render target.
struct Indicator final : Window {
    bool live = false;
    int halo = 0;
    bool horizontal = true;
    static constexpr COLORREF transparent = RGB(0, 255, 0);
    BYTE opacity = 255;
    static BYTE pulse(int layer, ULONGLONG ticks) {
        double brightness = 0.5 - 0.5 * std::cos((ticks % 3000) * 6.283185307179586 / 3000.);
        return BYTE(std::lround(layer == 1 ? 32 + 66 * brightness : 10 + 32 * brightness));
    }
    void animate(ULONGLONG ticks) {
        auto next = pulse(halo, ticks);
        if (next != opacity && SetLayeredWindowAttributes(h, transparent, next, LWA_COLORKEY | LWA_ALPHA))
            opacity = next;
    }
    int digit = 0;
    wstring time, hintText;
    void place(RECT r) {
        if (!h) {
            create(L"汽水盒子 · 录制提示", WS_POPUP,
                   WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED);
            bool strip = time.empty() && !digit;
            if (halo)
                opacity = pulse(halo, 0);
            need(SetLayeredWindowAttributes(h, transparent, opacity,
                                            strip ? LWA_COLORKEY | LWA_ALPHA : LWA_ALPHA) != FALSE);
            DWM_WINDOW_CORNER_PREFERENCE corner = strip ? DWMWCP_DONOTROUND : DWMWCP_ROUND;
            DwmSetWindowAttribute(h, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
        }
        // Reapply after display changes and check the actual policy before showing a recording layer.
        DWORD affinity{};
        if (!SetWindowDisplayAffinity(h, WDA_EXCLUDEFROMCAPTURE) ||
            !GetWindowDisplayAffinity(h, &affinity) || affinity != WDA_EXCLUDEFROMCAPTURE) {
            hide();
            if (live || !time.empty())
                throw L"无法排除录制提示";
        }
        need(SetWindowPos(h, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top,
                          SWP_NOACTIVATE | SWP_SHOWWINDOW) != FALSE);
        dpi = GetDpiForWindow(h) / 96.f;
        redraw();
        UpdateWindow(h);
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_NCHITTEST)
            return HTTRANSPARENT;
        if (m == WM_DPICHANGED) {
            dpi = HIWORD(a) / 96.f;
            reset();
            return 0;
        }
        return Window::event(m, a, b);
    }
    void paint(Canvas& g) override {
        if (digit) {
            g.fill(box(0, 0, w, v), pal.panel);
            g.stroke(box(1, 1, w - 2, v - 2), pal.accent, 10, 2);
            g.text(to_wstring(digit), box(0, 0, w, v - 26), pal.accent, 90, true, true);
            g.text(hintText, box(0, v - 38, w, 28), pal.ink, 13, true, true);
            return;
        }
        if (time.empty()) {
            // Exact color-key gaps, including at fractional desktop scaling.
            auto mode = g.t->GetAntialiasMode();
            g.t->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
            g.fill(box(0, 0, w, v), 0x00ff00);
            float length = horizontal ? w : v;
            float thickness = horizontal ? v : w;
            int intervals = std::max(1, int(std::lround((length - 10) / 18)));
            float pitch = (length - 10) / intervals;
            for (int i = 0; i <= intervals; ++i) {
                float padding = float(halo);
                float pos = pitch * i - padding;
                float dash = 10 + 2 * padding;
                g.fill(horizontal ? box(pos, 0, dash, thickness) : box(0, pos, thickness, dash),
                       live ? 0xff354e : 0x5965e8);
            }
            g.t->SetAntialiasMode(mode);
            return;
        }
        g.fill(box(0, 0, w, v), pal.panel);
        g.stroke(box(0.5f, 0.5f, w - 1, v - 1), pal.accent, 8, 1);
        g.fill(box(15, 15, 11, 11), 0xf04456, 6);
        g.text(L"录制中", box(35, 4, 86, 32), pal.ink, 15, true);
        g.text(time, box(w - 116, 4, 106, 32), pal.ink, 18, true, true);
        g.text(hintText, box(14, 33, w - 28, 27), pal.sub, 13, true);
    }
};
struct Recorder final : ToolWindow {
    Indicator edges[4], glow[2][4], badge, countdown;
    void clearGlow() {
        KillTimer(h, 83);
        for (auto& layer : glow)
            for (auto& strip : layer)
                if (strip.h)
                    strip.hide();
    }
    bool escapeRegistered = false;
    void stopCountdown() {
        if (escapeRegistered)
            UnregisterHotKey(h, 82);
        escapeRegistered = false;
        if (countdown.h)
            countdown.hide();
    }
    void showCountdown() {
        auto r = display.bounds;
        UINT dx = 96, dy = 96;
        GetDpiForMonitor(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &dx, &dy);
        LONG x = r.left + (r.right - r.left) / 2, y = r.top + (r.bottom - r.top) / 2;
        LONG half = MulDiv(82, int(dx), 96);
        escapeRegistered = RegisterHotKey(h, 82, MOD_NOREPEAT, VK_ESCAPE) != FALSE;
        countdown.hintText = escapeRegistered ? L"Esc 取消" : L"托盘右键取消";
        countdown.digit = 3;
        countdown.place({x - half, y - half, x + half, y + half});
    }
    void clearIndicators() {
        clearGlow();
        for (auto& edge : edges)
            if (edge.h)
                edge.hide();
        if (badge.h)
            badge.hide();
    }
    void updateBadge() {
        auto key = bindings::label(30);
        auto hint = key.empty() || key.find(L"占用") != wstring::npos ? wstring(L"右键托盘图标停止录制")
                                                                      : L"停止    " + key;
        auto t = elapsed();
        if (t == badge.time && hint == badge.hintText)
            return;
        badge.time = t;
        badge.hintText = hint;
        if (badge.h)
            badge.redraw();
    }
    void indicators() {
        if (phase == Phase::Finishing || (phase == Phase::Idle && (!IsWindowVisible(h) || IsIconic(h)))) {
            clearIndicators();
            return;
        }
        bool live = phase == Phase::Recording;
        RECT r = targetRect();
        r.right -= (r.right - r.left) % 2;
        r.bottom -= (r.bottom - r.top) % 2;
        auto monitor = MonitorFromRect(&display.bounds, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{sizeof(mi)};
        need(GetMonitorInfo(monitor, &mi) != FALSE);
        UINT dx = 96, dy = 96;
        GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dx, &dy);
        auto px = [&](int n) { return LONG(MulDiv(n, int(dx), 96)); };
        LONG d = px(2);
        RECT strips[] = {{r.left, r.top, r.right, r.top + d},
                         {r.left, r.bottom - d, r.right, r.bottom},
                         {r.left, r.top + d, r.left + d, r.bottom - d},
                         {r.right - d, r.top + d, r.right, r.bottom - d}};
        // Draw each halo once. Only the compositor opacity changes during recording.
        if (live) {
            for (int layer = 1; layer >= 0; --layer) {
                LONG margin = px(layer ? 6 : 3);
                for (int i = 0; i < 4; ++i) {
                    RECT area = strips[i];
                    InflateRect(&area, i < 2 ? 0 : margin, i < 2 ? margin : 0);
                    RECT clipped{};
                    IntersectRect(&clipped, &area, &display.bounds);
                    auto& strip = glow[layer][i];
                    strip.live = true;
                    strip.horizontal = i < 2;
                    strip.halo = layer + 1;
                    strip.place(clipped);
                }
            }
            SetTimer(h, 83, 50, nullptr);
        } else
            clearGlow();
        for (int i = 0; i < 4; ++i) {
            edges[i].horizontal = i < 2;
            edges[i].live = live;
            edges[i].place(strips[i]);
        }
        if (live) {
            updateBadge();
            LONG x = mi.rcWork.right - px(16), y = mi.rcWork.bottom - px(16);
            badge.place({x - px(254), y - px(66), x, y});
        } else if (badge.h)
            badge.hide();
    }
    Worker worker;
    Picker picker;
    Options opts;
    Display display{};
    RECT region{};
    Phase phase = Phase::Idle;
    std::atomic_bool stop = false;
    ULONGLONG started = 0;
    int generation = 0;
    wstring status;
    bool loaded = false, recovered = false;
    fs::path desktop() {
        PWSTR p{};
        check(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &p));
        Finally release{[&] { CoTaskMemFree(p); }};
        return fs::path(p);
    }
    static constexpr int rates[] = {15, 24, 25, 30, 50, 60};
    static constexpr int bits[] = {2, 4, 6, 8, 12, 16, 20, 30, 40, 60};
    static constexpr int limits[] = {5, 15, 30, 60, 120, 180, 300, 480, 720, 1080, 1440};
    static constexpr int sizes[] = {480, 720, 1080, 1440, 2160, 0};
    static wstring limitLabel(int minutes) {
        return minutes % 60 ? to_wstring(minutes) + L" 分钟" : to_wstring(minutes / 60) + L" 小时";
    }
    static wstring sizeLabel(int n) { return n ? L"最高 " + to_wstring(n) + L"p" : L"原始尺寸"; }
    void save() {
        try {
            auto str = std::format(L"{} {} {} {}\n{}", opts.fps, opts.mbps, int(opts.cursor),
                                   int(opts.audio), opts.folder.wstring());
            str += std::format(L"\nv3 {} {} {} {} {}", int(opts.dynamicFps), int(opts.dynamicRate),
                               opts.minutes, opts.resolution, int(opts.microphone));
            auto first = reinterpret_cast<const BYTE*>(str.data());
            saveFile(dataDir() / L"recorder.dat", Bytes(first, first + str.size() * 2));
        } catch (...) {
            status = L"本次设置有效，无法保存偏好";
        }
    }
    void load() {
        if (loaded)
            return;
        opts.folder = desktop();
        opts.cache = dataDir() / L"Recordings";
        std::ifstream in(dataDir() / L"recorder.dat", std::ios::binary);
        wstring text;
        wchar_t c;
        while (text.size() < 32800 && in.read(reinterpret_cast<char*>(&c), 2))
            text += c;
        std::wistringstream fields(text);
        int fps{}, mbps{};
        bool cursor{}, audio{};
        if (fields >> fps >> mbps >> cursor >> audio) {
            if (std::find(std::begin(rates), std::end(rates), fps) != std::end(rates))
                opts.fps = fps;
            if (std::find(std::begin(bits), std::end(bits), mbps) != std::end(bits))
                opts.mbps = mbps;
            opts.cursor = cursor;
            opts.audio = audio;
            wstring folder;
            fields.ignore();
            std::getline(fields, folder);
            wstring version;
            fields >> version;
            if (version == L"v3") {
                bool autoFps{}, autoRate{};
                int minutes{}, resolution{};
                if (fields >> autoFps >> autoRate >> minutes >> resolution) {
                    opts.dynamicFps = autoFps;
                    opts.dynamicRate = autoRate;
                    if (std::ranges::find(limits, minutes) != std::end(limits))
                        opts.minutes = minutes;
                    if (std::ranges::find(sizes, resolution) != std::end(sizes))
                        opts.resolution = resolution;
                    int mic{};
                    opts.microphone = (fields >> mic) && mic == 1;
                }
            } else if ((fps == 15 && mbps == 2) || (version.empty() && fps == 30 && mbps == 8)) {
                opts.fps = 30;
                opts.mbps = 2;
            } else {
                opts.dynamicFps = opts.dynamicRate = false;
            }
            if (fs::path(folder).is_absolute())
                opts.folder = folder;
        }
        loaded = true;
    }
    void sync() {
        auto list = displays();
        for (auto& d : list)
            if (EqualRect(&display.bounds, &d.bounds))
                return;
        auto primary = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
        display = list.front();
        for (auto& d : list)
            if (MonitorFromRect(&d.bounds, MONITOR_DEFAULTTONEAREST) == primary)
                display = d;
        region = {};
    }
    bool cropped() const { return !IsRectEmpty(&region); }
    RECT targetRect() const { return cropped() ? region : display.bounds; }
    void show() {
        if (picker.done) {
            SetForegroundWindow(picker.h);
            return;
        }
        load();
        if (phase == Phase::Idle)
            sync();
        open(28, L"汽水盒子 · 屏幕录制", 788, 534);
        indicators();
        redraw();
    }
    void chooseArea() {
        clearIndicators();
        Window::hide();
        DwmFlush();
        try {
            auto r = display.bounds;
            picker.begin(r, screen(r), [this](RECT selected) {
                show();
                if (!IsRectEmpty(&selected)) {
                    try {
                        region = evenArea(selected);
                        indicators();
                        status = L"已选区域   " + dimensions(region);
                    } catch (const wchar_t* msg) {
                        status = msg;
                    }
                }
                redraw();
            });
        } catch (...) {
            show();
            status = L"无法选择区域，请检查显示器";
            redraw();
        }
    }
    void start() {
        if (phase != Phase::Idle || picker.done)
            return;
        show();
        try {
            opts.area = evenArea(targetRect());
        } catch (const wchar_t* msg) {
            status = msg;
            redraw();
            return;
        }
        if (!SetTimer(h, 81, 100, nullptr)) {
            status = L"无法启动倒计时";
            return;
        }
        phase = Phase::Countdown;
        ShowWindow(h, SW_MINIMIZE);
        try {
            showCountdown();
        } catch (...) {
            end();
            status = L"无法显示录制倒计时";
            return;
        }
        started = GetTickCount64();
        status.clear();
        redraw();
    }
    void begin() {
        stopCountdown();
        if (!IsIconic(h))
            ShowWindow(h, SW_MINIMIZE);
        phase = Phase::Recording;
        started = GetTickCount64();
        try {
            indicators();
        } catch (...) {
            KillTimer(h, 81);
            phase = Phase::Idle;
            clearIndicators();
            status = L"无法安全排除录制提示，已取消录制";
            ShowWindow(h, SW_RESTORE);
            return;
        }
        stop = false;
        SetTimer(h, 81, 500, nullptr);
        auto token = ++generation;
        worker.run([this, token, settings = opts] {
            wstring message;
            bool fallback = false;
            try {
                DwmFlush();
                auto file = record(settings, stop);
                fallback = file.recovered;
                message = file.recovered     ? L"导出失败，已保留在缓存，点击「打开缓存」"
                          : file.interrupted ? L"采集设备中断，已提前结束并保存"
                          : file.lowSpace    ? L"缓存空间不足，已提前结束并保存"
                                             : L"已保存  " + file.file.filename().wstring();
            } catch (const wchar_t* msg) {
                message = msg;
            } catch (...) {
                message = L"录制失败，请检查编码支持、分辨率和磁盘空间";
            }
            post([this, token, message, fallback] {
                if (token != generation)
                    return;
                KillTimer(h, 81);
                clearIndicators();
                recovered = fallback;
                status = message;
                SetWindowText(h, L"汽水盒子 · 屏幕录制");
                ShowWindow(h, SW_RESTORE);
                phase = Phase::Idle;
                SetForegroundWindow(h);
                redraw();
            });
        });
    }
    void end() {
        if (phase == Phase::Countdown) {
            KillTimer(h, 81);
            stopCountdown();
            phase = Phase::Idle;
            status = L"已取消倒计时";
            ShowWindow(h, SW_RESTORE);
            redraw();
        } else if (phase == Phase::Recording) {
            phase = Phase::Finishing;
            clearIndicators();
            stop = true;
            KillTimer(h, 81);
            status = L"正在保存 MP4…";
            redraw();
        }
    }
    void hide() override {
        end();
        if (phase == Phase::Finishing)
            return;
        clearIndicators();
        Window::hide();
    }
    wstring elapsed() const {
        auto t = (GetTickCount64() - started) / 1000;
        return std::format(L"{:02}:{:02}:{:02}", t / 3600, (t / 60) % 60, t % 60);
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_SIZE && phase == Phase::Idle && loaded && !IsRectEmpty(&display.bounds)) {
            if (a == SIZE_MINIMIZED)
                clearIndicators();
            else if (IsIconic(h) == FALSE && IsWindowVisible(h))
                indicators();
        }
        if (m == WM_DISPLAYCHANGE) {
            if (phase != Phase::Idle)
                end();
            region = {};
            sync();
            indicators();
            redraw();
            return 0;
        }
        if (m == WM_HOTKEY && a == 82) {
            if (phase == Phase::Countdown)
                end();
            return 0;
        }
        if (m == WM_TIMER && a == 83) {
            if (phase == Phase::Recording) {
                auto ticks = GetTickCount64() - started;
                for (auto& layer : glow)
                    for (auto& strip : layer)
                        strip.animate(ticks);
            }
            return 0;
        }
        if (m == WM_TIMER && a == 81) {
            if (phase == Phase::Countdown) {
                auto ticks = GetTickCount64() - started;
                if (ticks >= 3000)
                    begin();
                else if (int digit = 3 - int(ticks / 1000); digit != countdown.digit) {
                    countdown.digit = digit;
                    countdown.redraw();
                }
            }
            if (phase == Phase::Recording) {
                updateBadge();
                SetWindowText(h, (L"录制中  " + badge.time + L"  ·  汽水盒子").c_str());
            }
            if (!IsIconic(h))
                redraw();
            return 0;
        }
        return ToolWindow::event(m, a, b);
    }
    bool key(UINT k) override {
        if (k != VK_ESCAPE)
            return false;
        if (phase == Phase::Countdown)
            end();
        else
            hide();
        return true;
    }
    void action(int id) override {
        if (id == 902 || id == 901) {
            if (phase == Phase::Countdown)
                end();
            ToolWindow::action(id);
            return;
        }
        if (id == 1) {
            if (phase == Phase::Idle)
                start();
            else
                end();
            return;
        }
        if (phase != Phase::Idle)
            return;
        status.clear();
        if (id == 2) {
            auto list = displays();
            vector<Option> choices;
            for (int i = 0; i < int(list.size()); ++i) {
                auto& d = list[i];
                choices.push_back({i + 1, d.name, Icon::Monitor, dimensions(d.bounds),
                                   bool(EqualRect(&d.bounds, &display.bounds))});
            }
            int n = popupMenu(h, choices, L"选择录制屏幕");
            if (n > 0) {
                display = list[n - 1];
                region = {};
            }
        }
        if (id == 3)
            region = {};
        if (id == 2 || id == 3)
            indicators();
        if (id == 4) {
            chooseArea();
            return;
        }
        if (id == 5 || id == 6) {
            vector<Option> choices;
            bool fps = id == 5;
            bool automatic = fps ? opts.dynamicFps : opts.dynamicRate;
            choices.push_back(
                {101, fps ? L"动态 · 最高 30 FPS" : L"动态 · 目标 2 Mbps", 0, L"", automatic});
            auto option = [&](int n) {
                choices.push_back({n, to_wstring(n) + (fps ? L" FPS" : L" Mbps"), 0, L"",
                                   !automatic && n == (fps ? opts.fps : opts.mbps)});
            };
            if (fps)
                for (auto n : rates)
                    option(n);
            else
                for (auto n : bits)
                    option(n);
            int n = popupMenu(h, choices, fps ? L"输出帧率" : L"视频码率");
            if (n > 0) {
                (fps ? opts.dynamicFps : opts.dynamicRate) = n == 101;
                (fps ? opts.fps : opts.mbps) = n == 101 ? (fps ? 30 : 2) : n;
            }
        }
        if (id == 12 || id == 13) {
            vector<Option> choices;
            bool duration = id == 12;
            if (duration) {
                for (int minutes : limits)
                    choices.push_back({minutes, limitLabel(minutes), 0, L"", minutes == opts.minutes});
            } else {
                for (int size : sizes)
                    choices.push_back({size + 1, sizeLabel(size), 0, L"", size == opts.resolution});
            }
            int n = popupMenu(h, choices,
                              duration ? L"到时自动结束，可提前停止" : L"输出分辨率 · 只缩小，不放大");
            if (n > 0) {
                if (duration)
                    opts.minutes = n;
                else
                    opts.resolution = n - 1;
            }
        }
        if (id == 7)
            opts.cursor = !opts.cursor;
        if (id == 8)
            opts.audio = !opts.audio;
        if (id == 14)
            opts.microphone = !opts.microphone;
        if (id == 9) {
            auto p = openFolder(h, opts.folder, L"选择录屏保存目录");
            if (!p.empty())
                opts.folder = p;
        }
        if (id == 10) {
            ShellExecuteW(h, L"open", (recovered ? opts.cache : opts.folder).c_str(), nullptr, nullptr,
                          SW_SHOWNORMAL);
            recovered = false;
        }
        if (id == 11)
            opts.folder = desktop();
        if (id >= 5 && id <= 14)
            save();
        redraw();
    }

    void paint(Canvas& g) override {
        header(g, Icon::Monitor, L"屏幕录制");
        bool idle = phase == Phase::Idle;
        g.text(L"MP4    /    H.264", box(w - 266, 10, 155, 38), pal.sub, 14, true, true);
        auto card = [&](int id, R r, const wstring& label, bool on = false, UINT icon = 0) {
            g.fill(r, pal.panel, 9);
            if (idle)
                button(g, id, r, icon, on, label);
            else
                g.text(label, r, pal.sub, 13, true, true);
        };
        g.text(L"录制模式", box(24, 70, 180, 28), pal.sub, 13, true);
        card(3, box(22, 102, 197, 40), L"整屏录制", !cropped(), Icon::Monitor);
        card(4, box(227, 102, 197, 40), cropped() ? L"重新框选" : L"选区录制", cropped(), Icon::Capture);
        card(2, box(22, 152, 402, 38), display.name + L"     " + dimensions(display.bounds) + L"     ▾");
        g.text(L"帧率", box(24, 200, 150, 26), pal.sub, 13, true);
        g.text(L"视频码率", box(229, 200, 150, 26), pal.sub, 13, true);
        card(5, box(22, 230, 197, 38),
             opts.dynamicFps ? L"动态 · 最高 30 FPS   ▾" : to_wstring(opts.fps) + L" FPS     ▾");
        card(6, box(227, 230, 197, 38),
             opts.dynamicRate ? L"动态 · 目标 2 Mbps   ▾" : to_wstring(opts.mbps) + L" Mbps     ▾");
        card(7, box(22, 281, 128, 38), opts.cursor ? L"录制鼠标  ·  开" : L"录制鼠标  ·  关", opts.cursor,
             opts.cursor ? Icon::Check : Icon::Rectangle);
        card(8, box(158, 281, 130, 38), opts.audio ? L"系统声音  ·  开" : L"系统声音  ·  关", opts.audio,
             opts.audio ? Icon::Check : Icon::Rectangle);
        card(14, box(296, 281, 128, 38), opts.microphone ? L"麦克风  ·  开" : L"麦克风  ·  关",
             opts.microphone, opts.microphone ? Icon::Check : Icon::Rectangle);
        card(12, box(22, 332, 197, 38), L"时长   " + limitLabel(opts.minutes) + L"    ▾");
        card(13, box(227, 332, 197, 38), L"输出   " + sizeLabel(opts.resolution) + L"    ▾");
        g.fill(box(442, 78, 324, 292), pal.panel, 14);
        auto area = targetRect(), r = display.bounds;
        float scale =
            std::min(264.f / std::max(1L, r.right - r.left), 142.f / std::max(1L, r.bottom - r.top));
        auto frame = box(604 - (r.right - r.left) * scale / 2, 173 - (r.bottom - r.top) * scale / 2,
                         (r.right - r.left) * scale, (r.bottom - r.top) * scale);
        g.fill(frame, pal.bg, 6);
        auto selection =
            box(frame.left + (area.left - r.left) * scale, frame.top + (area.top - r.top) * scale,
                (area.right - area.left) * scale, (area.bottom - area.top) * scale);
        g.fill(selection, pal.soft, 4);
        auto ink = phase == Phase::Recording ? 0xef384cu : pal.accent;
        for (float x = selection.left; x < selection.right; x += 8)
            for (float y : {selection.top, selection.bottom})
                g.line({x, y}, {std::min(x + 5, selection.right), y}, ink, 1.6f);
        for (float y = selection.top; y < selection.bottom; y += 8)
            for (float x : {selection.left, selection.right})
                g.line({x, y}, {x, std::min(y + 5, selection.bottom)}, ink, 1.6f);
        if (phase == Phase::Countdown) {
            g.fill(frame, pal.panel, 5, .88f);
            auto n = std::max(1, 3 - int((GetTickCount64() - started) / 1000));
            g.text(to_wstring(n), box(500, 117, 208, 112), pal.accent, 64, true, true);
        } else if (!cropped())
            g.glyph(Icon::Monitor, frame, pal.accent, 46);
        g.text((cropped() ? L"选区    " : L"整屏    ") + dimensions(area), box(450, 252, 308, 30), pal.ink,
               15, true, true);
        g.text(opts.hasAudio() ? L"AAC  ·  48 kHz  ·  立体声" : L"仅视频", box(450, 279, 308, 26), pal.sub,
               13, false, true);
        area.right -= (area.right - area.left) % 2;
        area.bottom -= (area.bottom - area.top) % 2;
        auto output = outputSize(area, opts.resolution);
        g.text(std::format(L"输出   {} × {}   ·   {}", output.cx, output.cy, limitLabel(opts.minutes)),
               box(450, 322, 308, 36), pal.accent, 14, true, true);
        g.fill(box(22, 387, 744, 42), pal.panel, 9);
        g.glyph(Icon::Folder, box(30, 390, 34, 36), pal.accent);
        g.text(opts.folder.wstring(), box(72, 388, 444, 40), pal.ink, 13);
        if (idle) {
            button(g, 9, box(522, 390, 78, 36), 0, false, L"更改");
            button(g, 11, box(603, 390, 72, 36), 0, false, L"桌面");
            button(g, 10, box(678, 390, 83, 36), 0, false, recovered ? L"打开缓存" : L"打开目录");
        }
        g.fill(box(0, 444, w, 90), pal.panel);
        if (phase != Phase::Finishing)
            button(g, 1, box(22, 465, 133, 46), idle ? Icon::Launch : Icon::Close, false,
                   idle                        ? L"开始录制"
                   : phase == Phase::Countdown ? L"取消倒计时"
                                               : L"停止录制",
                   true);
        g.text(phase == Phase::Recording   ? elapsed()
               : phase == Phase::Finishing ? L"保存中"
                                           : L"00:00:00",
               box(168, 457, 147, 62), phase == Phase::Recording ? 0xe5575b : pal.accent, 24, true, true);
        auto shortcut = [](int id) {
            auto value = bindings::label(id);
            return value.empty() ? wstring(L"未绑定") : value;
        };
        g.text(L"开始  " + shortcut(29) + L"      停止  " + shortcut(30), box(329, 456, 440, 31), pal.ink,
               13, true);
        g.text(!status.empty()             ? status
               : idle                      ? L"开始即最小化，屏幕中央倒计时 3 秒"
               : phase == Phase::Countdown ? L"准备录制，按 Esc 取消"
                                           : L"录制中，可通过托盘右键菜单停止",
               box(329, 488, 440, 30), pal.sub, 13);
    }
} recorder;
} // namespace
void control(int command) {
    if (command == 29)
        recorder.start();
    else if (command == 30)
        recorder.end();
    else
        recorder.show();
}
bool active() {
    return recorder.phase != Phase::Idle;
}
void shutdown() {
    ++recorder.generation;
    recorder.stop = true;
    recorder.worker.finish();
    recorder.stopCountdown();
    recorder.countdown.dispose();
    recorder.clearIndicators();
    for (auto& edge : recorder.edges)
        edge.dispose();
    for (auto& layer : recorder.glow)
        for (auto& strip : layer)
            strip.dispose();
    recorder.badge.dispose();
    recorder.picker.dispose();
    recorder.dispose();
}
} // namespace recording
