#pragma once
#include "media.hpp"

namespace fc {
struct Status {
    wstring label = L"准备中", peer, link, codec = L"H.264", resolution = L"—", fps = L"—", rate = L"—";
    Image image;
    bool pending = false, connected = false, active = false, paused = false;
};
struct Options {
    Display screen;
    Quality quality;
    bool strict = false, sound = true, adaptive = true, legacy = false, software = false, gdi = false;
    bool pattern = false;
};
class Session {
    std::mutex mu;
    Status status;
    Options opts;
    std::thread thread;
    std::atomic<bool> enabled{}, weak{}, force{true};
    std::atomic<Tick> rendered{};
    std::atomic<unsigned> epoch{};
    struct TimedFrame {
        unsigned epoch;
        Frame frame;
    };
    Queue<TimedFrame> video{8}, audio{16};
    Secret key;
    void receive();
    void send(const string& host);
    void sendVideo(const string& host, const string& id);
    void sendAudio(const string& host, const string& id);
    void decodeVideo();
    void playAudio();
    void stats(const Image& pic, const wstring& codec, size_t size, bool sender, unsigned generation = 0);
    Tick measured = 0, previewed = 0;
    size_t bytes = 0, count = 0;
    void fail(const wstring& msg);

  public:
    std::atomic<bool> stop{}, finished{}, pause{}, unattended{true}, mute{};
    std::atomic<int> volume{100}, decision{};
    std::atomic<int> audioPackets{};
    Session(Options opt, const string& host, const Settings& s);
    ~Session() {
        stop = true;
        if (thread.joinable()) thread.join();
    }
    Status read() {
        std::lock_guard l(mu);
        return status;
    }
    void togglePause() {
        pause = !pause;
        force = true;
    }
    void configure(Options next) {
        std::lock_guard l(mu);
        opts = next;
        force = true;
    }
};
std::map<string, Peer> scan();
} // namespace fc
