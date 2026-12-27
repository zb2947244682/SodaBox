#pragma once
#include "base.h"
fs::path saveMediaAs(HWND, bool, const wstring&);
fs::path openFolder(HWND, const fs::path& initial, const wchar_t* title = L"选择源文件夹");
void showBili();
void stopBili();
fs::path chooseRemoteFile(HWND, bool);
void showMeeting();
void showRemoteTransfer(HWND, bool);
void stopMeeting();
void toggleOtp();
void stopOtp();
void showCast();
void stopCast();
fs::path saveCastLog(HWND);
void showGba(const fs::path& rom = {});
void stopGba();
bool gbaLoadShortcut();
void showCompression();
void stopCompression();
void showNetwork();
void stopNetwork();
void showGit(fs::path folder = {});
bool gitMenuInstalled(HKEY root = HKEY_CURRENT_USER);
void gitMenuService(bool enable, HKEY root = HKEY_CURRENT_USER);
void stopGit();
void showUsb();
void stopUsb();
void showAbout(HWND parent, bool rapid);
void showDetails(HWND parent, const wchar_t* title, const wstring& body);
struct ToolWindow : Window {
    void open(int shortcut, const wchar_t* title, int cx, int cy, int command = SW_SHOW) {
        shortcutCommand = shortcut;
        create(title, WS_POPUP | WS_CLIPCHILDREN | WS_MINIMIZEBOX, WS_EX_APPWINDOW);
        if (IsIconic(h))
            ShowWindow(h, command == SW_MAXIMIZE ? SW_MAXIMIZE : SW_RESTORE);
        if (IsWindowVisible(h)) {
            SetForegroundWindow(h);
            return;
        }
        if (command == SW_MAXIMIZE && IsZoomed(h)) {
            present(command);
            return;
        }
        POINT pt{};
        GetCursorPos(&pt);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfo(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi);
        auto r = mi.rcWork;
        SetWindowPos(h, nullptr, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
        dpi = GetDpiForWindow(h) / 96.f;
        LONG x = lround(cx * dpi), y = lround(cy * dpi);
        SetWindowPos(h, nullptr, (r.left + r.right - x) / 2, (r.top + r.bottom - y) / 2, x, y,
                     SWP_NOACTIVATE);
        DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
        DwmSetWindowAttribute(h, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
        present(command);
    }
    void header(Canvas& g, UINT icon, const wchar_t* label, int maximizeId = 0) {
        g.fill(box(0, 0, w, 58), pal.panel);
        g.glyph(icon, box(18, 10, 38, 38), pal.accent);
        g.text(label, box(62, 0, 240, 58), pal.ink, 18, true);
        button(g, 901, box(w - (maximizeId ? 134 : 92), 10, 38, 38), Icon::Minimize);
        if (maximizeId)
            button(g, maximizeId, box(w - 92, 10, 38, 38), IsZoomed(h) ? Icon::Restore : Icon::Maximize);
        button(g, 902, box(w - 50, 10, 38, 38), Icon::Close);
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_GETMINMAXINFO) {
            MONITORINFO mi{sizeof(mi)};
            if (GetMonitorInfo(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) {
                auto& limits = *reinterpret_cast<MINMAXINFO*>(b);
                limits.ptMaxPosition = {mi.rcWork.left - mi.rcMonitor.left,
                                        mi.rcWork.top - mi.rcMonitor.top};
                limits.ptMaxSize = {mi.rcWork.right - mi.rcWork.left, mi.rcWork.bottom - mi.rcWork.top};
                return 0;
            }
        }
        if (m == WM_NCHITTEST) {
            POINT pt{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            ScreenToClient(h, &pt);
            P pos{pt.x / dpi, pt.y / dpi};
            if (hit(box(0, 0, w, 54), pos) && !at(pos))
                return HTCAPTION;
        }
        if (m == WM_NCLBUTTONDBLCLK && a == HTCAPTION) {
            ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE);
            return 0;
        }
        if (m == WM_SYSCOMMAND && (a & 0xfff0) == SC_KEYMENU)
            return 0;
        return Window::event(m, a, b);
    }
    void action(int id) override {
        if (id == 901)
            ShowWindow(h, SW_MINIMIZE);
        if (id == 902)
            hide();
    }
};
