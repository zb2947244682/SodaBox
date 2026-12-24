#pragma once
#include "base.h"
namespace gba {
struct GameInk {
    int cx = 720, cy = 480;
    R area{};
    int tool{};
    bool dragging{};
    P start{};
    Pic committed, preview;
    ComPtr<ID2D1Bitmap> bitmap;
    P mapPoint(P p) const {
        return {std::clamp((p.x - area.left) * cx / width(area), 0.f, float(cx - 1)),
                std::clamp((p.y - area.top) * cy / height(area), 0.f, float(cy - 1))};
    }
    void draw(P end) {
        preview = committed ? std::make_shared<Pixels>(*committed) : std::make_shared<Pixels>(cx, cy);
        bitmap.Reset();
        auto line = [&](P a, P b) {
            float dx = b.x - a.x, dy = b.y - a.y;
            int steps = std::max(1, int(std::ceil(std::max(std::abs(dx), std::abs(dy)))));
            constexpr UINT red = 0xffff2536;
            for (int i = 0; i <= steps; ++i) {
                int x = int(std::round(a.x + dx * i / steps)), y = int(std::round(a.y + dy * i / steps));
                for (int j = -2; j <= 2; ++j)
                    for (int k = -2; k <= 2; ++k)
                        if (j * j + k * k <= 4 && x + k >= 0 && x + k < cx && y + j >= 0 && y + j < cy)
                            memcpy(preview->data.data() + ((y + j) * cx + x + k) * 4, &red, 4);
            }
        };
        if (tool == 20) {
            P a{start.x, end.y}, b{end.x, start.y};
            line(start, a);
            line(a, end);
            line(end, b);
            line(b, start);
        } else {
            line(start, end);
            if (tool == 21) {
                float x = start.x - end.x, y = start.y - end.y;
                float scale = std::min(.45f, 22.f / std::max(1.f, std::hypot(x, y)));
                for (float side : {-.5f, .5f})
                    line(end, {end.x + scale * (x - side * y), end.y + scale * (y + side * x)});
            } else {
                committed = preview;
                start = end;
            }
        }
    }
};
} // namespace gba
