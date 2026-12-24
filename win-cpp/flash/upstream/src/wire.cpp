#include "wire.hpp"
#include <charconv>
namespace fc {
void Socket::nonblocking(bool on) const {
    u_long b = on;
    ioctlsocket(fd, FIONBIO, &b);
}
void Socket::timeout(int ms) const {
    for (int o : {SO_RCVTIMEO, SO_SNDTIMEO})
        setsockopt(fd, SOL_SOCKET, o, reinterpret_cast<char*>(&ms), sizeof ms);
}
void Socket::sendTo(const sockaddr_in& a, View data) const {
    sendto(fd, reinterpret_cast<const char*>(data.data()), int(data.size()), 0,
           reinterpret_cast<const sockaddr*>(&a), sizeof a);
}
void Socket::sendTo(const sockaddr_in& a, const string& s) const {
    sendTo(a, View(reinterpret_cast<const uint8_t*>(s.data()), s.size()));
}
sockaddr_in address(const string& ip, int port) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(u_short(port));
    if (inet_pton(AF_INET, ip.c_str(), &a.sin_addr) != 1) throw std::runtime_error("invalid IP");
    return a;
}
string ipOf(const sockaddr_in& a) {
    char s[32]{};
    inet_ntop(AF_INET, &a.sin_addr, s, sizeof s);
    return s;
}
Socket bindPort(int port, bool tcp, const string& ip) {
    Socket s(socket(AF_INET, tcp ? SOCK_STREAM : SOCK_DGRAM, 0));
    if (!s) return {};
    int yes = 1, n = 8 * 1024 * 1024;
    if (port) setsockopt(s.fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (char*)&yes, sizeof yes);
    if (!tcp) {
        setsockopt(s.fd, SOL_SOCKET, SO_BROADCAST, (char*)&yes, sizeof yes);
        setsockopt(s.fd, SOL_SOCKET, port ? SO_RCVBUF : SO_SNDBUF, (char*)&n, sizeof n);
    }
    auto a = address(ip, port);
    if (bind(s.fd, (sockaddr*)&a, sizeof a) != 0 || (tcp && port && listen(s.fd, 8) != 0)) return {};
    s.nonblocking();
    return s;
}
bool readable(SOCKET s, int ms) {
    fd_set set;
    FD_ZERO(&set);
    FD_SET(s, &set);
    timeval t{ms / 1000, (ms % 1000) * 1000};
    return select(0, &set, nullptr, nullptr, &t) > 0;
}
static void nt(NTSTATUS r) {
    if (r < 0) throw std::runtime_error(std::format("CNG 0x{:08x}", unsigned(r)));
}
string hex(View v) {
    static const char* digits = "0123456789abcdef";
    string out;
    out.reserve(v.size() * 2);
    for (auto b : v) {
        out += digits[b >> 4];
        out += digits[b & 15];
    }
    return out;
}
Bytes unhex(const string& s) {
    if (s.size() % 2) throw std::runtime_error("hex");
    Bytes v(s.size() / 2);
    for (size_t i = 0; i < v.size(); ++i) {
        auto a = s.data() + 2 * i;
        if (std::from_chars(a, a + 2, v[i], 16).ptr != a + 2) throw std::runtime_error("hex");
    }
    return v;
}
string sessionId() {
    uint8_t b[16];
    nt(BCryptGenRandom(nullptr, b, 16, BCRYPT_USE_SYSTEM_PREFERRED_RNG));
    b[6] = (b[6] & 15) | 64;
    b[8] = (b[8] & 63) | 128;
    return hex(b);
}
std::optional<Message> parseCommand(const string& s) {
    if (!s.starts_with("FC2 ") || s.size() < 42 || s.size() > 512 || s[36] != ' ') return {};
    Message m{};
    m.id = s.substr(4, 32);
    if (m.id.find_first_not_of("0123456789abcdefABCDEF") != string::npos) return {};
    auto a = s.find(' ', 37);
    if (a == string::npos) return {};
    auto [p, err] = std::from_chars(s.data() + 37, s.data() + a, m.seq);
    if (err != std::errc{} || p != s.data() + a || !m.seq) return {};
    auto b = s.find(' ', a + 1);
    if (b == string::npos) return {};
    m.cmd = s.substr(a + 1, b - a - 1);
    m.name = wide(s.substr(b + 1));
    std::erase_if(m.name, [](wchar_t c) { return c < 32; });
    m.name = m.name.substr(0, 48);
    return m;
}
Cipher::Cipher() {
    try {
        nt(BCryptOpenAlgorithmProvider(&ecdh, BCRYPT_ECDH_P256_ALGORITHM, nullptr, 0));
        nt(BCryptGenerateKeyPair(ecdh, &pair, 256, 0));
        nt(BCryptFinalizeKeyPair(pair, 0));
        DWORD size = 0;
        nt(BCryptExportKey(pair, nullptr, BCRYPT_ECCPUBLIC_BLOB, nullptr, 0, &size, 0));
        publicKey.resize(size);
        nt(BCryptExportKey(pair, nullptr, BCRYPT_ECCPUBLIC_BLOB, publicKey.data(), size, &size, 0));
        nt(BCryptOpenAlgorithmProvider(&aes, BCRYPT_AES_ALGORITHM, nullptr, 0));
        nt(BCryptSetProperty(aes, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM,
                             sizeof(BCRYPT_CHAIN_MODE_GCM), 0));
    } catch (...) {
        if (aes) BCryptCloseAlgorithmProvider(aes, 0);
        if (pair) BCryptDestroyKey(pair);
        if (ecdh) BCryptCloseAlgorithmProvider(ecdh, 0);
        throw;
    }
}
Cipher::~Cipher() {
    if (key) BCryptDestroyKey(key);
    BCryptDestroyKey(pair);
    BCryptCloseAlgorithmProvider(ecdh, 0);
    BCryptCloseAlgorithmProvider(aes, 0);
}
void Cipher::agree(const string& line) {
    if (key || !line.starts_with("FC3 ") || line == hello()) throw std::runtime_error("handshake");
    auto v = unhex(line.substr(4));
    if (v.size() != publicKey.size()) throw std::runtime_error("key");
    BCRYPT_KEY_HANDLE other{};
    BCRYPT_SECRET_HANDLE secret{};
    nt(BCryptImportKeyPair(ecdh, nullptr, BCRYPT_ECCPUBLIC_BLOB, &other, v.data(), ULONG(v.size()), 0));
    auto r = BCryptSecretAgreement(pair, other, &secret, 0);
    BCryptDestroyKey(other);
    nt(r);
    // Bind the derived key to both ephemeral public keys.
    auto suffix = std::min(hello(), line) + std::max(hello(), line);
    BCryptBuffer params[] = {
        {sizeof(BCRYPT_SHA256_ALGORITHM), KDF_HASH_ALGORITHM, (void*)BCRYPT_SHA256_ALGORITHM},
        {ULONG(suffix.size()), KDF_SECRET_APPEND, suffix.data()}};
    BCryptBufferDesc desc{BCRYPTBUFFER_VERSION, 2, params};
    UCHAR raw[32]{};
    DWORD n = 0;
    r = BCryptDeriveKey(secret, BCRYPT_KDF_HASH, &desc, raw, sizeof raw, &n, 0);
    BCryptDestroySecret(secret);
    if (r >= 0 && n == sizeof raw) r = BCryptGenerateSymmetricKey(aes, &key, nullptr, 0, raw, sizeof raw, 0);
    SecureZeroMemory(raw, sizeof raw);
    nt(r);
    if (!key) throw std::runtime_error("key");
}
static void put(Bytes& out, uint64_t v, int size) {
    for (int i = size - 1; i >= 0; --i)
        out.push_back(uint8_t(v >> (i * 8)));
}
static uint64_t get(View v, size_t offset, int n) {
    uint64_t result = 0;
    for (int i = 0; i < n; i++)
        result = result * 256 + v[offset + i];
    return result;
}
Bytes Cipher::crypt(bool encrypt, uint8_t domain, uint64_t seq, View aad, View payload) const {
    if (!key || (!encrypt && payload.size() <= 16)) throw std::runtime_error("packet");
    Bytes nonce{0, 0, 0, domain};
    put(nonce, seq, 8);
    ULONG n = ULONG(payload.size()) - (encrypt ? 0 : 16);
    Bytes out(n + (encrypt ? 16 : 0));
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = nonce.data();
    info.cbNonce = 12;
    info.pbAuthData = (PUCHAR)aad.data();
    info.cbAuthData = ULONG(aad.size());
    info.pbTag = encrypt ? out.data() + n : (PUCHAR)payload.data() + n;
    info.cbTag = 16;
    ULONG used = 0;
    nt((encrypt ? BCryptEncrypt : BCryptDecrypt)(key, (PUCHAR)payload.data(), n, &info, nullptr, 0,
                                                 out.data(), n, &used, 0));
    return out;
}
Channel::Channel(Socket s, string host, bool outbound) : socket(std::move(s)), ip(host), client(outbound) {
    socket.nonblocking(false);
    socket.timeout(120);
    int one = 1;
    setsockopt(socket.fd, IPPROTO_TCP, TCP_NODELAY, (char*)&one, sizeof one);
    sendLine(cipher->hello());
}
void Channel::sendLine(const string& s) {
    auto b = s + "\n";
    size_t offset = 0;
    while (offset < b.size()) {
        int n = send(socket.fd, b.data() + offset, int(b.size() - offset), 0);
        if (n <= 0) throw std::runtime_error("TCP send");
        offset += n;
    }
}
void Channel::sendCommand(const string& s) {
    sendLine(hex(cipher->crypt(true, client ? 1 : 2, ++tx, {}, View((const uint8_t*)s.data(), s.size()))));
}
std::optional<string> Channel::readLine() {
    while (true) {
        auto pos = in.find('\n');
        if (pos == string::npos) {
            if (in.size() > 2048) throw std::runtime_error("TCP size");
            if (!readable(socket.fd, 0)) return {};
            char buf[2048];
            int n = recv(socket.fd, buf, sizeof buf, 0);
            if (n <= 0) throw std::runtime_error("TCP end");
            in.append(buf, n);
            continue;
        }
        auto line = in.substr(0, pos);
        in.erase(0, pos + 1);
        if (!ready) {
            cipher->agree(line);
            ready = true;
            continue;
        }
        auto v = cipher->crypt(false, client ? 2 : 1, ++rx, {}, unhex(line));
        last = now();
        return string(v.begin(), v.end());
    }
}

