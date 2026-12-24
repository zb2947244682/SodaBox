#include "tree.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace zui {
using namespace detail;
Element Segmented(std::vector<std::wstring> labels, size_t initial) {
    if (initial >= labels.size())
        throw std::invalid_argument("invalid initial segment");
    auto group =
        HStack().height(40).gap(4).padding(4).paint([](Canvas &c, Rect r, const Theme &t, const State &,
                                                       auto) { c.box(r, t.muted, t.radius + 2); });
    auto &n = Tree::get(group);
    n.segmented = true;
    std::weak_ptr<Node> weak = n.shared_from_this();
    for (size_t i = 0; i < labels.size(); ++i) {
        auto item =
            Element()
                .text(std::move(labels[i]))
                .height(32)
                .grow()
                .paint([](Canvas &c, Rect r, const Theme &t, const State &s, auto label) {
                    if (s.focusVisible)
                        c.box(r, t.ring, t.radius, 2);
                    if (s.checked || s.hovered)
                        c.box(r, t.background.opacity(s.checked ? 1.f : .5f), t.radius);
                    c.text(r, label,
                           (s.checked ? t.foreground : t.mutedForeground).opacity(s.disabled ? .5f : 1),
                           14, 500, true);
                });
        group.add(item.onClick([weak, i] {
            auto p = weak.lock();
            if (!p || p->selection == i || i >= p->children.size())
                return;
            Tree::handle(p).selected(i);
            if (auto fn = p->select)
                fn(i);
        }));
    }
    return group.selected(initial);
}
Element Select(std::vector<std::wstring> items, size_t initial) {
    Element e;
    Tree::get(e).choices = std::make_shared<const std::vector<std::wstring>>();
    return e.options(std::move(items), initial)
        .height(36)
        .paint([](Canvas &c, Rect r, const Theme &t, const State &s, auto label) {
            float alpha = s.disabled ? .5f : 1.f;
            if (s.focusVisible)
                c.box({r.x - 1.5f, r.y - 1.5f, r.w + 3, r.h + 3}, t.ring.opacity(.5f), t.radius + 1.5f,
                      3);
            c.box(r, s.hovered ? t.accent : t.background, t.radius);
            c.box({r.x + .5f, r.y + .5f, r.w - 1, r.h - 1},
                  (s.invalid ? t.destructive : t.input).opacity(alpha), t.radius, 1);
            c.text({r.x + 12, r.y, r.w - 44, r.h}, label, t.foreground.opacity(alpha), 14);
            c.text({r.x + r.w - 32, r.y, 24, r.h}, L"⌄", t.mutedForeground.opacity(alpha), 16, 500,
                   true);
        });
}
Element Element::options(std::vector<std::wstring> items, size_t initial) {
    if (!n->choices || (!items.empty() && initial >= items.size()))
        throw std::invalid_argument("invalid choices");
    n->choices = std::make_shared<const std::vector<std::wstring>>(std::move(items));
    if (n->choices->empty()) {
        n->selection.reset();
        return text(L"");
    }
    return selected(initial);
}
Element Element::selected(size_t index) {
    if (n->segmented) {
        if (index >= n->children.size())
            throw std::out_of_range("invalid segment");
        n->selection = index;
        for (size_t i = 0; i < n->children.size(); ++i)
            n->children[i].checked(index == i);
        return *this;
    }
    if (!n->choices || index >= n->choices->size())
        throw std::out_of_range("invalid selection");
    n->selection = index;
    return text(n->choices->at(index));
}
Element ListView(size_t count, std::function<std::wstring(size_t)> label, float rowHeight) {
    if (!label || !std::isfinite(rowHeight) || rowHeight < 1)
        throw std::invalid_argument("invalid row");
    auto e = ScrollArea().height(240);
    auto &n = Tree::get(e);
    n.label = std::move(label);
    n.rowHeight = rowHeight;
    return e.itemCount(count);
}
Element Element::itemCount(size_t count) {
    if (!n->label || count > 16777216)
        throw std::invalid_argument("invalid count");
    n->count = count;
    if (n->selection >= count)
        n->selection.reset();
    n->dirty();
    return *this;
}
Element Element::onSelect(std::function<void(size_t)> fn) {
    n->select = std::move(fn);
    return *this;
}
std::optional<size_t> Element::selection() const {
    return n->selection;
}
void Tree::selectRow(Node &n, size_t index) {
    if (index >= n.count)
        return;
    float y = index * n.rowHeight;
    n.offset =
        std::max(0.f, std::clamp(n.offset, y + std::min(n.rowHeight, n.bounds.h) - n.bounds.h, y));
    bool changed = n.selection != index;
    n.selection = index;
    n.dirty();
    if (changed)
        if (auto fn = n.select)
            fn(index);
}
void Tree::drawList(Node &n, Canvas &c, const Theme &t, State s) {
    auto r = n.bounds;
    c.box(r, t.background, t.radius);
    c.box(r, s.focusVisible ? t.ring : t.border, t.radius, s.focusVisible ? 2.f : 1.f);
    c.pushClip({r.x + 1, r.y + 1, std::max(0.f, r.w - 2), std::max(0.f, r.h - 2)});
    auto first = static_cast<size_t>(n.offset / n.rowHeight);
    for (size_t i = first; i < n.count; ++i) {
        float y = r.y + i * n.rowHeight - n.offset;
        if (y >= r.y + r.h)
            break;
        Rect row{r.x + 4, y + 2, r.w - 12, n.rowHeight - 4};
        if (n.selection == i)
            c.box(row, t.accent, t.radius);
        c.text({row.x + 10, y, row.w - 20, n.rowHeight}, n.label(i),
               (n.selection == i ? t.accentForeground : t.foreground).opacity(s.disabled ? .5f : 1),
               14);
    }
    c.popClip();
}
} // namespace zui
