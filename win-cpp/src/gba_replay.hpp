#pragma once
#include "gba_lobby.hpp"
namespace gba::link {
inline void replayInt(Bytes& data, unsigned v) {
    for (int shift : {24, 16, 8, 0})
        data.push_back(BYTE(v >> shift));
}
inline unsigned replayHash(const Pic& pic) {
    unsigned v = 1;
    for (size_t i = 0; i < pic->data.size(); i += 4)
        v = v * 31 + (unsigned(pic->data[i]) | (unsigned(pic->data[i + 1]) << 8) |
                      (unsigned(pic->data[i + 2]) << 16));
    return v;
}
inline void packReplay(Bytes& out, const Bytes& raw) {
    for (size_t i = 0; i < raw.size();) {
        size_t n = 1;
        while (n < 255 && i + n < raw.size() && raw[i + n] == raw[i])
            ++n;
        if (n >= 4 || raw[i] == 255)
            out.insert(out.end(), {255, BYTE(n), raw[i]});
        else
            out.insert(out.end(), n, raw[i]);
        i += n;
    }
}
struct ReplaySource {
    std::mutex lock;
    Bytes keys, state, save;
    unsigned seq{}, checkpoint{};
    bool enabled{}, requested{}, ready{}, overflow{};
    std::jthread worker;
    void frame(Machine& game, unsigned key, const Pic& pic) {
        std::lock_guard guard(lock);
        if (!enabled || overflow)
            return;
        if (keys.size() >= 3600) {
            overflow = true;
            return;
        }
        ++seq;
        keys.push_back(BYTE(key >> 8));
        keys.push_back(BYTE(key));
        replayInt(keys, replayHash(pic));
        if (requested) {
            try {
                state = game.portableState();
                save = game.battery();
                checkpoint = seq;
                ready = true;
                requested = false;
            } catch (...) {
                overflow = true;
            }
        }
    }
    Bytes packet(BYTE cmd, std::stop_token stop) {
        std::unique_lock guard(lock);
        need(!overflow);
        if (!cmd) {
            enabled = false;
            keys.clear();
            return {};
        }
        enabled = true;
        Bytes data{cmd};
        if (cmd == 2) {
            requested = true;
            for (int i = 0; !ready && i < 1000 && !stop.stop_requested(); ++i) {
                guard.unlock();
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                guard.lock();
            }
            need(ready);
            ready = false;
            replayInt(data, checkpoint);
            replayInt(data, unsigned(save.size()));
            replayInt(data, unsigned(state.size()));
            auto sav = std::move(save), snapshot = std::move(state);
            guard.unlock();
            packReplay(data, sav);
            packReplay(data, snapshot);
        } else {
            if (keys.empty())
                return {};
            replayInt(data, seq - unsigned(keys.size() / 6) + 1);
            data.insert(data.end(), keys.begin(), keys.end());
            keys.clear();
        }
        return data;
    }
    void start(const Wire& match) {
        worker = std::jthread(
            [this, url = match.lobby, id = match.streamId, key = match.streamKey](std::stop_token stop) {
                try {
                    Browser net(url, stop);
                    net.dial();
                    auto request = "LBU1" + id;
                    request.append((char*)key.data(), key.size());
                    net.transfer(true, request.data(), request.size());
                    need(net.one() == 1);
                    while (!stop.stop_requested()) {
                        auto cmd = net.one();
                        need(cmd <= 2);
                        auto data = packet(cmd, stop);
                        if (!cmd)
                            continue;
                        need(data.size() <= 1500000);
                        auto n = htonl(ULONG(data.size()));
                        net.transfer(true, &n, 4);
                        if (!data.empty())
                            net.transfer(true, data.data(), data.size());
                    }
                } catch (...) {
                }
                std::lock_guard guard(lock);
                enabled = false;
            });
    }
};
inline void watchReplay(const LobbyEndpoint& url, const Room& room, const std::string& password,
                        unsigned target, const fs::path& rom, std::stop_token stop,
                        std::function<void(Pic)> render) {
    need(checksum(readGame(rom)) == room.digest);
    Browser net(url, stop);
    net.dial();
    auto req = "LBV1" + room.id + (password.empty() ? "----" : password);
    auto uid = htonl(target);
    req.append((char*)&uid, 4);
    net.transfer(true, req.data(), req.size());
    need(net.one() == 1);
    auto n = net.number();
    need(n >= 14 && n <= 1500000 && net.one() == 2);
    unsigned seq = net.number(), s = net.number(), t = net.number();
    need(s <= 262144 && t > 0 && t <= 1048576);
    Bytes packed(n - 13);
    net.transfer(false, packed.data(), packed.size());
    Bytes raw;
    for (size_t i = 0; i < packed.size();) {
        auto v = packed[i++];
        unsigned count = 1;
        if (v == 255) {
            need(i + 2 <= packed.size());
            count = packed[i++];
            v = packed[i++];
        }
        need(count && raw.size() + count <= s + t);
        raw.insert(raw.end(), count, v);
    }
    need(raw.size() == s + t);
    Bytes save(raw.begin(), raw.begin() + s);
    Machine game(rom, {}, {}, nullptr, false, &save);
    need(game.romHash() == room.digest);
    game.restoreLink(Bytes(raw.begin() + s, raw.end()));
    auto next = std::chrono::steady_clock::now();
    while (!stop.stop_requested()) {
        n = net.number();
        need(n >= 11 && n <= 3605 && (n - 5) % 6 == 0 && net.one() == 1);
        unsigned first = net.number();
        Bytes batch(n - 5);
        net.transfer(false, batch.data(), batch.size());
        for (size_t i = 0; i < batch.size() && !stop.stop_requested(); i += 6, ++first) {
            if (first <= seq)
                continue;
            need(first == ++seq && batch[i] < 4);
            game.run((batch[i] << 8) | batch[i + 1]);
            auto pic = game.picture();
            unsigned sum = 0;
            for (int j = 2; j < 6; j++)
                sum = (sum << 8) | batch[i + j];
            need(replayHash(pic) == sum);
            auto now = std::chrono::steady_clock::now();
            if (now > next + std::chrono::milliseconds(150))
                next = now;
            if (batch.size() - i > 72)
                continue;
            std::this_thread::sleep_until(next);
            render(pic);
            next += std::chrono::microseconds(16743);
        }
    }
}
} // namespace gba::link
