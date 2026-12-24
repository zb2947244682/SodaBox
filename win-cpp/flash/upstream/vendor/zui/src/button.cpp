#include "tree.hpp"
namespace zui {
Element Button(std::wstring label, Variant variant, Size size) {
    constexpr float heights[] = {24, 32, 36, 40};
    Element e;
    auto &n = detail::Tree::get(e);
    n.fontSize = size == Size::XS ? 12.f : 14.f;
    n.fontWeight = 500;
    constexpr float insets[] = {16, 24, 32, 48};
    n.inset = insets[static_cast<unsigned>(size)];
    return e.text(std::move(label))
        .height(heights[static_cast<unsigned>(size)])
        .paint([=](Canvas &c, Rect r, const Theme &t, const State &s, auto text) {
            auto bg = t.primary, fg = t.primaryForeground;
            bool hot = s.hovered || s.pressed || s.checked;
            switch (variant) {
            case Variant::Secondary:
                bg = t.secondary;
                fg = t.secondaryForeground;
                break;
            case Variant::Outline:
            case Variant::Ghost:
                bg = hot ? t.accent : t.background.opacity(variant == Variant::Ghost ? 0.f : 1.f);
                fg = t.foreground;
                break;
            case Variant::Destructive:
                bg = t.destructive;
                fg = Color::oklch(1);
                break;
            case Variant::Link:
                bg = t.background.opacity(0);
                fg = t.primary;
                break;
            default:
                break;
            }
            float alpha = s.disabled ? .5f : 1;
            float font = size == Size::XS ? 12.f : 14.f;
            if (s.focusVisible)
                c.box({r.x - 1.5f, r.y - 1.5f, r.w + 3, r.h + 3},
                      (s.invalid ? t.destructive : t.ring).opacity(.5f), t.radius + 1.5f, 3);
            c.box(r, bg.opacity(alpha * (s.pressed ? .75f : hot ? .9f : 1.f)), t.radius);
            if (variant == Variant::Outline || s.invalid)
                c.box({r.x + .5f, r.y + .5f, r.w - 1, r.h - 1},
                      (s.invalid ? t.destructive : t.border).opacity(alpha), t.radius, 1);
            c.text(r, text, fg.opacity(alpha), font, 500, true);
            if (variant == Variant::Link && hot) {
                auto width = c.measure(text, font, 500);
                c.box({r.x + (r.w - width) / 2, r.y + r.h / 2 + 9, width, 1}, fg);
            }
        });
}
} // namespace zui
