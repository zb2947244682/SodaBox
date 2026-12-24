#include "tree.hpp"
#include <cmath>
#include <algorithm>
#include <stdexcept>
namespace zui {
using namespace detail;
Element Layers() {
    Element e;
    Tree::get(e).layered = true;
    return e;
}
Element Element::anchor(Align x, Align y) {
    n->anchorX = x;
    n->anchorY = y;
    n->dirty();
    return *this;
}
Element Element::minWidth(float v) {
    if (!std::isfinite(v) || v < 0 || v > n->maxW)
        throw std::invalid_argument("invalid minWidth");
    n->minW = v;
    n->dirty();
    return *this;
}
Element Element::maxWidth(float v) {
    if (!std::isfinite(v) || v < 0 || v < n->minW)
        throw std::invalid_argument("invalid maxWidth");
    n->maxW = v;
    n->dirty();
    return *this;
}
Element Element::minHeight(float v) {
    if (!std::isfinite(v) || v < 0 || v > n->maxH)
        throw std::invalid_argument("invalid minHeight");
    n->minH = v;
    n->dirty();
    return *this;
}
Element Element::maxHeight(float v) {
    if (!std::isfinite(v) || v < 0 || v < n->minH)
        throw std::invalid_argument("invalid maxHeight");
    n->maxH = v;
    n->dirty();
    return *this;
}
Element Element::margin(float v) {
    if (!std::isfinite(v) || v < 0)
        throw std::invalid_argument("invalid margin");
    n->margin = v;
    n->dirty();
    return *this;
}
Element Element::widthPercent(float v) {
    if (!std::isfinite(v) || v < 0 || v > 100)
        throw std::invalid_argument("invalid widthPercent");
    n->relativeW = v / 100;
    n->dirty();
    return *this;
}
Element Element::heightPercent(float v) {
    if (!std::isfinite(v) || v < 0 || v > 100)
        throw std::invalid_argument("invalid heightPercent");
    n->relativeH = v / 100;
    n->dirty();
    return *this;
}
Element Element::columns(unsigned count) {
    if (!count || count > 65535)
        throw std::invalid_argument("invalid column count");
    n->columns = count;
    n->dirty();
    return *this;
}
void Tree::measure(Node &n, Canvas *canvas) {
    auto constrain = [&] {
        n.desiredW = std::clamp(n.desiredW, n.minW, n.maxW);
        n.desiredH = std::clamp(n.desiredH, n.minH, n.maxH);
    };
    if (n.columns) {
        n.rowHeights.clear();
        unsigned i = 0;
        float width = 0;
        for (auto &item : n.children) {
            auto &child = get(item);
            if (!child.visible)
                continue;
            measure(child, canvas);
            if (i++ % n.columns == 0)
                n.rowHeights.push_back(0);
            auto &height = n.rowHeights.back();
            height = std::max(height, child.desiredH + 2 * child.margin);
            width = std::max(width, child.desiredW + 2 * child.margin);
        }
        float h = 2 * n.padding;
        for (auto height : n.rowHeights)
            h += height + n.gap;
        n.desiredH = n.height ? n.height : h - (i ? n.gap : 0);
        n.desiredW = n.width ? n.width : 2 * n.padding + width * n.columns + n.gap * (n.columns - 1);
        constrain();
        return;
    }
    if (n.layered) {
        float width = 0, height = 0;
        for (auto &item : n.children) {
            auto &child = get(item);
            if (!child.visible)
                continue;
            measure(child, canvas);
            width = std::max(width, child.desiredW + 2 * child.margin);
            height = std::max(height, child.desiredH + 2 * child.margin);
        }
        n.desiredW = n.width ? n.width : width + 2 * n.padding;
        n.desiredH = n.height ? n.height : height + 2 * n.padding;
        constrain();
        return;
    }
    float main = 0, cross = 0;
    int count = 0;
    for (auto e : n.children) {
        auto &c = get(e);
        if (!c.visible)
            continue;
        measure(c, canvas);
        if (count++)
            main += n.gap;
        main += 2 * c.margin + (n.horizontal ? c.desiredW : c.desiredH);
        cross = std::max(cross, 2 * c.margin + (n.horizontal ? c.desiredH : c.desiredW));
    }
    n.desiredW = n.width ? n.width : 2 * n.padding + (n.horizontal ? main : cross);
    if (!n.width && canvas && n.fontSize > 0)
        n.desiredW = std::ceil(canvas->measure(n.text, n.fontSize, n.fontWeight)) + n.inset;
    n.desiredH = n.height ? n.height : 2 * n.padding + (n.horizontal ? cross : main);
    constrain();
}
void Tree::arrange(Node &n, Rect r) {
    n.bounds = r;
    if (n.layered) {
        for (auto &item : n.children) {
            auto &child = get(item);
            if (!child.visible)
                continue;
            auto axis = [&](float extent, Align align, float fixed, float desired,
                            std::optional<float> percent, float low, float high) {
                float inset = n.padding + child.margin;
                float area = std::max(0.f, extent - 2 * inset);
                float size = percent                   ? *percent * area
                             : fixed                   ? fixed
                             : align == Align::Stretch ? area
                                                       : desired;
                size = std::clamp(std::min(area, size), low, high);
                float offset = align == Align::Center ? (area - size) / 2
                               : align == Align::End  ? area - size
                                                      : 0;
                return std::pair{inset + offset, size};
            };
            auto [x, w] = axis(r.w, child.anchorX, child.width, child.desiredW, child.relativeW,
                               child.minW, child.maxW);
            auto [y, h] = axis(r.h, child.anchorY, child.height, child.desiredH, child.relativeH,
                               child.minH, child.maxH);
            arrange(child, {r.x + x, r.y + y, w, h});
        }
        return;
    }
    if (n.label) {
        n.limit = std::max(0.f, n.count * n.rowHeight - r.h);
        n.offset = std::min(n.offset, n.limit);
        return;
    }
    if (n.columns) {
        float cell = std::max(0.f, (r.w - 2 * n.padding - n.gap * (n.columns - 1)) / n.columns);
        unsigned i = 0;
        float y = r.y + n.padding;
        for (auto &item : n.children) {
            auto &child = get(item);
            if (!child.visible)
                continue;
            auto row = i / n.columns, col = i % n.columns;
            float h = n.rowHeights.at(row);
            float w = std::max(0.f, cell - 2 * child.margin),
                  height = std::max(0.f, h - 2 * child.margin);
            w = child.relativeW ? w * *child.relativeW : child.width ? std::min(w, child.width) : w;
            height = child.relativeH ? height * *child.relativeH : child.height ? child.height : height;
            arrange(child, {r.x + n.padding + col * (cell + n.gap) + child.margin, y + child.margin,
                            std::clamp(w, child.minW, child.maxW),
                            std::clamp(height, child.minH, child.maxH)});
            if (++i % n.columns == 0)
                y += h + n.gap;
        }
        return;
    }
    bool row = n.horizontal;
    float main = std::max(0.f, (row ? r.w : r.h) - 2 * n.padding),
          cross = std::max(0.f, (row ? r.h : r.w) - 2 * n.padding);
    float free = main, pos = 0, gap = n.gap;
    struct Track {
        Node *child;
        float size, min, max, grow, shrink;
    };
    std::vector<Track> tracks;
    tracks.reserve(n.children.size());
    for (auto &item : n.children) {
        auto &c = get(item);
        if (!c.visible)
            continue;
        if (!tracks.empty())
            free -= gap;
        auto min = row ? c.minW : c.minH, max = row ? c.maxW : c.maxH;
        auto ratio = row ? c.relativeW : c.relativeH;
        float basis = ratio ? *ratio * main : c.grow && !n.flex ? 0.f : (row ? c.desiredW : c.desiredH);
        basis = std::clamp(basis, min, max);
        tracks.push_back({&c, basis, min, max, c.grow, n.flex ? c.shrink * basis : 0});
        free -= basis + 2 * c.margin;
    }
    // Reassign residual space after tracks hit their bounds.
    bool expanding = free > 0;
    auto weight = [expanding](const Track &t) {
        return expanding ? (t.size < t.max ? t.grow : 0.f) : (t.size > t.min ? t.shrink : 0.f);
    };
    for (size_t pass = 0; pass < tracks.size() && std::abs(free) > .001f; ++pass) {
        float sum = 0;
        for (auto &t : tracks)
            sum += weight(t);
        if (!sum)
            break;
        float remaining = free;
        bool saturated = false;
        for (auto &t : tracks) {
            auto w = weight(t);
            if (!w)
                continue;
            float desired = t.size + free * (w / sum);
            auto size = std::clamp(desired, t.min, t.max);
            saturated |= size != desired;
            remaining -= size - t.size;
            t.size = size;
        }
        free = remaining;
        if (!saturated)
            break;
    }
    int count = static_cast<int>(tracks.size());
    if (free > .001f && count) {
        switch (n.justify) {
        case Justify::Center:
            pos = free / 2;
            break;
        case Justify::End:
            pos = free;
            break;
        case Justify::Between:
            if (count > 1)
                gap += free / (count - 1);
            break;
        case Justify::Evenly:
            pos = free / (count + 1);
            gap += pos;
            break;
        default:
            break;
        }
    }

    if (n.scrollable && !row) {
        n.limit = std::max(0.f, -free);
        n.offset = std::min(n.offset, n.limit);
        pos = -n.offset;
    }
    for (auto &track : tracks) {
        auto &c = *track.child;
        float length = track.size;
        float available = std::max(0.f, cross - 2 * c.margin);
        auto ratio = row ? c.relativeH : c.relativeW;
        float thickness = row ? c.height : c.width;
        if (!thickness && n.align != Align::Stretch)
            thickness = row ? c.desiredH : c.desiredW;
        thickness = ratio ? *ratio * available : thickness ? std::min(available, thickness) : available;
        thickness = std::clamp(thickness, row ? c.minH : c.minW, row ? c.maxH : c.maxW);
        float delta = (available - thickness) * (n.align == Align::Center ? .5f
                                                 : n.align == Align::End  ? 1.f
                                                                          : 0.f);
        float x = r.x + n.padding + c.margin + (row ? 0 : delta),
              y = r.y + n.padding + c.margin + (row ? delta : 0);
        arrange(c, row ? Rect{x + pos, y, length, thickness} : Rect{x, y + pos, thickness, length});
        pos += length + gap + 2 * c.margin;
    }
}
} // namespace zui
