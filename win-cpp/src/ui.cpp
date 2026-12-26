#include "base.h"
#include <map>
#include <dwrite_3.h>

// Only the arcade executable carries the Android pixel font.
int arcadeSkin = 0;
static HRSRC arcadeFont() {
    static auto resource = FindResourceW(nullptr, L"mint_pixel_ttf", RT_RCDATA);
    return resource;
}
static Palette arcadePalette(bool dark) {
    constexpr UINT base[]{0xecf5db,0xffe8ee,0xe1f4ff};
    constexpr UINT active[]{0x6ce6b5,0xffabc5,0x80d9ff};
    constexpr UINT accent[]{0x11604a,0x902551,0x165583};
    if(dark) return {0x182734,0x263645,0xf6ffe9,0xb5cbd0,0x0a1621,0x374b56,0x22554e,active[arcadeSkin]};
    return {base[arcadeSkin],0xfffef1,0x18393a,0x47665d,0x18393a,base[arcadeSkin],active[arcadeSkin],accent[arcadeSkin]};
}

static std::mutex lockJobs;
static std::deque<Job> jobs;
void post(Job f) {
    std::lock_guard guard(lockJobs);
    jobs.push_back(std::move(f));
    PostMessage(hub, ready, 0, 0);
}
void deliver() {
    std::deque<Job> batch;
    {
        std::lock_guard guard(lockJobs);
        batch.swap(jobs);
    }
    for (auto& f : batch)
        try {
            f();
        } catch (...) {
            warn(L"无法完成操作");
        }
}
void warn(const wchar_t* msg) {
    NOTIFYICONDATA n{sizeof(n)};
    n.hWnd = hub;
    n.uID = 1;
    n.uFlags = NIF_INFO;
    n.dwInfoFlags = NIIF_WARNING;
    wcscpy_s(n.szInfoTitle, L"汽水盒子");
    wcsncpy_s(n.szInfo, msg, _TRUNCATE);
    Shell_NotifyIcon(NIM_MODIFY, &n);
}
void Worker::run(Job job) {
    std::lock_guard guard(m);
    if (!thread.joinable())
        thread = std::thread([this] {
            HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            for (;;) {
                Job task;
                {
                    std::unique_lock g(m);
                    cv.wait(g, [&] { return stop || !queue.empty(); });
                    if (queue.empty())
                        break;
                    task = std::move(queue.front());
                    queue.pop_front();
                }
                try {
                    task();
                } catch (...) {
                    post([] { warn(L"处理失败，请检查文件、磁盘空间或图片大小。"); });
                }
            }
            if (SUCCEEDED(hr))
                CoUninitialize();
        });
    queue.push_back(std::move(job));
    cv.notify_one();
}
void Worker::finish() {
    {
        std::lock_guard guard(m);
        stop = true;
    }
    cv.notify_one();
    if (thread.joinable())
        thread.join();
}
bool isDark() {
    DWORD light = 1, sz = sizeof(light);
    RegGetValue(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &sz);
    return theme ? theme == 2 : !light;
}
static ComPtr<ID2D1Factory> factory;
static ComPtr<IDWriteFactory> write;
IDWriteFactory* writing() {
    if (!write)
        check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                  reinterpret_cast<IUnknown**>(write.GetAddressOf())));
    return write.Get();
}
Canvas::Canvas(ID2D1RenderTarget* rt) : t(rt) {
    check(t->CreateSolidColorBrush(ColorF(0u), &brush));
}
ID2D1Brush* Canvas::color(UINT c, float a) {
    brush->SetColor(ColorF(c, a));
    return brush.Get();
}
void Canvas::fill(R r, UINT c, float rad, float a) {
    if (arcadeFont()) t->FillRectangle(r, color(c, a));
    else t->FillRoundedRectangle(RoundedRect(r, rad, rad), color(c, a));
}
void Canvas::stroke(R r, UINT c, float rad, float thick) {
    if (arcadeFont()) t->DrawRectangle(r, color(c), thick);
    else t->DrawRoundedRectangle(RoundedRect(r, rad, rad), color(c), thick);
}
void Canvas::line(P a, P b, UINT c, float thick) {
    t->DrawLine(a, b, color(c), thick);
}
// A continuous filled silhouette avoids gaps and overlapping line caps at the tip.
void Canvas::arrow(P a, P b, UINT c, float thickness, bool halo) {
    float length = hypotf(b.x - a.x, b.y - a.y);
    if (length < 1)
        return;
    float dx = (b.x - a.x) / length, dy = (b.y - a.y) / length;
    float shaft = std::min(thickness, length * .19f);
    float head = std::min(length * .58f, shaft * 2.9f + 6.f);
    float wing = std::min(head * .52f, shaft * 1.5f + 2);
    auto point = [&](float x, float y) { return Point2F(a.x + dx * x - dy * y, a.y + dy * x + dx * y); };
    auto half = shaft * .5f;
    P vertices[] = {point(length - head, wing), point(length - head * .8f, half), point(half, half)};
    P bottom[] = {point(length - head * .8f, -half), point(length - head, -wing)};
    ComPtr<ID2D1Factory> f;
    t->GetFactory(&f);
    ComPtr<ID2D1PathGeometry> path;
    check(f->CreatePathGeometry(&path));
    ComPtr<ID2D1GeometrySink> sink;
    check(path->Open(&sink));
    sink->BeginFigure(b, D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLines(vertices, 3);
    sink->AddArc(ArcSegment(point(half, -half), SizeF(half, half), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE,
                            D2D1_ARC_SIZE_SMALL));
    sink->AddLines(bottom, 2);
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    check(sink->Close());
    if (halo)
        t->DrawGeometry(path.Get(), color(c == 0x171927 ? 0xffffff : 0x08152a, .34f), 1.6f);
    t->FillGeometry(path.Get(), color(c));
}
struct ArcadeTypeface {
    ComPtr<IDWriteFontCollection1> collection;
    wstring family;
    ArcadeTypeface() {
        if(!arcadeFont()) return;
        try {
            ComPtr<IDWriteFactory5> factory5;
            check(write.As(&factory5));
            ComPtr<IDWriteInMemoryFontFileLoader> loader;
            check(factory5->CreateInMemoryFontFileLoader(&loader));
            check(factory5->RegisterFontFileLoader(loader.Get()));
            ComPtr<IDWriteFontFile> file;
            check(loader->CreateInMemoryFontFileReference(write.Get(),LockResource(LoadResource(nullptr,arcadeFont())),
                SizeofResource(nullptr,arcadeFont()),nullptr,&file));
            ComPtr<IDWriteFontSetBuilder1> builder;
            check(factory5->CreateFontSetBuilder(&builder));
            check(builder->AddFontFile(file.Get()));
            ComPtr<IDWriteFontSet> fonts;
            check(builder->CreateFontSet(&fonts));
            check(factory5->CreateFontCollectionFromFontSet(fonts.Get(),&collection));
            ComPtr<IDWriteFontFamily> face;
            check(collection->GetFontFamily(0,&face));
            ComPtr<IDWriteLocalizedStrings> names;
            check(face->GetFamilyNames(&names));
            UINT32 length{};
            check(names->GetStringLength(0,&length));
            family.resize(length+1);
            check(names->GetString(0,family.data(),length+1));
            family.resize(length);
        } catch(...) {collection.Reset();}
    }
};
static IDWriteTextFormat* textFormat(float size, bool bold, bool center, bool wrap) {
    writing();
    static ArcadeTypeface pixel;
    static std::map<std::tuple<float, bool, bool, bool>, ComPtr<IDWriteTextFormat>> cache;
    auto& f = cache[{size, bold, center, wrap}];
    if (!f) {
        check(write->CreateTextFormat(
            pixel.collection ? pixel.family.c_str() : L"Microsoft YaHei UI", pixel.collection.Get(), bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"zh-CN", &f));
        f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (center)
            f->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        if (!wrap) {
            f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            ComPtr<IDWriteInlineObject> ell;
            write->CreateEllipsisTrimmingSign(f.Get(), &ell);
            DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER};
            f->SetTrimming(&trim, ell.Get());
        }
    }
    return f.Get();
}
float textWidth(const wstring& text, float size, bool bold) {
    auto format = textFormat(size, bold, false, false);
    ComPtr<IDWriteTextLayout> layout;
    check(write->CreateTextLayout(text.data(), UINT(text.size()), format, 8000, size * 1.5f, &layout));
    DWRITE_TEXT_METRICS metrics{};
    check(layout->GetMetrics(&metrics));
    return metrics.widthIncludingTrailingWhitespace;
}
void Canvas::text(const wstring& s, R r, UINT c, float size, bool bold, bool center, bool wrap,
                  float opacity) {
    if (s.empty() || width(r) <= 0 || height(r) <= 0)
        return;
    t->DrawText(s.c_str(), UINT(s.size()), textFormat(size, bold, center, wrap), r, color(c, opacity),
                D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
void Canvas::bitmap(const Pixels& p, ComPtr<ID2D1Bitmap>& b, R dst) {
    if (!b)
        check(t->CreateBitmap(
            SizeU(p.w, p.h), p.data.data(), p.w * 4,
            BitmapProperties(PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), &b));
    t->DrawBitmap(b.Get(), dst);
}
void registerUI() {
    WNDCLASS wc{};
    wc.lpfnWndProc = Window::proc;
    wc.hInstance = GetModuleHandle(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIcon(wc.hInstance, MAKEINTRESOURCE(101));
    wc.lpszClassName = L"LiteBox.UI";
    wc.style = CS_DBLCLKS;
    need(RegisterClass(&wc) != 0);
}
void Window::create(const wchar_t* name, DWORD style, DWORD ex) {
    if (h)
        return;
    need(CreateWindowEx(ex, L"LiteBox.UI", name, style, CW_USEDEFAULT, CW_USEDEFAULT, 940, 680, nullptr,
                        nullptr, GetModuleHandle(nullptr), this) != nullptr);
    dpi = GetDpiForWindow(h) / 96.f;
    setTheme();
}
void Window::setTheme() {
    BOOL dark = isDark();
    pal = arcadeFont() ? arcadePalette(dark) : dark ? night : day;
    DwmSetWindowAttribute(h, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    if (fieldWindow)
        fieldWindow->setTheme();
    redraw();
}
Window::~Window() {
    dispose();
}
void Window::dispose() {
    tipWindow.reset();
    fieldWindow.reset();
    if (h) {
        SetWindowLongPtr(h, GWLP_USERDATA, 0);
        DestroyWindow(h);
        h = edit = nullptr;
    }
}
namespace {
// A parent render target cannot draw over the independent HWND used by Field.
struct Tooltip final : Window {
    wstring label;
    void paint(Canvas& g) override {
        g.t->Clear(ColorF(pal.ink));
        g.text(label, box(0, 0, w, v), pal.panel, 12, false, true);
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_NCHITTEST)
            return HTTRANSPARENT;
        if (m == WM_MOUSEACTIVATE)
            return MA_NOACTIVATE;
        return Window::event(m, a, b);
    }
};
} // namespace
RECT tooltipBounds(RECT anchor, RECT work, float dpi, float labelWidth) {
    const LONG gap =
        std::min({lround(8 * dpi), (work.right - work.left) / 4, (work.bottom - work.top) / 4});
    const LONG cx = std::min(LONG(ceilf((labelWidth + 24) * dpi)), work.right - work.left - 2 * gap);
    const LONG cy = std::min(lround(32 * dpi), work.bottom - work.top - 2 * gap);
    const LONG x = std::clamp(anchor.left + (anchor.right - anchor.left - cx) / 2, work.left + gap,
                              work.right - gap - cx);
    LONG y = anchor.top - gap - cy;
    if (y < work.top + gap)
        y = anchor.bottom + gap;
    y = std::clamp(y, work.top + gap, work.bottom - gap - cy);
    return {x, y, x + cx, y + cy};
}
void Window::dismissTooltip() {
    KillTimer(h, 45);
    tipWindow.reset();
}
void Window::showTooltip() {
    const auto label = hint(hot);
    if (!hot || !label || down || at(mouse) != hot || !IsWindowVisible(h))
        return;
    for (auto [id, r] : buttons) {
        if (id != hot)
            continue;
        RECT anchor{lround(r.left * dpi), lround(r.top * dpi), lround(r.right * dpi),
                    lround(r.bottom * dpi)};
        MapWindowPoints(h, nullptr, reinterpret_cast<POINT*>(&anchor), 2);
        MONITORINFO mi{sizeof(mi)};
        if (!GetMonitorInfo(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &mi))
            return;
        auto pane = std::make_unique<Tooltip>();
        pane->label = label;
        auto popup =
            CreateWindowEx(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"LiteBox.UI", L"", WS_POPUP, anchor.left,
                           anchor.top, 1, 1, h, nullptr, GetModuleHandle(nullptr), pane.get());
        if (!popup)
            return;
        pane->dpi = GetDpiForWindow(popup) / 96.f;
        pane->pal = pal;
        auto rect = tooltipBounds(anchor, mi.rcWork, pane->dpi, textWidth(label, 12, false));
        DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
        DwmSetWindowAttribute(popup, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
        if (SetWindowPos(popup, HWND_TOP, rect.left, rect.top, rect.right - rect.left,
                         rect.bottom - rect.top, SWP_NOACTIVATE | SWP_SHOWWINDOW)) {
            tipWindow = std::move(pane);
            RedrawWindow(popup, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        }
        break;
    }
}
wstring Window::input() {
    wstring s(GetWindowTextLength(edit) + 1, 0);
    s.resize(GetWindowText(edit, s.data(), int(s.size())));
    return s;
}
// Only window shortcuts toggle. Preserve live jobs and unsaved documents without invoking Close.
bool Window::toggleShortcut(int command) {
    struct Search {
        int command;
        Window* match;
    } search{command, nullptr};
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND hwnd, LPARAM param) -> BOOL {
            auto& lookup = *reinterpret_cast<Search*>(param);
            if (GetClassLongPtr(hwnd, GCLP_WNDPROC) != reinterpret_cast<ULONG_PTR>(Window::proc))
                return TRUE;
            auto win = reinterpret_cast<Window*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
            if (!win || !win->shortcutCommand || win->shortcutCommand != lookup.command)
                return TRUE;
            lookup.match = win;
            return FALSE;
        },
        LPARAM(&search));
    auto win = search.match;
    if (!win || !IsWindowEnabled(win->h))
        return false;
    if (IsWindowVisible(win->h) && !IsIconic(win->h)) {
        win->dismissTooltip();
        win->shortcutHidden = true;
        ShowWindow(win->h, SW_HIDE);
        return true;
    }
    if (!win->shortcutHidden && !IsIconic(win->h))
        return false;
    ShowWindow(win->h, IsIconic(win->h) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(win->h);
    if (win->edit && IsWindowVisible(win->edit))
        SetFocus(win->edit);
    win->redraw();
    return true;
}
void Window::present(int command) {
    setTheme();
    fade = 0;
    SetTimer(h, 44, 16, nullptr);
    ShowWindow(h, command);
    SetForegroundWindow(h);
    SetFocus(h);
    redraw();
}
void Window::reset() {
    drop();
    target.Reset();
    buttons.clear();
    dismissTooltip();
    down = hot = 0;
}
void Window::hide() {
    shortcutHidden = false;
    KillTimer(h, 44);
    ShowWindow(h, SW_HIDE);
    if (fieldWindow)
        fieldWindow->reset();
    reset();
}
int Window::at(P pt) {
    for (auto& [id, r] : buttons)
        if (hit(r, pt))
            return id;
    return 0;
}
void Window::button(Canvas& g, int id, R r, UINT code, bool sel, const wstring& label, bool primary) {
    buttons.emplace_back(id, r);
    bool over = hot == id;
    UINT fg = primary ? 0xffffff : sel ? pal.accent : pal.ink;
    if (arcadeFont() && !label.empty() && height(r)>=28) {
        const bool active=primary || sel;
        const UINT border=pal.line;
        fg=active ? 0x18393a : pal.ink;
        if(down==id) r.top+=2;
        g.fill(r,border,2);
        g.fill({r.left+1.5f,r.top+1.5f,r.right-1.5f,r.bottom-(down==id?1.5f:3.5f)},
               active ? (isDark()?pal.accent:pal.soft) : over?pal.hover:pal.panel,1);
        if(over) g.stroke(r,pal.accent,2,1.5f);
    } else if (primary || over || sel)
        g.fill(r, primary ? (over ? 0x505bd9 : 0x5965e8) : sel ? pal.soft : pal.hover, 8);
    if (sel && over && !primary)
        g.fill(r, pal.accent, 8, .08f);
    if (down == id && !arcadeFont()) {
        g.fill(r, pal.ink, 8, .12f);
        r.top += 2;
    }
    if (code && !label.empty()) {
        // Measure with the drawing font. Wide Latin capitals can exceed half an em.
        float advance = ceilf(textWidth(label, 13, true));
        float group = std::min(width(r) - 6, advance + 24);
        float x = (r.left + r.right - group) / 2;
        g.glyph(code, box(x - 2, r.top, 20, height(r)), fg);
        g.text(label, box(x + 19, r.top, group - 18, height(r)), fg, 13, true, true);
    } else if (code)
        g.glyph(code, r, fg);
    else if (!label.empty())
        g.text(label, r, fg, 13, true, true);
}
LRESULT Window::event(UINT m, WPARAM a, LPARAM b) {
    P pt{GET_X_LPARAM(b) / dpi, GET_Y_LPARAM(b) / dpi};
    switch (m) {
    case WM_CLOSE:
        hide();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
        setTheme();
        break;
    case WM_CONTEXTMENU:
        return 0;
    case WM_COMMAND:
        if (HWND(b) == edit && HIWORD(a) == EN_CHANGE)
            change();
        break;
    case WM_KEYDOWN:
        if (key(UINT(a)))
            return 0;
        break;
    case WM_DPICHANGED: {
        dpi = HIWORD(a) / 96.f;
        auto r = *(RECT*)b;
        reset();
        SetWindowPos(h, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER);
        redraw();
        return 0;
    }
    case WM_SIZE:
        if (target && a != SIZE_MINIMIZED && FAILED(target->Resize(SizeU(LOWORD(b), HIWORD(b)))))
            reset();
        redraw();
        break;
    case WM_TIMER:
        if (a == 45) {
            KillTimer(h, 45);
            showTooltip();
            return 0;
        }
        if (a == 44) {
            fade = std::min(1.f, fade + .16f);
            if (fade >= 1)
                KillTimer(h, a);
            redraw();
        }
        break;
    case WM_MOUSELEAVE:
        dismissTooltip();
        hot = 0;
        mouse = {-1, -1};
        redraw();
        break;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT tr{sizeof(tr), TME_LEAVE, h};
        TrackMouseEvent(&tr);
        mouse = pt;
        int id = at(pt);
        if (id != hot) {
            hot = id;
            dismissTooltip();
            if (!down && hint(id))
                SetTimer(h, 45, 380, nullptr);
            redraw();
        }
        if (id)
            SetCursor(LoadCursor(nullptr, IDC_HAND));
        break;
    }
    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONDOWN:
        if ((down = at(pt))) {
            SetCapture(h);
            redraw();
        }
        break;
    case WM_LBUTTONUP:
        if (down) {
            int id = std::exchange(down, 0);
            ReleaseCapture();
            if (at(pt) == id)
                action(id);
            redraw();
        }
        break;
    case WM_CAPTURECHANGED:
        if (down)
            redraw();
        down = 0;
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        Finally end{[&] { EndPaint(h, &ps); }};
        RECT r;
        GetClientRect(h, &r);
        if (!r.right || !r.bottom || !IsWindowVisible(h))
            return 0;
        w = r.right / dpi;
        v = r.bottom / dpi;
        if (!factory)
            check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()));
        if (!target)
            check(factory->CreateHwndRenderTarget(RenderTargetProperties(),
                                                  HwndRenderTargetProperties(h, SizeU(r.right, r.bottom)),
                                                  &target));
        target->SetDpi(dpi * 96, dpi * 96);
        buttons.clear();
        target->BeginDraw();
        try {
            Canvas g(target.Get());
            target->Clear(ColorF(pal.bg));
            paint(g);
            if (tipWindow && at(mouse) != hot)
                dismissTooltip();
            if (fade < 1)
                g.fill(box(0, 0, w, v), pal.bg, 0, (1 - fade) * .26f);
        } catch (...) {
            target->EndDraw();
            reset();
            throw;
        }
        HRESULT hr = target->EndDraw();
        if (FAILED(hr)) {
            reset();
            if (hr == D2DERR_RECREATE_TARGET)
                redraw();
            else
                check(hr);
        }
        if (edit && IsWindowVisible(edit))
            InvalidateRect(edit, nullptr, FALSE);
        return 0;
    }
    }
    return DefWindowProc(h, m, a, b);
}
LRESULT CALLBACK Window::proc(HWND hwnd, UINT m, WPARAM a, LPARAM b) {
    auto self = reinterpret_cast<Window*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
    if (m == WM_NCCREATE) {
        self = static_cast<Window*>(reinterpret_cast<CREATESTRUCT*>(b)->lpCreateParams);
        self->h = hwnd;
        SetWindowLongPtr(hwnd, GWLP_USERDATA, LONG_PTR(self));
    }
    if (!self)
        return DefWindowProc(hwnd, m, a, b);
    try {
        if (m == WM_SHOWWINDOW && a)
            self->shortcutHidden = false;
        if ((self->hot || self->tipWindow) &&
            (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK || m == WM_RBUTTONDOWN || m == WM_KEYDOWN ||
             m == WM_MOUSEWHEEL || m == WM_MOVE || m == WM_SIZE || m == WM_THEMECHANGED ||
             m == WM_SETTINGCHANGE || (m == WM_ACTIVATE && LOWORD(a) == WA_INACTIVE)))
            self->dismissTooltip();
        return self->event(m, a, b);
    } catch (...) {
        warn(L"窗口操作失败，请检查系统资源。");
        return 0;
    }
}
