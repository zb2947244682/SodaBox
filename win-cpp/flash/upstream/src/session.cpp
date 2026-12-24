#include "session.hpp"
#include <mmsystem.h>
#include <libyuv.h>

namespace fc {
namespace {
const string label = "Windows · " + utf8(machine());
struct TimerResolution {
    TimerResolution() { timeBeginPeriod(1); }
    ~TimerResolution() { timeEndPeriod(1); }
};
struct StopWorkers {
    std::atomic<bool>& flag;
    ~StopWorkers() { flag = true; }
};
int receiveFrom(const Socket& s, Bytes& buf, sockaddr_in& from) {
    int len = sizeof from;
    return recvfrom(s.fd, (char*)buf.data(), int(buf.size()), 0, (sockaddr*)&from, &len);
}
bool supportsFC3(const string& host) {
    Socket s = bindPort(0);
    if (!s) return false;
    auto dest = address(host, DiscoveryPort);
    Bytes buf(2048);
    for (int attempt = 0; attempt < 2; attempt++) {
        s.sendTo(dest, Probe);
        if (readable(s.fd, 140)) {
            sockaddr_in remote{};
            int n = receiveFrom(s, buf, remote);
            if (n > 0 && ipOf(remote) == host) {
                auto peer = parseReply(string(buf.begin(), buf.begin() + n));
                if (peer) return peer->modern;
            }
        }
    }
    return false;
}
std::unique_ptr<Channel> dial(const string& host) {
    auto dest = address(host, ControlPort);
    auto sock = bindPort(0, true);
    if (!sock) return {};
    if (connect(sock.fd, (sockaddr*)&dest, sizeof dest) == SOCKET_ERROR) {
        if (WSAGetLastError() != WSAEWOULDBLOCK) return {};
        fd_set set;
        FD_ZERO(&set);
        FD_SET(sock.fd, &set);
        timeval wait{0, 450000};
        if (select(0, nullptr, &set, nullptr, &wait) != 1) return {};
        int err = 0, n = sizeof err;
        if (getsockopt(sock.fd, SOL_SOCKET, SO_ERROR, (char*)&err, &n) || err) return {};
    }
    auto tcp = std::make_unique<Channel>(std::move(sock), host, true);
    Tick start = now();
    while (!tcp->ready && now() - start < 550) {
        if (readable(tcp->socket.fd, 40)) tcp->readLine();
    }
    if (!tcp->ready) return {};
    return tcp;
}
} // namespace
std::map<string, Peer> scan() {
    std::map<string, Peer> result;
    auto lan = interfaces();
    vector<std::pair<Socket, Interface>> sockets;
    for (auto& a : lan) {
        auto s = bindPort(0, false, a.ip);
        if (s) sockets.emplace_back(std::move(s), a);
    }
    if (sockets.empty()) return result;
    Bytes buf(2048);
    Tick start = now();
    int round = 0;
    while (now() - start < 1500) {
        if (round < 3 && now() - start >= round * 500ull) {
            for (auto& [s, a] : sockets) {
                for (auto& dst : {a.broadcast, a.ip, string("255.255.255.255")})
                    s.sendTo(address(dst, DiscoveryPort), Probe);
            }
            ++round;
        }
        for (auto& [s, a] : sockets)
            for (int i = 0; i < 32; i++) {
                sockaddr_in src{};
                int n = receiveFrom(s, buf, src);
                if (n <= 0) break;
                auto ip = ipOf(src);
                if (ip.starts_with("127.") || result.contains(ip)) continue;
                if (auto peer = parseReply(string(buf.begin(), buf.begin() + n))) {
                    if (localIP(ip) &&
                        std::none_of(lan.begin(), lan.end(), [&](auto& x) { return x.ip == ip; }))
                        continue;
                    if (peer->name.empty()) peer->name = wide(ip);
                    result[ip] = *peer;
                }
            }
        Sleep(15);
    }
    return result;
}
Session::Session(Options opt, const string& host, const Settings& s) : opts(opt) {
    volume = s.volume;
    mute = s.mute;
    unattended = s.unattended;
    status.label = host.empty() ? L"启动接收服务" : L"正在连接";
    thread = std::thread([this, host] {
        Com com;
        try {
            if (host.empty())
                receive();
            else
                send(host);
        } catch (const std::exception& e) {
            fail(L"会话异常 · " + wide(e.what()));
        }
        stop = true;
        {
            std::lock_guard l(mu);
            status.active = status.connected = status.pending = false;
            status.image.reset();
        }
        finished = true;
    });
}
void Session::fail(const wstring& msg) {
    log(msg);
    std::lock_guard l(mu);
    status.label = msg;
    stop = true;
}
void Session::stats(const Image& pic, const wstring& codec, size_t size, bool sender, unsigned generation) {
    auto t = now();
    std::lock_guard l(mu);
    if (!sender) {
        if (!enabled || epoch != generation) return;
        rendered = t;
    }
    if (!measured) measured = t;
    bytes += size;
    count++;
    if (!sender || !status.image || t - previewed >= 90) {
        status.image = pic;
        previewed = t;
    }
    if (!status.connected && !sender) {
        status.connected = true;
        status.label = L"正在接收";
        log(std::format(L"解码首帧 · {} × {} · {}", pic->w, pic->h, codec));
    }
    status.codec = codec;
    status.resolution = std::format(L"{} × {}", pic->w, pic->h);
    if (t - measured >= 1000) {
        status.fps = std::format(L"{:.0f} fps", count * 1000. / double(t - measured));
        status.rate = std::format(L"{:.2f} Mbps", bytes * .008 / double(t - measured));
        bytes = count = 0;
        measured = t;
    }
}
void Session::receive() {
    auto ctl = bindPort(ControlPort), disc = bindPort(DiscoveryPort), v = bindPort(VideoPort),
         a = bindPort(AudioPort);
    auto listener = bindPort(ControlPort, true);
    if (!ctl || !v || !a || !disc || (opts.strict && !listener)) {
        fail(L"接收端口被占用 · 请关闭其他接收实例");
        return;
    }
    auto reply = discoveryReply(bool(listener));
    {
        std::lock_guard l(mu);
        status.active = true;
        status.label = L"等待投屏";
    }
    log(listener ? L"接收服务已开启 · 等待连接" : L"TCP 端口被占用 · 仅支持旧版连接");
    std::jthread decode([this] {
        try {
            decodeVideo();
        } catch (const std::exception& e) {
            fail(L"视频解码失败 · " + wide(e.what()));
        }
    });
    StopWorkers guard1{stop};
    std::jthread output([this] {
        try {
            playAudio();
        } catch (const std::exception& e) {
            log(L"音频播放失败 · " + wide(e.what()));
        }
    });
    StopWorkers guard2{stop};
    vector<std::unique_ptr<Channel>> clients;
    string peer, denied;
    uint64_t seq = 0;
    Tick seen = 0;
    Transport wire{};
    Assembly va, aa;
    bool approved = false, paused = false;
    auto reset = [&](bool deny) {
        if (deny) denied = wire.id;
        ++epoch;
        enabled = false;
        approved = paused = false;
        peer.clear();
        seq = 0;
        wire = {};
        va = {};
        aa = {};
        video.clear();
        audio.clear();
        std::lock_guard l(mu);
        rendered = 0;
        status = {};
        status.active = true;
        status.label = L"等待投屏";
        log(L"连接已释放 · 等待投屏");
    };
    auto control = [&](const string& ip, const string& msg, Secret cipher) -> string {
        auto m = parseCommand(msg);
        if (!m || (m->cmd != "BYE" && m->cmd != "PLAY" && m->cmd != "PAUSE")) return {};
        auto response = [&](const string& state) {
            return std::format("FC2 {} {} {} {}", m->id, m->seq, state, label);
        };
        if (m->id == denied || (opts.strict && !cipher)) return response("DENY");
        if (!peer.empty() && (ip != peer || m->id != wire.id || bool(wire.cipher) != bool(cipher)))
            return response("BUSY");
        if (m->seq <= seq) return {};
        if (m->cmd == "BYE") {
            if (!peer.empty()) {
                log(L"投屏端已发出断开请求");
                reset(true);
            }
            return {};
        }
        if (peer.empty()) {
            peer = ip;
            wire = {m->id, cipher};
            approved = unattended.load();
            ++epoch;
            std::lock_guard l(mu);
            status.peer = m->name + L" · " + wide(ip);
            status.link = cipher ? L"加密 · RTP" : L"兼容 · 明文";
            status.pending = !approved;
            log(L"连接请求 · " + status.peer + L" · " + status.link);
        }
        if (cipher != wire.cipher) {
            wire.cipher = cipher;
            va = {};
            aa = {};
        }
        seq = m->seq;
        seen = now();
        paused = m->cmd == "PAUSE";
        enabled = approved && !paused;
        if (!enabled) {
            audio.clear();
            video.clear();
        }
        Tick frame = rendered.load();
        bool stale = frame && seen > frame + 3000;
        string state = !approved ? "ASK" : paused ? "PAUSED" : !frame ? "READY" : stale ? "WEAK" : "LIVE";
        {
            std::lock_guard l(mu);
            status.paused = paused;
            status.label = !approved ? L"等待确认"
                           : paused  ? L"对方已暂停"
                           : !frame  ? L"等待首帧"
                           : stale   ? L"画面中断 · 等待恢复"
                                     : L"正在接收";
        }
        return response(state);
    };
    Bytes buffer(2048);
    while (!stop) {
        auto answer = decision.exchange(0);
        if (!peer.empty()) {
            if (answer < 0) {
                log(L"接收端拒绝或断开");
                reset(true);
            } else if (now() - seen >= 10000) {
                log(L"接收端心跳超时");
                reset(false);
            } else if (answer > 0 && !approved) {
                approved = true;
                enabled = !paused;
                std::lock_guard l(mu);
                status.pending = false;
                status.label = L"等待首帧";
            }
        }
        fd_set set;
        FD_ZERO(&set);
        for (auto fd : {ctl.fd, disc.fd, v.fd, a.fd, listener.fd})
            if (fd != INVALID_SOCKET) FD_SET(fd, &set);
        for (auto& c : clients)
            FD_SET(c->socket.fd, &set);
        timeval timeout{0, 20000};
        if (select(0, &set, nullptr, nullptr, &timeout) == SOCKET_ERROR) throw std::runtime_error("select");
        if (listener && FD_ISSET(listener.fd, &set)) {
            sockaddr_in src{};
            int len = sizeof src;
            Socket s(accept(listener.fd, (sockaddr*)&src, &len));
            if (s && clients.size() < 12) try {
                    clients.push_back(std::make_unique<Channel>(std::move(s), ipOf(src), false));
                } catch (...) {
                }
        }
        std::erase_if(clients, [&](auto& c) {
            if (now() - c->last > (c->ready ? 11000 : 1800)) return true;
            try {
                for (int i = 0; i < 4; i++) {
                    auto line = c->readLine();
                    if (!line) break;
                    auto result = control(c->ip, *line, c->cipher);
                    if (!result.empty()) c->sendCommand(result);
                }
            } catch (...) {
                return true;
            }
            return false;
        });
        for (auto sock : {&disc, &ctl, &a, &v}) {
            if (!FD_ISSET(sock->fd, &set)) continue;
            for (int limit = sock == &v ? 512 : 24; limit > 0; --limit) {
                sockaddr_in src{};
                int n = receiveFrom(*sock, buffer, src);
                if (n <= 0) break;
                if (sock == &disc) {
                    if (string(buffer.begin(), buffer.begin() + n) == Probe) disc.sendTo(src, reply);
                } else if (sock == &ctl) {
                    auto result = control(ipOf(src), string(buffer.begin(), buffer.begin() + n), nullptr);
                    if (!result.empty()) ctl.sendTo(src, result);
                } else if (approved && !paused && ipOf(src) == peer) {
                    bool sound = sock == &a;
                    auto p = wire.unpack(View(buffer.data(), n), sound);
                    if (!p) continue;
                    auto f = (sound ? aa : va).add(std::move(*p));
                    if (!f) continue;
                    (sound ? audio : video).push({epoch.load(), std::move(*f)});
                }
            }
        }
    }
}
void Session::decodeVideo() {
    Com com;
    unsigned generation = 0;
    std::unique_ptr<Decoder> dec;
    int empty = 0;
    bool fallback = opts.software;
    while (!stop) {
        auto item = video.pop(25);
        if (!item || !enabled || item->epoch != epoch) continue;
        if (generation != item->epoch) {
            generation = item->epoch;
            dec.reset();
            empty = 0;
            fallback = opts.software;
            measured = bytes = count = 0;
        }
        auto& f = item->frame;
        if (!dec && f.type != 0) continue;
        Image img;
        try {
            if (!dec) dec = decoder(fallback);
            img = dec->decode(f.data);
            if (!img && ++empty > 45 && !fallback) check(E_FAIL);
        } catch (const std::exception& e) {
            log(L"重置解码器 · " + wide(e.what()));
            fallback = true;
            dec.reset();
            continue;
        }
        if (img && enabled && epoch == generation) {
            empty = 0;
            stats(img, dec->name(), f.data.size(), false, generation);
        }
    }
}
void Session::playAudio() {
    Com com;
    std::unique_ptr<AudioDevice> device;
    std::unique_ptr<Opus> opus;
    unsigned generation = 0;
    Tick retry = 0;
    while (!stop) {
        auto item = audio.pop(25);
        if (generation != epoch) {
            device.reset();
            opus.reset();
            generation = epoch.load();
        }
        if (!item || item->epoch != generation || !enabled || mute || now() < retry) continue;
        try {
            auto& f = item->frame;
            if (f.type == 2) {
                if (!opus) opus = std::make_unique<Opus>();
                f.data = opus->expand(f.data);
            }
            if (f.data.empty()) continue;
            if (!device) {
                device = audioDevice(false);
                log(L"WASAPI 正在播放投屏声音");
            }
            device->play(f.data, volume);
            ++audioPackets;
        } catch (const std::exception& e) {
            device.reset();
            retry = now() + 5000;
            log(L"无可用播放设备 · " + wide(e.what()));
        }
    }
}
void Session::send(const string& host) {
    if (!validIP(host)) {
        fail(L"请输入有效的 IPv4 地址");
        return;
    }
    Socket ctl = bindPort(0);
    if (!ctl) throw std::runtime_error("UDP");
    auto dst = address(host, ControlPort);
    if (connect(ctl.fd, (sockaddr*)&dst, sizeof dst)) throw std::runtime_error("UDP connect");
    Options initial;
    {
        std::lock_guard l(mu);
        initial = opts;
    }
    string id = sessionId();
    bool modern = initial.strict || (!initial.legacy && supportsFC3(host));
    std::unique_ptr<Channel> tcp;
    if (modern) {
        tcp = dial(host);
        if (!tcp && initial.strict) {
            fail(L"加密连接失败 · 请核对接收端与 TCP 9333");
            return;
        }
        modern = bool(tcp);
    }
    bool sound = initial.sound && (!localIP(host) || initial.pattern);
    {
        std::lock_guard l(mu);
        if (modern) key = tcp->cipher;
        status.active = true;
        status.link = modern ? L"加密 · RTP" : L"兼容 · 明文";
        log(L"连接 " + wide(host) + L" · " + status.link +
            (sound ? (modern ? L" · Opus" : L" · PCM") : L" · 不传声音"));
    }
    std::jthread videoWorker([&] {
        try {
            sendVideo(host, id);
        } catch (const std::exception& e) {
            fail(L"采集或编码失败 · " + wide(e.what()));
        }
    });
    StopWorkers guard1{stop};
    std::jthread audioWorker([&] {
        if (sound) try {
                sendAudio(host, id);
            } catch (const std::exception& e) {
                log(L"声音采集不可用 · " + wide(e.what()));
            }
    });
    StopWorkers guard2{stop};
    Tick last = now(), ready = last;
    uint64_t seq = 0;
    int good = 0;
    string prior;
    while (!stop) {
        auto start = now();
        auto cmd = std::format("FC2 {} {} {} {}", id, ++seq, pause ? "PAUSE" : "PLAY", label);
        std::optional<Message> reply;
        if (modern) {
            try {
                if (!tcp) {
                    tcp = dial(host);
                    if (tcp) {
                        std::lock_guard l(mu);
                        key = tcp->cipher;
                        force = true;
                    }
                }
                if (tcp) {
                    tcp->sendCommand(cmd);
                    while (!stop && now() - start < 300) {
                        auto line = tcp->readLine();
                        if (line) {
                            reply = parseCommand(*line);
                            if (reply && reply->seq == seq) break;
                        } else
                            readable(tcp->socket.fd, 20);
                    }
                }
            } catch (...) {
                tcp.reset();
                enabled = false;
                reply.reset();
            }
        } else {
            ::send(ctl.fd, cmd.c_str(), int(cmd.size()), 0);
            for (int i = 0; i < 14 && !stop; ++i)
                if (readable(ctl.fd, 20)) {
                    char buf[1024];
                    int n = recv(ctl.fd, buf, sizeof buf, 0);
                    if (n <= 0) break;
                    reply = parseCommand(string(buf, n));
                    if (reply && reply->seq == seq) break;
                }
        }
        if (reply && reply->seq == seq && reply->id == id) {
            auto& state = reply->cmd;
            if (state == "DENY" || state == "BUSY") {
                fail(state == "DENY" ? L"对方已拒绝或断开投屏" : L"接收端正在使用中");
                break;
            }
            if (state != "ASK" && state != "PAUSED" && state != "LIVE" && state != "READY" &&
                state != "WEAK") {
                fail(L"接收端协议异常");
                break;
            }
            last = now();
            if (state != "READY") ready = last;
            if (last - ready > 12000) {
                fail(L"未收到画面解码确认，请检查接收端");
                break;
            }
            if (state == "WEAK" || last - start > 160) {
                weak = true;
                good = 0;
            } else if (++good >= 12)
                weak = false;
            bool go = state == "READY" || state == "LIVE" || state == "WEAK";
            if ((go && !enabled) || state == "WEAK") force = true;
            enabled = go;
            std::lock_guard l(mu);
            status.label = state == "ASK"      ? L"等待对方同意"
                           : state == "PAUSED" ? L"已暂停"
                           : state == "READY"  ? L"等待首帧"
                           : weak              ? L"网络较弱"
                                               : L"投屏中";
            status.peer = reply->name + std::format(L" · {} ms", last - start);
            status.paused = pause.load();
            status.connected = state == "LIVE" || state == "WEAK" || state == "PAUSED";
            if (state != prior) {
                log(status.label + L" · " + status.peer + L" [" + wide(state) + L"]");
                prior = state;
            }
        } else {
            good = 0;
            auto gap = now() - last;
            if (gap > 800) weak = true;
            if (gap > 2000) {
                enabled = false;
                ready = now();
                std::lock_guard l(mu);
                status.label = L"正在重连";
                status.connected = false;
            }
            if (gap > 30000) {
                fail(L"连接超时 · 请检查接收端与网络");
                break;
            }
        }
        while (!stop && now() - start < 400)
            Sleep(10);
    }
    enabled = false;
    auto bye = std::format("FC2 {} {} BYE -", id, seq + 1);
    if (tcp) {
        try {
            tcp->sendCommand(bye);
        } catch (...) {
        }
    } else if (!modern)
        for (int i = 0; i < 3; i++)
            ::send(ctl.fd, bye.data(), int(bye.size()), 0);
}
void Session::sendVideo(const string& host, const string& id) {
    Com com;
    TimerResolution timer;
    auto s = bindPort(0);
    if (!s) throw std::runtime_error("video socket");
    auto dst = address(host, VideoPort);
    Transport wire{id, {}};
    std::unique_ptr<Capture> cap;
    std::unique_ptr<Encoder> enc;
    Quality previous{};
    HMONITOR monitor = nullptr;
    bool soft = false, gdi = false;
    Tick lastKey = 0;
    Image lastImage;
    int skipped = 0;
    while (!stop) {
        if (!enabled || pause) {
            Sleep(15);
            continue;
        }
        auto t = now();
        Options config;
        {
            std::lock_guard l(mu);
            config = opts;
            wire.cipher = key;
        }
        auto q = config.quality;
        if (weak && config.adaptive) q.bitrate = q.bitrate * 6 / 10;
        if (previous != q || config.screen.handle != monitor || !enc) {
            if (!cap || previous.width != q.width || previous.height != q.height ||
                config.screen.handle != monitor) {
                cap.reset();
                lastImage.reset();
                if (!config.pattern) cap = capture(config.screen, q, config.gdi || gdi);
            }
            enc = encoder(q, config.software || soft);
            monitor = config.screen.handle;
            previous = q;
            force = true;
            log(std::format(L"{} · {} · {} × {} · {} fps · {:.1f} Mbps", cap ? cap->kind() : L"测试",
                            enc->name(), q.width, q.height, q.fps, q.bitrate / 1e6));
        }
        Image image;
        if (config.pattern) {
            image = std::make_shared<Picture>(q.width, q.height);
            for (size_t i = 0; i < image->pixels.size(); i += 4) {
                image->pixels[i] = uint8_t(wire.frame * 3);
                image->pixels[i + 1] = 190;
                image->pixels[i + 2] = 41;
            }
        } else
            try {
                image = cap->grab();
            } catch (...) {
                if (gdi || cap->kind() == L"GDI") throw;
                gdi = true;
                cap.reset();
                enc.reset();
                log(L"桌面捕获中断，改用 GDI");
                continue;
            }
        if (!image) continue;
        bool keyframe = force.exchange(false) || t - lastKey >= 1000;
        if (lastImage == image && !keyframe) continue;
        lastImage = image;
        Bytes out;
        try {
            out = enc->encode(*image, keyframe);
        } catch (...) {
            if (enc->name().find(L"MF") == wstring::npos) throw;
            soft = true;
            enc.reset();
            log(L"系统编码失败，改用内置编码器");
            continue;
        }
        if (!out.empty() && enabled && !pause && !stop) {
            bool idr = false;
            for (auto nal : nals(out))
                if ((nal[0] & 31) == 5) {
                    idr = true;
                    break;
                }
            if (idr) lastKey = t;
            skipped = 0;
            int n = 0;
            wire.sendFrame(out, idr ? 0 : 1, uint32_t(t * 90), [&](View b) {
                if (!stop && !pause && enabled) s.sendTo(dst, b);
                if (++n % 96 == 0 && out.size() > 180000) Sleep(1);
            });
            stats(image, enc->name(), out.size(), true);
        } else if (++skipped > 60 && !soft) {
            soft = true;
            enc.reset();
            skipped = 0;
        }
        auto interval = 1000u / unsigned(q.fps);
        auto took = now() - t;
        if (took < interval) Sleep(DWORD(interval - took));
    }
}
void Session::sendAudio(const string& host, const string& id) {
    Com com;
    auto s = bindPort(0);
    if (!s) throw std::runtime_error("audio socket");
    auto dst = address(host, AudioPort);
    Transport wire{id, {}};
    Opus opus;
    std::unique_ptr<AudioDevice> device;
    Bytes buffer;
    uint32_t stamp = uint32_t(now() * 48);
    bool pattern;
    {
        std::lock_guard l(mu);
        pattern = opts.pattern;
    }
    while (!stop) {
        if (!enabled || pause) {
            device.reset();
            buffer.clear();
            Sleep(20);
            continue;
        }
        {
            std::lock_guard l(mu);
            wire.cipher = key;
        }
        Bytes chunk;
        if (pattern) {
            chunk.resize(1920);
            Sleep(10);
        } else {
            try {
                if (!device) {
                    device = audioDevice(true);
                    log(L"WASAPI 正在采集默认播放设备");
                }
                chunk = device->read();
            } catch (const std::exception& e) {
                device.reset();
                buffer.clear();
                log(L"系统声音不可用，稍后重试 · " + wide(e.what()));
                for (int i = 0; i < 100 && !stop && enabled && !pause; ++i) Sleep(50);
                continue;
            }
        }
        if (chunk.empty()) {
            Sleep(3);
            continue;
        }
        buffer.insert(buffer.end(), chunk.begin(), chunk.end());
        size_t block = wire.cipher ? 1920 : 960, offset = 0;
        while (offset + block <= buffer.size() && !pause && enabled && !stop) {
            View data(buffer.data() + offset, block);
            Bytes encoded;
            if (wire.cipher) {
                encoded = opus.compress(data);
                data = encoded;
            }
            if (!data.empty())
                wire.sendFrame(data, wire.cipher ? 2 : 4, stamp, [&](View b) { s.sendTo(dst, b); });
            offset += block;
            stamp += uint32_t(block / 4);
        }
        buffer.erase(buffer.begin(), buffer.begin() + offset);
    }
}
} // namespace fc
