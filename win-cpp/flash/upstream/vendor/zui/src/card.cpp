#include <zui/zui.hpp>
namespace zui {
Element Card() {
    return VStack().padding(24).gap(12).paint(
        [](Canvas &c, Rect r, const Theme &t, const State &, auto) {
            c.box(r, t.card, t.radius + 6);
            c.box({r.x + .5f, r.y + .5f, r.w - 1, r.h - 1}, t.border, t.radius + 6, 1);
        });
}
} // namespace zui
