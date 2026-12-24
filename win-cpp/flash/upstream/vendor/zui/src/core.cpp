#include "tree.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
namespace zui {
Color Color::oklch(float l, float c, float hue, float alpha) {
    float angle = hue * std::numbers::pi_v<float> / 180;
    float a1 = c * std::cos(angle), b1 = c * std::sin(angle);
    auto cube = [](float v) { return v * v * v; };
    auto gamma = [](float v) {
        v = std::clamp(v, 0.f, 1.f);
        return v <= .0031308f ? 12.92f * v : 1.055f * std::pow(v, 1.f / 2.4f) - .055f;
    };
    float L = cube(l + .39633778f * a1 + .21580376f * b1),
          M = cube(l - .10556135f * a1 - .06385417f * b1),
          S = cube(l - .08948418f * a1 - 1.2914855f * b1);
    return {gamma(4.07674166f * L - 3.30771159f * M + .23096993f * S),
            gamma(-1.268438f * L + 2.6097574f * M - .3413194f * S),
            gamma(-.004196f * L - .7034186f * M + 1.7076147f * S), alpha};
}
Color Color::opacity(float f) const {
    return {r, g, b, a * f};
}
static Theme neutral(bool dark) {
    auto gray = [](float l) { return Color::oklch(l); };
    Theme t{};
    t.background = gray(dark ? .145f : 1);
    t.foreground = gray(dark ? .985f : .145f);
    t.card = t.popover = gray(dark ? .205f : 1);
    t.cardForeground = t.popoverForeground = t.sidebarForeground = t.foreground;
    t.primary = gray(dark ? .922f : .205f);
    t.primaryForeground = gray(dark ? .205f : .985f);
    t.secondary = t.muted = t.accent = gray(dark ? .269f : .97f);
    t.secondaryForeground = t.accentForeground = gray(dark ? .985f : .205f);
    t.mutedForeground = gray(dark ? .708f : .556f);
    t.destructive = dark ? Color::oklch(.704f, .191f, 22.216f) : Color::oklch(.577f, .245f, 27.325f);
    t.border = dark ? gray(1).opacity(.10f) : gray(.922f);
    t.input = dark ? gray(1).opacity(.15f) : t.border;
    t.ring = gray(dark ? .556f : .708f);
    t.sidebar = gray(dark ? .205f : .985f);
    t.chart = {gray(.87f), gray(.556f), gray(.439f), gray(.371f), gray(.269f)};
    return t;
}
Theme Theme::Light() {
    return neutral(false);
}
Theme Theme::Dark() {
    return neutral(true);
}
bool Rect::contains(float px, float py) const {
    return px >= x && py >= y && px < x + w && py < y + h;
}
using namespace detail;
void Node::dirty(bool layout) {
    if (auto p = parent.lock())
        p->dirty(layout);
    else if (notify)
        notify(layout);
}
Element::Element() : n(std::make_shared<Node>()) {}
Element Element::add(Element child) {
    if (!child.n->parent.expired() || child.n->notify)
        throw std::invalid_argument("node already attached");
    for (auto p = n; p; p = p->parent.lock())
        if (p == child.n)
            throw std::invalid_argument("cycle");
    n->children.push_back(child);
    child.n->parent = n;
    n->dirty();
    return *this;
}
Element Element::children(std::initializer_list<Element> items) {
    for (auto item : items)
        add(item);
    return *this;
}
Element Element::remove(Element e) {
    if (e.n->parent.lock() == n) {
        e.n->parent.reset();
        std::erase_if(n->children, [&](auto &v) { return v.n == e.n; });
        n->dirty();
    }
    return *this;
}
Element Element::clear() {
    for (auto &c : n->children)
        c.n->parent.reset();
    n->children.clear();
    n->dirty();
    return *this;
}
Element Element::width(float value) {
    if (!std::isfinite(value) || value < 0)
        throw std::invalid_argument("invalid dimension");
    n->relativeW.reset();
    n->width = value;
    n->dirty(true);
    return *this;
}
Element Element::height(float value) {
    if (!std::isfinite(value) || value < 0)
        throw std::invalid_argument("invalid dimension");
    n->relativeH.reset();
    n->height = value;
    n->dirty(true);
    return *this;
}
Element Element::grow(float value) {
    if (!std::isfinite(value) || value < 0)
        throw std::invalid_argument("invalid dimension");
    n->grow = std::move(value);
    n->dirty(true);
    return *this;
}
Element Element::padding(float value) {
    if (!std::isfinite(value) || value < 0)
        throw std::invalid_argument("invalid dimension");
    n->padding = std::move(value);
    n->dirty(true);
    return *this;
}
Element Element::gap(float value) {
    if (!std::isfinite(value) || value < 0)
        throw std::invalid_argument("invalid dimension");
    n->gap = std::move(value);
    n->dirty(true);
    return *this;
}
Element Element::horizontal(bool value) {
    n->horizontal = std::move(value);
    n->dirty(true);
    return *this;
}
Element Element::visible(bool value) {
    n->visible = std::move(value);
    n->dirty(true);
    return *this;
}
Element Element::disabled(bool value) {
    n->state.disabled = std::move(value);
    n->dirty(false);
    return *this;
}
Element Element::invalid(bool value) {
    n->state.invalid = std::move(value);
    n->dirty(false);
    return *this;
}
Element Element::checked(bool value) {
    n->state.checked = std::move(value);
    n->dirty(false);
    return *this;
}
Element Element::theme(Theme value) {
    n->theme = std::move(value);
    n->dirty(true);
    return *this;
}
Element Element::text(std::wstring value) {
    n->text = std::move(value);
    n->dirty(true);
    return *this;
}
Element Element::paint(Painter value) {
    n->paint = std::move(value);
    n->dirty(false);
    return *this;
}
Element Element::onDoubleClick(std::function<void()> fn) {
    n->doubleClick = std::move(fn);
    n->dirty(false);
    return *this;
}
Element Element::maxLength(unsigned units) {
    if (!units || units > 0x7ffffffe)
        throw std::invalid_argument("invalid edit limit");
    n->maxLength = units;
    n->dirty();
    return *this;
}
Element Element::onCancel(std::function<void()> fn) {
    n->cancelEdit = std::move(fn);
    return *this;
}
Element Element::onClick(std::function<void()> value) {
    n->click = std::move(value);
    n->dirty(true);
    return *this;
}
Element Element::onToggle(std::function<void(bool)> value) {
    n->toggle = std::move(value);
    n->dirty(true);
    return *this;
}
std::wstring Element::text() const {
    return n->text;
}
Rect Element::bounds() const {
    return n->bounds;
}
State Element::state() const {
    return n->state;
}
void Element::invoke() const {
    for (auto p = n; p; p = p->parent.lock())
        if (!p->visible || p->state.disabled)
            return;
    auto click = n->click;
    auto toggle = n->toggle;
    if (toggle) {
        bool next = !n->state.checked;
        n->state.checked = next;
        n->dirty(false);
        toggle(next);
    }
    if (click)
        click();
}
std::function<Element()> Element::weak() const {
    return [w = std::weak_ptr(n)] {
        auto p = w.lock();
        if (!p)
            throw std::runtime_error("expired element");
        return Tree::handle(p);
    };
}
Element Flex(bool horizontal) {
    auto e = Element().horizontal(horizontal);
    Tree::get(e).flex = true;
    return e;
}
Element Element::shrink(float weight) {
    if (!std::isfinite(weight) || weight < 0)
        throw std::invalid_argument("invalid shrink");
    n->shrink = weight;
    n->dirty();
    return *this;
}
Element Element::align(Align a) {
    n->align = a;
    n->dirty();
    return *this;
}
Element Element::justify(Justify j) {
    n->justify = j;
    n->dirty();
    return *this;
}
Element Element::onChange(std::function<void(const std::wstring &)> handler) {
    n->change = std::move(handler);
    return *this;
}
Element Input(std::wstring placeholder) {
    Element e;
    Tree::get(e).editable = true;
    return e.height(36).paint(
        [hint = std::move(placeholder)](Canvas &c, Rect r, const Theme &t, const State &s, auto text) {
            float alpha = s.disabled ? .5f : 1;
            c.box(r, t.background, t.radius);
            if (s.focused)
                c.box({r.x - 1.5f, r.y - 1.5f, r.w + 3, r.h + 3},
                      (s.invalid ? t.destructive : t.ring).opacity(.5f), t.radius + 1.5f, 3);
            c.box({r.x + .5f, r.y + .5f, r.w - 1, r.h - 1},
                  (s.invalid   ? t.destructive
                   : s.focused ? t.ring
                               : t.input)
                      .opacity(alpha),
                  t.radius, 1);
            if (!s.focused)
                c.text({r.x + 12, r.y, r.w - 24, r.h}, text.empty() ? std::wstring_view(hint) : text,
                       (text.empty() ? t.mutedForeground : t.foreground).opacity(alpha), 14);
        });
}
Element ScrollArea() {
    Element e;
    Tree::get(e).scrollable = true;
    return e;
}
Element Element::scrollTo(float offset) {
    if (!n->scrollable || !std::isfinite(offset))
        throw std::invalid_argument("invalid scroll");
    n->offset = std::max(0.f, offset);
    n->dirty();
    return *this;
}
float Element::scrollOffset() const {
    return n->offset;
}
bool Tree::wheel(Node &n, float x, float y, float delta) {
    if (!n.visible || n.state.disabled || !n.bounds.contains(x, y))
        return false;
    for (auto it = n.children.rbegin(); it != n.children.rend(); ++it)
        if (wheel(get(*it), x, y, delta))
            return true;
    if (!n.scrollable)
        return false;
    float next = std::clamp(n.offset + delta, 0.f, n.limit);
    if (next == n.offset)
        return false;
    n.offset = next;
    n.dirty();
    return true;
}
void Tree::reveal(Node &n) {
    auto r = n.bounds;
    for (auto p = n.parent.lock(); p; p = p->parent.lock()) {
        if (!p->scrollable)
            continue;
        float top = p->bounds.y, bottom = top + p->bounds.h;
        float delta = r.y < top ? r.y - top : std::max(0.f, r.y + r.h - bottom);
        auto next = std::clamp(p->offset + delta, 0.f, p->limit);
        if (next != p->offset) {
            r.y -= next - p->offset;
            p->offset = next;
            p->dirty();
        }
    }
}
Rect Tree::thumb(const Node &n) {
    auto r = n.bounds;
    if (n.limit <= 0 || r.h <= 0)
        return {};
    float h = std::min(r.h, std::max(18.f, r.h * r.h / (r.h + n.limit)));
    return {r.x + r.w - 9, r.y + (r.h - h) * n.offset / n.limit, 9, h};
}
void Bitmap::validate() const {
    if (!pixels && !width && !height)
        return;
    if (!pixels || !width || !height || width > 16384 || height > 16384 ||
        pixels->size() != size_t(width) * height * 4)
        throw std::invalid_argument("expected packed BGRA8");
}
Rect Bitmap::destination(Rect r, Fit mode) const {
    if (!width || !height || r.w <= 0 || r.h <= 0)
        return {};
    float x = r.w / width, y = r.h / height,
          scale = mode == Fit::Contain ? std::min(x, y) : std::max(x, y);
    float w = width * scale, h = height * scale;
    return {r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, w, h};
}
Element MatrixCode(unsigned size, std::function<bool(unsigned, unsigned)> module) {
    if (!size || size > 1024 || !module)
        throw std::invalid_argument("invalid matrix");
    std::vector<uint8_t> cells(size * size);
    for (unsigned y = 0; y < size; ++y)
        for (unsigned x = 0; x < size; ++x)
            cells[y * size + x] = module(x, y);
    return Element().height(220).paint(
        [size, cells = std::move(cells)](Canvas &c, Rect r, const Theme &, const State &, auto) {
            auto d = c.pixelsPerDip();
            float step = std::floor(std::min(r.w, r.h) * d / (size + 8)) / d;
            if (step <= 0)
                return;
            auto length = (size + 8) * step;
            auto x0 = std::round((r.x + (r.w - length) / 2) * d) / d,
                 y0 = std::round((r.y + (r.h - length) / 2) * d) / d;
            // A constant high-contrast light background and four-module quiet zone are intentional.
            c.box({x0, y0, length, length}, {1, 1, 1});
            for (unsigned y = 0; y < size; ++y) {
                unsigned x = 0;
                while (x < size) {
                    if (!cells[y * size + x]) {
                        ++x;
                        continue;
                    }
                    auto start = x;
                    while (x < size && cells[y * size + x])
                        ++x;
                    c.box({x0 + (4 + start) * step, y0 + (4 + y) * step, (x - start) * step, step},
                          {0, 0, 0});
                }
            }
        });
}
Element Image(Bitmap image, Fit mode) {
    return Element().frame(std::move(image)).fit(mode);
}
Element Element::frame(Bitmap image) {
    image.validate();
    n->image = std::move(image);
    n->dirty(false);
    return *this;
}
Element Element::fit(Fit mode) {
    n->fit = mode;
    n->dirty(false);
    return *this;
}
void Tree::draw(Node &n, Canvas &canvas, const Theme &inherited, bool disabled) {
    if (!n.visible)
        return;
    auto &theme = n.theme ? *n.theme : inherited;
    State state = n.state;
    state.disabled |= disabled;
    if (n.paint)
        n.paint(canvas, n.bounds, theme, state, n.text);
    if (n.image.pixels)
        canvas.bitmap(n.bounds, n.image, n.fit);
    if (n.label)
        drawList(n, canvas, theme, state);
    if (!n.children.empty() || n.label) {
        canvas.pushClip(n.bounds);
        for (auto e : n.children)
            draw(get(e), canvas, theme, state.disabled);
        if (n.scrollable && n.limit > 0) {
            auto r = thumb(n);
            canvas.box({r.x + 3, r.y, 4, r.h}, theme.mutedForeground.opacity(.45f), 2);
        }
        canvas.popClip();
    }
}
std::shared_ptr<Node> Tree::hit(Element e, float x, float y) {
    auto &n = get(e);
    if (!n.visible || n.state.disabled || !n.bounds.contains(x, y))
        return {};
    for (auto it = n.children.rbegin(); it != n.children.rend(); ++it)
        if (auto p = hit(*it, x, y))
            return p;
    return n.choices || n.doubleClick || n.click || n.toggle || n.editable || n.label ? e.n : nullptr;
}
} // namespace zui
