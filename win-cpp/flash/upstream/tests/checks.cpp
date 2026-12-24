#include "media.hpp"
#include "session.hpp"
#include <iostream>
#include <fstream>
using namespace fc;
#define require(x)                                                                                           \
    do {                                                                                                     \
        if (!(x)) throw std::runtime_error(#x);                                                              \
    } while (false)
static void wireTests() {
    auto id = sessionId();
    require(id.size() == 32);
    require(parseCommand("FC2 " + id + " 1 PLAY 安装 测试")->name == L"安装 测试");
    require(!parseCommand("FC2 bad 42 PLAY Fake"));
    require(!parseCommand("FC2 " + id + " -1 PAUSE test"));
    require(parseReply(discoveryReply(true))->modern);
    require(!parseReply("{}"));
    require(!validIP("0.0.0.0") && !validIP("224.0.0.1") && validIP("192.168.0.1"));
    auto a = std::make_shared<Cipher>(), b = std::make_shared<Cipher>();
    a->agree(b->hello());
    b->agree(a->hello());
    Bytes au{0, 0, 0, 1, 103, 25, 0, 0, 0, 1, 104, 26, 0, 0, 0, 1, 101};
    au.resize(8800, 42);
    for (bool modern : {true, false}) {
        Transport from{id, modern ? a : nullptr}, to{id, modern ? b : nullptr};
        vector<Bytes> packets;
        from.sendFrame(au, 0, 90000, [&](View v) { packets.emplace_back(v.begin(), v.end()); });
        Assembly assembly;
        std::optional<Frame> frame;
        auto bad = packets.back();
        bad.back() ^= 1;
        require(!to.unpack(bad, false));
        require(!to.unpack(packets.back(), true));
        require(!assembly.add({0, 1, 1, 0, {1}}));
        require(!assembly.add({0, 1, 0, 9000, {1}}));
        std::reverse(packets.begin(), packets.end());
        require(!assembly.add(*to.unpack(packets.front(), false)));
        for (auto& p : packets)
            frame = assembly.add(to.unpack(p, false).value());
        require(frame && frame->type == 0 && frame->data == au);
        for (auto& p : packets)
            require(!assembly.add(to.unpack(p, false).value()));
    }
    Opus codec;
    Bytes pcm(1920, 7);
    auto packed = codec.compress(pcm);
    require(!packed.empty() && packed.size() < pcm.size());
    require(codec.expand(packed).size() == 1920);
}
static void codecTests() {
    Quality q{640, 360, 30, 1500000};
    Picture pic(q.width, q.height);
    for (size_t i = 0; i < pic.pixels.size(); i += 4) {
        pic.pixels[i + 2] = 230;
        pic.pixels[i + 1] = 40;
        pic.pixels[i] = 15;
    }
    for (bool soft : {false, true}) {
        auto enc = encoder(q, soft);
        auto dec = decoder(soft);
        std::cout << utf8(enc->name()) << " => " << utf8(dec->name()) << std::endl;
        Image out;
        for (int i = 0; i < 20 && !out; i++) {
            auto bytes = enc->encode(pic, i == 0);
            if (!bytes.empty()) out = dec->decode(bytes);
        }
        require(out);
        std::cout << "decoded " << out->w << "x" << out->h << " red=" << int(out->pixels[2]) << std::endl;
        require(out->w == 640 && out->h == 360 && out->pixels[2] > 200 && out->pixels[0] < 40);
    }
}
template <class F> static bool waitUntil(F predicate, int ms = 6000) {
    Tick start = now();
    while (now() - start < ms) {
        if (predicate()) return true;
        Sleep(15);
    }
    return false;
}
static void integration(bool legacy, bool real) {
    Settings s;
    s.full = false;
    s.unattended = false;
    Options o{monitors().front(), {640, 360, 30, 1500000}};
    o.legacy = legacy;
    o.pattern = !real;
    o.software = legacy;
    o.gdi = legacy;
    Session receiver(o, "", s);
    require(waitUntil([&] { return receiver.read().active; }));
    Session sender(o, "127.0.0.1", s);
    require(waitUntil([&] { return receiver.read().pending; }));
    require(!receiver.read().image);
    receiver.decision = 1;
    require(waitUntil([&] { return receiver.read().connected && sender.read().connected; }));
    require(receiver.read().link == (legacy ? L"兼容 · 明文" : L"加密 · RTP"));
    require(receiver.read().image->w == 640);
    sender.pause = true;
    require(waitUntil([&] { return receiver.read().paused; }));
    sender.pause = false;
    o.quality = {480, 270, 20, 1000000};
    sender.configure(o);
    require(waitUntil([&] {
        auto f = receiver.read().image;
        return f && f->w == 480 && f->h == 270;
    }));
    if (!real) std::cout << "played audio packets: " << receiver.audioPackets << std::endl;
    sender.stop = true;
    require(waitUntil([&] { return !receiver.read().connected; }, 3000));
}
static void fixture(bool write) {
    Transport wire{"0123456789abcdef0123456789abcdef", {}};
    Bytes picture(8500, 77), pcm(960, 19);
    if (write) {
        std::ofstream file("build/win-packets.txt");
        auto save = [&](View v) { file << hex(v) << "\n"; };
        wire.sendFrame(picture, 0, 0, save);
        wire.sendFrame(pcm, 4, 0, save);
        require(file.good());
    } else {
        std::ifstream file("build/android-packets.txt");
        string line;
        Assembly assembly;
        int count = 0;
        while (std::getline(file, line)) {
            auto data = unhex(line);
            auto part = wire.unpack(data, count > 0);
            require(part);
            if (auto f = assembly.add(std::move(*part))) {
                require(f->data == (count ? pcm : picture));
                ++count;
            }
        }
        require(count == 2);
        std::cout << "Windows accepted both Android frames\n";
    }
}
int main(int argc, char** argv) {
    SetProcessDPIAware();
    WSADATA data{};
    WSAStartup(MAKEWORD(2, 2), &data);
    Com com;
    try {
        if (argc > 1 && (string(argv[1]) == "--write" || string(argv[1]) == "--read")) {
            fixture(string(argv[1]) == "--write");
            return 0;
        }
        wireTests();
        codecTests();
        if (argc > 1 && string(argv[1]) == "--audio") {
            auto capture = audioDevice(true);
            auto render = audioDevice(false);
            Bytes silence(1920);
            require(waitUntil(
                [&] {
                    render->play(silence, 0);
                    return !capture->read().empty();
                },
                2000));
            std::cout << "WASAPI loopback OK\n";
            return 0;
        }
        if (argc > 1) {
            for (bool legacy : {false, true})
                integration(legacy, string(argv[1]) == "--desktop");
            std::cout << utf8(logs());
        }
        std::cout << "OK\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n" << utf8(logs());
        return 1;
    }
    WSACleanup();
    return 0;
}
