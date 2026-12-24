#pragma once
#include "base.h"
#include <sstream>

namespace assist {
struct Gesture {
    enum Kind { Move, LeftDown, LeftUp, RightDown, RightUp, ScrollUp, ScrollDown, Key, Text };
    int kind{}, x{}, y{};
    bool parse(const wstring& message) {
        if (message.size() > 48)
            return false;
        std::wistringstream in(message);
        wchar_t extra{};
        if (!(in >> kind >> x >> y) || in >> extra)
            return false;
        if (kind == Text)
            return y == 0 && x >= 32 && x <= 0xffff && !(x >= 0xd800 && x <= 0xdfff);
        if (kind == Key)
            return y == 0 && (x == VK_RETURN || x == VK_BACK || x == VK_DELETE || x == VK_HOME ||
                              x == VK_END || (x >= VK_LEFT && x <= VK_DOWN));
        return kind >= Move && kind <= ScrollDown && x >= 0 && x <= 65535 && y >= 0 && y <= 65535;
    }
};

// A local user grants exactly one foreground window. No global keyboard/mouse injection.
class WindowGrant {
    HWND window{}, drag{};
    DWORD pid{};
    ULONGLONG until{};
    WPARAM held{};
    LPARAM lastPoint{};
    static bool available(HWND target, DWORD& process) {
        if (!target || !IsWindowVisible(target) || IsIconic(target) || !IsWindowEnabled(target) ||
            target == GetShellWindow() || !GetWindowThreadProcessId(target, &process) ||
            process == GetCurrentProcessId())
            return false;
        HANDLE app = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
        if (!app)
            return false;
        Finally done{[&] { CloseHandle(app); }};
        HANDLE token{};
        if (!OpenProcessToken(app, TOKEN_QUERY, &token))
            return false;
        Finally closeToken{[&] { CloseHandle(token); }};
        TOKEN_ELEVATION elevation{};
        DWORD size{};
        return GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) &&
               !elevation.TokenIsElevated;
    }
    RECT display{};
    bool sameMonitor() const {
        MONITORINFO mi{sizeof mi};
        return GetMonitorInfo(MonitorFromWindow(window, MONITOR_DEFAULTTONULL), &mi) &&
               EqualRect(&display, &mi.rcMonitor);
    }
    bool belongs(HWND target) const {
        DWORD process{};
        return target && GetAncestor(target, GA_ROOT) == window &&
               GetWindowThreadProcessId(target, &process) && process == pid;
    }

  public:
    bool active() const { return window != nullptr; }
    bool valid() const {
        return window && GetTickCount64() < until && GetForegroundWindow() == window && belongs(window) &&
               IsWindowVisible(window) && IsWindowEnabled(window) && !IsIconic(window) && sameMonitor();
    }
    void clear() {
        if (drag && belongs(drag))
            PostMessage(drag, held == MK_LBUTTON ? WM_LBUTTONUP : WM_RBUTTONUP, 0, lastPoint);
        held = 0;
        drag = window = nullptr;
        pid = 0;
        until = 0;
    }
    bool allowForeground() {
        clear();
        auto target = GetForegroundWindow();
        MONITORINFO mi{sizeof mi};
        if (!available(target, pid) ||
            !GetMonitorInfo(MonitorFromWindow(target, MONITOR_DEFAULTTONULL), &mi))
            return false;
        display = mi.rcMonitor;
        window = target;
        until = GetTickCount64() + 10 * 60 * 1000;
        return true;
    }
    void apply(const Gesture& g) {
        if (!valid())
            return;
        if (g.kind >= Gesture::Key) {
            GUITHREADINFO info{sizeof(info)};
            if (!GetGUIThreadInfo(GetWindowThreadProcessId(window, nullptr), &info) ||
                !belongs(info.hwndFocus))
                return;
            auto focus = info.hwndFocus;
            if (g.kind == Gesture::Text)
                PostMessage(focus, WM_CHAR, g.x, 1);
            else {
                auto scan = MapVirtualKey(g.x, MAPVK_VK_TO_VSC);
                LPARAM detail = 1 | (LPARAM(scan) << 16);
                PostMessage(focus, WM_KEYDOWN, g.x, detail);
                PostMessage(focus, WM_KEYUP, g.x, detail | 0xc0000000);
            }
            return;
        }
        POINT screen{display.left + MulDiv(g.x, display.right - display.left - 1, 65535),
                     display.top + MulDiv(g.y, display.bottom - display.top - 1, 65535)};
        HWND target = drag ? drag : WindowFromPoint(screen);
        if (!belongs(target))
            return;
        RECT r{};
        POINT pt = screen;
        if (!GetClientRect(target, &r) || !ScreenToClient(target, &pt) || (!drag && !PtInRect(&r, pt)))
            return;
        lastPoint = MAKELPARAM(pt.x, pt.y);
        if (g.kind == Gesture::Move)
            PostMessage(target, WM_MOUSEMOVE, held, lastPoint);
        else if (g.kind == Gesture::LeftDown || g.kind == Gesture::RightDown) {
            if (drag)
                return;
            drag = target;
            held = g.kind == Gesture::LeftDown ? MK_LBUTTON : MK_RBUTTON;
            PostMessage(target, held == MK_LBUTTON ? WM_LBUTTONDOWN : WM_RBUTTONDOWN, held, lastPoint);
        } else if (g.kind == Gesture::LeftUp || g.kind == Gesture::RightUp) {
            if (!drag)
                return;
            PostMessage(drag, held == MK_LBUTTON ? WM_LBUTTONUP : WM_RBUTTONUP, 0, lastPoint);
            drag = nullptr;
            held = 0;
        } else if (!drag)
            PostMessage(target, WM_MOUSEWHEEL, MAKEWPARAM(0, g.kind == Gesture::ScrollUp ? 120 : -120),
                        MAKELPARAM(screen.x, screen.y));
    }
};
} // namespace assist
