#include "media.hpp"
#include <d3d11.h>
#include <dxgi1_2.h>
#include "scale.h"
#include "vertex.h"
namespace fc {
namespace {
// When the driver supplies a separate hardware pointer, only round-trip
// the small cursor rectangle through GDI. DrawIconEx also handles XOR masks.
void overlayCursor(Picture& frame, RECT screen) {
    CURSORINFO ci{};
    ci.cbSize = sizeof ci;
    if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING)) return;
    ICONINFO shape{};
    if (!GetIconInfo(ci.hCursor, &shape)) return;
    BITMAP bm{};
    GetObjectW(shape.hbmColor ? shape.hbmColor : shape.hbmMask, sizeof bm, &bm);
    int dw = screen.right - screen.left, dh = screen.bottom - screen.top;
    int w = MulDiv(bm.bmWidth, frame.w, dw), h = MulDiv(bm.bmHeight / (shape.hbmColor ? 1 : 2), frame.h, dh);
    if (shape.hbmColor) DeleteObject(shape.hbmColor);
    if (shape.hbmMask) DeleteObject(shape.hbmMask);
    int x = MulDiv(ci.ptScreenPos.x - screen.left - int(shape.xHotspot), frame.w, dw);
    int y = MulDiv(ci.ptScreenPos.y - screen.top - int(shape.yHotspot), frame.h, dh);
    int left = std::max(x, 0), top = std::max(y, 0);
    int width = std::min(x + w, frame.w) - left, height = std::min(y + h, frame.h) - top;
    if (width <= 0 || height <= 0 || width > 1024 || height > 1024) return;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = width;
    bi.bmiHeader.biHeight = -height;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return;
    void* bits{};
    auto bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp) {
        auto old = SelectObject(dc, bmp);
        auto copy = [&](bool toScreen) {
            for (int row = 0; row < height; row++) {
                auto p = frame.pixels.data() + ((top + row) * frame.w + left) * 4;
                auto b = (BYTE*)bits + row * width * 4;
                if (toScreen)
                    memcpy(p, b, width * 4);
                else
                    memcpy(b, p, width * 4);
            }
        };
        copy(false);
        DrawIconEx(dc, x - left, y - top, ci.hCursor, w, h, 0, nullptr, DI_NORMAL);
        GdiFlush();
        copy(true);
        SelectObject(dc, old);
        DeleteObject(bmp);
    }
    DeleteDC(dc);
}
class Gdi : public Capture {
    RECT rect;
    Quality q;
    HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    HBITMAP dib{};
    HGDIOBJ old{};
    void* bits = nullptr;

  public:
    Gdi(Display d, Quality quality) : rect(d.rect), q(quality) {
        BITMAPINFO bi{};
        auto& h = bi.bmiHeader;
        h.biSize = sizeof h;
        h.biWidth = q.width;
        h.biHeight = -q.height;
        h.biPlanes = 1;
        h.biBitCount = 32;
        dib = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (dib) old = SelectObject(dc, dib);
        SetStretchBltMode(dc, HALFTONE);
        SetBrushOrgEx(dc, 0, 0, nullptr);
    }
    ~Gdi() {
        if (old) SelectObject(dc, old);
        if (dib) DeleteObject(dib);
        if (dc) DeleteDC(dc);
        if (screen) ReleaseDC(nullptr, screen);
    }
    Image grab() override {
        int w = rect.right - rect.left, h = rect.bottom - rect.top;
        if (!old || !bits ||
            !StretchBlt(dc, 0, 0, q.width, q.height, screen, rect.left, rect.top, w, h, SRCCOPY | CAPTUREBLT))
            throw std::runtime_error("GDI capture");
        CURSORINFO cursor{};
        cursor.cbSize = sizeof cursor;
        if (GetCursorInfo(&cursor) && cursor.flags == CURSOR_SHOWING) {
            ICONINFO icon{};
            if (GetIconInfo(cursor.hCursor, &icon)) {
                DrawIconEx(dc, MulDiv(cursor.ptScreenPos.x - rect.left - int(icon.xHotspot), q.width, w),
                           MulDiv(cursor.ptScreenPos.y - rect.top - int(icon.yHotspot), q.height, h),
                           cursor.hCursor, MulDiv(GetSystemMetrics(SM_CXCURSOR), q.width, w),
                           MulDiv(GetSystemMetrics(SM_CYCURSOR), q.height, h), 0, nullptr, DI_NORMAL);
                if (icon.hbmColor) DeleteObject(icon.hbmColor);
                if (icon.hbmMask) DeleteObject(icon.hbmMask);
            }
        }
        GdiFlush();
        auto img = std::make_shared<Picture>(q.width, q.height);
        memcpy(img->pixels.data(), bits, img->pixels.size());
        return img;
    }
    wstring kind() const override { return L"GDI"; }
};
class Duplication : public Capture {
    Quality q;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGIOutputDuplication> dup;
    ComPtr<ID3D11Texture2D> desktop, scaled, staging;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11SamplerState> sampler;
    Image previous;
    RECT screen;
    bool pointer = false;
    int width, height;
    Tick created = now();

