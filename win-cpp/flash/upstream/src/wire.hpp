#pragma once
#include "base.hpp"
#include <bcrypt.h>
namespace fc {
constexpr int ControlPort = 9333, DiscoveryPort = 9334, VideoPort = 9335, AudioPort = 9336;
constexpr auto Probe = "JDJYCAST-DISCOVER-V1";
struct Socket {
    SOCKET fd = INVALID_SOCKET;
    Socket() = default;
    explicit Socket(SOCKET s) : fd(s) {}
    Socket(Socket&& s) noexcept : fd(std::exchange(s.fd, INVALID_SOCKET)) {}
    Socket& operator=(Socket&& s) noexcept {
        std::swap(fd, s.fd);
        return *this;
    }
    ~Socket() {
        if (*this) closesocket(fd);
    }
    explicit operator bool() const { return fd != INVALID_SOCKET; }
    void nonblocking(bool on = true) const;
    void timeout(int ms) const;
    void sendTo(const sockaddr_in& target, View bytes) const;
    void sendTo(const sockaddr_in& target, const string& bytes) const;
};
sockaddr_in address(const string& ip, int port);
string ipOf(const sockaddr_in& a);
Socket bindPort(int port, bool tcp = false, const string& ip = "0.0.0.0");
bool readable(SOCKET s, int waitMs);
string hex(View v);
Bytes unhex(const string& s);
string sessionId();
struct Message {
    string id;
    uint64_t seq;
    string cmd;
    wstring name;
};
std::optional<Message> parseCommand(const string& line);

// A fresh P-256 exchange per TCP connection. Nonce domains separate the two
// control directions, video and audio even when sequence numbers coincide.
class Cipher {
    BCRYPT_ALG_HANDLE ecdh{}, aes{};
    BCRYPT_KEY_HANDLE pair{}, key{};
    Bytes publicKey;

  public:
    Cipher();
    ~Cipher();
    Cipher(const Cipher&) = delete;
    string hello() const { return "FC3 " + hex(publicKey); }
    void agree(const string& line);
    Bytes crypt(bool encrypt, uint8_t domain, uint64_t seq, View aad, View payload) const;
};
using Secret = std::shared_ptr<Cipher>;
struct Channel {
    Socket socket;
    string ip, in;
    Secret cipher = std::make_shared<Cipher>();
    bool client = false, ready = false;
    Tick last = now();
    uint64_t tx = 0, rx = 0;
    Channel(Socket s, string host, bool outbound);
    void sendLine(const string& msg);
    void sendCommand(const string& text);
    std::optional<string> readLine();
};
struct Frame {
    uint8_t type;
    uint32_t id;
    Bytes data;
};
struct Part {
    uint8_t type;
    uint32_t id;
    uint16_t index, count;
    Bytes data;
};
vector<View> nals(View annex);
struct Transport {
    string id;
    Secret cipher;
    uint64_t counter = 0;
    uint32_t frame = 0;
    void sendFrame(View bytes, uint8_t type, uint32_t timestamp, const std::function<void(View)>& send);
    std::optional<Part> unpack(View bytes, bool audio) const;
};
class Assembly {
    struct Slot {
        uint8_t type;
        vector<Bytes> pieces;
        size_t filled = 0;
    };
    std::map<uint32_t, Slot> slots;
    uint32_t last = 0;

  public:
    std::optional<Frame> add(Part part);
};
} // namespace fc
