#pragma once
#include "base.h"
#include <array>
namespace pixels {
inline void cut(Canvas& g, R r, float p, UINT color) {
    p = std::min(p, std::min(width(r), height(r)) / 5);
    g.fill({r.left + 2 * p, r.top, r.right - 2 * p, r.bottom}, color);
    g.fill({r.left + p, r.top + p, r.right - p, r.bottom - p}, color);
    g.fill({r.left, r.top + 2 * p, r.right, r.bottom - 2 * p}, color);
}
inline R inset(R r, float n) {
    return {r.left + n, r.top + n, r.right - n, r.bottom - n};
}
inline void sky(Canvas& g, R area, float dpi, bool dark) {
    auto previous = g.t->GetAntialiasMode();
    g.t->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    g.t->PushAxisAlignedClip(area, D2D1_ANTIALIAS_MODE_ALIASED);
    const float p = std::max(1.f, roundf(height(area) * dpi / 112)) / dpi;
    auto w = int(ceilf(width(area) / p)), h = int(ceilf(height(area) / p));
    auto rect = [&](int x, int y, int a, int b, UINT c) {
        g.fill(box(area.left + x * p, area.top + y * p, a * p, b * p), c);
    };
    static constexpr UINT dusk[]{0x192342, 0x213456, 0x325477, 0x547fa2, 0x8ca1bd};
    static constexpr UINT morning[]{0x78cdf3, 0x91dbfb, 0xb1e9ff, 0xfff1cd, 0xffdbac};
    for (int i = 0; i < 5; ++i)
        rect(0, i * h / 6, w, h, dark ? dusk[i] : morning[i]);
    for (int i = 0; i < w / 9; i++) {
        int x = (i * 53 + 7) % w, y = (i * 23 + 3) % std::max(1, h * 2 / 3);
        if (dark) {
            rect(x, y, 1, 1, 0xc3e6ff);
            if (i % 4 == 0) {
                rect(x - 1, y, 3, 1, 0xffe29f);
                rect(x, y - 1, 1, 3, 0xffe29f);
            }
        } else if (i % 3 == 0) {
            rect(x, y, 22, 2, 0xfdfded);
            rect(x + 4, y - 2, 13, 2, 0xfdfded);
            rect(x + 7, y - 4, 6, 2, 0xfdfded);
        }
    }
    for (int layer = 0; layer < 3; layer++) {
        for (int x = 0; x < w; x += 2) {
            int peak = abs((x + layer * 19) % 56 - 28);
            int y = h - (3 - layer) * h / 10 + peak / 2;
            rect(x, y, 2, h,
                 dark ? (layer == 0   ? 0x334372
                         : layer == 1 ? 0x243459
                                      : 0x15253f)
                      : (layer == 0   ? 0x77bdab
                         : layer == 1 ? 0x4c967f
                                      : 0x286662));
        }
    }
    for (int x = 2; x < w; x += 13) {
        int y = h - 6 - (x * 11) % 10;
        rect(x, y, 2, h, 0x162f40);
        for (int j = 0; j < 4; j++)
            rect(x - j, y + j * 2, 2 + j * 2, 3, dark ? 0x15243e : 0x205a52);
    }
    g.t->PopAxisAlignedClip();
    g.t->SetAntialiasMode(previous);
}
inline void handheld(Canvas& g, R body, R lcd, const std::array<R, 10>& keys, Palette pal, float dpi,
                     unsigned pressed, int hot) {
    auto previous = g.t->GetAntialiasMode();
    g.t->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    const float p = std::max(1.f, roundf(height(body) * dpi / 86)) / dpi;
    constexpr UINT outline = 0x102d38, shine = 0xeaffea;
    const UINT shell = isDark() ? pal.accent : pal.soft;
    R back = body;
    back.top += 3 * p;
    cut(g, back, 5 * p, outline);
    auto face = inset(back, p);
    cut(g, face, 4 * p, 0x287072);
    face.bottom -= 3 * p;
    cut(g, face, 4 * p, shell);
    g.fill({face.left + 9 * p, face.top, face.right - 9 * p, face.top + p}, shine);
    cut(g, inset(lcd, -5 * p), 2 * p, outline);
    cut(g, inset(lcd, -4 * p), p, 0x33465c);
    cut(g, inset(lcd, -2 * p), p, 0x0b1c2e);
    const float logoTop = lcd.bottom + 5 * p;
    g.text(L"S O D A", box(lcd.left, logoTop, width(lcd), face.bottom - logoTop), outline, 3 * p, true, true);
    constexpr const wchar_t* names[] = {L"A", L"B", L"SELECT", L"START", L"", L"", L"", L"", L"R", L"L"};
    for (int i = 0; i < 10; i++) {
        R r = keys[i];
        const bool held = (pressed & (1u << i)) != 0, hover = hot == 100 + i;
        float step = std::min(p, height(r) / 10);
        if (held)
            r.top += step;
        auto color = i < 2 ? 0xffcd54 : i < 4 ? 0x285265 : i < 8 ? 0x304459 : 0xfff4cc;
        if (hover || held)
            color = i >= 2 && i < 8 ? 0x47779a : 0xff9984;
        float radius = i < 2 ? step * 1.3f : step;
        cut(g, r, radius, outline);
        R key = inset(r, step);
        key.bottom -= held ? 0 : step;
        cut(g, key, radius, color);
        const float cx = (key.left + key.right) / 2, cy = (key.top + key.bottom) / 2;
        if (i >= 4 && i <= 7) {
            float t = std::min(width(key), height(key)) / 9;
            for (int j = 0; j < 3; j++) {
                float a = (i % 2 == 0 ? 1.f : -1.f) * (1 - j) * t, b = (j + .5f) * t;
                g.fill(i < 6 ? box(cx + a - t * .5f, cy - b, t, b * 2)
                             : box(cx - b, cy - a - t * .5f, b * 2, t),
                       shine);
            }
        } else {
            g.text(names[i], key, i == 2 || i == 3 ? shine : outline,
                   std::min(height(key) * .69f, width(key) / (i == 2 || i == 3 ? 4.2f : 1.6f)), true, true);
        }
    }
    const float sx = (lcd.right + body.right) * .5f, sy = body.bottom - 18 * p;
    for (int n = -2; n <= 2; n++)
        g.fill(box(sx + n * 3 * p, sy - n * p, 1.5f * p, 7 * p), outline);
    g.t->SetAntialiasMode(previous);
}
} // namespace pixels
