#include "media.hpp"
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <wmcodecdsp.h>
#include <codecapi.h>
#include <codec_api.h>
#include <libyuv.h>

namespace fc {
namespace {
// Resolve only at first use. A missing media pack must not prevent startup.
struct Foundation {
    HMODULE dll = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    template <class F> F function(const char* name) {
        FARPROC fp = dll ? GetProcAddress(dll, name) : nullptr;
        F result{};
        memcpy(&result, &fp, sizeof fp);
        return result;
    }
    decltype(&MFStartup) startup = function<decltype(&MFStartup)>("MFStartup");
    decltype(&MFShutdown) shutdown = function<decltype(&MFShutdown)>("MFShutdown");
    decltype(&MFCreateMediaType) type = function<decltype(&MFCreateMediaType)>("MFCreateMediaType");
    decltype(&MFCreateSample) sample = function<decltype(&MFCreateSample)>("MFCreateSample");
    decltype(&MFCreateMemoryBuffer) buffer =
        function<decltype(&MFCreateMemoryBuffer)>("MFCreateMemoryBuffer");
    bool ok =
        startup && shutdown && type && sample && buffer && SUCCEEDED(startup(MF_VERSION, MFSTARTUP_LITE));
    ~Foundation() {
        if (ok) shutdown();
        if (dll) FreeLibrary(dll);
    }
};
Foundation& mf() {
    static Foundation api;
    if (!api.ok) throw std::runtime_error("Media Foundation unavailable");
    return api;
}
ComPtr<IMFMediaType> mediaType(const GUID& sub, const Quality* q = nullptr) {
    ComPtr<IMFMediaType> t;
    check(mf().type(&t));
    check(t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    check(t->SetGUID(MF_MT_SUBTYPE, sub));
    if (q) {
        check(t->SetUINT64(MF_MT_FRAME_SIZE, (uint64_t(q->width) << 32) | q->height));
        check(t->SetUINT64(MF_MT_FRAME_RATE, (uint64_t(q->fps) << 32) | 1));
        check(t->SetUINT64(MF_MT_PIXEL_ASPECT_RATIO, (1ull << 32) | 1));
        check(t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
    }
    return t;
}
ComPtr<IMFSample> allocate(DWORD size, View data = {}) {
    ComPtr<IMFSample> s;
    check(mf().sample(&s));
    ComPtr<IMFMediaBuffer> b;
    check(mf().buffer(size, &b));
    if (!data.empty()) {
        BYTE* p;
        check(b->Lock(&p, nullptr, nullptr));
        memcpy(p, data.data(), data.size());
        b->Unlock();
        check(b->SetCurrentLength(DWORD(data.size())));
    }
    check(s->AddBuffer(b.Get()));
    return s;
}
struct Transform {
    ComPtr<IMFTransform> t;
    ComPtr<ICodecAPI> api;
    LONGLONG time = 0;
    explicit Transform(REFCLSID id) {
        mf();
        check(CoCreateInstance(id, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&t)));
        t.As(&api);
        ComPtr<IMFAttributes> attrs;
        if (SUCCEEDED(t->GetAttributes(&attrs))) attrs->SetUINT32(MF_LOW_LATENCY, TRUE);
    }
    void option(const GUID& key, unsigned value, bool flag = false) {
        if (!api) return;
        VARIANT v{};
        if (flag) {
            v.vt = VT_BOOL;
            v.boolVal = value ? VARIANT_TRUE : VARIANT_FALSE;
        } else {
            v.vt = VT_UI4;
            v.ulVal = value;
        }
        api->SetValue(&key, &v);
    }
    void begin() {
        check(t->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0));
        check(t->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0));
    }
    void input(View bytes, int fps) {
        auto s = allocate(DWORD(bytes.size()), bytes);
        check(s->SetSampleTime(time));
        check(s->SetSampleDuration(10000000 / fps));
        time += 10000000 / fps;
        check(t->ProcessInput(0, s.Get(), 0));
    }
    HRESULT output(Bytes& data) {
        MFT_OUTPUT_STREAM_INFO info{};
        check(t->GetOutputStreamInfo(0, &info));
        if (info.cbSize > 64 * 1024 * 1024) check(E_INVALIDARG);
        ComPtr<IMFSample> sample;
        if (!(info.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES))
            sample = allocate(std::max<DWORD>(1, info.cbSize));
        MFT_OUTPUT_DATA_BUFFER out{};
        out.pSample = sample.Get();
        DWORD flags = 0;
        HRESULT hr = t->ProcessOutput(0, 1, &out, &flags);
        if (out.pEvents) out.pEvents->Release();
        if (out.pSample != sample.Get()) sample.Attach(out.pSample);
        if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT || hr == MF_E_TRANSFORM_STREAM_CHANGE) return hr;
        check(hr);
        if (!sample) check(E_FAIL);
        ComPtr<IMFMediaBuffer> buf;
        check(sample->ConvertToContiguousBuffer(&buf));
        BYTE* start;
        DWORD n;
        check(buf->Lock(&start, nullptr, &n));
        data.assign(start, start + n);
        buf->Unlock();
        return S_OK;
    }
};
struct MFEncoder : Encoder, Transform {
    Quality q;
    Bytes yuv, headers;
    int waiting = 0;
    explicit MFEncoder(Quality quality)
        : Transform(CLSID_CMSH264EncoderMFT), q(quality), yuv(q.width * q.height * 3 / 2) {
        option(CODECAPI_AVLowLatencyMode, 1, true);
        option(CODECAPI_AVEncCommonRealTime, 1, true);
        option(CODECAPI_AVEncMPVDefaultBPictureCount, 0);
        option(CODECAPI_AVEncMPVGOPSize, q.fps);
        option(CODECAPI_AVEncCommonQualityVsSpeed, 100);
        auto out = mediaType(MFVideoFormat_H264, &q);
        check(out->SetUINT32(MF_MT_AVG_BITRATE, q.bitrate));
        check(out->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Base));
        check(t->SetOutputType(0, out.Get(), 0));
        auto in = mediaType(MFVideoFormat_NV12, &q);
        check(t->SetInputType(0, in.Get(), 0));
        if (SUCCEEDED(t->GetOutputCurrentType(0, out.ReleaseAndGetAddressOf()))) {
            UINT32 n = 0;
            if (SUCCEEDED(out->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER, &n)) && n) {
                headers.resize(n);
                check(out->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER, headers.data(), n, nullptr));
            }
        }
        begin();
    }
    wstring name() const override { return L"H.264 · MF"; }
    Bytes encode(const Picture& p, bool force) override {
        if (force) option(CODECAPI_AVEncVideoForceKeyFrame, 1);
        libyuv::ARGBToNV12(p.pixels.data(), p.w * 4, yuv.data(), p.w, yuv.data() + p.w * p.h, p.w, p.w, p.h);
        input(yuv, q.fps);
        Bytes data;
        auto hr = output(data);
        if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT && ++waiting < 8) return {};
        check(hr);
        waiting = 0;
        bool idr = false, sps = false;
        for (auto nal : nals(data)) {
            idr |= (nal[0] & 31) == 5;
            sps |= (nal[0] & 31) == 7;
        }
        if (idr && !sps) data.insert(data.begin(), headers.begin(), headers.end());
        return data;
    }
};
struct MFDecoder : Decoder, Transform {
    int w = 0, h = 0, stride = 0, rows = 0;
    explicit MFDecoder() : Transform(CLSID_CMSH264DecoderMFT) {
        option(CODECAPI_AVLowLatencyMode, 1, true);
        check(t->SetInputType(0, mediaType(MFVideoFormat_H264).Get(), 0));
        choose();
        begin();
    }
    wstring name() const override { return L"H.264 · MF"; }
    void choose() {
        ComPtr<IMFMediaType> type;
        for (DWORD i = 0;; ++i) {
            check(t->GetOutputAvailableType(0, i, type.ReleaseAndGetAddressOf()));
            GUID sub{};
            check(type->GetGUID(MF_MT_SUBTYPE, &sub));
            if (sub == MFVideoFormat_NV12) break;
        }
        check(t->SetOutputType(0, type.Get(), 0));
        UINT64 size = 0;
        type->GetUINT64(MF_MT_FRAME_SIZE, &size);
        w = int(size >> 32);
        h = int(size & 0xffffffff);
        stride = w;
        rows = h;
        // NV12 planes include codec alignment rows. Show the clean aperture,
        // but read chroma after the padded luma plane.
        for (auto key : {MF_MT_MINIMUM_DISPLAY_APERTURE, MF_MT_GEOMETRIC_APERTURE}) {
            MFVideoArea area{};
            if (SUCCEEDED(type->GetBlob(key, (BYTE*)&area, sizeof area, nullptr)) && area.Area.cx > 0 &&
                area.Area.cy > 0 && area.Area.cx <= w && area.Area.cy <= h) {
                w = area.Area.cx;
                h = area.Area.cy;
                break;
            }
        }
        UINT32 pitch = 0;
        if (SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &pitch))) stride = int(pitch);
    }
    Image decode(View bytes) override {
        input(bytes, 30);
        Image img;
        for (int attempt = 0; attempt < 6; attempt++) {
            Bytes out;
            auto hr = output(out);
            if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) break;
            if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
                choose();
                continue;
            }
            if (w < 2 || h < 2 || w > 8192 || h > 8192 || stride < w || stride > 16384 || w % 2 || h % 2 ||
                rows < h || rows > 8192 || out.size() < size_t(stride) * rows * 3 / 2)
                check(E_INVALIDARG);
            img = std::make_shared<Picture>(w, h);
            libyuv::NV12ToARGB(out.data(), stride, out.data() + stride * rows, stride, img->pixels.data(),
                               w * 4, w, h);
        }
        return img;
    }
};

