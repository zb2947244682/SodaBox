#include "gba.h"
namespace gba {
namespace {
// Portable pixel filters adapted from RapidGBA. See docs/gba-filters.txt.

typedef uint32_t Pixel;
static Pixel palette[32768];
static int encode(float linear) {
    return linear <= 0 ? 0 : linear >= 1 ? 255 : (int)(255 * sqrtf(linear) + .5f);
}

// mGBA GBA Color, sRGB matrix. Build once for the 15-bit GBA gamut.
static void makePalette(void) {
    float light[32];
    for (int i = 0; i < 32; ++i)
        light[i] = .93f * powf(i / 31.f, 2.5f);
    for (int i = 0; i < 32768; ++i) {
        float r = light[i >> 10], g = light[(i >> 5) & 31], b = light[i & 31];
        palette[i] = 0xff000000u | (encode(.80f * r + .275f * g - .075f * b) << 16) |
                     (encode(.135f * r + .64f * g + .225f * b) << 8) |
                     encode(.195f * r + .155f * g + .65f * b);
    }
}

struct Kernel {
    int W, H;
    inline Pixel sample(const Pixel* src, int x, int y) {
        x = x < 0 ? 0 : x >= W ? W - 1 : x;
        y = y < 0 ? 0 : y >= H ? H - 1 : y;
        return src[y * W + x];
    }

    inline int lightness(Pixel c) { return ((c >> 16) & 255) + ((c >> 8) & 255) + (c & 255); }

    // Evaluate MMPX in mirrored coordinates, with the candidate corner at (-1,-1).
    // Each direction is processed in both axes to keep the line rules symmetric.
    inline void mmpx(const Pixel* src, int x, int y, Pixel q[4]) {
        Pixel e = src[y * W + x];
        for (int k = 0; k < 4; ++k) {
            int dx = k & 1 ? 1 : -1, dy = k & 2 ? 1 : -1;
            Pixel d = sample(src, x + dx, y), b = sample(src, x, y + dy);
            if (d == b && d != sample(src, x - dx, y) && b != sample(src, x, y - dy)) {
                Pixel a = sample(src, x + dx, y + dy);
                int darker = lightness(e) < lightness(d);
                if ((!darker || a == e) &&
                    (a == e || sample(src, x - dx, y + dy) == e || sample(src, x + dx, y - dy) == e) &&
                    (darker || a != d || sample(src, x + 2 * dx, y) != e ||
                     sample(src, x, y + 2 * dy) != e))
                    q[k] = d;
            }
        }
        for (int axis = 0; axis < 2; ++axis) {
            int bit = axis ? 1 : 2, other = 3 ^ bit;
            for (int sign = -1; sign <= 1; sign += 2) {
                int side = sign > 0 ? bit : 0;
                int dx = axis ? sign : 0, dy = axis ? 0 : sign;
                Pixel b = sample(src, x + dx, y + dy), h = sample(src, x - dx, y - dy);
                if (b == e)
                    continue;
                Pixel d = sample(src, x - dy, y - dx), f = sample(src, x + dy, y + dx);
                Pixel a = sample(src, x + dx - dy, y + dy - dx), c = sample(src, x + dx + dy, y + dy + dx);
                Pixel g = sample(src, x - dx - dy, y - dy - dx), i = sample(src, x - dx + dy, y - dy + dx);
                if (a == e && c == e && h == e && sample(src, x - 2 * dx, y - 2 * dy) == e && d == b &&
                    f == b && sample(src, x + 3 * dx, y + 3 * dy) != b)
                    q[side] = q[side | other] = b;
                if (lightness(b) < lightness(e) && g == e && i == e && h == e &&
                    sample(src, x - 2 * dx, y - 2 * dy) == e && a != e && c != e && d != e && f != e)
                    q[side] = q[side | other] = b;
            }
        }
        // Extend 2:1 slopes without joining nearby parallel strokes.
        for (int axis = 0; axis < 2; ++axis)
            for (int k = 0; k < 4; ++k) {
                int dx = k & 1 ? 1 : -1, dy = k & 2 ? 1 : -1;
                int u = axis ? dx : 0, v = axis ? 0 : dy;
                int s = dx - u, t = dy - v;
                Pixel b = sample(src, x + u, y + v);
                if (b != e && b != sample(src, x - u, y - v) && b == sample(src, x + dx, y + dy) &&
                    b == sample(src, x - s, y - t) && b == sample(src, x - 2 * s, y - 2 * t) &&
                    b != sample(src, x + s, y + t) && b != sample(src, x - u + s, y - v + t) &&
                    b != sample(src, x - dx, y - dy) && b != sample(src, x - u - 2 * s, y - v - 2 * t))
                    q[k] = q[k ^ (axis ? 2 : 1)];
            }
    }