  public:
    Duplication(Display d, Quality quality)
        : q(quality), screen(d.rect), width(d.rect.right - d.rect.left), height(d.rect.bottom - d.rect.top) {
        ComPtr<IDXGIFactory1> factory;
        check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
        for (UINT i = 0; !dup; i++) {
            ComPtr<IDXGIAdapter1> adapter;
            check(factory->EnumAdapters1(i, &adapter));
            for (UINT j = 0;; j++) {
                ComPtr<IDXGIOutput> output;
                if (FAILED(adapter->EnumOutputs(j, &output))) break;
                DXGI_OUTPUT_DESC desc{};
                check(output->GetDesc(&desc));
                if (desc.Monitor != d.handle) continue;
                if (desc.Rotation != DXGI_MODE_ROTATION_IDENTITY) check(E_NOTIMPL);
                check(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                        D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &dev,
                                        nullptr, &context));
                ComPtr<IDXGIOutput1> out;
                check(output.As(&out));
                check(out->DuplicateOutput(dev.Get(), &dup));
                break;
            }
        }
        D3D11_TEXTURE2D_DESC td{};
        td.Width = width;
        td.Height = height;
        td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        check(dev->CreateTexture2D(&td, nullptr, &desktop));
        check(dev->CreateShaderResourceView(desktop.Get(), nullptr, &srv));
        td.Width = q.width;
        td.Height = q.height;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
        check(dev->CreateTexture2D(&td, nullptr, &scaled));
        check(dev->CreateRenderTargetView(scaled.Get(), nullptr, &rtv));
        td.BindFlags = 0;
        td.Usage = D3D11_USAGE_STAGING;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        check(dev->CreateTexture2D(&td, nullptr, &staging));
        check(dev->CreateVertexShader(vertexShader, sizeof vertexShader, nullptr, &vs));
        check(dev->CreatePixelShader(scaleShader, sizeof scaleShader, nullptr, &ps));
        D3D11_SAMPLER_DESC s{};
        s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        s.ComparisonFunc = D3D11_COMPARISON_NEVER;
        s.MaxLOD = D3D11_FLOAT32_MAX;
        check(dev->CreateSamplerState(&s, &sampler));
        D3D11_VIEWPORT vp{0, 0, float(q.width), float(q.height), 0, 1};
        context->RSSetViewports(1, &vp);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
        context->VSSetShader(vs.Get(), nullptr, 0);
        context->PSSetShader(ps.Get(), nullptr, 0);
        context->PSSetSamplers(0, 1, sampler.GetAddressOf());
        context->PSSetShaderResources(0, 1, srv.GetAddressOf());
    }
    Image grab() override {
        DXGI_OUTDUPL_FRAME_INFO fi{};
        ComPtr<IDXGIResource> res;
        auto hr = dup->AcquireNextFrame(12, &fi, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
            if (!previous && now() - created > 1200) check(hr);
            return previous;
        }
        check(hr);
        {
            struct Guard {
                IDXGIOutputDuplication* p;
                ~Guard() { p->ReleaseFrame(); }
            } guard{dup.Get()};
            ComPtr<ID3D11Texture2D> source;
            check(res.As(&source));
            D3D11_TEXTURE2D_DESC desc{};
            source->GetDesc(&desc);
            if (desc.Width != UINT(width) || desc.Height != UINT(height)) check(E_FAIL);
            context->CopyResource(desktop.Get(), source.Get());
        }
        context->Draw(3, 0);
        context->CopyResource(staging.Get(), scaled.Get());
        auto img = std::make_shared<Picture>(q.width, q.height);
        D3D11_MAPPED_SUBRESOURCE map{};
        check(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map));
        for (int y = 0; y < q.height; y++)
            memcpy(img->pixels.data() + y * q.width * 4, (BYTE*)map.pData + y * map.RowPitch, q.width * 4);
        context->Unmap(staging.Get(), 0);
        if (fi.LastMouseUpdateTime.QuadPart) pointer = fi.PointerPosition.Visible != FALSE;
        if (pointer) overlayCursor(*img, screen);
        previous = img;
        return previous;
    }
    wstring kind() const override { return L"DXGI + D3D11"; }
};
} // namespace
std::unique_ptr<Capture> capture(Display d, Quality q, bool gdi) {
    if (!gdi && d.handle) try {
            return std::make_unique<Duplication>(d, q);
        } catch (const std::exception& e) {
            log(L"DXGI 不可用 · " + wide(e.what()));
        }
    return std::make_unique<Gdi>(d, q);
}
} // namespace fc
