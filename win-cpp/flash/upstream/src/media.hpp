#pragma once
#include "wire.hpp"
namespace fc {
class Capture {
  public:
    virtual ~Capture() = default;
    virtual Image grab() = 0;
    virtual wstring kind() const = 0;
};
std::unique_ptr<Capture> capture(Display d, Quality q, bool gdi = false);
struct Encoder {
    virtual ~Encoder() = default;
    virtual Bytes encode(const Picture& p, bool force) = 0;
    virtual wstring name() const = 0;
};
struct Decoder {
    virtual ~Decoder() = default;
    virtual Image decode(View data) = 0;
    virtual wstring name() const = 0;
};
std::unique_ptr<Encoder> encoder(Quality q, bool software = false);
std::unique_ptr<Decoder> decoder(bool software = false);
class AudioDevice {
  public:
    virtual ~AudioDevice() = default;
    virtual Bytes read() = 0;
    virtual void play(Bytes& data, int volume) = 0;
};
std::unique_ptr<AudioDevice> audioDevice(bool recording);
struct Opus {
    void *enc{}, *dec{};
    Opus();
    Opus(const Opus&) = delete;
    ~Opus();
    Bytes compress(View pcm);
    Bytes expand(View opus);
};
} // namespace fc
