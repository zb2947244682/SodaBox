#pragma once
#include <winsock2.h>
#include <ws2tcpip.h>
#include "gba.h"
#include <bcrypt.h>
#include <format>
#include <ctime>
#include <chrono>
#include "gba_tls.hpp"

namespace gba::link {
inline bool localIp(in_addr addr) {
    auto n = ntohl(addr.s_addr);
    return n >> 24 == 10 || n >> 20 == 0xac1 || n >> 16 == 0xc0a8 || n == 0x7f000001;
}
struct Socket {
    SOCKET value = INVALID_SOCKET;
    Socket() = default;
    Socket(const Socket&) = delete;
    ~Socket() {
        if (value != INVALID_SOCKET)
            closesocket(value);
    }
};
inline constexpr char defaultLobby[] = "tls://8.141.5.105:24443";
struct LobbyEndpoint {
    std::string address, pin = relayKey;
    unsigned short port{};
    explicit LobbyEndpoint(std::string url = defaultLobby) {
        if (!url.starts_with("tls://") || url.size() > 320)
            throw L"大厅地址格式为 tls://主机:端口";
        if (auto pos = url.find('#'); pos != std::string::npos) {
            pin = url.substr(pos + 1);
            url.resize(pos);
            if (pin.size() != 64 || pin.find_first_not_of("0123456789abcdef") != std::string::npos)
                throw L"请填写 64 位小写公钥指纹。";
        }
        auto split = url.find(':', 6);
        if (split == std::string::npos || split <= 6 || url.size() <= split + 1 || url.size() > split + 6 ||
            url.find_first_not_of("0123456789", split + 1) != std::string::npos)
            throw L"请检查大厅地址和端口。";
        address = url.substr(6, split - 6);
        auto value = std::stoul(url.substr(split + 1));
        if (value == 0 || value > 65535 ||
            address.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") !=
                std::string::npos)
            throw L"无效主机或端口";
        port = static_cast<unsigned short>(value);
    }
};
struct Person {
    unsigned id{}, ticket{};
    BYTE state{};
    bool live() const { return state & 128; }
    wstring name() const { return id ? L"玩家 " + std::to_wstring(id) : L"房主"; }
    wstring status() const {
        const wchar_t* labels[] = {L"等待", L"自己玩", L"联机中", L"观看中", L"在房间"};
        return wstring(labels[state & 127]) + (live() ? L" · 直播中" : L"") + (ticket ? L" · 邀请中" : L"");
    }
    bool operator==(const Person&) const = default;
};
struct Roster {
    unsigned me{};
    vector<Person> people;
    bool operator==(const Roster&) const = default;
};
struct Wire {
    Socket peer;
    std::stop_token stop;
    bool host;
    bool wireless = false;
    unsigned sequence = 0, delay = 0;
    std::unique_ptr<SecureStream> secure;
    using Packet = std::array<unsigned, 3>;
    std::deque<Packet> pending;
    Wire(bool hosting, std::stop_token token) : stop(token), host(hosting) {}
    void wait(SOCKET fd, short events, ULONGLONG deadline) {
        WSAPOLLFD item{fd, events, 0};
        while (!stop.stop_requested() && GetTickCount64() < deadline) {
            int n = WSAPoll(&item, 1, 80);
            if (n > 0 && item.revents & events)
                return;
            if (n)
                throw L"连接已断开，请重新联机。";
        }
        throw L"连接超时，请检查地址、房间码及防火墙。";
    }
    void transfer(bool sendData, void* buffer, size_t length) {
        auto end = GetTickCount64() + (secure && length > 1024 ? 25000 : 8000);
        if (secure)
            return secure->transfer(sendData, buffer, length, end);
        auto p = static_cast<char*>(buffer);
        while (length) {
            wait(peer.value, sendData ? POLLWRNORM : POLLRDNORM, end);
            int n = sendData ? send(peer.value, p, int(length), 0) : recv(peer.value, p, int(length), 0);
            if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK)
                continue;
            if (n <= 0)
                throw L"对方已离开或网络中断。";
            p += n;
            length -= n;
        }
    }
    void open(wstring address, const std::function<void(wstring)>& publishRoom) {
        sockaddr_in endpoint{};
        endpoint.sin_family = AF_INET;
        unsigned port = 0, pin = 0;
        if (!host) {
            auto pos = address.find(L':');
            wchar_t tail{};
            if (pos == wstring::npos ||
                swscanf_s(address.c_str() + pos, L":%u:%u%c", &port, &pin, &tail, 1u) != 2 || !port ||
                port > 65535 || pin < 100000 || pin > 999999)
                throw L"请输入房主显示的完整地址和房间码。";
            address.resize(pos);
            endpoint.sin_port = htons(u_short(port));
        }
        if (InetPtonW(AF_INET, address.c_str(), &endpoint.sin_addr) != 1 || !localIp(endpoint.sin_addr))
            throw L"仅支持局域网 IPv4 地址。";
        Socket server;
        auto& fd = host ? server.value : peer.value;
        fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        u_long nonblocking = 1;
        need(fd != INVALID_SOCKET && !ioctlsocket(fd, FIONBIO, &nonblocking));
        if (host) {
            int len = sizeof endpoint;
            need(!bind(fd, (sockaddr*)&endpoint, len) && !getsockname(fd, (sockaddr*)&endpoint, &len) &&
                 !listen(fd, 1));
            need(BCryptGenRandom(nullptr, (BYTE*)&pin, sizeof pin, BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0);
            pin = 100000 + pin % 900000;
            publishRoom(std::format(L"{}:{}:{}", address, ntohs(endpoint.sin_port), pin));
            wait(fd, POLLRDNORM, GetTickCount64() + 180000);
            sockaddr_in remote{};
            peer.value = accept(fd, (sockaddr*)&remote, &len);
            need(peer.value != INVALID_SOCKET && localIp(remote.sin_addr));
            need(!ioctlsocket(peer.value, FIONBIO, &nonblocking));
        } else if (connect(fd, (sockaddr*)&endpoint, sizeof endpoint)) {
            if (WSAGetLastError() != WSAEWOULDBLOCK)
                throw L"无法连接房主。";
            wait(fd, POLLWRNORM, GetTickCount64() + 8000);
            int err = 0, len = sizeof err;
            need(!getsockopt(fd, SOL_SOCKET, SO_ERROR, (char*)&err, &len) && !err);
        }
        BOOL fast = TRUE;
        need(!setsockopt(peer.value, IPPROTO_TCP, TCP_NODELAY, (char*)&fast, sizeof fast));
        handshake(pin);
    }
    LobbyEndpoint lobby;
    std::string password;
    Bytes listing, streamKey;
    std::string streamId;
    BYTE activity = 0;

    std::function<void(bool)> deliver;
    void dial() {
        sockaddr_in endpoint{};
        endpoint.sin_family = AF_INET;
        endpoint.sin_port = htons(lobby.port);
        addrinfo hints{}, *result = nullptr;
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(lobby.address.c_str(), nullptr, &hints, &result) != 0)
            throw L"无法解析大厅地址。";
        endpoint.sin_addr = reinterpret_cast<sockaddr_in*>(result->ai_addr)->sin_addr;
        freeaddrinfo(result);
        auto& fd = peer.value;
        fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        u_long nonblocking = 1;
        BOOL fast = TRUE;
        need(fd != INVALID_SOCKET && !ioctlsocket(fd, FIONBIO, &nonblocking) &&
             !setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, (char*)&fast, sizeof fast));
        if (connect(fd, (sockaddr*)&endpoint, sizeof endpoint)) {
            if (WSAGetLastError() != WSAEWOULDBLOCK)
                throw L"无法连接在线服务器。";
            wait(fd, POLLWRNORM, GetTickCount64() + 8000);
            int err = 0, len = sizeof err;
            if (getsockopt(fd, SOL_SOCKET, SO_ERROR, (char*)&err, &len) || err)
                throw L"无法连接在线服务器。";
        }
        secure = std::make_unique<SecureStream>();
        secure->io = [this](bool sending, BYTE* bytes, int size, ULONGLONG end) {
            for (;;) {
                wait(peer.value, sending ? POLLWRNORM : POLLRDNORM, end);
                int n = sending ? send(peer.value, (char*)bytes, size, 0)
                                : recv(peer.value, (char*)bytes, size, 0);
                if (n > 0)
                    return n;
                if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK)
                    continue;
                throw L"在线房间已过期或对方已离开。";
            }
        };
        secure->handshake(lobby.pin);
    }
    Bytes gameHash;
    std::function<unsigned(const Roster&)> update;
    std::atomic_bool established{};
    std::jthread control;
    Roster roster() {
        BYTE n{};
        transfer(false, &n, 1);
        need(n && n <= 25);
        auto get = [&]() {
            ULONG a;
            transfer(false, &a, 4);
            return ntohl(a);
        };
        Roster list;
        list.me = get();
        for (int i = 0; i < n; i++) {
            Person p;
            p.id = get();
            transfer(false, &p.state, 1);
            need((p.state & 127) <= 4);
            p.ticket = get();
            list.people.push_back(p);
        }
        return list;
    }
    void startControl() {
        control = std::jthread([this](std::stop_token end) {
            try {
                Wire w(false, end);
                w.lobby = lobby;
                w.dial();
                auto req = "LBC1" + streamId;
                req.append((char*)streamKey.data(), 16);
                w.transfer(true, req.data(), req.size());
                ULONG cmd = 0;
                while (!end.stop_requested()) {
                    w.transfer(true, &cmd, 4);
                    BYTE op{};
                    w.transfer(false, &op, 1);
                    need(op == 4);
                    auto people = w.roster();
                    std::this_thread::sleep_for(std::chrono::milliseconds(240));
                    cmd = htonl(update ? update(people) : 0);
                }
            } catch (...) {
                if (!end.stop_requested() && host && !established)
                    shutdown(peer.value, SD_BOTH);
            }
        });
    }

    void openOnline(const wstring& number, const std::function<void(wstring)>& publish) {
        if (!host && (number.size() != 9 || number[0] == L'0' ||
                      number.find_first_not_of(L"0123456789") != wstring::npos))
            throw L"请输入 9 位在线房间号。";
        dial();
        std::string request =
            host ? "LBR3000000000"
                 : "LBM1" + std::to_string(std::stoul(number)) + (password.empty() ? "----" : password);
        if (!host) {
            need(gameHash.size() == 32);
            request.append((char*)gameHash.data(), 32);
        }
        transfer(true, request.data(), request.size());
        wstring code = number;
        if (host) {
            need(!listing.empty());
            transfer(true, listing.data(), listing.size());
            char digits[9];
            transfer(false, digits, 9);
            code.assign(digits, digits + 9);
            need(code.find_first_not_of(L"0123456789") == wstring::npos);
        } else {
            BYTE ack{};
            transfer(false, &ack, 1);
            if (ack != 7)
                throw L"房间密码错误、人数已满或 ROM 不一致。";
        }
        streamId = std::to_string(std::stoul(code));
        streamKey.resize(16);
        transfer(false, streamKey.data(), 16);
        if (host)
            startControl();
        publish(code);
        BYTE paired = 0;
        ULONG cmd = 0;
        for (;;) {
            if (!host)
                transfer(true, &cmd, 4);
            secure->transfer(false, &paired, 1, GetTickCount64() + (host ? 28805000 : 10000));
            if (!host && paired == 4) {
                auto people = roster();
                std::this_thread::sleep_for(std::chrono::milliseconds(240));
                cmd = htonl(update ? update(people) : 0);
                continue;
            }
            if (!host || !deliver || (paired != 2 && paired != 3))
                break;
            deliver(paired == 3);
        }
        if (paired != 1)
            throw L"密码错误、房间忙碌或已过期。";
        established = true;
        handshake(unsigned(std::stoul(code)));
        if (!host)
            startControl();
    }
    void handshake(unsigned pin) {
        std::array<unsigned, 2> hello{0x32414247, pin}, reply{};
        if (!host)
            transfer(true, hello.data(), sizeof hello);
        transfer(false, reply.data(), sizeof reply);
        // Guests always send GBA2. Only the host chooses the accessory.
        constexpr unsigned radio = 0x32554652; // RFU2
        if (!host && reply[0] == radio) {
            wireless = true;
            hello[0] = radio;
        }
        if (reply != hello)
            throw L"房间码或协议版本不匹配。";
        if (host) {
            if (wireless)
                hello[0] = radio;
            transfer(true, hello.data(), sizeof hello);
        }
    }
    Bytes exchange(const Machine& local, int64_t& epoch) {
        Bytes hash = local.romHash(), remote(32);
        transfer(true, hash.data(), 32);
        transfer(false, remote.data(), 32);
        if (hash != remote)
            throw L"双方 ROM 不一致，请使用完全相同的游戏文件。";
        transfer(host, &epoch, sizeof epoch);
        need(epoch >= 0 && epoch < 4102444800000LL);
        Bytes data = local.initialSave();
        unsigned size = unsigned(data.size());
        auto sendSave = [&] {
            transfer(true, &size, sizeof size);
            transfer(true, data.data(), size);
        };
        if (host)
            sendSave();
        unsigned amount = 0;
        transfer(false, &amount, sizeof amount);
        need(amount <= 131088);
        remote.resize(amount);
        transfer(false, remote.data(), amount);
        if (!host)
            sendSave();
        return remote;
    }
    // Send snapshots only after both ROM hashes and battery saves agree on framing.
    Bytes exchangeState(const Bytes& state, size_t expected) {
        unsigned size = unsigned(state.size());
        need(!size || size == expected);
        auto sendState = [&] {
            transfer(true, &size, sizeof size);
            transfer(true, const_cast<BYTE*>(state.data()), size);
        };
        if (host)
            sendState();
        unsigned count = 0;
        transfer(false, &count, sizeof count);
        if (count && count != expected)
            throw L"即时存档格式不一致，请双方升级模拟器。";
        Bytes remote(count);
        transfer(false, remote.data(), count);
        if (!host)
            sendState();
        return remote;
    }
    void calibrate() {
        std::array<unsigned, 7> samples{};
        for (BYTE i = 0; i < 7; i++) {
            BYTE echo = 0;
            auto start = std::chrono::steady_clock::now();
            transfer(true, &i, 1);
            transfer(false, &echo, 1);
            need(echo == i);
            samples[i] = unsigned(std::chrono::duration_cast<std::chrono::microseconds>(
                                      std::chrono::steady_clock::now() - start)
                                      .count());
        }
        std::sort(samples.begin(), samples.end());
        BYTE frames = BYTE(std::clamp((samples[5] + 19599) / 16600, 1u, 8u)), other = 0;
        transfer(true, &frames, 1);
        transfer(false, &other, 1);
        need(other >= 1 && other <= 8);
        delay = std::max(frames, other);
    }
    unsigned step(unsigned keys, unsigned check, unsigned* applied = nullptr) {
        Packet packet{sequence++, keys, check}, reply{};
        transfer(true, packet.data(), sizeof packet);
        if (delay) {
            need(applied != nullptr);
            pending.push_back(packet);
            if (pending.size() <= delay) {
                *applied = 0;
                return 0;
            }
            packet = pending.front();
            pending.pop_front();
            *applied = packet[1];
        }
        transfer(false, reply.data(), sizeof reply);
        if (reply[0] != packet[0] || reply[1] > 1023 || reply[2] != packet[2])
            throw L"联机状态不同步，已停止。请用相同版本重新联机。";
        return reply[1];
    }
};
inline unsigned fingerprint(const Pic& a, const Pic& b, unsigned transfers) {
    unsigned hash = transfers;
    for (auto& image : {a, b})
        for (auto byte : image->data)
            hash = (hash ^ byte) * 16777619u;
    return hash;
}
} // namespace gba::link
