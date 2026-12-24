#include "base.h"
#include <fstream>
Pixels::Pixels(UINT x, UINT y) : w(x), h(y) {
    need(x && y && uint64_t(x) * y <= 100000000);
    data.resize(size_t(x) * y * 4);
}
ComPtr<IWICImagingFactory> imaging() {
    ComPtr<IWICImagingFactory> f;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)));
    return f;
}
Pic decode(const fs::path& path, const Bytes* memory, UINT limit) {
    auto f = imaging();
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> dec;
    if (memory) {
        need(memory->size() <= MAXDWORD);
        check(f->CreateStream(&stream));
        check(stream->InitializeFromMemory(const_cast<BYTE*>(memory->data()), DWORD(memory->size())));
        check(f->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec));
    } else
        check(f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                           WICDecodeMetadataCacheOnDemand, &dec));
    ComPtr<IWICBitmapFrameDecode> frame;
    check(dec->GetFrame(0, &frame));
    UINT w, h;
    check(frame->GetSize(&w, &h));
    need(w && h && uint64_t(w) * h <= 100000000);
    ComPtr<IWICBitmapSource> src = frame;
    if (limit && std::max(w, h) > limit) {
        auto longest = std::max(w, h);
        w = std::max(1u, UINT(uint64_t(w) * limit / longest));
        h = std::max(1u, UINT(uint64_t(h) * limit / longest));
        ComPtr<IWICBitmapScaler> scaler;
        check(f->CreateBitmapScaler(&scaler));
        check(scaler->Initialize(src.Get(), w, h, WICBitmapInterpolationModeFant));
        src = scaler;
    }
    auto p = std::make_shared<Pixels>(w, h);
    ComPtr<IWICFormatConverter> cv;
    check(f->CreateFormatConverter(&cv));
    check(cv->Initialize(src.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                         WICBitmapPaletteTypeCustom));
    check(cv->CopyPixels(nullptr, w * 4, UINT(p->data.size()), p->data.data()));
    return p;
}
Bytes png(const Pixels& p) {
    return converted(p, p.w, p.h, 0, 0);
}
Bytes converted(const Pixels& p, UINT width, UINT height, int rotation, int format) {
    need(width && height && uint64_t(width) * height <= 100000000 && format >= 0 && format <= 2);

    auto f = imaging();
    ComPtr<IStream> stream;
    check(CreateStreamOnHGlobal(nullptr, TRUE, &stream));
    ComPtr<IWICBitmapEncoder> enc;
    check(f->CreateEncoder(format == 1   ? GUID_ContainerFormatJpeg
                           : format == 2 ? GUID_ContainerFormatBmp
                                         : GUID_ContainerFormatPng,
                           nullptr, &enc));
    check(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame;
    check(enc->CreateNewFrame(&frame, nullptr));
    check(frame->Initialize(nullptr));
    check(frame->SetSize(width, height));
    auto fmt = format ? GUID_WICPixelFormat24bppBGR : GUID_WICPixelFormat32bppBGRA;
    check(frame->SetPixelFormat(&fmt));
    ComPtr<IWICBitmap> bitmap;
    check(f->CreateBitmapFromMemory(p.w, p.h, GUID_WICPixelFormat32bppPBGRA, p.w * 4, UINT(p.data.size()),
                                    const_cast<BYTE*>(p.data.data()), &bitmap));
    ComPtr<IWICBitmapSource> src = bitmap;
    if (rotation % 4) {
        ComPtr<IWICBitmapFlipRotator> rot;
        check(f->CreateBitmapFlipRotator(&rot));
        check(rot->Initialize(src.Get(), WICBitmapTransformOptions(rotation % 4)));
        src = rot;
    }
    UINT x, y;
    check(src->GetSize(&x, &y));
    if (width != x || height != y) {
        ComPtr<IWICBitmapScaler> scaler;
        check(f->CreateBitmapScaler(&scaler));
        check(scaler->Initialize(src.Get(), width, height, WICBitmapInterpolationModeFant));
        src = scaler;
    }
    if (format) {
        Pixels opaque(width, height);
        check(src->CopyPixels(nullptr, width * 4, UINT(opaque.data.size()), opaque.data.data()));
        for (size_t i = 0; i < opaque.data.size(); i += 4) {
            auto pixel = opaque.data.data() + i;
            for (int j = 0; j < 3; j++)
                pixel[j] = BYTE(std::min(255, pixel[j] + 255 - pixel[3]));
            pixel[3] = 255;
        }
        ComPtr<IWICBitmap> bg;
        check(f->CreateBitmapFromMemory(width, height, GUID_WICPixelFormat32bppPBGRA, width * 4,
                                        UINT(opaque.data.size()), opaque.data.data(), &bg));
        ComPtr<IWICFormatConverter> cv;
        check(f->CreateFormatConverter(&cv));
        check(
            cv->Initialize(bg.Get(), fmt, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
        check(frame->WriteSource(cv.Get(), nullptr));
    } else
        check(frame->WriteSource(src.Get(), nullptr));
    check(frame->Commit());
    check(enc->Commit());
    STATSTG st{};
    check(stream->Stat(&st, STATFLAG_NONAME));
    Bytes bytes(st.cbSize.QuadPart);
    check(stream->Seek({}, STREAM_SEEK_SET, nullptr));
    ULONG n;
    check(stream->Read(bytes.data(), ULONG(bytes.size()), &n));
    need(n == bytes.size());
    return bytes;
}
void saveFile(fs::path path, const Bytes& bytes) {
    auto tmp = path;
    tmp += L".litebox-" + to_wstring(GetCurrentProcessId()) + L".tmp";
    HANDLE file =
        CreateFile(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    need(file != INVALID_HANDLE_VALUE);
    DWORD n = 0;
    BOOL ok = WriteFile(file, bytes.data(), DWORD(bytes.size()), &n, nullptr);
    CloseHandle(file);
    if (!ok || n != bytes.size() || !MoveFileEx(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFile(tmp.c_str());
        need(false);
    }
}
Pic screen(RECT r) {
    auto p = std::make_shared<Pixels>(r.right - r.left, r.bottom - r.top);
    auto dc = GetDC(nullptr);
    need(dc != nullptr);
    Finally freeDC{[&] { ReleaseDC(nullptr, dc); }};
    auto mem = CreateCompatibleDC(dc);
    need(mem != nullptr);
    Finally done{[&] { DeleteDC(mem); }};
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), LONG(p->w), -LONG(p->h), 1, 32, BI_RGB};
    void* data{};
    auto bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &data, nullptr, 0);
    need(bm != nullptr);
    auto old = SelectObject(mem, bm);
    Finally cleanup{[&] {
        SelectObject(mem, old);
        DeleteObject(bm);
    }};
    need(BitBlt(mem, 0, 0, p->w, p->h, dc, r.left, r.top, SRCCOPY | CAPTUREBLT) != 0);
    GdiFlush();
    memcpy(p->data.data(), data, p->data.size());
    for (size_t i = 3; i < p->data.size(); i += 4)
        p->data[i] = 255;
    return p;
}
Pic fromDib(const void* data, size_t n) {
    BITMAPINFOHEADER bi{};
    need(n >= sizeof(bi));
    memcpy(&bi, data, sizeof(bi));
    need(bi.biSize >= sizeof(bi) && bi.biSize <= n && bi.biWidth > 0 && bi.biHeight &&
         bi.biHeight != LONG_MIN && bi.biPlanes == 1);
    need((bi.biBitCount == 24 || bi.biBitCount == 32) &&
         (bi.biCompression == BI_RGB || bi.biCompression == BI_BITFIELDS));
    size_t off = bi.biSize + size_t(bi.biClrUsed) * 4;
    if (bi.biCompression == BI_BITFIELDS) {
        need(n >= 52);
        DWORD masks[3];
        memcpy(masks, (const BYTE*)data + 40, 12);
        need(masks[0] == 0xff0000 && masks[1] == 0xff00 && masks[2] == 255);
        if (bi.biSize == 40)
            off += 12;
    }
    UINT x = bi.biWidth, y = abs(bi.biHeight), step = bi.biBitCount / 8;
    size_t stride = (size_t(x) * step + 3) & ~size_t(3);
    need(off <= n && y <= (n - off) / stride);
    auto p = std::make_shared<Pixels>(x, y);
    for (UINT j = 0; j < y; j++) {
        auto src = (const BYTE*)data + off + stride * (bi.biHeight < 0 ? j : y - 1 - j);
        auto dst = p->data.data() + size_t(j) * x * 4;
        for (UINT i = 0; i < x; i++, src += step, dst += 4) {
            memcpy(dst, src, 3);
            dst[3] = 255;
        }
    }
    return p;
}
Bytes dib(const Pixels& p) {
    BITMAPINFOHEADER bi{sizeof(bi), LONG(p.w), LONG(p.h), 1, 32, BI_RGB, DWORD(p.data.size())};
    Bytes data(sizeof(bi) + p.data.size());
    memcpy(data.data(), &bi, sizeof(bi));
    for (UINT i = 0; i < p.h; i++)
        memcpy(data.data() + sizeof(bi) + i * p.w * 4, p.data.data() + (p.h - i - 1) * p.w * 4, p.w * 4);
    return data;
}
bool publish(HWND owner, UINT format, const void* data, size_t n, const DWORD* expected) {
    auto mem = GlobalAlloc(GMEM_MOVEABLE, n);
    if (!mem)
        return false;
    auto dst = GlobalLock(mem);
    if (dst) {
        memcpy(dst, data, n);
        GlobalUnlock(mem);
        if (OpenClipboard(owner)) {
            bool ok = (!expected || *expected == GetClipboardSequenceNumber()) && EmptyClipboard() &&
                      SetClipboardData(format, mem);
            CloseClipboard();
            if (ok)
                return true;
        }
    }
    GlobalFree(mem);
    return false;
}
