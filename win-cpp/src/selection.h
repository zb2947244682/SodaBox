#pragma once
#include "base.h"

namespace selection {
enum Handle { Left = 1, Top = 2, Right = 4, Bottom = 8, Move = 16 };
constexpr int grips[] = {Left | Top, Right | Top, Right | Bottom, Left | Bottom, Top, Right, Bottom, Left};
inline P anchor(R r, int grip) {
    return {grip & Left    ? r.left
            : grip & Right ? r.right
                           : (r.left + r.right) / 2,
            grip & Top      ? r.top
            : grip & Bottom ? r.bottom
                            : (r.top + r.bottom) / 2};
}
inline int handleAt(R r, P pt) {
    for (int grip : grips) {
        auto p = anchor(r, grip);
        if (fabsf(pt.x - p.x) <= 5 && fabsf(pt.y - p.y) <= 5)
            return grip;
    }
    if (hit(box(r.left - 2, r.top - 2, width(r) + 4, height(r) + 4), pt) &&
        !hit(box(r.left + 2, r.top + 2, width(r) - 4, height(r) - 4), pt))
        return Move;
    return 0;
}
inline LPCWSTR pointer(int grip) {
    switch (grip) {
    case Left | Top:
    case Right | Bottom:
        return IDC_SIZENWSE;
    case Right | Top:
    case Left | Bottom:
        return IDC_SIZENESW;
    case Left:
    case Right:
        return IDC_SIZEWE;
    case Top:
    case Bottom:
        return IDC_SIZENS;
    case Move:
        return IDC_SIZEALL;
    default:
        return IDC_CROSS;
    }
}
inline R resize(R initial, int grip, P delta, float w, float h, float minSize) {
    if (grip == Move) {
        auto x = std::clamp(initial.left + delta.x, 0.f, std::max(0.f, w - width(initial)));
        auto y = std::clamp(initial.top + delta.y, 0.f, std::max(0.f, h - height(initial)));
        return box(x, y, width(initial), height(initial));
    }
    float minW = std::min(minSize, width(initial)), minH = std::min(minSize, height(initial));
    if (grip & Left)
        initial.left = std::clamp(initial.left + delta.x, 0.f, std::max(0.f, initial.right - minW));
    if (grip & Right)
        initial.right = std::clamp(initial.right + delta.x, std::min(w, initial.left + minW), w);
    if (grip & Top)
        initial.top = std::clamp(initial.top + delta.y, 0.f, std::max(0.f, initial.bottom - minH));
    if (grip & Bottom)
        initial.bottom = std::clamp(initial.bottom + delta.y, std::min(h, initial.top + minH), h);
    return initial;
}
// Keep every control on the display containing the selection's lower right corner.
inline R toolbarRect(R sel, R display) {
    bool narrow = width(display) < 690;
    float length = narrow ? 372.f : 666.f, barHeight = narrow ? 96.f : 54.f;
    float x = std::clamp(sel.right - length, display.left + 8,
                         std::max(display.left + 8, display.right - length - 8));
    float y = sel.bottom + 12;
    if (y + barHeight > display.bottom - 8)
        y = sel.top - barHeight - 12;
    if (y < display.top + 8)
        y = display.bottom - 8 - barHeight;
    return box(x, y, length, barHeight);
}
inline R monitorBounds(HWND h, P local, float dpi) {
    POINT pt{lround(local.x * dpi), lround(local.y * dpi)};
    ClientToScreen(h, &pt);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfo(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &info);
    RECT r = info.rcMonitor;
    MapWindowPoints(nullptr, h, reinterpret_cast<POINT*>(&r), 2);
    return {r.left / dpi, r.top / dpi, r.right / dpi, r.bottom / dpi};
}
inline P constrained(P from, P end, int tool) {
    float x = end.x - from.x, y = end.y - from.y;
    if (tool == 1) {
        float side = std::max(fabsf(x), fabsf(y));
        return {from.x + copysignf(side, x), from.y + copysignf(side, y)};
    }
    constexpr float step = 3.14159265f / 4;
    float angle = roundf(atan2f(y, x) / step) * step;
    float dist = hypotf(x, y);
    return {from.x + dist * cosf(angle), from.y + dist * sinf(angle)};
}
} // namespace selection
