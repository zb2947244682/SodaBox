#include "base.h"
#include <commctrl.h>
#include <imm.h>

namespace {
// Single-line editor shared by search, annotations, export dimensions and paths.
// IMM supplies composition text. DirectWrite owns layout, selection and caret geometry.
struct Field final : Window {
    Window& owner;
    wstring value, placeholder, composition;
    UINT caret{}, anchor{}, limit = 32767;
    bool masked = false;
    bool lit = true, dragging = false, composing = false;
    float size = 15, scroll = 0;
    ComPtr<IDWriteTextLayout> layout;
    struct Snapshot {
        wstring text;
        UINT anchor, caret;
    };
    std::deque<Snapshot> undo, redo;
    void remember(std::deque<Snapshot>& states) {
        if (states.size() == 24)
            states.pop_front();
        states.push_back({value, anchor, caret});
    }
    void revert(bool forward) {
        auto& states = forward ? redo : undo;
        if (states.empty())
            return;
        remember(forward ? undo : redo);
        auto last = std::move(states.back());
        states.pop_back();
        value = std::move(last.text);
        layout.Reset();
        select(last.anchor, last.caret);
        SendMessage(owner.h, WM_COMMAND, MAKEWPARAM(0, EN_CHANGE), LPARAM(h));
    }
    explicit Field(Window& p) : owner(p) {}
    UINT start() const { return std::min(anchor, caret); }
    UINT end() const { return std::max(anchor, caret); }
    UINT length() const { return UINT(value.size()); }
    UINT prev(UINT p) const {
        return !p                                                                            ? 0
               : p >= 2 && IS_LOW_SURROGATE(value[p - 1]) && IS_HIGH_SURROGATE(value[p - 2]) ? p - 2
                                                                                             : p - 1;
    }
    UINT next(UINT p) const {
        return p >= length()                                                   ? length()
               : p + 1 < length() && IS_SURROGATE_PAIR(value[p], value[p + 1]) ? p + 2
                                                                               : p + 1;
    }
    void blink() {
        lit = true;
        if (GetFocus() == h) {
            auto ms = GetCaretBlinkTime();
            if (ms && ms != INFINITE)
                SetTimer(h, 72, ms, nullptr);
        }
        redraw();
    }
    void select(UINT a, UINT c) {
        anchor = std::min(length(), a);
        caret = std::min(length(), c);
        blink();
    }
    void replace(wstring s, bool record = true) {
        if (record) {
            remember(undo);
            redo.clear();
        } else {
            undo.clear();
            redo.clear();
        }
        for (auto& ch : s)
            if (ch == '\r' || ch == '\n' || ch == '\t')
                ch = L' ';
        auto room = limit - std::min(limit, length() - (end() - start()));
        if (s.size() > room)
            s.resize(room);
        if (!s.empty() && IS_HIGH_SURROGATE(s.back()) && s.size() == room)
            s.pop_back();
        auto pos = start();
        value.replace(pos, end() - pos, s);
        layout.Reset();
        select(pos + UINT(s.size()), pos + UINT(s.size()));
        SendMessage(owner.h, WM_COMMAND, MAKEWPARAM(0, EN_CHANGE), LPARAM(h));
    }
    void copy(bool cut) {
        if (masked || start() == end())
            return;
        auto s = value.substr(start(), end() - start());
        if (publish(h, CF_UNICODETEXT, s.c_str(), (s.size() + 1) * 2) && cut)
            replace({});
    }
    void paste() {
        wstring s;
        {
            if (!OpenClipboard(h))
                return;
            Finally close{[] { CloseClipboard(); }};
            auto mem = GetClipboardData(CF_UNICODETEXT);
            if (!mem)
                return;
            auto ptr = static_cast<const wchar_t*>(GlobalLock(mem));
            if (!ptr)
                return;
            Finally unlock{[&] { GlobalUnlock(mem); }};
            s.assign(ptr, wcsnlen_s(ptr, std::min<size_t>(limit, GlobalSize(mem) / 2)));
        }
        replace(std::move(s));
    }
    void menu() {
        vector<Option> items;
        if (!masked && start() != end()) {
            items.push_back({1, L"剪切", Icon::Cut, L"Ctrl + X"});
            items.push_back({2, L"复制", Icon::Copy, L"Ctrl + C"});
        }
        if (IsClipboardFormatAvailable(CF_UNICODETEXT))
            items.push_back({3, L"粘贴", Icon::Clipboard, L"Ctrl + V"});
        items.push_back({4, L"全选", Icon::SelectAll, L"Ctrl + A"});
        switch (contextMenu(owner.h, items)) {
        case 1:
            copy(true);
            break;
        case 2:
            copy(false);
            break;
        case 3:
            paste();
            break;
        case 4:
            select(0, length());
            break;
        }
        if (IsWindowVisible(h) && GetForegroundWindow() == owner.h)
            SetFocus(h);
    }
    bool key(UINT k) override {
        owner.dismissTooltip();
        if (composing || k == VK_PROCESSKEY)
            return false;
        bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
        if (ctrl) {
            if (k == 'Z' || k == 'Y') {
                revert(k == 'Y' || shift);
                return true;
            }
            if (k == 'A') {
                select(0, length());
                return true;
            }
            if (k == 'V') {
                paste();
                return true;
            }
            if (k == 'C' || k == 'X') {
                copy(k == 'X');
                return true;
            }
        }
        if (k == VK_APPS) {
            menu();
            return true;
        }
        if (k != VK_HOME && k != VK_END && owner.key(k))
            return true;
        if ((k == VK_HOME || k == VK_END) && value.empty() && owner.key(k))
            return true;
        if (k == VK_DELETE || k == VK_BACK) {
            if (anchor == caret)
                anchor = k == VK_BACK ? prev(caret) : next(caret);
            if (anchor != caret)
                replace({});
            return true;
        }
        UINT p = caret;
        if (k == VK_LEFT)
            p = !shift && anchor != caret ? start() : prev(caret);
        else if (k == VK_RIGHT)
            p = !shift && anchor != caret ? end() : next(caret);
        else if (k == VK_HOME)
            p = 0;
        else if (k == VK_END)
            p = length();
        else
            return false;
        if (ctrl && k == VK_LEFT)
            while (p && !iswspace(value[p - 1]))
                p = prev(p);
        if (ctrl && k == VK_RIGHT)
            while (p < length() && !iswspace(value[p]))
                p = next(p);
        select(shift ? anchor : p, p);
        return true;
    }
    UINT hitText(float x) {
        if (!layout)
            return 0;
        BOOL trail{}, inside{};
        DWRITE_HIT_TEST_METRICS metrics{};
        check(layout->HitTestPoint(x + scroll, v / 2, &trail, &inside, &metrics));
        return std::min(length(), metrics.textPosition + (trail ? metrics.length : 0));
    }
    float xpos(UINT pos) {
        if (!layout)
            return 0;
        float x = 0, y = 0;
        DWRITE_HIT_TEST_METRICS m{};
        check(layout->HitTestTextPosition(pos, FALSE, &x, &y, &m));
        return x;
    }
    void paint(Canvas& g) override {
        auto& p = owner.pal;
        g.fill(box(0, 0, w, v), p.panel);
        if (!layout) {
            auto display = value;
            display.insert(caret, composition);
            if (masked)
                display.assign(display.size(), L'•');
            ComPtr<IDWriteTextFormat> format;
            check(writing()->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                              DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size,
                                              L"zh-CN", &format));
            format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            check(writing()->CreateTextLayout(display.data(), UINT(display.size()), format.Get(), 1000000,
                                              v, &layout));
        }
        float x = xpos(caret + UINT(composition.size()));
        scroll = std::max(0.f, std::max(x - w + 3, std::min(scroll, x - 1)));
        if (start() != end() && composition.empty()) {
            float l = xpos(start()) - scroll, r = xpos(end()) - scroll;
            g.fill(box(std::min(l, r), 1, fabsf(r - l), v - 2), p.soft, 2);
        }
        if (value.empty() && composition.empty())
            g.text(placeholder, box(2, 0, w - 2, v), p.sub, std::min(size, 14.f));
        else
            g.t->DrawTextLayout({-scroll, 0}, layout.Get(), g.color(p.ink), D2D1_DRAW_TEXT_OPTIONS_CLIP);
        if (!composition.empty())
            g.line({xpos(caret) - scroll, v - 2}, {x - scroll, v - 2}, p.accent);
        if (GetFocus() == h) {
            float cx = std::clamp(x - scroll, 1.f, std::max(1.f, w - 1));
            if (lit)
                g.line({cx, 2}, {cx, v - 2}, p.accent, 1.5f);
            if (auto ctx = ImmGetContext(h)) {
                CANDIDATEFORM form{};
                form.dwStyle = CFS_EXCLUDE;
                form.ptCurrentPos = {LONG(cx * dpi), LONG(v * dpi)};
                GetClientRect(h, &form.rcArea);
                ImmSetCandidateWindow(ctx, &form);
                ImmReleaseContext(h, ctx);
            }
        }
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        switch (m) {
        case WM_IME_SETCONTEXT:
            return DefWindowProc(h, m, a, b & ~ISC_SHOWUICOMPOSITIONWINDOW);
        case WM_IME_STARTCOMPOSITION:
            composing = true;
            return 0;
        case WM_IME_ENDCOMPOSITION:
            composing = false;
            composition.clear();
            layout.Reset();
            blink();
            return 0;
        case WM_IME_COMPOSITION: {
            auto ctx = ImmGetContext(h);
            if (!ctx)
                return 0;
            Finally release{[&] { ImmReleaseContext(h, ctx); }};
            auto read = [&](DWORD flag) {
                LONG bytes = ImmGetCompositionString(ctx, flag, nullptr, 0);
                if (bytes <= 0 || bytes > 65534)
                    return wstring{};
                wstring s(size_t(bytes) / 2, L'\0');
                ImmGetCompositionString(ctx, flag, s.data(), DWORD(s.size() * 2));
                return s;
            };
            if (b & GCS_RESULTSTR) {
                composition.clear();
                replace(read(GCS_RESULTSTR));
            }
            if (b & GCS_COMPSTR)
                composition = read(GCS_COMPSTR);
            layout.Reset();
            blink();
            return 0;
        }
        case WM_IME_CHAR:
            return 0;
        case WM_SIZE:
            layout.Reset();
            break;
        case WM_SHOWWINDOW:
            if (!a) {
                KillTimer(h, 72);
                composition.clear();
                composing = false;
                dragging = false;
                layout.Reset();
                reset();
            }
            break;
        case WM_SETCURSOR:
            SetCursor(LoadCursor(nullptr, IDC_IBEAM));
            return TRUE;
        case WM_SETFOCUS:
            blink();
            owner.redraw();
            return 0;
        case WM_KILLFOCUS:
            KillTimer(h, 72);
            owner.redraw();
            redraw();
            return 0;
        case WM_TIMER:
            if (a == 72) {
                lit = !lit;
                redraw();
                return 0;
            }
            break;
        case WM_CHAR:
            if (a >= 32 && a != 127 && !composing)
                replace(wstring(1, wchar_t(a)));
            return 0;
        case WM_UNDO:
            revert(false);
            return TRUE;
        case WM_PASTE:
            paste();
            return 0;
        case WM_COPY:
        case WM_CUT:
            copy(m == WM_CUT);
            return 0;
        case WM_GETTEXTLENGTH:
            if (masked)
                return 0;
            return length();
        case WM_GETTEXT:
            if (masked)
                return 0;
            if (a && b) {
                auto n = std::min(size_t(a - 1), value.size());
                memcpy((void*)b, value.data(), n * 2);
                ((wchar_t*)b)[n] = 0;
                return LRESULT(n);
            }
            return 0;
        case WM_SETTEXT:
            anchor = 0;
            caret = length();
            scroll = 0;
            composition.clear();
            replace(b ? (const wchar_t*)b : L"", false);
            return TRUE;
        case EM_SETLIMITTEXT:
            limit = a ? UINT(a) : 32767;
            return 0;
        case EM_SETSEL:
            select(UINT(a), UINT(b));
            return 0;
        case EM_SETCUEBANNER:
            placeholder = b ? (const wchar_t*)b : L"";
            redraw();
            return TRUE;
        case WM_MOUSEWHEEL:
            return SendMessage(owner.h, m, a, b);
        case WM_LBUTTONDBLCLK:
            select(0, length());
            return 0;
        case WM_LBUTTONDOWN: {
            SetFocus(h);
            SetCapture(h);
            dragging = true;
            auto i = hitText(GET_X_LPARAM(b) / dpi);
            select(GetKeyState(VK_SHIFT) < 0 ? anchor : i, i);
            return 0;
        }
        case WM_MOUSEMOVE:
            if (dragging)
                select(anchor, hitText(GET_X_LPARAM(b) / dpi));
            return 0;
        case WM_CAPTURECHANGED:
            dragging = false;
            return 0;
        case WM_LBUTTONUP:
            if (dragging)
                ReleaseCapture();
            return 0;
        case WM_RBUTTONUP:
            menu();
            return 0;
        }
        return Window::event(m, a, b);
    }
};
} // namespace
void maskInput(Window& window) {
    auto& field = static_cast<Field&>(window);
    field.masked = true;
    field.layout.Reset();
}
wstring fieldValue(Window& window) {
    return static_cast<Field&>(window).value;
}
void Window::field(R r, float size) {
    placeField(fieldWindow, edit, r, size);
}
void Window::placeField(std::unique_ptr<Window>& childWindow, HWND& handle, R r, float size) {
    if (!childWindow) {
        auto child = std::make_unique<Field>(*this);
        handle = CreateWindowEx(0, L"LiteBox.UI", L"", WS_CHILD, 0, 0, 0, 0, h, nullptr,
                                GetModuleHandle(nullptr), child.get());
        need(handle != nullptr);
        childWindow = std::move(child);
    }
    auto& control = static_cast<Field&>(*childWindow);
    if (control.size != size || control.dpi != dpi) {
        control.size = size;
        control.dpi = dpi;
        control.layout.Reset();
    }
    RECT old{};
    GetWindowRect(handle, &old);
    MapWindowPoints(nullptr, h, reinterpret_cast<POINT*>(&old), 2);
    int x = lround(r.left * dpi), y = lround(r.top * dpi), cx = lround(width(r) * dpi),
        cy = lround(height(r) * dpi);
    if (x != old.left || y != old.top || cx != old.right - old.left || cy != old.bottom - old.top)
        MoveWindow(handle, x, y, cx, cy, TRUE);
    if (!(GetWindowLong(handle, GWL_STYLE) & WS_VISIBLE))
        ShowWindow(handle, SW_SHOW);
}
