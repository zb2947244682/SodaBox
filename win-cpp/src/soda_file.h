#pragma once
#include "wire.hpp"
#include <filesystem>
#include <fstream>

namespace sodaFile {
constexpr size_t chunk = 65536;
constexpr uint64_t limit = 16ull << 30;
inline void require(bool ok) {
    if (!ok)
        throw std::runtime_error("Transfer interrupted");
}
inline fc::Bytes randomBytes(ULONG count) {
    fc::Bytes bytes(count);
    require(BCryptGenRandom(nullptr, bytes.data(), count, BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0);
    return bytes;
}
struct Channel {
    SOCKET socket;
    const std::atomic<bool>& cancel;
    BCRYPT_KEY_HANDLE key{};
    uint32_t next{};
    fc::Bytes salt;

    Channel(SOCKET fd, const std::atomic<bool>& stop, fc::Bytes& secret) : socket(fd), cancel(stop) {
        require(secret.size() == 32);
        require(BCryptGenerateSymmetricKey(BCRYPT_AES_GCM_ALG_HANDLE, &key, nullptr, 0, secret.data(),
                                           ULONG(secret.size()), 0) >= 0);
    }
    Channel(const Channel&) = delete;
    ~Channel() { BCryptDestroyKey(key); }
    void io(bool write, uint8_t* bytes, size_t left) {
        while (left) {
            require(!cancel);
            auto p = reinterpret_cast<char*>(bytes);
            auto n = write ? send(socket, p, int(left), 0) : recv(socket, p, int(left), 0);
            require(n > 0);
            bytes += n;
            left -= n;
        }
    }
    fc::Bytes record(bool write, fc::Bytes plain = {}) {
        // Each transfer uses a new QR key. A fresh client salt also isolates repeated scans.
        require(next < 0x7fffffff && salt.size() == 8);
        uint32_t len = htonl(uint32_t(plain.size()));
        if (!write)
            io(false, reinterpret_cast<uint8_t*>(&len), sizeof(len));
        ULONG n = ntohl(len);
        require(n && n <= chunk + 1);
        fc::Bytes wire(n + 16);
        if (!write) {
            io(false, wire.data(), wire.size());
            plain.resize(n);
        }
        auto nonce = salt;
        nonce.resize(12);
        auto counter = htonl((write ? 0x80000000u : 0) | next++);
        memcpy(nonce.data() + 8, &counter, 4);
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = nonce.data();
        info.cbNonce = 12;
        info.pbTag = wire.data() + n;
        info.cbTag = 16;
        ULONG done{};
        auto fn = write ? BCryptEncrypt : BCryptDecrypt;
        require(fn(key, write ? plain.data() : wire.data(), n, &info, nullptr, 0,
                   write ? wire.data() : plain.data(), n, &done, 0) >= 0 &&
                done == n);
        if (write) {
            io(true, reinterpret_cast<uint8_t*>(&len), sizeof(len));
            io(true, wire.data(), wire.size());
        }
        return plain;
    }
};

struct Offer {
    fc::Socket listener;
    fc::Bytes secret = randomBytes(32);
    std::atomic<bool> cancel{};
    std::atomic<uint64_t> bytes{};
    std::atomic<int> status{}; // 0 waiting, 1 connected, 2 done, -1 failure, -2 expired
    std::mutex lock;
    SOCKET peer = INVALID_SOCKET;
    std::string code;
    bool sending;
    std::filesystem::path path;

    Offer(const std::string& ip, bool outbound, std::filesystem::path file)
        : listener(fc::bindPort(0, true, ip)), sending(outbound), path(std::move(file)) {
        require(listener && listen(listener.fd, 1) == 0);
        sockaddr_in addr{};
        int n = sizeof(addr);
        require(getsockname(listener.fd, reinterpret_cast<sockaddr*>(&addr), &n) == 0);
        code = "SFILE1|" + ip + "|" + std::to_string(ntohs(addr.sin_port)) + "|" + (sending ? "D|" : "U|") +
               fc::hex(secret);
        if (sending) {
            auto name = path.filename().u8string();
            if (name.size() <= 120)
                code += "|" + fc::hex({reinterpret_cast<const uint8_t*>(name.data()), name.size()});
        }
    }
    void stop() {
        cancel = true;
        std::lock_guard guard(lock);
        if (peer != INVALID_SOCKET)
            shutdown(peer, SD_BOTH);
    }
    void serve() noexcept {
        auto waiting = std::move(listener);
        try {
            auto deadline = GetTickCount64() + 120000;
            while (!cancel && !fc::readable(waiting.fd, 150)) {
                if (GetTickCount64() >= deadline) {
                    status = -2;
                    return;
                }
            }
            require(!cancel);
            fc::Socket client(accept(waiting.fd, nullptr, nullptr));
            require(bool(client));
            client.nonblocking(false);
            client.timeout(15000);
            {
                std::lock_guard guard(lock);
                peer = client.fd;
            }
            struct Clear {
                Offer& owner;
                ~Clear() {
                    std::lock_guard guard(owner.lock);
                    owner.peer = INVALID_SOCKET;
                }
            } clear{*this};
            Channel channel(client.fd, cancel, secret);
            channel.salt.resize(8);
            channel.io(false, channel.salt.data(), 8);
            require(channel.record(false) == fc::Bytes{uint8_t(sending ? 'D' : 'U')});
            status = 1;
            channel.record(true, {'Y'});
            if (sending) {
                std::ifstream input(path, std::ios::binary);
                require(bool(input));
                do {
                    fc::Bytes data(chunk + 1);
                    data[0] = 1;
                    input.read(reinterpret_cast<char*>(data.data() + 1), chunk);
                    require(!input.bad() && (input || input.eof()));
                    size_t n = size_t(input.gcount());
                    if (!n)
                        break;
                    require(bytes + n <= limit);
                    data.resize(n + 1);
                    channel.record(true, std::move(data));
                    bytes += n;
                } while (!input.eof());
                channel.record(true, {0});
                require(channel.record(false) == fc::Bytes{'K'});
            } else {
                receive(channel);
            }
            status = 2;
        } catch (...) {
            status = -1;
        }
    }
    void receive(Channel& channel) {
        namespace fs = std::filesystem;
        auto tmp = path.parent_path() / (L".soda-" + fc::wide(fc::hex(randomBytes(16))) + L".part");
        HANDLE out =
            CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        require(out != INVALID_HANDLE_VALUE);
        try {
            for (;;) {
                auto part = channel.record(false);
                if (part == fc::Bytes{0})
                    break;
                require(part[0] == 1 && part.size() > 1);
                auto n = DWORD(part.size() - 1);
                require(bytes + n <= limit);
                DWORD written{};
                require(WriteFile(out, part.data() + 1, n, &written, nullptr) && written == n);
                bytes += n;
            }
            require(FlushFileBuffers(out));
            CloseHandle(out);
            out = INVALID_HANDLE_VALUE;
            require(!cancel && MoveFileW(tmp.c_str(), path.c_str()));
        } catch (...) {
            if (out != INVALID_HANDLE_VALUE)
                CloseHandle(out);
            DeleteFileW(tmp.c_str());
            throw;
        }
        channel.record(true, {'K'});
    }
};
} // namespace sodaFile
