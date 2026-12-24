#include <zui/zui.hpp>
namespace zui {
Element Separator(bool vertical) {
    auto e = Element().paint(
        [](Canvas &c, Rect r, const Theme &t, const State &, auto) { c.box(r, t.border); });
    return vertical ? e.width(1) : e.height(1);
}
} // namespace zui
