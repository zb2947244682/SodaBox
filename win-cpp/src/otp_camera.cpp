#include "otp.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/implements.h>
namespace otp {
Pic cameraFrame(UINT w, UINT h, const BYTE* buffer, size_t size, size_t first, LONG stride) {
    need(buffer && w >= 21 && h >= 21 && w <= 3072 && h <= 3072 && first < size &&
         size <= 128ull * 1024 * 1024);
    need(std::abs(int64_t(stride)) >= w * 4);
    auto frame = std::make_shared<Pixels>(w, h);
    for (UINT y = 0; y < h; y++) {
        auto offset = int64_t(first) + int64_t(y) * stride;
        need(offset >= 0 && size_t(offset) + w * 4 <= size);
        auto row = frame->data.data() + y * w * 4;
        memcpy(row, buffer + offset, w * 4);
        for (UINT x = 0; x < w; x++)
            row[x * 4 + 3] = 255;
    }
    return frame;
}
namespace {
struct ReaderCallback final
    : Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                   IMFSourceReaderCallback> {
    HANDLE readyEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    ComPtr<IMFSample> frame;
    HRESULT resultCode{};
    DWORD flags{};
    ~ReaderCallback() {
        if (readyEvent)
            CloseHandle(readyEvent);
    }
    HRESULT STDMETHODCALLTYPE OnReadSample(HRESULT hr, DWORD, DWORD sampleFlags, LONGLONG,
                                           IMFSample* sample) override {
        frame = sample;
        flags = sampleFlags;
        resultCode = hr;
        SetEvent(readyEvent);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnEvent(DWORD, IMFMediaEvent*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnFlush(DWORD) override { return S_OK; }
};
Pic readFrame(IMFSample* sample, UINT w, UINT h, LONG stride) {
    ComPtr<IMFMediaBuffer> buffer;
    check(sample->ConvertToContiguousBuffer(&buffer));
    ComPtr<IMF2DBuffer2> two;
    BYTE* data{};
    DWORD size{};
    if (SUCCEEDED(buffer.As(&two))) {
        BYTE* first{};
        check(two->Lock2DSize(MF2DBuffer_LockFlags_Read, &first, &stride, &data, &size));
        Finally release{[&] { two->Unlock2D(); }};
        need(first >= data);
        return cameraFrame(w, h, data, size, size_t(first - data), stride);
    }
    check(buffer->Lock(&data, nullptr, &size));
    Finally release{[&] { buffer->Unlock(); }};
    return cameraFrame(w, h, data, size, stride < 0 ? size_t(h - 1) * size_t(-int64_t(stride)) : 0, stride);
}
} // namespace
List cameraScan(const std::atomic_bool& cancelled, const std::function<void(Pic)>& preview) {
    if (cancelled)
        return {};
    check(MFStartup(MF_VERSION));
    Finally finish{[] { MFShutdown(); }};
    ComPtr<IMFAttributes> attr;
    check(MFCreateAttributes(&attr, 1));
    check(
        attr->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID));
    IMFActivate** devices{};
    UINT count{};
    check(MFEnumDeviceSources(attr.Get(), &devices, &count));
    Finally release{[&] {
        for (UINT i = 0; i < count; i++)
            devices[i]->Release();
        CoTaskMemFree(devices);
    }};
    need(count > 0);
    if (cancelled)
        return {};
    ComPtr<IMFMediaSource> source;
    check(devices[0]->ActivateObject(IID_PPV_ARGS(&source)));
    Finally close{[&] {
        source->Shutdown();
        devices[0]->ShutdownObject();
    }};
    auto callback = Microsoft::WRL::Make<ReaderCallback>();
    need(callback && callback->readyEvent);
    ComPtr<IMFAttributes> opts;
    check(MFCreateAttributes(&opts, 2));
    check(opts->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK, callback.Get()));
    check(opts->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE));
    ComPtr<IMFSourceReader> reader;
    check(MFCreateSourceReaderFromMediaSource(source.Get(), opts.Get(), &reader));
    ComPtr<IMFMediaType> type;
    check(MFCreateMediaType(&type));
    check(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    check(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32));
    constexpr DWORD video = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    check(reader->SetCurrentMediaType(video, nullptr, type.Get()));
    check(reader->GetCurrentMediaType(video, type.ReleaseAndGetAddressOf()));
    UINT w{}, h{};
    check(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &w, &h));
    need(w >= 21 && h >= 21 && w <= 3072 && h <= 3072);
    auto stride = LONG(MFGetAttributeUINT32(type.Get(), MF_MT_DEFAULT_STRIDE, w * 4));
    auto deadline = GetTickCount64() + 30000;
    ULONGLONG next{};
    while (!cancelled && GetTickCount64() < deadline) {
        check(reader->ReadSample(video, 0, nullptr, nullptr, nullptr, nullptr));
        for (;;) {
            DWORD wait = WaitForSingleObject(callback->readyEvent, 100);
            if (cancelled || GetTickCount64() >= deadline)
                return {};
            if (wait == WAIT_OBJECT_0)
                break;
            need(wait == WAIT_TIMEOUT);
        }
        check(callback->resultCode);
        need(!(callback->flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM |
                                  MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)));
        auto sample = std::move(callback->frame);
        if (!sample || GetTickCount64() < next)
            continue;
        next = GetTickCount64() + 125;
        auto frame = readFrame(sample.Get(), w, h, stride);
        preview(frame);
        try {
            return scan(*frame);
        } catch (const std::runtime_error&) {
        }
    }
    return {};
}
} // namespace otp
