#pragma once
#include "base.h"

// The WebView starts below this strip. Native hit testing remains available even
// while the renderer is loading or blocked. All coordinates here are client pixels.
namespace arcade {
struct TitleBar {
    static constexpr int heightDip = 48;
    int hover = -1, pressed = -1;
    ComPtr<ID2D1Factory> factory;
    ComPtr<ID2D1DCRenderTarget> surface;
    static int px(HWND h, int dip) { return MulDiv(dip, GetDpiForWindow(h), 96); }
    static RECT bounds(HWND h) {
        RECT area{};
        GetClientRect(h, &area);
        area.bottom = px(h, heightDip);
        return area;
    }
    static int button(HWND h, POINT point) {
        auto area = bounds(h);
        if (!PtInRect(&area, point))
            return -1;
        int index = (area.right - 1 - point.x) / px(h, 48);
        return index < 3 ? index : -1;
    }
    static void invalidate(HWND h) {
        auto bar = bounds(h);
        InvalidateRect(h, &bar, FALSE);
    }
    static LRESULT hit(HWND h, LPARAM l) {
        POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        ScreenToClient(h, &p);
        auto bar = bounds(h);
        RECT rc{};
        GetClientRect(h, &rc);
        if (!IsZoomed(h)) {
            const int band = px(h, 5);
            bool left = p.x < 0, right = p.x >= rc.right;
            if (p.y < band) {
                if (p.x < px(h, 10))
                    return HTTOPLEFT;
                if (p.x >= rc.right - px(h, 10))
                    return HTTOPRIGHT;
                return HTTOP;
            }
            if (p.y >= rc.bottom)
                return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
            if (left)
                return HTLEFT;
            if (right)
                return HTRIGHT;
        }
        if (PtInRect(&bar, p) && button(h, p) < 0)
            return HTCAPTION;
        return HTCLIENT;
    }
    void paint(HWND h, HDC dc, int skin) {
        const auto rect = bounds(h);
        if (rect.right <= 0)
            return;
        if (!factory)
            check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()));
        if (!surface) {
            auto props = D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_DEFAULT,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
            check(factory->CreateDCRenderTarget(&props, &surface));
        }
        check(surface->BindDC(dc, &rect));
        float dpi = float(GetDpiForWindow(h));
        surface->SetDpi(dpi, dpi);
        float width = rect.right * 96.f / dpi;
        const bool dark = isDark();
        const UINT ink = dark ? 0xf6ffe9 : 0x18393a;
        const UINT edge = dark ? 0x0a1621 : 0x18393a;
        const UINT mint[] = {0x6ce6b5, 0xffabc5, 0x80d9ff};
        const UINT light[] = {0xecf5db, 0xffe8ee, 0xe1f4ff};
        auto bg = dark ? 0x263645 : 0xfffef1;
        surface->BeginDraw();
        surface->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
        Canvas g(surface.Get());
        g.fill(box(0, 0, width, heightDip), bg);
        g.fill(box(0, heightDip - 2, width, 2), edge);
        g.text(L"汽水游戏厅", box(57, 0, 128, 46), ink, 19, true);
        for (int i = 0; i < 3; i++) {
            float x = width - (i + 1) * 48.f;
            bool down = pressed == i && hover == i;
            auto fill = i == 0 ? 0xff867a : (hover == i ? mint[skin] : dark ? 0x374b56 : light[skin]);
            auto fg = i == 0 || hover == i ? 0x18393a : ink;
            float y = down ? 8.f : 6.f;
            g.fill(box(x + 3, y, 38, down ? 33.f : 35.f), edge, 3);
            g.fill(box(x + 5, y + 2, 34, 29), fill, 1);
            float cx = x + 22, cy = y + 16;
            if (i == 2)
                g.fill(box(cx - 7, cy + 4, 14, 3), fg);
            else if (i == 1) {
                if (IsZoomed(h)) {
                    g.stroke(box(cx - 4, cy - 7, 11, 11), fg, 0, 2);
                    g.fill(box(cx - 7, cy - 4, 11, 11), fill);
                    g.stroke(box(cx - 7, cy - 4, 11, 11), fg, 0, 2);
                } else
                    g.stroke(box(cx - 6, cy - 6, 12, 12), fg, 0, 2);
            } else
                for (int n = -3; n <= 3; n++) {
                    g.fill(box(cx + 2 * n - 1, cy + 2 * n - 1, 3, 3), fg);
                    g.fill(box(cx - 2 * n - 1, cy + 2 * n - 1, 3, 3), fg);
                }
        }
        if (FAILED(surface->EndDraw()))
            surface.Reset();
        DrawIconEx(dc, px(h, 13), px(h, 5), LoadIconW(GetModuleHandle(nullptr), MAKEINTRESOURCE(101)),
                   px(h, 36), px(h, 36), 0, nullptr, DI_NORMAL);
    }
    LRESULT mouse(HWND h, UINT m, LPARAM l) {
        POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        const int target = button(h, p);
        if (m == WM_MOUSEMOVE) {
            TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, h, 0};
            TrackMouseEvent(&tracking);
            if (hover == target)
                return 0;
            hover = target;
        } else if (m == WM_LBUTTONDOWN) {
            if (target < 0)
                return 0;
            pressed = hover = target;
            SetCapture(h);
        } else if (m == WM_LBUTTONUP) {
            int chosen = pressed;
            pressed = -1;
            if (GetCapture() == h)
                ReleaseCapture();
            if (chosen >= 0 && target == chosen)
                PostMessage(h, WM_SYSCOMMAND,
                            chosen == 0   ? SC_CLOSE
                            : chosen == 2 ? SC_MINIMIZE
                            : IsZoomed(h) ? SC_RESTORE
                                          : SC_MAXIMIZE,
                            0);
        } else {
            hover = -1;
            if (m == WM_CAPTURECHANGED)
                pressed = -1;
        }
        invalidate(h);
        return 0;
    }
};
} // namespace arcade