struct OpenEncoder : Encoder {
    struct Destroy {
        void operator()(ISVCEncoder* p) {
            p->Uninitialize();
            WelsDestroySVCEncoder(p);
        }
    };
    std::unique_ptr<ISVCEncoder, Destroy> enc;
    Bytes yuv;
    explicit OpenEncoder(Quality q) : yuv(q.width * q.height * 3 / 2) {
        ISVCEncoder* raw = nullptr;
        if (WelsCreateSVCEncoder(&raw) != 0) check(E_FAIL);
        enc.reset(raw);
        SEncParamExt cfg{};
        enc->GetDefaultParams(&cfg);
        cfg.iUsageType = SCREEN_CONTENT_REAL_TIME;
        cfg.iPicWidth = q.width;
        cfg.iPicHeight = q.height;
        cfg.iTargetBitrate = q.bitrate;
        cfg.iRCMode = RC_BITRATE_MODE;
        cfg.fMaxFrameRate = float(q.fps);
        cfg.iComplexityMode = LOW_COMPLEXITY;
        cfg.uiIntraPeriod = q.fps;
        cfg.iMultipleThreadIdc = 4;
        cfg.bEnableAdaptiveQuant = false;
        cfg.bEnableBackgroundDetection = false;
        cfg.bEnableFrameSkip = true;
        cfg.iSpatialLayerNum = 1;
        cfg.iTemporalLayerNum = 1;
        auto& l = cfg.sSpatialLayers[0];
        l.iVideoWidth = q.width;
        l.iVideoHeight = q.height;
        l.fFrameRate = float(q.fps);
        l.iSpatialBitrate = q.bitrate;
        l.uiProfileIdc = PRO_BASELINE;
        l.sSliceArgument.uiSliceMode = SM_FIXEDSLCNUM_SLICE;
        l.sSliceArgument.uiSliceNum = 4;
        if (enc->InitializeExt(&cfg) != 0) check(E_FAIL);
    }
    wstring name() const override { return L"H.264 · OpenH264"; }
    Bytes encode(const Picture& p, bool force) override {
        if (force) enc->ForceIntraFrame(true);
        SSourcePicture pic{};
        pic.iColorFormat = videoFormatI420;
        pic.iPicWidth = p.w;
        pic.iPicHeight = p.h;
        pic.iStride[0] = p.w;
        pic.iStride[1] = pic.iStride[2] = p.w / 2;
        pic.pData[0] = yuv.data();
        pic.pData[1] = yuv.data() + p.w * p.h;
        pic.pData[2] = pic.pData[1] + p.w * p.h / 4;
        pic.uiTimeStamp = now();
        libyuv::ARGBToI420(p.pixels.data(), p.w * 4, pic.pData[0], p.w, pic.pData[1], p.w / 2, pic.pData[2],
                           p.w / 2, p.w, p.h);
        SFrameBSInfo info{};
        if (enc->EncodeFrame(&pic, &info) != 0) check(E_FAIL);
        Bytes out;
        for (int i = 0; i < info.iLayerNum; i++) {
            auto& l = info.sLayerInfo[i];
            int n = 0;
            for (int j = 0; j < l.iNalCount; j++)
                n += l.pNalLengthInByte[j];
            if (n) out.insert(out.end(), l.pBsBuf, l.pBsBuf + n);
        }
        return out;
    }
};
struct OpenDecoder : Decoder {
    ISVCDecoder* dec{};
    OpenDecoder() {
        if (WelsCreateDecoder(&dec) != 0) check(E_FAIL);
        SDecodingParam p{};
        p.sVideoProperty.eVideoBsType = VIDEO_BITSTREAM_AVC;
        p.eEcActiveIdc = ERROR_CON_SLICE_COPY;
        if (dec->Initialize(&p) != 0) {
            WelsDestroyDecoder(dec);
            check(E_FAIL);
        }
    }
    ~OpenDecoder() {
        dec->Uninitialize();
        WelsDestroyDecoder(dec);
    }
    wstring name() const override { return L"H.264 · OpenH264"; }
    Image decode(View bytes) override {
        unsigned char* dst[3]{};
        SBufferInfo info{};
        dec->DecodeFrameNoDelay(bytes.data(), int(bytes.size()), dst, &info);
        if (!info.iBufferStatus || !dst[0] || !dst[1] || !dst[2]) return {};
        auto& b = info.UsrData.sSystemBuffer;
        int w = b.iWidth, h = b.iHeight;
        if (w < 2 || h < 2 || w > 8192 || h > 8192 || size_t(w) * h > 16777216) return {};
        auto img = std::make_shared<Picture>(w, h);
        libyuv::I420ToARGB(dst[0], b.iStride[0], dst[1], b.iStride[1], dst[2], b.iStride[1],
                           img->pixels.data(), w * 4, w, h);
        return img;
    }
};
} // namespace
std::unique_ptr<Encoder> encoder(Quality q, bool soft) {
    if (!soft) try {
            return std::make_unique<MFEncoder>(q);
        } catch (const std::exception& e) {
            log(L"MF 编码不可用，切换到 OpenH264 · " + wide(e.what()));
        }
    return std::make_unique<OpenEncoder>(q);
}
std::unique_ptr<Decoder> decoder(bool soft) {
    if (!soft) try {
            return std::make_unique<MFDecoder>();
        } catch (const std::exception& e) {
            log(L"MF 解码不可用，切换到 OpenH264 · " + wide(e.what()));
        }
    return std::make_unique<OpenDecoder>();
}
} // namespace fc
