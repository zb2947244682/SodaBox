#include "base.hpp"
#include <iphlpapi.h>
#include <shlobj.h>
#include <wincodec.h>
#include <filesystem>
#include <fstream>
#include "json.hpp"

namespace fc {
using json = nlohmann::json;
namespace fs = std::filesystem;

string utf8(const wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    string r(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), r.data(), n, nullptr, nullptr);
    return r;
}
wstring wide(const string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    wstring r(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), r.data(), n);
    return r;
}
wstring machine() {
    wchar_t n[256] = {};
    DWORD len = 256;
    return GetComputerNameW(n, &len) ? n : L"Windows";
}
wstring timestamp() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    return std::format(L"{:04}{:02}{:02}-{:02}{:02}{:02}", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
                       t.wSecond);
}
static std::mutex logLock;
static std::deque<wstring> entries;
static Tick boot = now();
static size_t dropped = 0;
void log(const wstring& msg) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    std::lock_guard lock(logLock);
    if (entries.size() == 3000) {
        entries.pop_front();
        ++dropped;
    }
    entries.push_back(
        std::format(L"{:02}:{:02}:{:02}.{:03}  {}", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, msg));
}
wstring lastLog() {
    std::lock_guard lock(logLock);
    return entries.empty() ? L"就绪" : entries.back().substr(14);
}
wstring logs() {
    std::lock_guard lock(logLock);
    auto result = std::format(L"嘻哈投屏 Windows x64 v1.2.0 · 运行 {} 秒 · 丢弃 {} 条\r\n",
                              (now() - boot) / 1000, dropped);
    for (auto& e : entries)
        result += e + L"\r\n";
    return result;
}
vector<Display> monitors() {
    vector<Display> list;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR h, HDC, LPRECT r, LPARAM ptr) -> BOOL {
            auto& m = *reinterpret_cast<vector<Display>*>(ptr);
            MONITORINFO i{};
            i.cbSize = sizeof i;
            if (GetMonitorInfoW(h, &i)) {
                bool main = i.dwFlags & MONITORINFOF_PRIMARY;
                m.insert(main ? m.begin() : m.end(), Display{*r, h, main ? L"主屏" : L"扩展屏"});
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&list));
    if (list.size() != 1) {
        LONG x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
        list.push_back(
            {{x, y, x + GetSystemMetrics(SM_CXVIRTUALSCREEN), y + GetSystemMetrics(SM_CYVIRTUALSCREEN)},
             nullptr,
             L"全部屏幕"});
    }
    unsigned next = 1;
    for (auto& d : list) {
        auto r = d.rect;
        if (d.name == L"扩展屏") d.name += L" " + std::to_wstring(++next);
        d.name += std::format(L"  ·  {} × {}", r.right - r.left, r.bottom - r.top);
    }
    return list;
}
static vector<Interface> addresses(bool all) {
    ULONG size = 16000;
    Bytes buf(size);
    for (int i = 0; i < 3; i++) {
        auto first = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data());
        auto status = GetAdaptersAddresses(
            AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr,
            first, &size);
        if (status == ERROR_BUFFER_OVERFLOW) {
            buf.resize(size);
            continue;
        }
        if (status) break;
        vector<Interface> result;
        for (auto a = first; a; a = a->Next) {
            if (a->OperStatus != IfOperStatusUp) continue;
            bool wifi = a->IfType == IF_TYPE_IEEE80211;
            if (!all) {
                if (!wifi && a->IfType != IF_TYPE_ETHERNET_CSMACD) continue;
                MIB_IF_ROW2 row{};
                row.InterfaceLuid = a->Luid;
                if (GetIfEntry2(&row) == NO_ERROR && !row.InterfaceAndOperStatusFlags.HardwareInterface)
                    continue;
            }
            for (auto u = a->FirstUnicastAddress; u; u = u->Next) {
                if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
                auto addr = reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr)->sin_addr;
                auto host = ntohl(addr.s_addr);
                if (!all && ((host >> 24) == 127 || (host >> 16) == 0xa9fe || !host)) continue;
                unsigned bits = u->OnLinkPrefixLength;
                in_addr dest{
                    .S_un = {.S_addr = htonl(host | (bits > 0 && bits < 31 ? (0xffffffffu >> bits) : 0u))}};
                char ip[32]{}, bc[32]{};
                inet_ntop(AF_INET, &addr, ip, 32);
                inet_ntop(AF_INET, &dest, bc, 32);
                result.push_back({ip, bc, a->FriendlyName, wifi, a->Ipv4Metric});
            }
        }
        std::stable_sort(result.begin(), result.end(), [](auto& a, auto& b) { return a.metric < b.metric; });
        return result;
    }
    return {};
}
vector<Interface> interfaces() {
    return addresses(false);
}
bool localIP(const string& ip) {
    if (ip.starts_with("127.")) return true;
    for (auto& a : addresses(true))
        if (a.ip == ip) return true;
    return false;
}
bool validIP(const string& ip) {
    in_addr a{};
    return !ip.empty() && ip.find('\0') == string::npos && inet_pton(AF_INET, ip.c_str(), &a) == 1 &&
           (ntohl(a.s_addr) >> 24) > 0 && (ntohl(a.s_addr) >> 24) < 224;
}
static fs::path pref(bool legacy = false) {
    wchar_t dir[MAX_PATH]{};
    check(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, dir));
    return fs::path(dir) / L"FlashCast" / (legacy ? L"preferences.json" : L"windows.json");
}
static json preferenceValues(const Settings& s) {
    json j = {{"unattended", s.unattended},
              {"mute", s.mute},
              {"sound", s.sound},
              {"full", s.full},
              {"adaptive", s.adaptive},
              {"low", s.low},
              {"strict", s.strict},
              {"crop", s.crop},
              {"preset", s.preset},
              {"fps", s.fps},
              {"rate", s.rate},
              {"volume", s.volume},
              {"last", s.last},
              {"devices", json::object()}};
    for (auto& [ip, p] : s.devices)
        if (p.star || !p.alias.empty() || ip == s.last)
            j["devices"][ip] = {{"name", utf8(p.name)}, {"alias", utf8(p.alias)}, {"star", p.star}};
    return j;
}
void Settings::load() {
    baseline = preferenceValues(*this).dump();
    try {
        auto file = pref();
        std::ifstream stream(fs::exists(file) ? file : pref(true));
        if (!stream) return;
        auto j = json::parse(stream);
        if (j.contains("unattended") && j["unattended"].is_null()) j.erase("unattended");
        unattended = j.value("unattended", true);
        mute = j.value("mute", false);
        sound = j.value("sound", true);
        full = j.value("full", true);
        adaptive = j.value("adaptive", true);
        low = j.value("low", false);
        strict = j.value("strict", false);
        crop = j.value("crop", false);
        preset = std::clamp(j.value("preset", 4), 0, 4);
        fps = std::clamp(j.value("fps", 0), 0, 4);
        rate = std::clamp(j.value("rate", 0), 0, 7);
        volume = std::clamp(j.value("volume", 100), 0, 100);
        last = j.value("last", "");
        if (!validIP(last)) last.clear();
        for (auto& [ip, p] : j["devices"].items())
            if (validIP(ip))
                devices[ip] = {wide(p.value("name", ip)), wide(p.value("alias", "")), p.value("star", false)};
        baseline = preferenceValues(*this).dump();
    } catch (...) {
        log(L"偏好文件内容有误，未读取的选项使用默认值");
    }
}
void Settings::save() {
    // Two windows may be casting to each other. Only commit fields changed
    // by this window, particularly the incoming-session permission flags.
    struct PreferenceLock {
        HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\JDJY.FlashCast.NativePreferences");
        ~PreferenceLock() {
            if (mutex) {
                ReleaseMutex(mutex);
                CloseHandle(mutex);
            }
        }
    } guard;
    try {
        auto acquired = WaitForSingleObject(guard.mutex, 500);
        if (acquired != WAIT_OBJECT_0 && acquired != WAIT_ABANDONED)
            throw std::runtime_error("preferences busy");
        auto path = pref();
        fs::create_directories(path.parent_path());
        auto current = preferenceValues(*this), j = current;
        if (!baseline.empty() && fs::exists(path)) {
            std::ifstream stream(path);
            auto disk = json::parse(stream, nullptr, false);
            if (disk.is_object()) {
                j = std::move(disk);
                auto old = json::parse(baseline);
                for (auto& [key, val] : current.items())
                    if (key != "devices" && old[key] != val) j[key] = val;
                if (!j["devices"].is_object()) j["devices"] = json::object();
                for (auto& [ip, val] : old["devices"].items())
                    if (!current["devices"].contains(ip)) j["devices"].erase(ip);
                for (auto& [ip, val] : current["devices"].items())
                    if (old["devices"][ip] != val) j["devices"][ip] = val;
            }
        }
        auto tmp = path.wstring() + std::to_wstring(GetCurrentProcessId()) + L".tmp";
        std::ofstream stream(tmp, std::ios::binary);
        stream << j.dump(2);
        stream.close();
        if (!stream || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
            throw std::runtime_error("write");
        baseline = current.dump();
    } catch (...) {
        log(L"保存设置失败");
    }
}
string discoveryReply(bool modern) {
    return json{{"magic", "JDJYCAST-DISCOVER-V1"}, {"port", 9333}, {"name", utf8(machine())}, {"fc3", modern}}
        .dump();
}
std::optional<Peer> parseReply(const string& raw) {
    try {
        auto j = json::parse(raw);
        if (j.value("magic", "") == "JDJYCAST-DISCOVER-V1" && j.value("port", 0) == 9333) {
            auto n = wide(j.value("name", ""));
            std::erase_if(n, [](wchar_t c) { return c < 32; });
            return Peer{n.substr(0, 48), {}, false, true, j.value("fc3", false)};
        }
    } catch (...) {
    }
    return {};
}
Quality quality(const Settings& s, const Display& d) {
    static constexpr int w[] = {1280, 1920, 1920, 2560, 4096}, h[] = {720, 1080, 1080, 1440, 2304};
    static constexpr int fps[] = {0, 20, 30, 45, 60},
                         rates[] = {0, 1500, 2500, 6000, 10000, 20000, 30000, 45000},
                         br[] = {4000, 12000, 20000, 30000, 45000};
    int x = d.rect.right - d.rect.left, y = d.rect.bottom - d.rect.top, i = s.preset;
    double k = std::min({1., double(w[i]) / std::max(x, y), double(h[i]) / std::max(1, std::min(x, y))});
    return {std::max(16, int(x * k + .5) & ~1), std::max(16, int(y * k + .5) & ~1),
            s.fps ? fps[s.fps] : (i < 2 ? 30 : 60), (s.rate ? rates[s.rate] : br[i]) * (s.low ? 800 : 1000)};
}
void png(const wstring& path, const Picture& p) {
    ComPtr<IWICImagingFactory> f;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)));
    ComPtr<IWICStream> st;
    check(f->CreateStream(&st));
    check(st->InitializeFromFilename(path.c_str(), GENERIC_WRITE));
    ComPtr<IWICBitmapEncoder> enc;
    check(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc));
    check(enc->Initialize(st.Get(), WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame;
    check(enc->CreateNewFrame(&frame, nullptr));
    check(frame->Initialize(nullptr));
    check(frame->SetSize(p.w, p.h));
    auto fmt = GUID_WICPixelFormat32bppBGRA;
    check(frame->SetPixelFormat(&fmt));
    if (fmt != GUID_WICPixelFormat32bppBGRA) check(E_FAIL);
    Bytes pixels = p.pixels;
    for (size_t i = 3; i < pixels.size(); i += 4)
        pixels[i] = 255;
    check(frame->WritePixels(p.h, p.w * 4, UINT(pixels.size()), pixels.data()));
    check(frame->Commit());
    check(enc->Commit());
}
} // namespace fc