    inline int distanceRGB(Pixel a, Pixel b) {
        return 2 * abs((int)((a >> 16) & 255) - (int)((b >> 16) & 255)) +
               3 * abs((int)((a >> 8) & 255) - (int)((b >> 8) & 255)) +
               abs((int)(a & 255) - (int)(b & 255));
    }

    inline Pixel average(Pixel a, Pixel b) { return (a & b) + (((a ^ b) & 0xfefefefeu) >> 1); }

    Pixel corner(const Pixel* src, int x, int y, int dx, int dy) {
        Pixel e = src[y * W + x], f = sample(src, x + dx, y), h = sample(src, x, y + dy);
        if (e == f || e == h)
            return e;
        Pixel i = sample(src, x + dx, y + dy);
        int across = 4 * distanceRGB(f, h) + distanceRGB(e, sample(src, x + dx, y - dy)) +
                     distanceRGB(e, sample(src, x - dx, y + dy)) +
                     distanceRGB(i, sample(src, x + 2 * dx, y)) +
                     distanceRGB(i, sample(src, x, y + 2 * dy));
        int along = 4 * distanceRGB(e, i) + distanceRGB(f, sample(src, x, y - dy)) +
                    distanceRGB(h, sample(src, x - dx, y)) +
                    distanceRGB(f, sample(src, x + 2 * dx, y + dy)) +
                    distanceRGB(h, sample(src, x + dx, y + 2 * dy));
        if (across >= along)
            return e;
        Pixel edge = distanceRGB(e, f) < distanceRGB(e, h) ? f : h;
        Pixel mid = average(e, edge);
        return across * 2 < along ? mid : average(e, mid);
    }

