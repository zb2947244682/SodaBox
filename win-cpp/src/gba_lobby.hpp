#pragma once
#include "gba_wire.hpp"
#include <fstream>

namespace gba::link {
inline Bytes checksum(const Bytes& data) {
    Bytes digest(32);
    need(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<BYTE*>(data.data()),
                    ULONG(data.size()), digest.data(), 32) >= 0);
    return digest;
}
inline Bytes readGame(const fs::path& file) {
    auto size = fs::file_size(file);
    need(size >= 192 && size <= 33554432);
    Bytes data(size);
    need(bool(std::ifstream(file, std::ios::binary).read(reinterpret_cast<char*>(data.data()), size)));
    return data;
}
inline std::string encode(const wstring& value) {
    if (value.empty())
        return {};
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), int(value.size()), nullptr, 0,
                                nullptr, nullptr);
    need(n > 0);
    std::string s(n, 0);
    need(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), int(value.size()), s.data(), n,
                             nullptr, nullptr) == n);
    return s;
}
inline wstring decode(const std::string& s) {
    if (s.empty())
        return {};
    wstring v(s.size(), 0);
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), v.data(),
                                int(v.size()));
    need(n > 0);
    v.resize(n);
    for (auto c : v)
        need(c >= 32);
    return v;
}
struct Room {
    std::string id;
    wstring name, title;
    unsigned size{};
    Bytes digest, saves;
    BYTE flags{}, liveCount{};
    bool locked() const { return flags & 1; }
    bool available() const {
        return std::any_of(saves.begin(), saves.end(), [](BYTE b) { return b != 0; });
    }
    bool operator==(const Room& b) const {
        return id == b.id && name == b.name && title == b.title && size == b.size && digest == b.digest &&
               saves == b.saves && flags == b.flags;
    }
};
inline void offer(Wire& wire, const fs::path& rom, const Bytes& digest, const wstring& title, bool allow) {
    auto data = readGame(rom);
    need(checksum(data) == digest);
    auto saves = allow ? lobbySaves(rom, digest) : Bytes{};
    auto& m = wire.listing;
    ULONG size = htonl(ULONG(data.size()));
    m.resize(4);
    memcpy(m.data(), &size, 4);
    m.insert(m.end(), digest.begin(), digest.end());
    auto hash = saves.empty() ? Bytes(32) : checksum(saves);
    m.insert(m.end(), hash.begin(), hash.end());
    m.push_back(BYTE((wire.password.empty() ? 0 : 1) + (wire.wireless ? 2 : 0) + wire.activity));
    auto text = [&](const wstring& value, size_t maxBytes) {
        auto s = encode(value);
        need(s.size() <= maxBytes);
        m.push_back(BYTE(s.size()));
        m.insert(m.end(), s.begin(), s.end());
    };
    text(rom.filename().wstring(), 255);
    text(title, 96);
    auto pass = wire.password.empty() ? "----" : wire.password;
    m.insert(m.end(), pass.begin(), pass.end());
    wire.deliver = [&wire, data = std::move(data), saves = std::move(saves)](bool include) mutable {
        need(!include || !saves.empty());
        auto end = GetTickCount64() + 240000;
        wire.secure->transfer(true, data.data(), data.size(), end);
        if (include) {
            ULONG len = htonl(ULONG(saves.size()));
            wire.transfer(true, &len, 4);
            wire.secure->transfer(true, saves.data(), saves.size(), end);
        }
    };
}
struct Browser : Wire {
    Browser(const LobbyEndpoint& url, std::stop_token token) : Wire(false, token) { lobby = url; }
    BYTE one() {
        BYTE b{};
        transfer(false, &b, 1);
        return b;
    }
    unsigned number() {
        ULONG n{};
        transfer(false, &n, 4);
        return ntohl(n);
    }
    std::string text(size_t n) {
        std::string s(n, 0);
        transfer(false, s.data(), n);
        return s;
    }
    Room readRoom(std::string id) {
        Room r;
        r.id = id;
        need(id.size() == 9 && id[0] != '0' && id.find_first_not_of("0123456789") == std::string::npos);
        r.size = number();
        need(r.size >= 192 && r.size <= 33554432);
        r.digest.resize(32);
        r.saves.resize(32);
        transfer(false, r.digest.data(), 32);
        transfer(false, r.saves.data(), 32);
        r.flags = one();
        r.name = decode(text(one()));
        r.title = decode(text(one()));
        need(r.flags >= 64 && r.flags <= 127 && r.name.size() > 4 &&
             r.name.find_first_of(L"/\\:*?\"<>|") == wstring::npos &&
             !_wcsicmp(r.name.c_str() + r.name.size() - 4, L".gba"));
        auto stem = r.name.substr(0, r.name.size() - 4);
        need(stem.back() != L'.' && stem.back() != L' ');
        return r;
    }
    vector<Room> list() {
        dial();
        std::string request = "LBL3000000000";
        transfer(true, request.data(), request.size());
        auto n = one();
        need(n <= 64);
        vector<Room> rooms;
        for (unsigned i = 0; i < n; i++) {
            rooms.push_back(readRoom(text(9)));
            rooms.back().liveCount = one();
        }
        return rooms;
    }
    Room enter(std::string op, const std::string& id, const std::string& pass) {
        dial();
        auto request = op + id + (pass.empty() ? "----" : pass);
        transfer(true, request.data(), request.size());
        if (one() != 1)
            throw L"密码错误、房间忙碌或已过期，请刷新大厅。";
        return readRoom(id);
    }
    fs::path download(const Room& r, const std::string& pass, bool include, const fs::path& dir) {
        need(enter(include ? "LBS1" : "LBD1", r.id, pass) == r);
        Bytes data(r.size);
        auto end = GetTickCount64() + 240000;
        secure->transfer(false, data.data(), data.size(), end);
        if (checksum(data) != r.digest)
            throw L"ROM 校验失败";
        vector<std::pair<unsigned, Bytes>> records;
        if (include) {
            auto n = number();
            need(n > 0 && n <= 5 * 1024 * 1024);
            Bytes payload(n);
            secure->transfer(false, payload.data(), n, end);
            need(checksum(payload) == r.saves);
            unsigned mask = 0;
            for (size_t off = 0; off < n;) {
                need(n - off >= 5);
                auto slot = payload[off++];
                need(slot <= 9 && !(mask & (1u << slot)));
                mask |= 1u << slot;
                ULONG len;
                memcpy(&len, &payload[off], 4);
                off += 4;
                len = ntohl(len);
                need(len && len <= n - off && len <= 524288);
                if (!slot)
                    need(len == 512 || len == 8192 || len == 32768 || len == 65536 || len == 131072 ||
                         len == 131088);
                records.emplace_back(slot, Bytes(payload.begin() + off, payload.begin() + off + len));
                off += len;
            }
        }
        // Always use a new basename for both ROM and save directory. Never replace local progress.
        fs::create_directories(dir);
        auto stem = fs::path(r.name).stem().wstring();
        auto file = dir / r.name;
        for (unsigned i = 1; fs::exists(file) || fs::exists(dir / file.stem()); i++) {
            need(i < 1000);
            file = dir / (stem + std::format(L" ({})", i) + L".gba");
        }
        auto folder = dir / file.stem();
        need(fs::create_directory(folder));
        vector<fs::path> created;
        Finally rollback{[&] {
            std::error_code ec;
            for (auto& path : created)
                fs::remove(path, ec);
            fs::remove(folder, ec);
        }};
        auto store = [&](const fs::path& path, const Bytes& bytes) {
            HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                        FILE_ATTRIBUTE_NORMAL, nullptr);
            need(handle != INVALID_HANDLE_VALUE);
            Finally close{[&] { CloseHandle(handle); }};
            created.push_back(path);
            DWORD written{};
            need(WriteFile(handle, bytes.data(), DWORD(bytes.size()), &written, nullptr) &&
                 written == bytes.size());
        };
        store(file, data);
        Bytes shadow;
        Machine probe(file, dir, {}, nullptr, false, &shadow);
        for (auto& [slot, bytes] : records) {
            if (slot)
                probe.restoreLink(bytes);
            auto suffix = slot ? std::format(L".slot-{}.state", slot) : L".sav";
            store(folder / (file.stem().wstring() + suffix), bytes);
        }
        created.clear();
        return file;
    }
};
struct LiveFrames {
    std::atomic_bool connected{};
    std::atomic<Pic> image;
    std::jthread sender;
    void start(const Wire& match) {
        if (match.streamKey.empty())
            return;
        if (sender.joinable()) {
            sender.request_stop();
            sender.join();
        }
        connected = false;
        sender = std::jthread(
            [this, url = match.lobby, id = match.streamId, key = match.streamKey](std::stop_token stop) {
                try {
                    Apartment com(COINIT_MULTITHREADED);
                    Browser wire(url, stop);
                    wire.dial();
                    auto request = "LBP2" + id;
                    request.append(reinterpret_cast<const char*>(key.data()), key.size());
                    wire.transfer(true, request.data(), request.size());
                    need(wire.one() == 1);
                    connected = true;
                    Finally offline{[&] { connected = false; }};
                    while (!stop.stop_requested()) {
                        if (!wire.one())
                            continue;
                        auto pic = image.load();
                        Bytes data;
                        if (pic)
                            data = converted(*pic, 240, 160, 0, 1);
                        need(data.size() <= 65536);
                        auto n = htonl(ULONG(data.size()));
                        wire.transfer(true, &n, 4);
                        wire.transfer(true, data.data(), data.size());
                    }
                } catch (...) { /* Keep the game running if the separate picture stream fails. */
                }
            });
    }
};
inline void watch(const LobbyEndpoint& url, const std::string& id, const std::string& password,
                  std::stop_token stop, std::function<void(Pic)> render, unsigned target = 0) {
    Browser wire(url, stop);
    wire.dial();
    auto req = "LBW2" + id + (password.empty() ? "----" : password);
    ULONG uid = htonl(target);
    req.append((char*)&uid, 4);
    wire.transfer(true, req.data(), req.size());
    if (wire.one() != 1)
        throw L"房间已关闭、密码有误或观众已满";
    while (!stop.stop_requested()) {
        auto n = wire.number();
        need(n > 0 && n <= 65536);
        Bytes jpeg(n);
        wire.transfer(false, jpeg.data(), n);
        auto pic = ::decode({}, &jpeg, 240);
        need(pic->w == 240 && pic->h == 160);
        render(pic);
        BYTE ack = 1;
        wire.transfer(true, &ack, 1);
    }
}
} // namespace gba::link
