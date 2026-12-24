#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <map>
#include <stdexcept>
#include "tree.hpp"
namespace zui::detail {
using Microsoft::WRL::ComPtr;
inline void check(HRESULT hr) {
    if (FAILED(hr))
        throw std::runtime_error("Windows resource creation failed");
}
struct Renderer final : Canvas {
    ComPtr<ID2D1Factory> factory;
    ComPtr<IDWriteFactory> write;
    ComPtr<ID2D1RenderTarget> target;
    ComPtr<ID2D1HwndRenderTarget> windowTarget;
    ComPtr<ID2D1SolidColorBrush> brush;
    std::map<std::tuple<float, int, bool>, ComPtr<IDWriteTextFormat>> fonts;
    Renderer() {
        check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()));
        check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                  reinterpret_cast<IUnknown **>(write.GetAddressOf())));
    }
    ComPtr<ID2D1Bitmap> surface;
    std::weak_ptr<const std::vector<std::uint8_t>> uploaded;
    void bitmap(Rect viewport, const Bitmap &image, Fit fit) override {
        image.validate();
        if (!image.pixels || viewport.w <= 0 || viewport.h <= 0)
            return;
        auto dim = D2D1::SizeU(image.width, image.height);
        auto stride = image.width * 4;
        if (!surface || surface->GetPixelSize().width != image.width ||
            surface->GetPixelSize().height != image.height) {
            surface.Reset();
            auto props = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96, 96);
            check(target->CreateBitmap(dim, image.pixels->data(), stride, props, &surface));
        } else if (uploaded.lock() != image.pixels) {
            check(surface->CopyFromMemory(nullptr, image.pixels->data(), stride));
        }
        uploaded = image.pixels;
        pushClip(viewport);
        target->DrawBitmap(surface.Get(), rect(image.destination(viewport, fit)));
        popClip();
    }
    float pixelsPerDip() const override {
        float x, y;
        target->GetDpi(&x, &y);
        return x / 96.f;
    }
    void reset() {
        surface.Reset();
        uploaded.reset();
        brush.Reset();
        target.Reset();
        windowTarget.Reset();
    }
    void begin(HWND hwnd, UINT w, UINT h, float dpi, Color background) {
        auto size = D2D1::SizeU(w, h);
        if (target) {
            auto old = target->GetPixelSize();
            if ((old.width != w || old.height != h) && FAILED(windowTarget->Resize(size)))
                reset();
        }
        if (!target) {
            auto props = D2D1::HwndRenderTargetProperties(hwnd, size);
            if (FAILED(factory->CreateHwndRenderTarget(D2D1::RenderTargetProperties(), props,
                                                       &windowTarget)))
                check(factory->CreateHwndRenderTarget(
                    D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE), props,
                    &windowTarget));
            target = windowTarget;
            check(target->CreateSolidColorBrush(color(background), &brush));
        }
        target->SetDpi(dpi, dpi);
        target->BeginDraw();
        target->Clear(color(background));
    }
    bool end() {
        auto hr = target->EndDraw();
        if (hr == D2DERR_RECREATE_TARGET) {
            reset();
            return false;
        }
        check(hr);
        return true;
    }
    static D2D1_COLOR_F color(Color c) {
        return {c.r, c.g, c.b, c.a};
    }
    static D2D1_RECT_F rect(Rect r) {
        return {r.x, r.y, r.x + r.w, r.y + r.h};
    }
    void box(Rect r, Color c, float radius, float stroke) override {
        if (r.w <= 0 || r.h <= 0)
            return;
        brush->SetColor(color(c));
        auto rr = D2D1::RoundedRect(rect(r), radius, radius);
        if (stroke > 0)
            target->DrawRoundedRectangle(rr, brush.Get(), stroke);
        else
            target->FillRoundedRectangle(rr, brush.Get());
    }
    IDWriteTextFormat *font(float size, int weight, bool centered) {
        auto &f = fonts[{size, weight, centered}];
        if (!f) {
            check(write->CreateTextFormat(L"Segoe UI", nullptr, static_cast<DWRITE_FONT_WEIGHT>(weight),
                                          DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size,
                                          L"zh-CN", &f));
            f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            if (centered)
                f->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        return f.Get();
    }
    void text(Rect r, std::wstring_view s, Color c, float size, int weight, bool centered) override {
        if (s.empty() || r.w <= 0 || r.h <= 0)
            return;
        brush->SetColor(color(c));
        target->DrawText(s.data(), static_cast<UINT32>(s.size()), font(size, weight, centered), rect(r),
                         brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    float measure(std::wstring_view s, float size, int weight) override {
        ComPtr<IDWriteTextLayout> layout;
        check(write->CreateTextLayout(s.data(), static_cast<UINT32>(s.size()),
                                      font(size, weight, false), 65535, 65535, &layout));
        DWRITE_TEXT_METRICS metrics{};
        check(layout->GetMetrics(&metrics));
        return metrics.widthIncludingTrailingWhitespace;
    }
    void pushClip(Rect r) override {
        target->PushAxisAlignedClip(rect(r), D2D1_ANTIALIAS_MODE_ALIASED);
    }
    void popClip() override {
        target->PopAxisAlignedClip();
    }
};
} // namespace zui::detail