vector<View> nals(View a) {
    vector<View> result;
    size_t start = 0;
    for (size_t i = 2; i < a.size(); ++i)
        if (a[i] == 1 && a[i - 1] == 0 && a[i - 2] == 0) {
            size_t end = i - 2;
            if (end > 0 && a[end - 1] == 0) --end;
            if (end > start) result.push_back(a.subspan(start, end - start));
            start = i + 1;
        }
    if (start < a.size()) result.push_back(a.subspan(start));
    return result;
}
// FC3 uses RTP single NAL units and FU-A. A private extension carries the
// access-unit fragment position and a 64-bit per-channel packet number.
void Transport::sendFrame(View data, uint8_t type, uint32_t stamp, const std::function<void(View)>& send) {
    ++frame;
    bool audio = type == 2;
    if (!cipher) {
        auto count = std::max<size_t>(1, (data.size() + 1186) / 1187);
        if (count > 8192) return;
        for (size_t i = 0; i < count; i++) {
            Bytes b{'F', 'C', 'S', '1', type};
            put(b, frame, 4);
            put(b, i, 2);
            put(b, count, 2);
            auto v = data.subspan(i * 1187, std::min<size_t>(1187, data.size() - i * 1187));
            b.insert(b.end(), v.begin(), v.end());
            b.insert(b.end(), id.begin(), id.end());
            send(b);
        }
        return;
    }
    vector<View> units = audio ? vector<View>{data} : nals(data);
    size_t count = 0;
    for (auto unit : units)
        count += unit.size() <= 1140 ? 1 : (unit.size() - 1 + 1137) / 1138;
    if (!count || count > 8192) return;
    size_t i = 0;
    auto emit = [&](View payload) {
        ++counter;
        Bytes b{0x90, uint8_t((audio ? 111 : 96) | (!audio && i + 1 == count ? 128 : 0))};
        put(b, counter, 2);
        put(b, stamp, 4);
        auto ssrc = unhex(id.substr(audio ? 8 : 0, 8));
        b.insert(b.end(), ssrc.begin(), ssrc.end());
        put(b, 0xfc03, 2);
        put(b, 4, 2);
        put(b, frame, 4);
        put(b, i++, 2);
        put(b, count, 2);
        put(b, counter, 8);
        auto ct = cipher->crypt(true, audio ? 4 : 3, counter, b, payload);
        b.insert(b.end(), ct.begin(), ct.end());
        send(b);
    };
    for (auto unit : units) {
        if (unit.size() <= 1140) {
            emit(unit);
            continue;
        }
        if (audio) return;
        for (size_t pos = 1; pos < unit.size(); pos += 1138) {
            auto end = std::min(unit.size(), pos + 1138);
            Bytes frag{uint8_t((unit[0] & 0xe0) | 28),
                       uint8_t((unit[0] & 31) | (pos == 1 ? 128 : 0) | (end == unit.size() ? 64 : 0))};
            frag.insert(frag.end(), unit.begin() + pos, unit.begin() + end);
            emit(frag);
        }
    }
}
std::optional<Part> Transport::unpack(View v, bool audio) const {
    if (v.size() > 1300) return {};
    if (!cipher) {
        if (v.size() <= 45 || id.size() != 32 || memcmp(v.data(), "FCS1", 4) ||
            memcmp(v.data() + v.size() - 32, id.data(), 32))
            return {};
        if (audio ? (v[4] != 4 || v.size() != 1005 || get(v, 9, 4) != 1) : v[4] > 1) return {};
        return Part{v[4], uint32_t(get(v, 5, 4)), uint16_t(get(v, 9, 2)), uint16_t(get(v, 11, 2)),
                    Bytes(v.begin() + 13, v.end() - 32)};
    }
    if (v.size() <= 48 || v[0] != 0x90 || (v[1] & 127) != (audio ? 111 : 96) || get(v, 12, 4) != 0xfc030004)
        return {};
    auto seq = get(v, 24, 8);
    if (uint16_t(seq) != get(v, 2, 2) || hex(v.subspan(8, 4)) != id.substr(audio ? 8 : 0, 8)) return {};
    Bytes data;
    try {
        data = cipher->crypt(false, audio ? 4 : 3, seq, v.first(32), v.subspan(32));
    } catch (...) {
        return {};
    }
    if (!audio) {
        auto nal = data[0] & 31;
        bool start = true;
        if (nal == 28) {
            if (data.size() < 3) return {};
            start = (data[1] & 128) != 0;
            if (start) data[1] = (data[0] & 0xe0) | (data[1] & 31);
            data.erase(data.begin(), data.begin() + (start ? 1 : 2));
        } else if (nal == 0 || nal >= 24)
            return {};
        if (start) data.insert(data.begin(), {0, 0, 0, 1});
    }
    return Part{uint8_t(audio ? 2 : 1), uint32_t(get(v, 16, 4)), uint16_t(get(v, 20, 2)),
                uint16_t(get(v, 22, 2)), std::move(data)};
}
std::optional<Frame> Assembly::add(Part p) {
    if (!p.count || p.count > 8192 || p.index >= p.count || p.id <= last || p.data.empty()) return {};
    uint32_t newest = slots.empty() ? p.id : std::max(slots.rbegin()->first, p.id);
    if (newest - p.id > 2) return {};
    while (!slots.empty() && newest - slots.begin()->first > 2)
        slots.erase(slots.begin());
    auto [it, created] = slots.try_emplace(p.id);
    auto& s = it->second;
    if (created) {
        s.type = p.type;
        s.pieces.resize(p.count);
    }
    if (s.type != p.type || s.pieces.size() != p.count || !s.pieces[p.index].empty()) return {};
    s.pieces[p.index] = std::move(p.data);
    if (++s.filled < p.count) return {};
    Frame f{s.type, p.id, {}};
    f.data.reserve(p.count * 1188u);
    for (auto& b : s.pieces)
        f.data.insert(f.data.end(), b.begin(), b.end());
    slots.erase(slots.begin(), std::next(it));
    last = p.id;
    if (f.type == 1)
        for (auto n : nals(f.data))
            if ((n[0] & 31) == 5) {
                f.type = 0;
                break;
            }
    return f;
}
} // namespace fc
