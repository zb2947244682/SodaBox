#include "movie.hpp"
#include "gba.h"
namespace recording {
namespace {
// Pre-render the keycaps once per recording, then copy only the requested states.
struct GameKeyBar {
    static constexpr int width = gba::screenW * 3, height = 64;
    struct Key {
        unsigned bit;
        int x, span;
        const wchar_t* label;
    };
    static constexpr Key keys[] = {{5, 24, 50, L"←"},  {6, 82, 50, L"↑"},       {7, 140, 50, L"↓"},
                                   {4, 198, 50, L"→"}, {2, 268, 94, L"SELECT"}, {3, 370, 82, L"START"},
                                   {9, 472, 50, L"L"}, {8, 530, 50, L"R"},      {1, 588, 50, L"B"},
                                   {0, 646, 50, L"A"}};
    struct MiniKey {
        int bit, x, y, w;
        const wchar_t* label;
    };
    static constexpr int padW = 214, padH = 82;
    static constexpr MiniKey mini[] = {
        {5, 6, 30, 22, L"←"},   {4, 54, 30, 22, L"→"}, {6, 30, 6, 22, L"↑"},    {7, 30, 54, 22, L"↓"},
        {9, 82, 7, 30, L"L"},   {8, 116, 7, 30, L"R"}, {2, 78, 53, 36, L"SEL"}, {3, 118, 53, 36, L"STA"},
        {1, 156, 39, 23, L"B"}, {0, 183, 18, 23, L"A"}};
    Bytes atlas, pad;
    void compact(BYTE* dst, unsigned pressed, unsigned rapid) {
        for (int y = 0; y < padH; y++) {
            auto row = dst + 4 * ((480 - padH - 10 + y) * width + 10);
            for (int x = 0; x < padW; x++) {
                auto target = row + 4 * x;
                for (int c = 0; c < 3; c++)
                    target[c] = BYTE((target[c] * 2 + (c == 2 ? 38 : 12) * 3) / 5);
            }
        }
        for (auto k : mini) {
            bool down = (pressed & (1u << k.bit)) != 0;
            for (int y = k.y; y < k.y + 22; y++)
                for (int x = k.x; x < k.x + k.w; x++) {
                    auto target = dst + 4 * ((480 - padH - 10 + y) * width + 10 + x);
                    auto source = pad.data() + 4 * ((y + (down ? padH : 0)) * width + x);
                    if (source[2])
                        for (int c = 0; c < 3; c++)
                            target[c] = BYTE((source[c] * 9 + target[c]) / 10);
                    if ((rapid & (1u << k.bit)) && y == k.y + 20) {
                        target[0] = 42;
                        target[1] = 190;
                        target[2] = 255;
                    }
                }
        }
    }
    std::array<int, 16> trail{};
    vector<Key> layout{std::begin(keys), std::end(keys)};
    explicit GameKeyBar(bool general = false) {
        if (general) {
            constexpr const wchar_t* labels[] = {L"B", L"Y", L"SEL", L"ST", L"↑",  L"↓",  L"←",  L"→",
                                                 L"A", L"X", L"L",   L"R",  L"L2", L"R2", L"L3", L"R3"};
            layout.clear();
            for (int i = 0; i < 16; ++i)
                layout.push_back({unsigned(i), i * 45 + 2, 41, labels[i]});
        }
        HDC dc = CreateCompatibleDC(nullptr);
        need(dc != nullptr);
        Finally done{[&] { DeleteDC(dc); }};
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height * 3, 1, 32, BI_RGB};
        void* bits{};
        auto image = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        need(image != nullptr);
        auto old = SelectObject(dc, image);
        Finally release{[&] {
            SelectObject(dc, old);
            DeleteObject(image);
        }};
        SelectObject(dc, GetStockObject(DC_BRUSH));
        SelectObject(dc, GetStockObject(NULL_PEN));
        SetBkMode(dc, TRANSPARENT);
        SetDCBrushColor(dc, RGB(16, 20, 34));
        Rectangle(dc, 0, 0, width + 1, height * 3 + 1);
        constexpr COLORREF fills[] = {RGB(41, 49, 71), RGB(56, 100, 132), RGB(101, 232, 215)};
        for (auto key : layout) {
            int size = general ? 16 : key.span > 50 ? 17 : key.bit >= 4 && key.bit <= 7 ? 26 : 22;
            auto font = CreateFontW(-size, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0,
                                    ANTIALIASED_QUALITY, 0, L"Segoe UI");
            need(font != nullptr);
            auto previous = SelectObject(dc, font);
            Finally restore{[&] {
                SelectObject(dc, previous);
                DeleteObject(font);
            }};
            for (int state = 0; state < 3; ++state) {
                int y = state * height;
                SetDCBrushColor(dc, fills[state]);
                RoundRect(dc, key.x, y + 10, key.x + key.span, y + 54, 20, 20);
                SetTextColor(dc, state == 2 ? RGB(9, 35, 44) : RGB(221, 230, 251));
                RECT r{key.x, y + 10, key.x + key.span, y + 54};
                DrawTextW(dc, key.label, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
        }
        GdiFlush();
        auto bytes = static_cast<BYTE*>(bits);
        atlas.assign(bytes, bytes + width * height * 3 * 4);
        PatBlt(dc, 0, 0, width, 2 * padH, BLACKNESS);
        auto font = CreateFontW(-15, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0,
                                ANTIALIASED_QUALITY, 0, L"Segoe UI");
        need(font != nullptr);
        auto before = SelectObject(dc, font);
        Finally restoreFont{[&] {
            SelectObject(dc, before);
            DeleteObject(font);
        }};
        for (auto key : mini)
            for (int active = 0; active <= 1; active++) {
                int top = key.y + active * padH;
                SetDCBrushColor(dc, active ? RGB(255, 39, 69) : RGB(225, 78, 98));
                RoundRect(dc, key.x, top, key.x + key.w, top + 22, 10, 10);
                if (!active) {
                    SetDCBrushColor(dc, RGB(0, 0, 0));
                    RoundRect(dc, key.x + 1, top + 1, key.x + key.w - 1, top + 21, 9, 9);
                }
                SetTextColor(dc, active ? RGB(255, 255, 255) : RGB(255, 119, 135));
                RECT r{key.x, top, key.x + key.w, top + 22};
                DrawTextW(dc, key.label, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
        GdiFlush();
        pad.assign(bytes, bytes + width * 2 * padH * 4);
    }
    void draw(BYTE* dst, unsigned pressed, unsigned rapid) {
        memcpy(dst, atlas.data(), width * height * 4);
        for (auto key : layout) {
            unsigned mask = 1u << key.bit;
            auto& remaining = trail[key.bit];
            bool held = (pressed & mask) != 0;
            if (held)
                remaining = 7;
            int state = held ? 2 : remaining ? 1 : 0;
            if (!held && remaining)
                --remaining;
            if (state) {
                for (int y = 10; y < 54; ++y) {
                    int offset = (width * y + key.x) * 4;
                    memcpy(dst + offset, atlas.data() + state * width * height * 4 + offset, key.span * 4);
                }
            }
            // A/B auto-fire stays identifiable even when fast-forward combines pulses.
            if (rapid & mask) {
                constexpr UINT amber = 0xffffb848;
                for (int y = 56; y < 60; ++y)
                    for (int x = key.x + 9; x < key.x + key.span - 9; ++x)
                        memcpy(dst + (width * y + x) * 4, &amber, 4);
            }
        }
    }
};
} // namespace
void GameMovie::submit(const Pic& image, const short* pcm, int samples, unsigned keys, unsigned rapid) {
    std::lock_guard lock(guard);
    if (stopped || samples <= 0)
        return;
    // Bound latency and memory without blocking the emulation thread on the encoder.
    if (queue.size() >=
        (canvas.cx ? std::clamp<size_t>((96u << 20) / std::max<size_t>(1, image->data.size()), 3, 120)
                   : 120)) {
        stopped = overloaded = true;
    } else {
        Packet packet{image,       overlay.load(), vector<short>(size_t(samples) * 2), keys, rapid,
                      clockTime(), filter.load()};
        if (pcm)
            memcpy(packet.audio.data(), pcm, packet.audio.size() * sizeof(short));
        queue.push_back(std::move(packet));
    }
    ready.notify_one();
}
void GameMovie::stop() {
    std::lock_guard lock(guard);
    stopped = true;
    ready.notify_one();
}
Result GameMovie::write(const fs::path& folder, const fs::path& cache) {
    static_assert(gba::sampleRate == rate);
    need(!paired || (!keyStyle && !microphone));
    const bool custom = canvas.cx != 0;
    need(!custom || (!paired && (keyStyle == 0 || keyStyle == 2) && canvas.cx >= 64 && canvas.cy >= 64 &&
                     canvas.cx <= 1920 && canvas.cy <= 1920 && !(canvas.cx % 2) && !(canvas.cy % 2)));
    const int width = custom ? canvas.cx : paired ? gba::screenW * 4 : GameKeyBar::width;
    const int gameHeight = custom ? canvas.cy : gba::screenH * (paired ? 2 : 3);
    const int height = gameHeight + (keyStyle == 2 ? GameKeyBar::height : 0);
    const int factor = scale;
    need(factor >= 1 && factor <= 4);
    const int outWidth = custom ? width : gba::screenW * factor * (paired ? 2 : 1),
              outGameHeight = custom ? gameHeight : gba::screenH * factor;
    const int outHeight = outGameHeight + height - gameHeight;
    Options opts{{0, 0, outWidth, outHeight}, 60, factor * 2, false, true, folder};
    opts.resolution = 0; // Preserve the chosen GBA scale, including wide dual-screen output.
    opts.compactGame = true;
    opts.cache = cache;
    bool low = false, interrupted = false;
    Finally end{[&] { stop(); }};
    auto path = encode(
        opts,
        [&](Movie& movie) {
            GameKeyBar bar(custom);
            Bytes strip(GameKeyBar::width * GameKeyBar::height * 4);
            AudioSource voice;
            auto micOrigin = clockTime();
            if (microphone)
                try {
                    voice.open(true);
                } catch (...) {
                    throw L"无法打开麦克风，请检查 Windows 权限或关闭麦克风";
                }
            Pic previous;
            Bytes pixels(width * height * 4);
            Bytes output(width == outWidth && gameHeight == outGameHeight ? 0 : outWidth * outHeight * 4);
            LONGLONG nextCheck = rate * 5;
            for (;;) {
                Packet packet;
                {
                    std::unique_lock lock(guard);
                    ready.wait(lock, [&] { return stopped || !queue.empty(); });
                    if (queue.empty()) {
                        interrupted = overloaded;
                        break;
                    }
                    packet = std::move(queue.front());
                    queue.pop_front();
                }
                auto mode = gba::Filter(packet.filter);
                auto processed =
                    (custom || paired) ? packet.image : gba::filterFrame(packet.image, mode, previous);
                previous = packet.image;
                auto& image = *processed;
                need(libyuv::ARGBScale(image.data.data(), image.w * 4, image.w, image.h, pixels.data(),
                                       width * 4, width, gameHeight,
                                       mode == gba::Filter::Bilinear ? libyuv::kFilterBilinear
                                                                     : libyuv::kFilterNone) == 0);
                if (keyStyle == 2) {
                    bar.draw(strip.data(), packet.keys, packet.rapid);
                    need(libyuv::ARGBScale(strip.data(), GameKeyBar::width * 4, GameKeyBar::width,
                                           GameKeyBar::height, pixels.data() + width * gameHeight * 4,
                                           width * 4, width, GameKeyBar::height,
                                           libyuv::kFilterBilinear) == 0);
                }
                // Each packet retains the marks visible at capture time, even after Clear.
                if (packet.ink) {
                    const auto& marks = packet.ink->data;
                    need(marks.size() == width * gameHeight * 4);
                    for (size_t i = 0; i < marks.size(); i += 4)
                        if (marks[i + 3])
                            memcpy(pixels.data() + i, marks.data() + i, 4);
                }
                // Audio samples are the shared clock. Pauses add no frames or silence.
                if (keyStyle == 1)
                    bar.compact(pixels.data(), packet.keys, packet.rapid);
                int count = int(std::min<LONGLONG>(packet.audio.size() / 2, limit * rate - movie.written));
                if (microphone) {
                    // Match capture timestamps, discarding speech during pauses.
                    auto end = (packet.stamp - micOrigin) * rate / second;
                    voice.drain(micOrigin, end);
                    voice.mix(packet.audio.data(), end - count, count);
                }
                // Compare the fully composited frame so input and ink changes survive.
                if (opts.compactGame) {
                    // Keep the overlay coordinate system fixed. Nearest sampling preserves
                    // integer pixel boundaries. Resize the optional key strip separately.
                    if (!output.empty()) {
                        need(libyuv::ARGBScale(pixels.data(), width * 4, width, gameHeight, output.data(),
                                               outWidth * 4, outWidth, outGameHeight,
                                               libyuv::kFilterNone) == 0);
                        if (keyStyle == 2)
                            need(libyuv::ARGBScale(pixels.data() + width * gameHeight * 4, width * 4, width,
                                                   GameKeyBar::height,
                                                   output.data() + outWidth * outGameHeight * 4,
                                                   outWidth * 4, outWidth, GameKeyBar::height,
                                                   libyuv::kFilterBilinear) == 0);
                    }
                    movie.push(output.empty() ? pixels.data() : output.data(),
                               movie.written * second / rate, true);
                } else
                    movie.frame(pixels.data(), movie.written * second / rate,
                                (movie.written + count) * second / rate);
                movie.pcm(reinterpret_cast<const BYTE*>(packet.audio.data()), count);
                writtenSamples = movie.written;
                elapsed = unsigned(movie.written / rate);
                if (movie.written >= limit * rate)
                    break;
                if (movie.written >= nextCheck) {
                    nextCheck = movie.written + rate * 5;
                    if (shortOnSpace(cache)) {
                        low = true;
                        break;
                    }
                }
            }
            movie.flushFrame(movie.written * second / rate);
            if (!movie.written)
                throw L"没有录到游戏画面";
        },
        custom ? L"汽水NDS模拟器" : L"汽水GBA模拟器", gameName);
    return {path, cache != folder && path.parent_path() == cache, low, interrupted};
}
} // namespace recording
