#include "tree.hpp"
namespace zui {
Element Badge(std::wstring label, Variant variant) {
    Element badge;
    auto &n = detail::Tree::get(badge);
    n.fontSize = 12;
    n.fontWeight = 500;
    n.inset = 18;
    return badge.height(22)
        .text(std::move(label))
        .paint([variant](Canvas &c, Rect r, const Theme &t, const State &s, auto text) {
            Color bg = t.primary, fg = t.primaryForeground;
            bool outline = variant == Variant::Outline;
            switch (variant) {
            case Variant::Secondary:
                bg = t.secondary;
                fg = t.secondaryForeground;
                break;
            case Variant::Destructive:
                bg = t.destructive;
                fg = Color::oklch(1);
                break;
            case Variant::Link:
            case Variant::Ghost:
            case Variant::Outline:
                bg = t.background.opacity(0);
                fg = t.foreground;
                break;
            default:
                break;
            }
            float a = s.disabled ? .5f : 1.f;
            if (s.focusVisible)
                c.box(r, t.ring.opacity(.55f), r.h / 2, 3);
            c.box(r, bg.opacity(a), r.h / 2);
            if (outline)
                c.box({r.x + .5f, r.y + .5f, r.w - 1, r.h - 1}, t.border.opacity(a), r.h / 2, 1);
            c.text(r, text, fg.opacity(a), 12, 500, true);
        });
}
} // namespace zui
