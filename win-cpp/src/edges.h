#pragma once
#include "base.h"
inline UINT sample(const Pixels& src, int x, int y) {
    x = std::clamp(x, 0, int(src.w) - 1);
    y = std::clamp(y, 0, int(src.h) - 1);
    auto p = src.data.data() + (size_t(y) * src.w + x) * 4;
    return (UINT(p[2]) << 16) | (UINT(p[1]) << 8) | p[0];
}
inline wstring colorLabel(UINT c, bool rgb) {
    wchar_t text[40];
    if (rgb)
        swprintf_s(text, L"rgb(%u, %u, %u)", c >> 16, (c >> 8) & 255, c & 255);
    else
        swprintf_s(text, L"#%06X", c);
    return text;
}
// Find a continuous boundary, ignoring isolated glyphs and fine texture.
inline RECT detectEdges(const Pixels& src, POINT cursor, RECT area) {
    RECT full{0, 0, LONG(src.w), LONG(src.h)};
    if (!IntersectRect(&area, &area, &full) || !PtInRect(&area, cursor))
        return full;
    auto edge = [&](bool vertical, int n, int along) {
        UINT a = vertical ? sample(src, n - 1, along) : sample(src, along, n - 1);
        UINT b = vertical ? sample(src, n, along) : sample(src, along, n);
        return std::max({abs(int(a >> 16) - int(b >> 16)), abs(int((a >> 8) & 255) - int((b >> 8) & 255)),
                         abs(int(a & 255) - int(b & 255))}) >= 15;
    };
    auto ray = [&](bool vertical, int sign, int end) {
        int along = vertical ? cursor.y : cursor.x;
        int from = (vertical ? cursor.x : cursor.y) + (sign > 0);
        for (int n = from; n != end; n += sign) {
            if (!edge(vertical, n, along))
                continue;
            int votes = 0;
            for (int d = -18; d <= 18; d += 3)
                votes += edge(vertical, n, along + d);
            if (votes >= 8)
                return n;
        }
        return end;
    };
    RECT r{ray(true, -1, area.left), ray(false, -1, area.top), ray(true, 1, area.right),
           ray(false, 1, area.bottom)};
    if (r.right - r.left < 34 || r.bottom - r.top < 20)
        return area;
    auto solid = [&](bool vertical, int n) {
        int lo = vertical ? r.top : r.left, hi = vertical ? r.bottom : r.right, votes = 0;
        for (int i = 1; i < 16; i++)
            votes += edge(vertical, n, lo + (hi - lo) * i / 16);
        return votes >= 10;
    };
    int found = 0;
    for (auto x : {r.left, r.right})
        if (x != area.left && x != area.right) {
            if (!solid(true, x))
                return area;
            found++;
        }
    for (auto y : {r.top, r.bottom})
        if (y != area.top && y != area.bottom) {
            if (!solid(false, y))
                return area;
            found++;
        }
    return found >= 2 ? r : area;
}
inline RECT windowRegion(HWND overlay, POINT local) {
    POINT pt = local;
    ClientToScreen(overlay, &pt);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfo(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi);
    RECT area = mi.rcMonitor;
    for (auto hwnd = GetTopWindow(nullptr); hwnd; hwnd = GetWindow(hwnd, GW_HWNDNEXT)) {
        if (hwnd == overlay || !IsWindowVisible(hwnd) || IsIconic(hwnd) ||
            (GetWindowLong(hwnd, GWL_EXSTYLE) & WS_EX_TRANSPARENT))
            continue;
        DWORD cloaked = 0;
        DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
        if (cloaked)
            continue;
        RECT r{};
        if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))))
            GetWindowRect(hwnd, &r);
        if (!PtInRect(&r, pt))
            continue;
        IntersectRect(&area, &area, &r);
        for (int depth = 0; depth < 12; depth++) {
            POINT p = pt;
            ScreenToClient(hwnd, &p);
            auto child = ChildWindowFromPointEx(hwnd, p, CWP_SKIPINVISIBLE | CWP_SKIPTRANSPARENT);
            if (!child || child == hwnd || !GetWindowRect(child, &r) || !PtInRect(&r, pt) ||
                r.right - r.left < 32 || r.bottom - r.top < 20)
                break;
            IntersectRect(&area, &area, &r);
            hwnd = child;
        }
        break;
    }
    MapWindowPoints(nullptr, overlay, (POINT*)&area, 2);
    return area;
}
