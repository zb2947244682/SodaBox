#include <zui/zui.hpp>
namespace zui {
Element Switch(std::wstring label, bool checked) {
    return Element()
        .text(std::move(label))
        .height(32)
        .checked(checked)
        .paint([](Canvas &c, Rect r, const Theme &t, const State &s, auto text) {
            float alpha = s.disabled ? .5f : 1;
            float y = r.y + (r.h - 20) / 2;
            if (s.focusVisible)
                c.box({r.x - 1.5f, y - 1.5f, 39, 23}, t.ring.opacity(.5f), 12, 3);
            c.box({r.x, y, 36, 20}, (s.checked ? t.primary : t.input).opacity(alpha), 10);
            c.box({r.x + (s.checked ? 18 : 2), y + 2, 16, 16},
                  (s.checked ? t.primaryForeground : Color::oklch(1)).opacity(alpha), 8);
            c.text({r.x + 48, r.y, r.w - 48, r.h}, text, t.foreground.opacity(alpha), 14);
        });
}
} // namespace zui
