#pragma once
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mmsystem.h>
#include "tools.h"
#include "gba.h"
#include "cheats.h"
#include <format>
#include <fstream>
#include <sstream>
#include <map>
#include <span>
#include <chrono>
#include <array>
#include <random>
#include <archive.h>
#include <archive_entry.h>
namespace soda {
using std::string;
using namespace std::chrono_literals;
inline constexpr wchar_t brand[] = L"汽水NDS模拟器";
inline void require(bool ok, const wstring& text = L"操作失败，请检查文件和目录权限") {
    if (!ok)
        throw wstring(text);
}
inline string utf8(const wstring& s) {
    if (s.empty())
        return {};
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0, nullptr,
                                nullptr);
    require(n > 0);
    string out(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}
inline wstring wide(const string& s) {
    if (s.empty())
        return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0);
    require(n > 0);
    wstring out(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n);
    return out;
}
inline std::span<const BYTE> resource(int id) {
    auto r = FindResource(nullptr, MAKEINTRESOURCE(id), RT_RCDATA);
    need(r != nullptr);
    auto p = LockResource(LoadResource(nullptr, r));
    need(p != nullptr);
    return {static_cast<const BYTE*>(p), SizeofResource(nullptr, r)};
}
inline wstring lower(wstring s) {
    CharLowerBuffW(s.data(), DWORD(s.size()));
    return s;
}
inline wstring unique() {
    GUID id;
    check(CoCreateGuid(&id));
    wchar_t buf[48];
    StringFromGUID2(id, buf, 48);
    return buf;
}
inline fs::path data, library;
inline fs::path dir(const fs::path& p) {
    fs::create_directories(p);
    return p;
}
inline bool safe(const wstring& s) {
    if (s.empty() || s.size() > 240 || s[0] == '.' || s[0] == ' ' || s.back() == '.' || s.back() == ' ' ||
        s.find_first_of(L"<>:\"/\\|?*") != wstring::npos ||
        std::any_of(s.begin(), s.end(), [](auto c) { return c < 32; }))
        return false;
    auto base = lower(s.substr(0, s.find('.')));
    while (!base.empty() && base.back() == ' ')
        base.pop_back();
    return !base.empty() && base != L"con" && base != L"nul" && base != L"prn" && base != L"aux" &&
           !(base.size() == 4 && (base.starts_with(L"com") || base.starts_with(L"lpt")) &&
             iswdigit(base[3]));
}
struct System {
    wstring id, title, core, formats;
    bool accepts(const fs::path& p) const {
        auto ext = lower(p.extension().wstring());
        return safe(p.filename().wstring()) && ext.size() > 1 &&
               (L" " + formats + L" ").find(L" " + ext.substr(1) + L" ") != wstring::npos;
    }
    fs::path folder() const {
        auto n = id.substr(0, id.find('-'));
        CharUpperBuffW(n.data(), DWORD(n.size()));
        auto path = library / n;
        return id.ends_with(L"-zip") ? path / L"ZIP" : path;
    }
    System zip() const { return {id + L"-zip", title + L" ZIP", L"", L"zip"}; }
};
inline vector<System> systems;
inline System apk{L"apk", L"APK", L"", L"apk"};
struct Task {
    cheats::Channel codes;
    std::atomic_bool stop{}, mute{}, paused{}, reset{}, shot{}, recording{};
    std::atomic_int speed{1}, slot{1}, save{}, load{};
    bool autoLoad = false, recordingComplete = false;
    std::atomic_bool mic{};
    std::atomic_uint physical{}, port{4};
    unsigned inputMask() const { return mask.load() | (physical.load() & 65535); }
    unsigned rapidMask() const {
        unsigned v = connected ? 0 : physical.load();
        return rapid.load() | ((v >> 17 & 1) * 256) | (v >> 18 & 1);
    }
    int playbackSpeed() const { return !connected && (physical.load() & 65536) ? 8 : speed.load(); }
    std::atomic_uint rapid{}, mask{}, touch{UINT_MAX};
    std::mutex mutex;
    wstring status;
    std::atomic_bool hosting{}, connected{}, viewer{};
    std::atomic_uint pad2{}, rate{};
    std::array<std::atomic_short, 4> axes{};
    vector<short> samples;
    wstring invitation;
    std::jthread server;
    void closeRoom() {
        hosting = false;
        if (server.joinable())
            server.join();
    }
    ~Task() {
        stop = true;
        closeRoom();
    }
    Pic frame, raw, previous;
    int effect{};
    std::atomic<Pic> marks;
    std::atomic_bool showInputs{}, exportZip{}, replay{};
    std::atomic_uint canvas{}, seconds{};
    fs::path clip, start;
    void setEffect(int next) {
        std::lock_guard lock(mutex);
        effect = next;
        if (raw)
            frame = gba::filterFrame(raw, gba::Filter(effect), previous);
    }
    int rotation{};
    void report(wstring text) {
        std::lock_guard lock(mutex);
        status = std::move(text);
    }
    void video(Pic pic, int angle = 0) {
        std::lock_guard lock(mutex);
        previous = std::move(raw);
        raw = std::move(pic);
        frame = gba::filterFrame(raw, gba::Filter(effect), previous);
        if (frame == raw && effect > 1 && effect != int(gba::Filter::Blend))
            status = L"画面分辨率过高，当前使用原始像素";
        rotation = angle;
    }
    void test() { require(!stop, L"已取消"); }
};
struct Audio {
    HWAVEOUT device{};
    struct Block {
        WAVEHDR header{};
        Bytes bytes;
    };
    std::deque<Block> blocks;
    void play(const void*, size_t, unsigned);
    ~Audio();
};
void play(Task&, const System&, const fs::path&, int frames = 0);
void host(Task&, const System&, const wstring&, DWORD);
void join(Task&, const System&, const wstring&);
void transfer(Task&, const System&, const fs::path&, const string&);
wstring ips();
wstring original(const fs::path&);
void remember(const fs::path&, const wstring&);
void install(Task&, const System&, const fs::path&, const wstring&, const fs::path&);
fs::path selectFile(HWND, const System&);
wstring alias(const fs::path&);
void renameGame(const fs::path&, const wstring&);
void migrateNames();
void write(const fs::path&, std::span<const BYTE>);
Bytes read(const fs::path&, uint64_t);
void selfTest();
void bundle(Task&, const System&, const fs::path&);
} // namespace soda
