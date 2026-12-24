#include <zui/zui.hpp>
namespace zui {
Element Checkbox(std::wstring label, bool checked) {
    return Element()
        .text(std::move(label))
        .height(32)
        .checked(checked)
        .paint([](Canvas &c, Rect r, const Theme &t, const State &s, auto text) {
            float a = s.disabled ? .5f : 1;
            Rect box{r.x, r.y + (r.h - 16) / 2, 16, 16};
            if (s.focusVisible)
                c.box({box.x - 1.5f, box.y - 1.5f, 19, 19}, t.ring.opacity(.5f), 5, 3);
            c.box(box,
                  (s.checked   ? t.primary
                   : s.invalid ? t.destructive
                               : t.input)
                      .opacity(a),
                  4, s.checked ? 0.f : 1.f);
            if (s.checked)
                c.text(box, L"✓", t.primaryForeground.opacity(a), 13, 600, true);
            c.text({r.x + 26, r.y, r.w - 26, r.h}, text, t.foreground.opacity(a), 14);
        });
}
} // namespace zui
