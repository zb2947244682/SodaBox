#include "d2d.hpp"
#include <windowsx.h>
#include <dwmapi.h>
#include <shobjidl.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <type_traits>
namespace zui {
using namespace detail;
static thread_local int windows;
Application::Application() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    check(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
}
Application::~Application() {
    CoUninitialize();
}
int Application::run() {
    MSG msg{};
    while (windows) {
        int result = GetMessageW(&msg, nullptr, 0, 0);
        if (result <= 0)
            return result ? 1 : static_cast<int>(msg.wParam);
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
struct Window::Impl {
    using Ptr = std::shared_ptr<Node>;
    HWND hwnd{};
    Renderer renderer;
    using Icon = std::unique_ptr<std::remove_pointer_t<HICON>, decltype(&DestroyIcon)>;
    Icon smallIcon{nullptr, DestroyIcon}, largeIcon{nullptr, DestroyIcon};
    std::uint16_t iconId{};
    bool loadIcons(std::uint16_t id, UINT dpi) {
        auto load = [=](int x, int y) {
            auto handle = LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(id), IMAGE_ICON,
                                     GetSystemMetricsForDpi(x, dpi), GetSystemMetricsForDpi(y, dpi), 0);
            return Icon(static_cast<HICON>(handle), DestroyIcon);
        };
        auto newSmall = load(SM_CXSMICON, SM_CYSMICON);
        auto newLarge = load(SM_CXICON, SM_CYICON);
        if (!newSmall || !newLarge)
            return false;
        SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(newSmall.get()));
        SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(newLarge.get()));
        smallIcon = std::move(newSmall);
        largeIcon = std::move(newLarge);
        iconId = id;
        return true;
    }
    Theme theme = Theme::Light();
    Element root;
    bool dirty = true;
    Ptr hover, focus, press;
    int key{};
    float scale() const {
        float value = GetDpiForWindow(hwnd) / 96.f;
        RECT area{};
        if ((options.logicalWidthFloor > 0 || options.logicalHeightFloor > 0) &&
            GetClientRect(hwnd, &area) && area.right > 0 && area.bottom > 0) {
            if (options.logicalWidthFloor > 0)
                value = std::min(value, float(area.right) / options.logicalWidthFloor);
            if (options.logicalHeightFloor > 0)
                value = std::min(value, float(area.bottom) / options.logicalHeightFloor);
        }
        return std::max(.25f, value);
    }
    std::shared_ptr<int> lifetime = std::make_shared<int>(0);
    WindowOptions options;
    bool full = false;
    WINDOWPLACEMENT placement{sizeof(WINDOWPLACEMENT)};
    LONG_PTR savedStyle{};
    std::function<bool(unsigned)> keyHandler;
    std::function<bool(float)> wheelHandler;
    std::function<void()> pointerHandler, displayHandler, tick;
    void coverMonitor() {
        MONITORINFO mi{sizeof(MONITORINFO)};
        if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
            auto r = mi.rcMonitor;
            SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                         SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
        }
    }
    void fullscreen(bool enabled) {
        if (full == enabled || !hwnd)
            return;
        if (enabled) {
            if (!GetWindowPlacement(hwnd, &placement))
                throw std::runtime_error("cannot read window placement");
            if (IsZoomed(hwnd))
                ShowWindow(hwnd, SW_RESTORE);
            savedStyle = GetWindowLongPtrW(hwnd, GWL_STYLE);
            full = true;
            SetWindowLongPtrW(hwnd, GWL_STYLE, (savedStyle & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
            coverMonitor();
        } else {
            full = false;
            SetWindowLongPtrW(hwnd, GWL_STYLE, savedStyle);
            SetWindowPlacement(hwnd, &placement);
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                         SWP_FRAMECHANGED | SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        refresh(true);
    }
    explicit Impl(WindowOptions o) : options(o) {
        WNDCLASSW wc{};
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"ZUI.Native.1";
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            throw std::runtime_error("Window class failed");
        auto dpi = GetDpiForSystem();
        RECT r{0, 0, MulDiv(o.width, dpi, 96), MulDiv(o.height, dpi, 96)};
        if (!o.customCaptionHeight)
            AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
        if (!CreateWindowExW(0, wc.lpszClassName, o.title.c_str(),
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                             r.right - r.left, r.bottom - r.top, nullptr, nullptr, wc.hInstance, this))
            throw std::runtime_error("Window creation failed");
        ++windows;
    }
    HWND edit{};
    WNDPROC original{};
    HFONT font{};
    HBRUSH bgBrush{};
    COLORREF fg{}, bg{};
    int fontHeight{};
    bool syncing{};
    std::wstring editStart;
    ~Impl() {
        for (auto &layer : layers)
            Tree::get(layer.below).notify = {};
        Tree::get(root).notify = {};
        if (hwnd)
            DestroyWindow(hwnd);
        if (font)
            DeleteObject(font);
        if (bgBrush)
            DeleteObject(bgBrush);
    }
    static LRESULT CALLBACK editorProc(HWND h, UINT m, WPARAM w, LPARAM l) {
        auto p = reinterpret_cast<Impl *>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (!p)
            return DefWindowProcW(h, m, w, l);
        try {
            if (m == WM_KEYDOWN && w == VK_TAB) {
                p->tab(GetKeyState(VK_SHIFT) < 0);
                return 0;
            }
            if (m == WM_KEYDOWN && w == VK_ESCAPE && p->focus) {
                auto node = p->focus;
                auto saved = p->editStart;
                bool changed = node->text != saved;
                node->text = saved;
                p->setFocus({});
                if (changed)
                    if (auto fn = node->change)
                        fn(saved);
                if (auto fn = node->cancelEdit)
                    fn();
                return 0;
            }
            if (m == WM_KEYDOWN && w == VK_RETURN) {
                p->activate(p->focus);
                return 0;
            }
            if (m == WM_KEYDOWN && w == 'A' && GetKeyState(VK_CONTROL) < 0) {
                SendMessageW(h, EM_SETSEL, 0, -1);
                return 0;
            }
            if (m == WM_CHAR && (w == VK_TAB || w == VK_RETURN || w == VK_ESCAPE))
                return 0;
            if (m == WM_MOUSEWHEEL)
                return SendMessageW(p->hwnd, m, w, l);
            return CallWindowProcW(p->original, h, m, w, l);
        } catch (...) {
            PostQuitMessage(1);
            return 0;
        }
    }
    std::wstring editorText() {
        std::wstring result(static_cast<size_t>(GetWindowTextLengthW(edit)) + 1, L'\0');
        result.resize(GetWindowTextW(edit, result.data(), static_cast<int>(result.size())));
        return result;
    }
    void syncEditor(bool start = false) {
        if (!focus || !focus->editable) {
            if (edit && IsWindowVisible(edit)) {
                if (GetFocus() == edit)
                    SetFocus(hwnd);
                ShowWindow(edit, SW_HIDE);
            }
            return;
        }
        if (!edit) {
            edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL, 0, 0, 1, 1, hwnd,
                                   nullptr, GetModuleHandleW(nullptr), nullptr);
            if (!edit)
                throw std::runtime_error("Edit creation failed");
            SetWindowLongPtrW(edit, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
            original = reinterpret_cast<WNDPROC>(
                SetWindowLongPtrW(edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(editorProc)));
            SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
        }
        const Theme *t = &theme;
        for (auto p = focus; p; p = p->parent.lock())
            if (p->theme) {
                t = &*p->theme;
                break;
            }
        auto rgb = [](Color c) { return RGB(c.r * 255, c.g * 255, c.b * 255); };
        fg = rgb(t->foreground);
        if (!bgBrush || bg != rgb(t->background)) {
            bg = rgb(t->background);
            if (bgBrush)
                DeleteObject(bgBrush);
            bgBrush = CreateSolidBrush(bg);
        }
        int height = static_cast<int>(std::round(14 * scale()));
        if (fontHeight != height) {
            auto next = CreateFontW(-height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                    0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
            SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(next), FALSE);
            if (font)
                DeleteObject(font);
            font = next;
            fontHeight = height;
        }
        if (start)
            editStart = focus->text;
        SendMessageW(edit, EM_SETLIMITTEXT, focus->maxLength, 0);
        if (start || editorText() != focus->text) {
            syncing = true;
            SetWindowTextW(edit, focus->text.c_str());
            syncing = false;
        }
        auto r = focus->bounds;
        float d = scale();
        auto px = [d](float x) { return static_cast<int>(std::round(x * d)); };
        int x = px(r.x + 12), y = px(r.y + (r.h - 21) / 2), width = std::max(1, px(r.w - 24)),
            h = px(21);
        RECT clip{x, y, x + width, y + h};
        for (auto p = focus; p; p = p->parent.lock()) {
            auto b = p->bounds;
            RECT a{px(b.x), px(b.y), px(b.x + b.w), px(b.y + b.h)};
            IntersectRect(&clip, &clip, &a);
        }
        OffsetRect(&clip, -x, -y);
        auto region = CreateRectRgnIndirect(&clip);
        if (!SetWindowRgn(edit, region, FALSE))
            DeleteObject(region);
        SetWindowPos(edit, HWND_TOP, x, y, width, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        if (start) {
            SetFocus(edit);
            SendMessageW(edit, EM_SETSEL, 0, -1);
        }
    }
    void refresh(bool layout = false) {
        dirty |= layout;
        if (hwnd)
            InvalidateRect(hwnd, nullptr, FALSE);
    }
    void setHover(Ptr p) {
        if (hover)
            hover->state.hovered = false;
        hover = p;
        if (p)
            p->state.hovered = true;
        refresh();
    }
    void setFocus(Ptr p, bool keyboard = false) {
        if (focus)
            focus->state.focused = focus->state.focusVisible = false;
        focus = p;
        if (p) {
            p->state.focused = true;
            p->state.focusVisible = keyboard;
            if (keyboard)
                Tree::reveal(*p);
        }
        syncEditor(true);
        refresh();
    }
    Ptr dragging;
    float dragStart{}, dragOffset{};
    Ptr thumbAt(Node &node, float x, float y) {
        if (!node.visible || node.state.disabled || !node.bounds.contains(x, y))
            return {};
        if (node.scrollable && node.limit > 0 && Tree::thumb(node).contains(x, y))
            return node.shared_from_this();
        for (auto it = node.children.rbegin(); it != node.children.rend(); ++it)
            if (auto found = thumbAt(Tree::get(*it), x, y))
                return found;
        return {};
    }
    void cancel() {
        dragging.reset();
        if (press)
            press->state.pressed = false;
        press = {};
        key = 0;
        if (hwnd && GetCapture() == hwnd)
            ReleaseCapture();
        refresh();
    }
    void choose(Ptr trigger) {
        auto items = trigger->choices;
        if (!items || items->empty())
            return;
        auto panel = ListView(items->size(), [items](size_t i) { return items->at(i); }, 34);
        panel.width(std::max(130.f, trigger->bounds.w)).height(std::min(238.f, 34.f * items->size()));
        auto &list = Tree::get(panel);
        list.selection = trigger->selection;
        if (list.selection)
            panel.scrollTo(*list.selection * 34.f);
        panel.onClick([this, trigger, items] {
            auto next = root.selection();
            pop(false);
            if (!next || !valid(trigger) || items != trigger->choices || next == trigger->selection)
                return;
            Tree::handle(trigger).selected(*next);
            if (auto notify = trigger->select)
                notify(*next);
        });
        open(panel, {}, trigger);
    }
    void activate(Ptr p) {
        if (p && valid(p) && p->choices) {
            choose(p);
            return;
        }
        if (p && valid(p))
            Tree::handle(p).invoke();
    }
    bool valid(Ptr p) {
        for (; p; p = p->parent.lock()) {
            if (!p->visible || p->state.disabled)
                return false;
            if (p.get() == &Tree::get(root))
                return true;
        }
        return false;
    }
    void content(Element e) {
        auto &n = Tree::get(e);
        if (n.notify || !n.parent.expired())
            throw std::invalid_argument("attached root");
        cancel();
        setHover({});
        setFocus({});
        Tree::get(root).notify = {};
        root = e;
        n.notify = [this](bool layout) {
            if (focus && !valid(focus))
                setFocus({});
            if (hover && !valid(hover))
                setHover({});
            if ((press && !valid(press)) || (dragging && !valid(dragging)))
                cancel();
            refresh(layout);
        };
        refresh(true);
    }
    void tab(bool back) {
        std::vector<Ptr> v;
        auto visit = [&](auto &&self, Node &n) -> void {
            if (!n.visible || n.state.disabled)
                return;
            if (auto parent = n.parent.lock(); parent && parent->segmented && !n.state.checked)
                return;
            if (n.choices || n.click || n.toggle || n.editable || n.label)
                v.push_back(n.shared_from_this());
            for (auto e : n.children)
                self(self, Tree::get(e));
        };
        visit(visit, Tree::get(root));
        if (v.empty())
            return;
        auto i = std::find(v.begin(), v.end(), focus);
        if (back)
            setFocus(i == v.begin() || i == v.end() ? v.back() : *--i, true);
        else
            setFocus(i == v.end() || ++i == v.end() ? v.front() : *i, true);
    }
    struct Layer {
        Element below;
        std::weak_ptr<Node> previous;
        std::weak_ptr<Node> anchor;
        std::function<void()> dismiss;
        bool popup;
    };
    std::vector<Layer> layers;
    void open(Element panel, std::function<void()> dismiss, Ptr anchor = {}) {
        auto &n = Tree::get(panel);
        if (n.notify || !n.parent.expired() || (anchor && !valid(anchor)))
            throw std::invalid_argument("invalid overlay");
        layers.push_back({root, focus, anchor, std::move(dismiss), bool(anchor)});
        root = Element();
        content(panel);
        // A native editor needs its final width before EM_SETSEL scrolls to the caret.
        RECT area{};
        GetClientRect(hwnd, &area);
        arrangeRoots(area);
        tab(false);
    }
    void pop(bool dismissed) {
        if (layers.empty())
            return;
        cancel();
        setHover({});
        setFocus({});
        auto layer = std::move(layers.back());
        layers.pop_back();
        Tree::get(root).notify = {};
        root = layer.below;
        if (auto prev = layer.previous.lock(); prev && valid(prev))
            setFocus(prev, true);
        refresh(true);
        if (dismissed && layer.dismiss)
            layer.dismiss();
    }
    Rect arrangePanel(Node &node, Layer &layer, Rect client) {
        float width = std::min(node.desiredW > 0 ? node.desiredW : 420.f, std::max(0.f, client.w - 16));
        float height = std::min(node.desiredH, std::max(0.f, client.h - 16));
        if (auto p = layer.anchor.lock()) {
            auto a = p->bounds;
            float above = std::max(0.f, a.y - 8), below = std::max(0.f, client.h - a.y - a.h - 8);
            bool up = height > below && above > below;
            height = std::min(height, up ? above : below);
            return {std::clamp(a.x, 0.f, client.w - width), up ? a.y - height - 4 : a.y + a.h + 4,
                    width, height};
        }
        return {(client.w - width) / 2, (client.h - height) / 2, width, height};
    }
    void arrangeRoots(RECT r) {
        Rect client{0, 0, r.right / scale(), r.bottom / scale()};
        for (size_t i = 0; i <= layers.size(); ++i) {
            auto &node = Tree::get(i == layers.size() ? root : layers[i].below);
            Tree::measure(node, &renderer);
            Tree::arrange(node, i ? arrangePanel(node, layers[i - 1], client) : client);
        }
        dirty = false;
    }
    void render() {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd, &ps);
        RECT r{};
        GetClientRect(hwnd, &r);
        bool again = false;
        try {
            if (r.right && r.bottom) {
                auto &n = Tree::get(root);
                if (dirty) {
                    arrangeRoots(r);
                    syncEditor();
                }
                renderer.begin(hwnd, r.right, r.bottom, scale() * 96, theme.background);
                for (auto &layer : layers) {
                    Tree::draw(Tree::get(layer.below), renderer, theme);
                    if (!layer.popup)
                        renderer.box({0, 0, r.right / scale(), r.bottom / scale()}, Color{0, 0, 0, .5f},
                                     0, 0);
                }
                Tree::draw(n, renderer, theme);
                again = !renderer.end();
            }
        } catch (...) {
            EndPaint(hwnd, &ps);
            throw;
        }
        EndPaint(hwnd, &ps);
        if (again)
            refresh();
    }
    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
        auto p = reinterpret_cast<Impl *>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (m == WM_NCCREATE) {
            p = static_cast<Impl *>(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams);
            p->hwnd = h;
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(p));
        }
        if (!p)
            return DefWindowProcW(h, m, w, l);
        try {
            return p->message(m, w, l);
        } catch (...) {
            PostQuitMessage(1);
            return 0;
        }
    }
    LRESULT message(UINT m, WPARAM w, LPARAM l) {
        auto hit = [&] {
            return Tree::hit(root, GET_X_LPARAM(l) / scale(), GET_Y_LPARAM(l) / scale());
        };
        switch (m) {
        case WM_NCCALCSIZE:
            if (options.customCaptionHeight || full)
                return 0;
            break;
        case WM_GETMINMAXINFO: {
            auto info = reinterpret_cast<MINMAXINFO *>(l);
            MONITORINFO mi{sizeof(MONITORINFO)};
            if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi))
                break;
            auto r = full ? mi.rcMonitor : mi.rcWork;
            if (options.customCaptionHeight || full) {
                info->ptMaxPosition = {r.left - mi.rcMonitor.left, r.top - mi.rcMonitor.top};
                info->ptMaxSize = {r.right - r.left, r.bottom - r.top};
            }
            if (options.minWidth)
                info->ptMinTrackSize.x =
                    std::min(r.right - r.left,
                             static_cast<LONG>(options.minWidth * (GetDpiForWindow(hwnd) / 96.f)));
            if (options.minHeight)
                info->ptMinTrackSize.y =
                    std::min(r.bottom - r.top,
                             static_cast<LONG>(options.minHeight * (GetDpiForWindow(hwnd) / 96.f)));
            return 0;
        }
        case WM_NCHITTEST: {
            if (full)
                return HTCLIENT;
            if (!options.customCaptionHeight)
                break;
            if (!layers.empty())
                return HTCLIENT;
            POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            ScreenToClient(hwnd, &pt);
            RECT area{};
            GetClientRect(hwnd, &area);
            float x = pt.x / scale(), y = pt.y / scale();
            if (!IsZoomed(hwnd)) {
                bool left = x < 6, right = x >= area.right / scale() - 6;
                if (y < 6)
                    return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
                if (y >= area.bottom / scale() - 6)
                    return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
                if (left || right)
                    return left ? HTLEFT : HTRIGHT;
            }
            return y < options.customCaptionHeight && !Tree::hit(root, x, y) ? HTCAPTION : HTCLIENT;
        }
        case WM_TIMER:
            if (w == 1) {
                if (auto fn = tick)
                    fn();
                return 0;
            }
            break;
        case WM_DISPLAYCHANGE:
            if (full)
                coverMonitor();
            if (auto fn = displayHandler)
                fn();
            return 0;
        case WM_NCDESTROY: {
            auto h = hwnd;
            SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            hwnd = nullptr;
            --windows;
            return DefWindowProcW(h, m, w, l);
        }
        case WM_CTLCOLOREDIT:
            if (edit && reinterpret_cast<HWND>(l) == edit) {
                auto dc = reinterpret_cast<HDC>(w);
                SetTextColor(dc, fg);
                SetBkColor(dc, bg);
                return reinterpret_cast<LRESULT>(bgBrush);
            }
            break;
        case WM_COMMAND:
            if (edit && reinterpret_cast<HWND>(l) == edit && HIWORD(w) == EN_CHANGE && !syncing &&
                focus && focus->editable) {
                auto p = focus;
                auto value = editorText();
                p->text = value;
                refresh();
                if (auto fn = p->change)
                    fn(value);
                return 0;
            }
            break;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            render();
            return 0;
        case WM_SIZE:
            refresh(true);
            return 0;
        case WM_DPICHANGED: {
            if (iconId)
                loadIcons(iconId, HIWORD(w));
            if (full) {
                refresh(true);
                return 0;
            }
            auto r = reinterpret_cast<RECT *>(l);
            SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            refresh(true);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            if (layers.empty())
                if (auto fn = wheelHandler)
                    if (fn(GET_WHEEL_DELTA_WPARAM(w) / 120.f))
                        return 0;
            if (!layers.empty() && layers.back().popup) {
                POINT cursor{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
                ScreenToClient(hwnd, &cursor);
                if (!root.bounds().contains(cursor.x / scale(), cursor.y / scale())) {
                    pop(true);
                    return 0;
                }
            }
            POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            ScreenToClient(hwnd, &p);
            if (Tree::wheel(Tree::get(root), p.x / scale(), p.y / scale(),
                            -48.f * GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA))
                return 0;
            break;
        }
        case WM_MOUSEMOVE: {
            if (auto fn = pointerHandler)
                fn();
            if (dragging) {
                float travel = dragging->bounds.h - Tree::thumb(*dragging).h;
                if (travel > 0) {
                    dragging->offset = std::clamp(dragOffset + (GET_Y_LPARAM(l) / scale() - dragStart) *
                                                                   dragging->limit / travel,
                                                  0.f, dragging->limit);
                    refresh(true);
                }
                return 0;
            }
            auto p = hit();
            if (p != hover)
                setHover(p);
            TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&t);
            return 0;
        }
        case WM_MOUSELEAVE:
            setHover({});
            return 0;
        case WM_LBUTTONDBLCLK: {
            auto p = hit();
            if (p && p->doubleClick) {
                cancel();
                setFocus(p);
                auto fn = p->doubleClick;
                fn();
                return 0;
            }
            [[fallthrough]];
        }
        case WM_LBUTTONDOWN:
            cancel();
            SetFocus(hwnd);
            if (!layers.empty() &&
                !root.bounds().contains(GET_X_LPARAM(l) / scale(), GET_Y_LPARAM(l) / scale())) {
                if (layers.back().popup)
                    pop(true);
                return 0;
            }
            dragStart = GET_Y_LPARAM(l) / scale();
            dragging = thumbAt(Tree::get(root), GET_X_LPARAM(l) / scale(), dragStart);
            if (dragging) {
                dragOffset = dragging->offset;
                SetCapture(hwnd);
                return 0;
            }
            setFocus(hit());
            if (focus && focus->editable) {
                POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
                MapWindowPoints(hwnd, edit, &pt, 1);
                SendMessageW(edit, WM_LBUTTONDOWN, w, MAKELPARAM(pt.x, pt.y));
                return 0;
            }
            press = focus;
            if (press) {
                SetCapture(hwnd);
                press->state.pressed = true;
                refresh();
            }
            return 0;
        case WM_LBUTTONUP:
            if (!key) {
                auto p = press;
                cancel();
                if (p && p == hit()) {
                    if (p->label)
                        Tree::selectRow(*p, static_cast<size_t>(
                                                (GET_Y_LPARAM(l) / scale() - p->bounds.y + p->offset) /
                                                p->rowHeight));
                    activate(p);
                }
            }
            return 0;
        case WM_CAPTURECHANGED:
        case WM_CANCELMODE:
            cancel();
            return 0;
        case WM_KILLFOCUS:
            if (edit && reinterpret_cast<HWND>(w) == edit)
                return 0;
            cancel();
            setFocus({});
            return 0;
        case WM_KEYDOWN:
            if (focus && (w == VK_LEFT || w == VK_RIGHT)) {
                if (auto group = focus->parent.lock();
                    group && group->segmented && !group->children.empty()) {
                    auto size = group->children.size();
                    auto index = (group->selection.value_or(0) + (w == VK_LEFT ? size - 1 : 1)) % size;
                    auto next = Tree::get(group->children[index]).shared_from_this();
                    setFocus(next, true);
                    activate(next);
                    return 0;
                }
            }
            if (layers.empty() && !(l & (1LL << 30))) {
                if (auto fn = keyHandler)
                    if (fn(static_cast<unsigned>(w)))
                        return 0;
                if (full && w == VK_ESCAPE) {
                    fullscreen(false);
                    return 0;
                }
            }
            if (focus && focus->choices && (w == VK_DOWN || w == VK_UP) && !(l & (1LL << 30))) {
                choose(focus);
                return 0;
            }
            if (focus && focus->label && focus->count) {
                auto list = focus;
                auto last = list->count - 1;
                auto i = list->selection.value_or(0);
                auto page = std::max<size_t>(1, static_cast<size_t>(list->bounds.h / list->rowHeight));
                switch (w) {
                case VK_HOME:
                    Tree::selectRow(*list, 0);
                    return 0;
                case VK_END:
                    Tree::selectRow(*list, last);
                    return 0;
                case VK_UP:
                    Tree::selectRow(*list, i ? i - 1 : 0);
                    return 0;
                case VK_DOWN:
                    Tree::selectRow(*list, list->selection ? std::min(last, i + 1) : 0);
                    return 0;
                case VK_PRIOR:
                    Tree::selectRow(*list, i > page ? i - page : 0);
                    return 0;
                case VK_NEXT:
                    Tree::selectRow(*list, std::min(last, i + page));
                    return 0;
                }
            }
            if (w == VK_TAB) {
                cancel();
                tab(GetKeyState(VK_SHIFT) < 0);
                return 0;
            }
            if (w == VK_ESCAPE) {
                cancel();
                if (!layers.empty() && !(l & (1LL << 30)))
                    pop(true);
                return 0;
            }
            if ((w == VK_SPACE || w == VK_RETURN) && focus && !press) {
                press = focus;
                key = static_cast<int>(w);
                press->state.pressed = true;
                refresh();
                return 0;
            }
            break;
        case WM_KEYUP:
            if (key && key == static_cast<int>(w)) {
                auto p = press;
                cancel();
                if (p == focus)
                    activate(p);
                return 0;
            }
            break;
        }
        return DefWindowProcW(hwnd, m, w, l);
    }
};
Window::Window(WindowOptions o) : impl(std::make_unique<Impl>(o)) {}
Window::~Window() = default;
void Window::showDialog(Element panel, std::function<void()> fn) {
    impl->open(panel, std::move(fn));
}
void Window::closeDialog() {
    impl->pop(false);
}
bool Window::hasDialog() const {
    return !impl->layers.empty();
}
void Window::setContent(Element e) {
    if (hasDialog())
        throw std::logic_error("close overlays before replacing content");
    impl->content(e);
}
void Window::setIconResource(std::uint16_t id) {
    if (!impl->hwnd)
        throw std::logic_error("closed window");
    if (!id || !impl->loadIcons(id, GetDpiForWindow(impl->hwnd)))
        throw std::runtime_error("Cannot load executable icon resource");
}
void Window::setTheme(Theme t) {
    impl->theme = t;
    BOOL dark = t.background.r < .5f;
    DwmSetWindowAttribute(impl->hwnd, 20, &dark, sizeof(dark));
    impl->refresh(true);
}
std::optional<std::wstring> Window::saveFile(std::wstring name, std::wstring extension) const {
    if (!impl->hwnd)
        throw std::logic_error("closed window");
    if (extension.empty() ||
        extension.find_first_not_of(
            L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != std::wstring::npos)
        throw std::invalid_argument("specify a file extension without dot");
    ComPtr<IFileSaveDialog> dialog;
    check(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)));
    FILEOPENDIALOGOPTIONS flags{};
    check(dialog->GetOptions(&flags));
    check(dialog->SetOptions(flags | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT | FOS_NOCHANGEDIR));
    auto pattern = L"*." + extension;
    COMDLG_FILTERSPEC spec{pattern.c_str(), pattern.c_str()};
    check(dialog->SetFileTypes(1, &spec));
    check(dialog->SetDefaultExtension(extension.c_str()));
    check(dialog->SetFileName(name.c_str()));
    auto hr = dialog->Show(impl->hwnd);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED))
        return std::nullopt;
    check(hr);
    ComPtr<IShellItem> item;
    check(dialog->GetResult(&item));
    PWSTR raw = nullptr;
    check(item->GetDisplayName(SIGDN_FILESYSPATH, &raw));
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(raw, CoTaskMemFree);
    return std::wstring(path.get());
}
bool Window::copyText(const std::wstring &value) const {
    if (!impl->hwnd)
        return false;
    size_t bytes = (value.size() + 1) * sizeof(wchar_t);
    auto data = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!data)
        return false;
    auto ptr = GlobalLock(data);
    if (!ptr) {
        GlobalFree(data);
        return false;
    }
    std::memcpy(ptr, value.c_str(), bytes);
    GlobalUnlock(data);
    if (!OpenClipboard(impl->hwnd)) {
        GlobalFree(data);
        return false;
    }
    bool ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, data);
    CloseClipboard();
    if (!ok)
        GlobalFree(data);
    return ok;
}
void Window::setTopmost(bool enabled) {
    if (impl->hwnd)
        SetWindowPos(impl->hwnd, enabled ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}
void Window::setFullscreen(bool enabled) {
    impl->fullscreen(enabled);
}
bool Window::fullscreen() const {
    return impl->full;
}
Element Window::windowControls() const {
    auto make = [weak = std::weak_ptr(impl->lifetime), host = impl.get()](std::wstring glyph,
                                                                          UINT action) {
        return Button(std::move(glyph), Variant::Ghost, Size::Small)
            .width(44)
            .onClick([weak, host, action] {
                if (weak.expired() || !host->hwnd)
                    return;
                if (action == SC_CLOSE)
                    PostMessageW(host->hwnd, WM_CLOSE, 0, 0);
                else if (action == SC_MINIMIZE)
                    ShowWindow(host->hwnd, SW_MINIMIZE);
                else if (!host->full)
                    ShowWindow(host->hwnd, IsZoomed(host->hwnd) ? SW_RESTORE : SW_MAXIMIZE);
            });
    };
    return HStack().height(32).width(132).children(
        {make(L"−", SC_MINIMIZE), make(L"□", SC_MAXIMIZE), make(L"×", SC_CLOSE)});
}
Element Window::titleBar(std::wstring title) const {
    if (impl->options.customCaptionHeight < 32)
        throw std::logic_error("custom caption requires at least 32 DIP");
    return HStack()
        .height(static_cast<float>(impl->options.customCaptionHeight))
        .align(Align::Center)
        .children({Element().width(16), Text(std::move(title), 15, 600).grow(), windowControls(),
                   Element().width(6)});
}
void Window::minimize() {
    if (impl->hwnd)
        ShowWindow(impl->hwnd, SW_MINIMIZE);
}
void Window::toggleMaximized() {
    if (impl->hwnd && !impl->full)
        ShowWindow(impl->hwnd, IsZoomed(impl->hwnd) ? SW_RESTORE : SW_MAXIMIZE);
}
void Window::onKey(std::function<bool(unsigned)> fn) {
    impl->keyHandler = std::move(fn);
}
void Window::onWheel(std::function<bool(float)> fn) {
    impl->wheelHandler = std::move(fn);
}
void Window::onPointerMove(std::function<void()> fn) {
    impl->pointerHandler = std::move(fn);
}
void Window::onDisplayChange(std::function<void()> fn) {
    impl->displayHandler = std::move(fn);
}
void Window::onTick(unsigned ms, std::function<void()> fn) {
    if (!impl->hwnd)
        throw std::logic_error("closed window");
    KillTimer(impl->hwnd, 1);
    impl->tick = {};
    if (ms && fn) {
        if (!SetTimer(impl->hwnd, 1, ms, nullptr))
            throw std::runtime_error("timer failed");
        impl->tick = std::move(fn);
    }
}
void Window::show() {
    ShowWindow(impl->hwnd, SW_SHOW);
    UpdateWindow(impl->hwnd);
}
void Window::close() {
    if (impl->hwnd)
        DestroyWindow(impl->hwnd);
}
void *Window::nativeHandle() const {
    return impl->hwnd;
}
} // namespace zui
