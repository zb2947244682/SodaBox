#include "movie.hpp"
namespace recording {
SIZE outputSize(RECT area, int resolution) {
    LONG w = area.right - area.left, h = area.bottom - area.top;
    double scale = resolution ? std::min({1., resolution * 16. / 9 / std::max(1L, std::max(w, h)),
                                          double(resolution) / std::max(1L, std::min(w, h))})
                              : 1.;
    auto even = [&](LONG side) { return std::max(2L, LONG(side * scale + 0.00001) & ~1L); };
    return {even(w), even(h)};
}
RECT evenArea(RECT r) {
    LONG w = r.right - r.left, h = r.bottom - r.top;
    if (w < 64 || h < 64 || w > 8192 || h > 8192 || int64_t(w) * h > 8192LL * 4608)
        throw L"录制范围需至少 64 × 64，最大支持 8192 × 4608 像素或同等竖屏";
    r.right -= w % 2;
    r.bottom -= h % 2;
    return r;
}
Result record(const Options& opts, const std::atomic_bool& stop) {
    need(opts.minutes > 0 && opts.minutes <= 1440);
    auto previous = SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
    Finally restore{[&] {
        if (previous)
            SetThreadExecutionState(previous);
    }};
    bool low = false, interrupted = false;
    auto file = encode(opts, [&](Movie& movie) {
        Surface surface;
        surface.open(evenArea(opts.area));
        AudioMix audio;
        if (opts.audio)
            try {
                audio.system.open(false);
            } catch (...) {
                throw L"无法录制系统声音，请检查默认播放设备或关闭系统声音后重试";
            }
        if (opts.microphone)
            try {
                audio.microphone.open(true);
            } catch (...) {
                throw L"无法录制麦克风，请检查默认输入设备和 Windows 麦克风权限";
            }
        if (stop)
            throw L"已取消录制";
        auto origin = clockTime();
        LONGLONG index = 0, nextCheck = 5 * second;
        const auto limit = duration(opts.minutes);
        do {
            auto now = clockTime() - origin;
            if (now >= limit)
                break;
            if (now >= nextCheck) {
                if (shortOnSpace(opts.cache)) {
                    low = true;
                    break;
                }
                nextCheck = now + 5 * second;
            }
            index = std::max(index, now * opts.fps / second);
            auto end = (index + 1) * second / opts.fps;
            const BYTE* pixels{};
            try {
                pixels = surface.capture(opts.cursor);
            } catch (...) {
                if (movie.pending.empty())
                    throw;
                interrupted = true;
                break;
            }
            movie.push(pixels, index * second / opts.fps, opts.dynamicFps);
            if (opts.hasAudio()) {
                try {
                    auto until = (clockTime() - origin) * rate / second;
                    audio.drain(origin, until);
                    // Allow 200 ms for packets from either device to arrive.
                    audio.write(movie, until - rate / 5);
                } catch (...) {
                    interrupted = true;
                    break;
                }
            }
            ++index;
            auto remaining = end - (clockTime() - origin);
            if (remaining > 0)
                std::this_thread::sleep_for(std::chrono::nanoseconds(remaining * 100));
        } while (!stop);
        auto end = std::min(limit, clockTime() - origin);
        movie.flushFrame(end);
        if (opts.hasAudio()) {
            auto until = end * rate / second;
            if (!interrupted) {
                try {
                    audio.drain(origin, until);
                } catch (...) {
                    interrupted = true;
                }
            }
            audio.write(movie, until);
        }
    });
    return {file, file.parent_path() == opts.cache, low, interrupted};
}
} // namespace recording
