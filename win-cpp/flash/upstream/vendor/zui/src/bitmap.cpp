#include <algorithm>
#include "d2d.hpp"
#include <wincodec.h>
namespace zui {
Bitmap renderBitmap(Element root, unsigned width, unsigned height, const Theme &theme) {
    using namespace detail;
    auto &node = Tree::get(root);
    if (!width || !height || width > 16384 || height > 16384 || node.notify || !node.parent.expired())
        throw std::invalid_argument("snapshot needs a detached tree and valid dimensions");
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                           IID_PPV_ARGS(&factory)));
    ComPtr<IWICBitmap> buffer;
    check(factory->CreateBitmap(width, height, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad,
                                &buffer));
    Renderer canvas;
    auto props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    check(canvas.factory->CreateWicBitmapRenderTarget(buffer.Get(), props, &canvas.target));
    check(canvas.target->CreateSolidColorBrush(Renderer::color(theme.background), &canvas.brush));
    Tree::measure(node, &canvas);
    Tree::arrange(node, {0, 0, float(width), float(height)});
    canvas.target->BeginDraw();
    canvas.target->Clear(Renderer::color(theme.background));
    Tree::draw(node, canvas, theme);
    check(canvas.target->EndDraw());
    canvas.reset();
    auto bytes = std::make_shared<std::vector<uint8_t>>(size_t(width) * height * 4);
    check(buffer->CopyPixels(nullptr, width * 4, static_cast<UINT>(bytes->size()), bytes->data()));
    return {width, height, bytes};
}
void Bitmap::savePng(const std::wstring &path) const {
    validate();
    if (!pixels || path.empty())
        throw std::invalid_argument("missing frame or output path");
    using namespace detail;
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                           IID_PPV_ARGS(&factory)));
    ComPtr<IWICStream> output;
    check(factory->CreateStream(&output));
    check(output->InitializeFromFilename(path.c_str(), GENERIC_WRITE));
    ComPtr<IWICBitmapEncoder> encoder;
    check(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder));
    check(encoder->Initialize(output.Get(), WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame;
    check(encoder->CreateNewFrame(&frame, nullptr));
    check(frame->Initialize(nullptr));
    check(frame->SetSize(width, height));
    auto format = GUID_WICPixelFormat24bppBGR;
    check(frame->SetPixelFormat(&format));
    if (format != GUID_WICPixelFormat24bppBGR)
        throw std::runtime_error("unsupported PNG format");
    // Ignore the spare channel, as in the Direct2D preview.
    std::vector<BYTE> row(3 * width);
    for (unsigned y = 0; y < height; ++y) {
        auto src = pixels->data() + size_t(y) * width * 4;
        for (unsigned x = 0; x < width; ++x)
            std::copy_n(src + 4 * x, 3, row.data() + 3 * x);
        check(frame->WritePixels(1, width * 3, width * 3, row.data()));
    }
    check(frame->Commit());
    check(encoder->Commit());
}
} // namespace zui
