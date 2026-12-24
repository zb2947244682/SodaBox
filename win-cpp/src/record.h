#pragma once
#include "base.h"
namespace recording {
struct Options {
    RECT area{};
    int fps = 30, mbps = 2;
    bool cursor = true, audio = false;
    fs::path folder;
    bool dynamicFps = true, dynamicRate = true;
    int minutes = 300, resolution = 720;
    fs::path cache;
    bool microphone = false;
    bool compactGame = false;
    bool hasAudio() const { return audio || microphone; }
};
SIZE outputSize(RECT area, int resolution);
struct Result {
    fs::path file;
    bool recovered, lowSpace, interrupted;
};
RECT evenArea(RECT r);
Result record(const Options&, const std::atomic_bool&);
class GameMovie {
    struct Packet {
        Pic image, ink;
        vector<short> audio;
        unsigned keys, rapid;
        LONGLONG stamp;
        BYTE filter;
    };
    std::mutex guard;
    std::condition_variable ready;
    std::deque<Packet> queue;
    bool stopped{}, overloaded{};

  public:
    std::atomic<Pic> overlay;
    std::atomic<unsigned> elapsed{};
    unsigned long long writtenSamples{};
    std::atomic<BYTE> filter{};
    // Other cores supply an even output size and their own already composed video.
    SIZE canvas{};
    bool paired = false;
    static constexpr int defaultScale = 4;
    int scale = defaultScale;
    int keyStyle = 0; // 0 off, 1 compact, 2 classic
    bool microphone = false;
    wstring gameName;
    Bytes startState;
    static constexpr unsigned limit = 2 * 60 * 60;
    void submit(const Pic&, const short*, int samples, unsigned keys = 0, unsigned rapid = 0);
    void stop();
    Result write(const fs::path& folder, const fs::path& cache);
};
void control(int command);
bool active();
void shutdown();
} // namespace recording
