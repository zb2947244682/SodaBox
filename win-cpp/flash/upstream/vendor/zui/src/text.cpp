#include "tree.hpp"
namespace zui {
Element Text(std::wstring text, float size, int weight, bool muted) {
    Element e;
    auto &n = detail::Tree::get(e);
    n.fontSize = size;
    n.fontWeight = weight;
    return e.height(size * 1.5f)
        .text(std::move(text))
        .paint([=](Canvas &c, Rect r, const Theme &t, const State &s, auto label) {
            c.text(r, label, (muted ? t.mutedForeground : t.foreground).opacity(s.disabled ? .5f : 1),
                   size, weight);
        });
}
} // namespace zui
