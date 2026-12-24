#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
namespace zui {
struct Color {
    float r{}, g{}, b{}, a{1};
    static Color oklch(float l, float c = 0, float hue = 0, float alpha = 1);
    Color opacity(float factor) const;
};
struct Theme {
    Color background, foreground, card, cardForeground, popover, popoverForeground, primary,
        primaryForeground, secondary, secondaryForeground, muted, mutedForeground, accent,
        accentForeground, destructive, border, input, ring, sidebar, sidebarForeground;
    std::array<Color, 5> chart;
    float radius = 6, unit = 4;
    static Theme Light();
    static Theme Dark();
};
struct Rect {
    float x{}, y{}, w{}, h{};
    bool contains(float px, float py) const;
};
enum class Fit { Contain, Cover };
struct Bitmap {
    unsigned width{}, height{};
    std::shared_ptr<const std::vector<std::uint8_t>> pixels;
    void validate() const;
    void savePng(const std::wstring &path) const;
    Rect destination(Rect viewport, Fit fit) const;
};
struct Canvas {
    virtual void bitmap(Rect viewport, const Bitmap &image, Fit fit) = 0;
    virtual float pixelsPerDip() const = 0;
    virtual ~Canvas() = default;
    virtual void box(Rect, Color, float radius = 0, float stroke = 0) = 0;
    virtual void text(Rect, std::wstring_view, Color, float size, int weight = 400,
                      bool centered = false) = 0;
    virtual float measure(std::wstring_view, float size, int weight) = 0;
    virtual void pushClip(Rect) = 0;
    virtual void popClip() = 0;
};
struct State {
    bool hovered{}, pressed{}, focused{}, focusVisible{}, disabled{}, checked{}, invalid{};
};
using Painter = std::function<void(Canvas &, Rect, const Theme &, const State &, std::wstring_view)>;
namespace detail {
struct Node;
struct Tree;
} // namespace detail
enum class Align { Stretch, Start, Center, End };
enum class Justify { Start, Center, End, Between, Evenly };
class Element {
    std::shared_ptr<detail::Node> n;
    friend struct detail::Tree;

  public:
    Element();
    Element children(std::initializer_list<Element>);
    Element add(Element);
    Element remove(Element);
    Element clear();
    Element anchor(Align horizontal, Align vertical);
    Element frame(Bitmap image);
    Element fit(Fit mode);
    Element options(std::vector<std::wstring> items, size_t initial = 0);
    Element selected(size_t index);
    Element itemCount(size_t count);
    Element onSelect(std::function<void(size_t)> fn);
    std::optional<size_t> selection() const;
    Element minWidth(float);
    Element maxWidth(float);
    Element minHeight(float);
    Element maxHeight(float);
    Element margin(float);
    Element widthPercent(float);
    Element heightPercent(float);
    Element onChange(std::function<void(const std::wstring &)>);
    Element shrink(float weight);
    Element align(Align);
    Element justify(Justify);
    Element columns(unsigned count);
    Element scrollTo(float offset);
    float scrollOffset() const;
    Element width(float);
    Element height(float);
    Element grow(float weight = 1);
    Element padding(float);
    Element gap(float);
    Element horizontal(bool value = true);
    Element visible(bool);
    Element disabled(bool);
    Element invalid(bool);
    Element checked(bool);
    Element theme(Theme);
    Element text(std::wstring);
    std::wstring text() const;
    Rect bounds() const;
    State state() const;
    Element paint(Painter);
    Element onDoubleClick(std::function<void()>);
    Element maxLength(unsigned units);
    Element onCancel(std::function<void()>);
    Element onClick(std::function<void()>);
    Element onToggle(std::function<void(bool)>);
    void invoke() const;
    std::function<Element()> weak() const;
};
inline Element Grid(unsigned count) {
    return Element().columns(count);
}
Element Layers();
Element Flex(bool horizontal = true);
Element Segmented(std::vector<std::wstring> labels, size_t initial = 0);
Element Select(std::vector<std::wstring> items, size_t initial = 0);
Element ListView(size_t count, std::function<std::wstring(size_t)> label, float rowHeight = 36);
Element ScrollArea();
inline Element Spacer(float weight = 1) {
    return Element().grow(weight);
}
inline Element VStack() {
    return {};
}
inline Element HStack() {
    return Element().horizontal();
}
class Application {
  public:
    Application();
    ~Application();
    Application(const Application &) = delete;
    Application &operator=(const Application &) = delete;
    int run();
};
struct WindowOptions {
    std::wstring title = L"ZUI";
    int width = 1000, height = 700;
    int minWidth = 0, minHeight = 0;
    int customCaptionHeight = 0;
    int logicalWidthFloor = 0, logicalHeightFloor = 0;
};
class Window {
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    explicit Window(WindowOptions = {});
    ~Window();
    void setContent(Element);
    void showDialog(Element panel, std::function<void()> onDismiss = {});
    void closeDialog();
    bool hasDialog() const;
    void setTheme(Theme);
    void setIconResource(std::uint16_t id);
    std::optional<std::wstring> saveFile(std::wstring defaultName, std::wstring extension) const;
    bool copyText(const std::wstring &) const;
    void setTopmost(bool enabled);
    void setFullscreen(bool enabled);
    bool fullscreen() const;
    Element titleBar(std::wstring title) const;
    Element windowControls() const;
    void minimize();
    void toggleMaximized();
    void onKey(std::function<bool(unsigned virtualKey)>);
    void onWheel(std::function<bool(float steps)>);
    void onPointerMove(std::function<void()>);
    void onDisplayChange(std::function<void()>);
    void onTick(unsigned milliseconds, std::function<void()>);
    void show();
    void close();
    void *nativeHandle() const;
};
Element Text(std::wstring text, float size = 14, int weight = 400, bool muted = false);
enum class Variant { Primary, Secondary, Outline, Ghost, Destructive, Link };
enum class Size { XS, Small, Medium, Large };
Element Badge(std::wstring label, Variant variant = Variant::Primary);
Element Button(std::wstring label, Variant variant = Variant::Primary, Size size = Size::Medium);
Element Switch(std::wstring label, bool checked = false);
Element Checkbox(std::wstring label, bool checked = false);
Element Input(std::wstring placeholder = L"");
Bitmap renderBitmap(Element root, unsigned width, unsigned height, const Theme &theme = Theme::Light());
Element MatrixCode(unsigned size, std::function<bool(unsigned x, unsigned y)> module);
Element Image(Bitmap image = {}, Fit fit = Fit::Contain);
Element Card();
Element Separator(bool vertical = false);
} // namespace zui