    void interpolate(const Pixel* src, Pixel* out, int sharp) {
        int n = sharp ? 3 : 2;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                Pixel* row = out + (y * n * W + x) * n;
                for (int v = 0; v < n; ++v)
                    for (int u = 0; u < n; ++u)
                        row[v * n * W + u] =
                            sharp ? src[y * W + x] : corner(src, x, y, 2 * u - 1, 2 * v - 1);
            }
    }
};
UINT pixel(const Pixels& source, int x, int y) {
    x = std::clamp(x, 0, int(source.w) - 1);
    y = std::clamp(y, 0, int(source.h) - 1);
    UINT value;
    memcpy(&value, source.data.data() + 4 * (y * source.w + x), 4);
    return value;
}
void put(Pixels& out, UINT x, UINT y, UINT value) {
    memcpy(out.data.data() + 4 * (y * out.w + x), &value, 4);
}
// Scale2x and Scale3x propagate matching neighbours across a corner only
// when the two opposite pairs differ. Clamp at the outside edge.
Pic scaleArt(const Pixels& source, int factor) {
    auto out = std::make_shared<Pixels>(source.w * factor, source.h * factor);
    for (int y = 0; y < int(source.h); y++)
        for (int x = 0; x < int(source.w); x++) {
            const UINT b = pixel(source, x, y - 1), d = pixel(source, x - 1, y), e = pixel(source, x, y),
                       f = pixel(source, x + 1, y), h = pixel(source, x, y + 1);
            UINT cells[9] = {e, e, e, e, e, e, e, e, e};
            if (b != h && d != f) {
                if (d == b)
                    cells[0] = d;
                if (b == f)
                    cells[factor - 1] = f;
                if (d == h)
                    cells[factor * (factor - 1)] = d;
                if (h == f)
                    cells[factor * factor - 1] = f;
                if (factor == 3) {
                    auto a = pixel(source, x - 1, y - 1), c = pixel(source, x + 1, y - 1),
                         g = pixel(source, x - 1, y + 1), i = pixel(source, x + 1, y + 1);
                    if ((d == b && e != c) || (b == f && e != a))
                        cells[1] = b;
                    if ((d == b && e != g) || (d == h && e != a))
                        cells[3] = d;
                    if ((b == f && e != i) || (h == f && e != c))
                        cells[5] = f;
                    if ((d == h && e != i) || (h == f && e != g))
                        cells[7] = h;
                }
            }
            for (int j = 0; j < factor; j++)
                for (int k = 0; k < factor; k++)
                    put(*out, x * factor + k, y * factor + j, cells[j * factor + k]);
        }
    return out;
}
} // namespace
Pic filterFrame(const Pic& frame, Filter mode, const Pic& previous) {
    need(frame && frame->w && frame->h && frame->w <= 16384 && frame->h <= 16384 &&
         frame->data.size() == size_t(frame->w) * frame->h * 4 && mode < Filter::Count);
    const int W = int(frame->w), H = int(frame->h);
    Kernel kernel{W, H};
    // Bound allocations when a hardware core renders above native resolution.
    const unsigned factor =
        mode == Filter::Scale4 ? 4
        : (mode == Filter::Sharp || mode == Filter::Scale3 || mode == Filter::LCD || mode == Filter::CRT)
            ? 3
        : (mode == Filter::Mmpx || mode == Filter::Xbr || mode == Filter::Scale2) ? 2
                                                                                  : 1;
    if (uint64_t(W) * H * factor * factor > 8388608 || std::max(W, H) * factor > 8192)
        return frame;
    switch (mode) {
    case Filter::Original:
    case Filter::Bilinear:
        return frame;
    case Filter::Blend: {
        if (!previous || previous->w != frame->w || previous->data.size() != frame->data.size())
            return frame;
        auto mixed = std::make_shared<Pixels>(W, H);
        for (size_t i = 0; i < frame->data.size(); ++i)
            mixed->data[i] = BYTE((frame->data[i] + previous->data[i]) / 2);
        return mixed;
    }
    case Filter::Mmpx:
    case Filter::Sharp:
    case Filter::Calibrated:
    case Filter::Xbr: {
        int scale = mode == Filter::Sharp ? 3 : mode == Filter::Calibrated ? 1 : 2;
        auto result = std::make_shared<Pixels>(W * scale, H * scale);
        auto src = reinterpret_cast<const Pixel*>(frame->data.data());
        auto dst = reinterpret_cast<Pixel*>(result->data.data());
        if (mode == Filter::Mmpx) {
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) {
                    Pixel c = src[y * W + x], q[] = {c, c, c, c};
                    if (c != kernel.sample(src, x - 1, y) || c != kernel.sample(src, x + 1, y) ||
                        c != kernel.sample(src, x, y - 1) || c != kernel.sample(src, x, y + 1))
                        kernel.mmpx(src, x, y, q);
                    auto row = dst + 4 * y * W + 2 * x;
                    row[0] = q[0];
                    row[1] = q[1];
                    row[2 * W] = q[2];
                    row[2 * W + 1] = q[3];
                }
        } else if (mode == Filter::Calibrated) {
            static std::once_flag once;
            std::call_once(once, makePalette);
            for (int i = 0; i < W * H; i++) {
                Pixel c = src[i];
                dst[i] = palette[((c >> 9) & 0x7c00) | ((c >> 6) & 0x3e0) | ((c >> 3) & 31)];
            }
        } else
            kernel.interpolate(src, dst, mode == Filter::Sharp);
        return result;
    }
    case Filter::Scale2:
        return scaleArt(*frame, 2);
    case Filter::Scale3:
        return scaleArt(*frame, 3);
    case Filter::Scale4:
        return scaleArt(*scaleArt(*frame, 2), 2);
    default:
        break;
    }
    const bool lcd = mode == Filter::LCD;
    const int scale = mode == Filter::Color ? 1 : 3;
    auto out = std::make_shared<Pixels>(W * scale, H * scale);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            auto src = frame->data.data() + 4 * (y * W + x);
            int b = src[0], g = src[1], r = src[2];
            if (mode == Filter::Color) {
                // Low-contrast, slightly warm reflective LCD palette.
                int red = 14 + (190 * r + 26 * g + 8 * b) / 256,
                    green = 15 + (13 * r + 189 * g + 19 * b) / 256,
                    blue = 17 + (17 * r + 36 * g + 155 * b) / 256;
                put(*out, x, y, 0xff000000u | UINT(red << 16) | UINT(green << 8) | UINT(blue));
                continue;
            }
            for (int j = 0; j < 3; j++)
                for (int k = 0; k < 3; k++) {
                    auto dst = out->data.data() + 4 * ((y * 3 + j) * out->w + x * 3 + k);
                    int gain =
                        lcd ? ((j == 2 ? 216 : 256) * (k == 2 ? 222 : 256) / 256) : (j == 2 ? 151 : 256);
                    for (int channel = 0; channel < 3; channel++) {
                        int sample = src[channel];
                        if (!lcd && k != 1) {
                            int neighbour = std::clamp(x + k - 1, 0, W - 1);
                            sample = (sample * 3 + frame->data[4 * (y * W + neighbour) + channel]) / 4;
                        }
                        dst[channel] = BYTE(sample * gain / 256);
                    }
                    dst[3] = 255;
                }
        }
    return out;
}
} // namespace gba
