#pragma once
#include <zui/zui.hpp>
#include <optional>
#include <limits>
namespace zui::detail {
struct Node : std::enable_shared_from_this<Node> {
    std::weak_ptr<Node> parent;
    std::vector<Element> children;
    std::function<void(bool)> notify;
    std::optional<Theme> theme;
    float width{}, height{}, grow{}, padding{}, gap{}, desiredW{}, desiredH{};
    float margin{}, minW{}, minH{}, maxW = std::numeric_limits<float>::max(),
                                    maxH = std::numeric_limits<float>::max();
    std::optional<float> relativeW, relativeH;
    bool horizontal{}, visible = true;
    unsigned columns{};
    std::vector<float> rowHeights;
    bool layered{};
    Align anchorX = Align::Stretch, anchorY = Align::Stretch;
    bool flex{};
    float shrink = 1;
    Align align = Align::Stretch;
    Justify justify = Justify::Start;
    bool scrollable{};
    float offset{}, limit{};
    State state;
    Rect bounds;
    std::wstring text;
    float fontSize{}, inset{};
    int fontWeight = 400;
    std::function<std::wstring(size_t)> label;
    std::shared_ptr<const std::vector<std::wstring>> choices;
    size_t count{};
    float rowHeight{};
    std::optional<size_t> selection;
    std::function<void(size_t)> select;
    unsigned maxLength = 32767;
    std::function<void()> doubleClick, cancelEdit;
    bool segmented{};
    bool editable{};
    std::function<void(const std::wstring &)> change;
    Bitmap image;
    Fit fit = Fit::Contain;
    Painter paint;
    std::function<void()> click;
    std::function<void(bool)> toggle;
    void dirty(bool layout = true);
};
struct Tree {
    // A borrowed node requires a live owning handle at the call site.
    static Node &get(const Element &&) = delete;
    static Node &get(const Element &e) {
        return *e.n;
    }
    static Rect thumb(const Node &);
    static bool wheel(Node &, float, float, float);
    static void selectRow(Node &, size_t);
    static void drawList(Node &, Canvas &, const Theme &, State);
    static void reveal(Node &);
    static void measure(Node &, Canvas *canvas = nullptr);
    static void arrange(Node &, Rect);
    static void draw(Node &, Canvas &, const Theme &, bool disabled = false);
    static std::shared_ptr<Node> hit(Element, float, float);
    static Element handle(std::shared_ptr<Node> p) {
        Element e;
        e.n = p;
        return e;
    }
};
} // namespace zui::detail
