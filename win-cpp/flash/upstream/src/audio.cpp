#include "media.hpp"
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <opus.h>

namespace fc {
class Wasapi final : public AudioDevice {
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> input;
    ComPtr<IAudioRenderClient> output;
    UINT32 capacity{};

  public:
    explicit Wasapi(bool recording) {
        ComPtr<IMMDeviceEnumerator> devices;
        check(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices)));
        ComPtr<IMMDevice> device;
        check(devices->GetDefaultAudioEndpoint(eRender, eConsole, &device));
        check(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)client.GetAddressOf()));
        WAVEFORMATEX fmt{WAVE_FORMAT_PCM, 2, 48000, 192000, 4, 16, 0};
        DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        if (recording) flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
        check(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 600000, 0, &fmt, nullptr));
        check(client->GetBufferSize(&capacity));
        if (recording)
            check(client->GetService(IID_PPV_ARGS(&input)));
        else
            check(client->GetService(IID_PPV_ARGS(&output)));
        check(client->Start());
    }
    ~Wasapi() { client->Stop(); }
    Bytes read() override {
        UINT32 frames = 0;
        DWORD flags = 0;
        BYTE* buf = nullptr;
        check(input->GetNextPacketSize(&frames));
        if (!frames) return {};
        check(input->GetBuffer(&buf, &frames, &flags, nullptr, nullptr));
        Bytes result(frames * 4);
        if (buf && !(flags & AUDCLNT_BUFFERFLAGS_SILENT)) memcpy(result.data(), buf, result.size());
        input->ReleaseBuffer(frames);
        return result;
    }
    void play(Bytes& data, int volume) override {
        UINT32 frames = UINT32(data.size() / 4), used = 0;
        if (!frames || frames > capacity) return;
        for (int i = 0; i < 12; i++) {
            check(client->GetCurrentPadding(&used));
            if (used + frames <= capacity) break;
            Sleep(2);
        }
        if (used + frames > capacity) return;
        BYTE* out;
        check(output->GetBuffer(frames, &out));
        auto samples = (int16_t*)data.data();
        auto dst = (int16_t*)out;
        for (size_t i = 0; i < frames * 2; i++)
            dst[i] = int16_t(samples[i] * volume / 100);
        check(output->ReleaseBuffer(frames, 0));
    }
};
std::unique_ptr<AudioDevice> audioDevice(bool recording) {
    return std::make_unique<Wasapi>(recording);
}
Opus::Opus() {
    int err = 0;
    enc = opus_encoder_create(48000, 2, OPUS_APPLICATION_RESTRICTED_LOWDELAY, &err);
    dec = opus_decoder_create(48000, 2, &err);
    if (!enc || !dec) {
        if (enc) opus_encoder_destroy((OpusEncoder*)enc);
        if (dec) opus_decoder_destroy((OpusDecoder*)dec);
        throw std::runtime_error("Opus");
    }
    opus_encoder_ctl((OpusEncoder*)enc, OPUS_SET_BITRATE(128000));
}
Opus::~Opus() {
    opus_encoder_destroy((OpusEncoder*)enc);
    opus_decoder_destroy((OpusDecoder*)dec);
}
Bytes Opus::compress(View pcm) {
    if (pcm.size() != 1920) return {};
    Bytes out(1000);
    auto n = opus_encode((OpusEncoder*)enc, (const opus_int16*)pcm.data(), 480, out.data(),
                         opus_int32(out.size()));
    if (n <= 0) return {};
    out.resize(n);
    return out;
}
Bytes Opus::expand(View data) {
    Bytes pcm(1920);
    auto n =
        opus_decode((OpusDecoder*)dec, data.data(), opus_int32(data.size()), (opus_int16*)pcm.data(), 480, 0);
    if (n != 480) return {};
    return pcm;
}
} // namespace fc
