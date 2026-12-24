#pragma once
static_assert(_MSVC_LANG == 202302L, "FlashCast requires MSVC with /std:c++23 support");
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include <format>

namespace fc {
using Microsoft::WRL::ComPtr;
using namespace std::chrono_literals;
using std::string;
using std::vector;
using std::wstring;
using Bytes = vector<uint8_t>;
using View = std::span<const uint8_t>;
using Tick = ULONGLONG;
inline Tick now() {
    return GetTickCount64();
}
inline void check(HRESULT hr) {
    if (FAILED(hr)) throw std::runtime_error(std::format("HRESULT 0x{:08X}", unsigned(hr)));
}
struct Com {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Com() {
        if (SUCCEEDED(hr)) CoUninitialize();
    }
};
string utf8(const wstring& w);
wstring wide(const string& s);
wstring machine();
wstring timestamp();
void log(const wstring& msg);
wstring lastLog();
wstring logs();
struct Display {
    RECT rect;
    HMONITOR handle;
    wstring name;
};
vector<Display> monitors();
struct Interface {
    string ip, broadcast;
    wstring name;
    bool wifi;
    ULONG metric;
};
vector<Interface> interfaces();
bool localIP(const string& ip);
bool validIP(const string& ip);
struct Peer {
    wstring name, alias;
    bool star = false, online = false, modern = false;
    wstring title() const { return alias.empty() ? name : alias; }
};
struct Settings {
    bool unattended = true, mute = false, sound = true, full = true, adaptive = true, low = false,
         strict = false, crop = false;
    int preset = 4, rate = 0, fps = 0, volume = 100;
    string last;
    std::map<string, Peer> devices;
    void load();
    void save();

  private:
    string baseline;
};
string discoveryReply(bool modern);
std::optional<Peer> parseReply(const string& raw);
struct Quality {
    int width, height, fps, bitrate;
    bool operator==(const Quality&) const = default;
};
Quality quality(const Settings& s, const Display& d);
struct Picture {
    int w, h;
    Bytes pixels;
    Picture(int w, int h) : w(w), h(h), pixels(size_t(w) * h * 4) {}
};
using Image = std::shared_ptr<Picture>;
void png(const wstring& path, const Picture& p);

template <class T> class Queue {
    std::mutex m;
    std::condition_variable cv;
    std::deque<T> q;
    size_t limit;

  public:
    explicit Queue(size_t n) : limit(n) {}
    void push(T v) {
        std::lock_guard l(m);
        if (q.size() >= limit) q.pop_front();
        q.push_back(std::move(v));
        cv.notify_one();
    }
    std::optional<T> pop(int ms = 0) {
        std::unique_lock l(m);
        if (ms) cv.wait_for(l, std::chrono::milliseconds(ms), [&] { return !q.empty(); });
        if (q.empty()) return {};
        auto item = std::move(q.front());
        q.pop_front();
        return item;
    }
    void clear() {
        std::lock_guard l(m);
        q.clear();
    }
};
} // namespace fc
