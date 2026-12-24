#pragma once
#include "base.hpp"
#include "gba.h"
#include "qrcodegen.hpp"
#include <bcrypt.h>
#include <format>
#include <fstream>
namespace gba {
namespace {
bool lanAddress(const std::string& ip) {
    in_addr a{};
    if (InetPtonA(AF_INET, ip.c_str(), &a) != 1)
        return false;
    auto n = ntohl(a.s_addr);
    return n >> 24 == 10 || n >> 20 == 0xac1 || n >> 16 == 0xc0a8;
}
std::string hexCode(const Bytes& data) {
    std::string s;
    for (auto b : data)
        s += std::format("{:02x}", b);
    return s;
}
using SaveReader = Bytes (*)(const fs::path&, const Bytes&, bool);
struct FileOffer {
    SaveReader transferSaves{};
    bool room = false;
    int mode = 1; // ROM only, ROM with saves, saves only, APK
    std::string address, code;
    fs::path file;
    Bytes digest;
    enum Phase { Preparing, Ready, Sending, Sent, Expired, Failed, NoSaves };
    std::atomic<Phase> phase{Preparing};

    void serve(std::stop_token stop) {
        try {
            auto size = fs::file_size(file);
            const bool apk = mode == 4;
            need(size >= 192 && size <= (apk ? 1073741824 : 33554432));
            Bytes data(apk ? 65536 : size), actual(32), secret(16);
            std::ifstream input(file, std::ios::binary);
            BCRYPT_HASH_HANDLE hash{};
            need(BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash, nullptr, 0, nullptr, 0, 0) >= 0);
            Finally releaseHash{[&] { BCryptDestroyHash(hash); }};
            for (auto left = size; left;) {
                if (stop.stop_requested())
                    return;
                auto n = std::min<uintmax_t>(left, data.size());
                need(bool(input.read(reinterpret_cast<char*>(data.data()), n)));
                need(BCryptHashData(hash, data.data(), ULONG(n), 0) >= 0);
                left -= n;
            }
            // Direct sends use the digest of the selected bytes. Active games must still match.
            need(BCryptFinishHash(hash, actual.data(), 32, 0) >= 0);
            need(apk || actual == digest ||
                 (!room && digest.empty() && !_wcsicmp(file.extension().c_str(), L".gba")));
            if (apk)
                input.seekg(0);
            need(BCryptGenRandom(nullptr, secret.data(), 16, BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0);
            auto token = hexCode(secret);
            auto name = file.filename().u8string();
            need(!name.empty() && name.size() <= 1024);
            Bytes saves;
            std::string suffix;
            if (room) {
                try {
                    saves = transferSaves(file, actual, true);
                } catch (...) {
                    // A broken slot must not prevent an ordinary link or ROM download.
                }
            }
            if (!room && !apk && mode != 1) {
                saves = transferSaves(file, actual, false);
                if (saves.empty()) {
                    phase = NoSaves;
                    return;
                }
            }
            if (!saves.empty()) {
                Bytes sum(32);
                need(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, saves.data(), ULONG(saves.size()),
                                sum.data(), 32) >= 0);
                suffix = (mode == 2 ? "/both/" : "/saves/") + hexCode(sum);
                if (mode == 3)
                    data.clear();
            }
            SOCKET server = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            need(server != INVALID_SOCKET);
            Finally closeServer{[&] {
                if (server != INVALID_SOCKET)
                    closesocket(server);
            }};
            sockaddr_in host{};
            host.sin_family = AF_INET;
            int len = sizeof(host);
            need(InetPtonA(AF_INET, address.c_str(), &host.sin_addr) == 1 &&
                 bind(server, reinterpret_cast<sockaddr*>(&host), len) == 0 &&
                 getsockname(server, reinterpret_cast<sockaddr*>(&host), &len) == 0 &&
                 listen(server, 2) == 0);
            u_long nonblocking = 1;
            need(ioctlsocket(server, FIONBIO, &nonblocking) == 0);
            code = std::format("{}://{}:{}/{}/{}", apk ? "liteapk" : "litegba", address,
                               ntohs(host.sin_port), token, hexCode(actual)) +
                   suffix;
            if (room)
                code = std::format("?size={}&offer={}", size, code);
            phase = Ready;
            phase.notify_all();
            auto deadline = GetTickCount64() + (room ? 180000 : 120000);
            while (!stop.stop_requested() && GetTickCount64() < deadline) {
                WSAPOLLFD listener{server, POLLRDNORM, 0};
                int n = WSAPoll(&listener, 1, 150);
                need(n >= 0);
                if (!n)
                    continue;
                auto peer = accept(server, nullptr, nullptr);
                if (peer == INVALID_SOCKET)
                    continue;
                Finally closePeer{[&] { closesocket(peer); }};
                need(ioctlsocket(peer, FIONBIO, &nonblocking) == 0);
                auto transfer = [&](bool sending, void* buffer, size_t count, ULONGLONG until) {
                    auto ptr = static_cast<char*>(buffer);
                    while (count && !stop.stop_requested() && GetTickCount64() < until) {
                        WSAPOLLFD p{peer, short(sending ? POLLWRNORM : POLLRDNORM), 0};
                        auto pollResult = WSAPoll(&p, 1, 150);
                        if (pollResult < 0)
                            return false;
                        if (!pollResult)
                            continue;
                        auto done =
                            sending ? send(peer, ptr, int(count), 0) : recv(peer, ptr, int(count), 0);
                        if (done == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK)
                            continue;
                        if (done <= 0)
                            return false;
                        count -= done;
                        ptr += done;
                    }
                    return count == 0;
                };
                std::string request(32, ' ');
                if (!transfer(false, request.data(), 32, std::min(deadline, GetTickCount64() + 3000)) ||
                    request != token)
                    continue;
                // Room clients with a verified local copy can request only the save records.
                if (room) {
                    BYTE savesOnly{};
                    if (!transfer(false, &savesOnly, 1, GetTickCount64() + 3000) || savesOnly > 1 ||
                        (savesOnly && saves.empty()))
                        continue;
                    if (savesOnly)
                        data.clear();
                }
                phase = Sending;
                closesocket(server);
                server = INVALID_SOCKET;
                auto until = GetTickCount64() + (apk ? 600000 : 120000);
                auto sendFile = [&] {
                    if (!apk)
                        return transfer(true, data.data(), data.size(), until);
                    for (auto left = size; left;) {
                        auto n = std::min<uintmax_t>(left, data.size());
                        if (!input.read(reinterpret_cast<char*>(data.data()), n) ||
                            !transfer(true, data.data(), n, until))
                            return false;
                        left -= n;
                    }
                    return true;
                };
                ULONG header[] = {htonl(ULONG(name.size())), htonl(ULONG(apk ? size : data.size()))};
                ULONG saveLength = htonl(ULONG(saves.size()));
                char ack{};
                need(transfer(true, header, sizeof header, until) &&
                     transfer(true, name.data(), name.size(), until) && sendFile() &&
                     (saves.empty() || (transfer(true, &saveLength, sizeof saveLength, until) &&
                                        transfer(true, saves.data(), saves.size(), until))) &&
                     transfer(false, &ack, 1, until) && ack == 1);
                phase = Sent;
                return;
            }
            phase = Expired;
        } catch (...) {
            phase = Failed;
        }
    }
};
struct RomPanel final : Panel, FileOffer {
    bool switchNetwork = false;
    std::optional<qrcodegen::QrCode> qr;
    Phase shown = Preparing;
    std::jthread task;
    LRESULT event(UINT msg, WPARAM a, LPARAM b) override {
        if (msg == WM_TIMER && a == 701) {
            auto state = phase.load();
            if (shown != state) {
                shown = state;
                if (state == Ready)
                    qr.emplace(qrcodegen::QrCode::encodeText(code.c_str(), qrcodegen::QrCode::Ecc::MEDIUM));
                if (state >= Sent && h)
                    KillTimer(h, 701);
                if (state == Sent) {
                    hide();
                    return 0;
                }
                redraw();
            }
            return 0;
        }
        return Panel::event(msg, a, b);
    }
    void action(int id) override { end(id); }
    void paint(Canvas& g) override {
        if (!address.empty() && !task.joinable()) {
            SetTimer(h, 701, 200, nullptr);
            task = std::jthread([this](std::stop_token stop) { serve(stop); });
        }
        g.text(mode == 4   ? L"发送 APK"
               : mode == 1 ? L"分享 ROM"
               : mode == 2 ? L"分享 ROM 和存档"
                           : L"分享存档",
               box(20, 8, w - 80, 40), pal.ink, 18, true);
        button(g, 1, box(w - 53, 8, 36, 36), Icon::Close);
        if (switchNetwork)
            button(g, 2, box(w - 183, 8, 122, 36), Icon::Monitor, false, L"切换网络");
        g.text(file.filename().wstring(), box(18, 50, w - 36, 28), pal.sub, 14, false, true);
        if (address.empty()) {
            g.text(L"没有可用的局域网，请连接网络后重试", box(10, v / 2 - 60, w - 20, 36), pal.ink, 15,
                   true, true);
            button(g, 2, box(w / 2 - 60, v / 2, 120, 40), Icon::Monitor, false, L"重试");
            return;
        }
        if (shown == Ready && qr) {
            int n = qr->getSize();
            float scale = floorf(std::min(w - 36, v - 162) * dpi / (n + 8)) / dpi;
            float x0 = roundf((w - n * scale) * dpi / 2) / dpi,
                  y0 = roundf((v - n * scale) * dpi / 2) / dpi;
            g.fill(box(x0 - 4 * scale, y0 - 4 * scale, (n + 8) * scale, (n + 8) * scale), 0xffffff);
            for (int y = 0; y < n; ++y)
                for (int x = 0; x < n; ++x)
                    if (qr->getModule(x, y))
                        g.fill(box(x0 + x * scale, y0 + y * scale, scale, scale), 0);
            g.text(mode == 4 ? L"手机点「扫码接收数据」接收安装包"
                             : L"手机打开模拟器 → 扫码接收数据",
                   box(8, v - 75, w - 16, 30), pal.ink, 14, false, true);
            g.text(wstring(address.begin(), address.end()) + L"   ·   2 分钟有效，关闭即停止",
                   box(8, v - 43, w - 16, 28), pal.sub, 13, false, true);
        } else {
            const wchar_t* labels[] = {L"正在准备…",
                                       L"",
                                       L"正在传输，请勿关闭窗口…",
                                       L"手机已接收文件",
                                       L"二维码已过期，请重新分享",
                                       L"未确认接收，请检查网络和文件后重试",
                                       L"没有可分享的存档，请先保存游戏"};
            g.text(labels[shown], box(10, v / 2 - 24, w - 20, 48), pal.ink, 15, true, true);
        }
    }
};
} // namespace
static void shareFile(HWND owner, const fs::path& file, const Bytes& digest, bool apk,
                      bool direct = false, SaveReader reader = nullptr) {
    WSADATA wsa{};
    need(WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    Finally cleanup{[] { WSACleanup(); }};
    bool askNetwork = !direct;
    for (;;) {
        vector<Option> options;
        vector<std::string> ips;
        for (auto& nic : fc::interfaces())
            if (lanAddress(nic.ip)) {
                ips.push_back(nic.ip);
                options.push_back({int(ips.size()),
                                   nic.name + L" · " + wstring(nic.ip.begin(), nic.ip.end()),
                                   Icon::Monitor});
            }
        if (ips.empty() && !apk) {
            popupMenu(owner, {{1, L"请连接局域网后重试", Icon::Monitor}}, L"没有可用的局域网 IPv4 地址");
            return;
        }
        int choice = 1;
        if (askNetwork && ips.size() > 1) {
            choice = popupMenu(owner, options, L"选择与手机相连的网络");
            if (!choice)
                return;
        }
        int mode = apk ? 4 : !reader ? 1
                       : popupMenu(owner,
                                   {{1, L"仅 ROM", Icon::Monitor},
                                    {2, L"ROM 和存档", Icon::Grid},
                                    {3, L"仅存档", Icon::Save}},
                                   L"分享给手机 · 存档含 .sav 和即时槽位");
        if (!mode)
            return;
        RomPanel panel;
        panel.mode = mode;
        panel.transferSaves = reader;
        panel.file = file;
        panel.digest = digest;
        panel.switchNetwork = apk && ips.size() > 1;
        if (!ips.empty())
            panel.address = ips.at(choice - 1);
        if (panel.run(owner, apk ? L"发送 APK" : L"分享 ROM", 430, 520) != 2)
            return;
        askNetwork = !ips.empty();
    }
}
} // namespace gba
