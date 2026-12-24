#include "base.h"

// One 24-unit artboard for every action. Use the same stroke, caps and
// joins for all states, including checked, disabled and pressed buttons.
namespace {
struct Path {
    ComPtr<ID2D1GeometrySink> sink;
    void begin(P p) { sink->BeginFigure(p, D2D1_FIGURE_BEGIN_FILLED); }
    void line(P p) { sink->AddLine(p); }
    void curve(P a, P b, P p) { sink->AddBezier(BezierSegment(a, b, p)); }
    void end(bool closed = false) {
        sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
    }
    void poly(std::initializer_list<P> points, bool close = false) {
        begin(*points.begin());
        sink->AddLines(points.begin() + 1, UINT(points.size() - 1));
        end(close);
    }
    void arc(P p, float radius) {
        sink->AddArc(
            ArcSegment(p, SizeF(radius, radius), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    }
    void circle(float x, float y, float r) {
        begin({x, y - r});
        arc({x, y + r}, r);
        arc({x, y - r}, r);
        end(true);
    }
    void rect(float l, float t, float r, float b, float d = 2) {
        begin({l + d, t});
        line({r - d, t});
        arc({r, t + d}, d);
        line({r, b - d});
        arc({r - d, b}, d);
        line({l + d, b});
        arc({l, b - d}, d);
        line({l, t + d});
        arc({l + d, t}, d);
        end(true);
    }
    void dot(float x, float y) { circle(x, y, .55f); }
    void trace(UINT id) {
        switch (id) {
        case Icon::Clipboard:
            rect(8, 2.5f, 16, 7, 1.6f);
            begin({16, 5});
            line({17.5f, 5});
            arc({20, 7.5f}, 2.5f);
            line({20, 19});
            arc({17.5f, 21.5f}, 2.5f);
            line({6.5f, 21.5f});
            arc({4, 19}, 2.5f);
            line({4, 7.5f});
            arc({6.5f, 5}, 2.5f);
            line({8, 5});
            end();
            poly({{8, 12}, {16, 12}});
            poly({{8, 16}, {13, 16}});
            break;
        case Icon::Star:
        case Icon::StarFill:
            poly({{12, 2.5f},
                  {15, 8.6f},
                  {21.6f, 9.5f},
                  {16.8f, 14.2f},
                  {18, 21},
                  {12, 17.8f},
                  {6, 21},
                  {7.2f, 14.2f},
                  {2.4f, 9.5f},
                  {9, 8.6f}},
                 true);
            break;
        case Icon::Trash:
            poly({{3, 6}, {21, 6}});
            poly({{8, 6}, {9, 3}, {15, 3}, {16, 6}});
            poly({{5, 6}, {6, 20}, {7, 21}, {17, 21}, {18, 20}, {19, 6}});
            poly({{10, 10}, {10, 17}});
            poly({{14, 10}, {14, 17}});
            break;
        case Icon::Capture:
            poly({{8, 3}, {3, 3}, {3, 8}});
            poly({{16, 3}, {21, 3}, {21, 8}});
            poly({{3, 16}, {3, 21}, {8, 21}});
            poly({{16, 21}, {21, 21}, {21, 16}});
            circle(12, 12, 4.2f);
            break;
        case Icon::Picture:
            rect(2.5f, 3.5f, 21.5f, 20.5f, 3);
            circle(8, 9, 1.7f);
            poly({{3, 17}, {8, 13}, {11, 15}, {16, 10}, {21, 15}});
            break;
        case Icon::Refresh:
            begin({20, 9});
            curve({17, 0}, {4, 2}, {3, 11});
            end();
            poly({{20.5f, 3.5f}, {20.5f, 9}, {15, 9}});
            begin({4, 15});
            curve({7, 24}, {20, 22}, {21, 13});
            end();
            poly({{3.5f, 20.5f}, {3.5f, 15}, {9, 15}});
            break;
        case Icon::Palette:
            begin({12, 21.4f});
            curve({6, 21.4f}, {2.5f, 17}, {2.5f, 12});
            curve({2.5f, 6}, {7, 2.5f}, {12, 2.5f});
            curve({17.5f, 2.5f}, {21.5f, 6.5f}, {21.5f, 11});
            curve({21.5f, 17}, {16, 13}, {14, 15});
            curve({12, 17}, {17, 21.4f}, {12, 21.4f});
            end(true);
            dot(7, 12);
            dot(9.5f, 7.7f);
            dot(15, 7.7f);
            break;
        case Icon::Power:
            begin({7, 5});
            curve({0, 10}, {3, 21}, {12, 21});
            curve({21, 21}, {24, 10}, {17, 5});
            end();
            poly({{12, 2.5f}, {12, 12}});
            break;
        case Icon::Monitor:
            rect(2.5f, 4, 21.5f, 17);
            poly({{12, 17}, {12, 21}});
            poly({{7, 21}, {17, 21}});
            break;
        case Icon::Sun:
            circle(12, 12, 4.3f);
            for (int i = 0; i < 8; i++) {
                float dx = cosf(i * .78539816f), dy = sinf(i * .78539816f);
                poly({{12 + dx * 8, 12 + dy * 8}, {12 + dx * 10, 12 + dy * 10}});
            }
            break;
        case Icon::Moon:
            begin({10, 3});
            curve({0, 5}, {0, 21}, {12, 21});
            curve({16.6f, 21}, {20, 18}, {21, 14});
            curve({13, 17}, {7, 10}, {10, 3});
            end(true);
            break;
        case Icon::Copy:
            rect(8, 8, 21, 21, 2.7f);
            begin({16, 5});
            curve({16, 3}, {15, 3}, {13, 3});
            line({5, 3});
            curve({3.8f, 3}, {3, 4}, {3, 5});
            line({3, 13});
            curve({3, 15}, {3, 16}, {5, 16});
            end();
            break;
        case Icon::Edit:
            poly({{3, 21}, {4, 16}, {17, 3}, {21, 7}, {8, 20}}, true);
            poly({{14, 6}, {18, 10}});
            break;
        case Icon::Keyboard:
            rect(2, 5, 22, 19, 2.6f);
            for (int i = 6; i <= 18; i += 4) {
                dot(float(i), 9);
                dot(float(i), 12.5f);
            }
            poly({{9, 16}, {15, 16}});
            break;
        case Icon::History:
            begin({3, 10});
            curve({5, 0}, {21, 0}, {21, 12});
            curve({21, 22}, {8, 24}, {4, 16});
            end();
            poly({{3, 4.5f}, {3, 10}, {8.5f, 10}});
            poly({{12, 7}, {12, 12}, {15.5f, 14.5f}});
            break;
        case Icon::Clear:
            poly({{8, 20}, {3, 15}, {15, 3}, {21, 9}, {10, 20}}, true);
            poly({{8, 10}, {14, 16}});
            poly({{8, 20}, {21, 20}});
            break;
        case Icon::Close:
            poly({{5, 5}, {19, 19}});
            poly({{5, 19}, {19, 5}});
            break;
        case Icon::More:
            dot(4, 12);
            dot(12, 12);
            dot(20, 12);
            break;
        case Icon::Check:
            poly({{3.5f, 12}, {9, 17.5f}, {20.5f, 6}});
            break;
        case Icon::Search:
        case Icon::ZoomIn:
        case Icon::ZoomOut:
            circle(10.5f, 10.5f, 7.5f);
            poly({{16, 16}, {21, 21}});
            if (id != Icon::Search)
                poly({{7.2f, 10.5f}, {13.8f, 10.5f}});
            if (id == Icon::ZoomIn)
                poly({{10.5f, 7.2f}, {10.5f, 13.8f}});
            break;
        case Icon::Grid:
            for (auto x : {3.f, 14.f})
                for (auto y : {3.f, 14.f})
                    rect(x, y, x + 7, y + 7);
            break;
        case Icon::Chart:
            poly({{3, 20}, {21, 20}});
            poly({{5, 15}, {5, 17}});
            poly({{12, 10}, {12, 17}});
            poly({{19, 4}, {19, 17}});
            break;
        case Icon::Text:
            poly({{3, 5}, {21, 5}});
            poly({{3, 10}, {16, 10}});
            poly({{3, 15}, {21, 15}});
            poly({{3, 20}, {13, 20}});
            break;
        case Icon::Web:
            circle(12, 12, 9.5f);
            begin({12, 2.5f});
            curve({6, 6}, {6, 18}, {12, 21.5f});
            curve({18, 18}, {18, 6}, {12, 2.5f});
            end(true);
            poly({{3, 12}, {21, 12}});
            break;
        case Icon::Folder:
        case Icon::Open:
            poly({{3, 19.5f}, {2.5f, 4.5f}, {9, 4.5f}, {11.5f, 7}, {20.5f, 7}, {20.5f, 10}});
            if (id == Icon::Folder)
                poly({{20.5f, 10}, {20.5f, 19.5f}, {3, 19.5f}});
            else
                poly({{3, 19.5f}, {6, 10.5f}, {22, 10.5f}, {19, 19.5f}}, true);
            break;
        case Icon::Cut:
            circle(6.5f, 6.5f, 3.2f);
            circle(6.5f, 17.5f, 3.2f);
            poly({{9, 9}, {21, 20}});
            poly({{9, 15}, {21, 4}});
            break;
        case Icon::SelectAll:
            rect(7.8f, 7.8f, 16.2f, 16.2f, 1);
            for (auto i : {3.f, 21.f})
                for (auto j : {3.f, 21.f})
                    poly({{i, (j == 3 ? 6.f : 18.f)}, {i, j}, {i + (i == 3 ? 3.f : -3.f), j}});
            break;
        case Icon::Info:
            circle(12, 12, 9.3f);
            dot(12, 7.5f);
            poly({{11, 11.5f}, {12, 11.5f}, {12, 16.5f}});
            break;
        case Icon::Undo:
        case Icon::Redo: {
            float d = id == Icon::Undo ? 1.f : -1.f;
            poly({{12 - 3 * d, 3}, {12 - 9 * d, 9}, {12 - 3 * d, 15}});
            begin({12 - 9 * d, 9});
            line({12 + 3 * d, 9});
            curve({12 + 11 * d, 9}, {12 + 11 * d, 20}, {12 + 3 * d, 20});
            line({12 - d, 20});
            end();
            break;
        }
        case Icon::Save:
            poly({{3, 3}, {16, 3}, {21, 8}, {21, 21}, {3, 21}}, true);
            poly({{8, 3}, {8, 9}, {15, 9}, {15, 3}});
            poly({{8, 21}, {8, 14}, {16, 14}, {16, 21}});
            break;
        case Icon::Up:
            poly({{4, 11}, {12, 3}, {20, 11}});
            poly({{12, 4}, {12, 21}});
            break;
        case Icon::Download:
            poly({{12, 3}, {12, 15}});
            poly({{6, 10}, {12, 16}, {18, 10}});
            poly({{3, 15}, {3, 21}, {21, 21}, {21, 15}});
            break;
        case Icon::Document:
            poly({{5, 2.5f}, {14, 2.5f}, {19, 7.5f}, {19, 21.5f}, {5, 21.5f}}, true);
            poly({{14, 3}, {14, 8}, {19, 8}});
            poly({{9, 12}, {15, 12}});
            poly({{9, 16}, {14, 16}});
            break;
        case Icon::Drive:
            rect(2.5f, 12, 21.5f, 20, 2.4f);
            poly({{3, 13}, {6, 4}, {18, 4}, {21, 13}});
            dot(17, 16);
            break;
        case Icon::Next:
            poly({{8.5f, 4}, {16.5f, 12}, {8.5f, 20}});
            break;
        case Icon::Prev:
            poly({{15.5f, 4}, {7.5f, 12}, {15.5f, 20}});
            break;
        case Icon::Lock:
        case Icon::Unlock:
            rect(4.5f, 10.5f, 19.5f, 21, 2.5f);
            poly({{12, 14.5f}, {12, 17}});
            begin({7, 10});
            line({7, 8});
            if (id == Icon::Lock) {
                curve({7, 1}, {17, 1}, {17, 7.5f});
                line({17, 10});
            } else
                curve({7, 2}, {13, 1}, {15.5f, 5});
            end();
            break;
        case Icon::Minimize:
            poly({{4, 12}, {20, 12}});
            break;
        case Icon::Restore:
            rect(3, 8, 16, 21);
            poly({{8, 5}, {8, 3}, {21, 3}, {21, 16}, {19, 16}});
            break;
        case Icon::Maximize:
            rect(4, 4, 20, 20);
            break;
        case Icon::Fit:
            poly({{3, 9}, {3, 4}, {8, 4}});
            poly({{16, 4}, {21, 4}, {21, 9}});
            poly({{3, 15}, {3, 20}, {8, 20}});
            poly({{16, 20}, {21, 20}, {21, 15}});
            rect(7, 8, 17, 16, 1);
            break;
        case Icon::Rotate:
            begin({4, 8});
            curve({8, 0}, {20, 2}, {20, 12});
            end();
            poly({{15, 9}, {20, 13}, {22, 7}});
            rect(3, 11, 13, 21, 1.5f);
            break;
        case Icon::Launch:
            circle(12, 12, 9.25f);
            poly({{10, 8}, {16, 12}, {10, 16}}, true);
            break;
        case Icon::Rectangle:
            rect(2.5f, 4.5f, 21.5f, 19.5f, 2.5f);
            break;
        case Icon::Arrow:
            poly({{4, 20}, {20, 4}});
            poly({{8, 4}, {20, 4}, {20, 16}});
            break;
        case Icon::Type:
            poly({{4, 7}, {4, 4}, {20, 4}, {20, 7}});
            poly({{12, 4}, {12, 20}});
            poly({{8, 20}, {16, 20}});
            break;
        case Icon::Dropper:
            poly({{11, 7}, {4, 14}, {3, 21}, {10, 20}, {17, 13}});
            poly({{9, 5}, {19, 15}});
            begin({12, 8});
            line({16, 4});
            curve({19, 1}, {23, 5}, {20, 8});
            line({16, 12});
            end();
            poly({{6, 16}, {10, 16}});
            break;
        }
    }
};
struct IconSet {
    ComPtr<ID2D1Factory> factory;
    ComPtr<ID2D1StrokeStyle> stroke;
    ComPtr<ID2D1PathGeometry> shapes[Icon::Count];
    ID2D1PathGeometry* get(UINT code) {
        if (!stroke) {
            constexpr auto round = D2D1_CAP_STYLE_ROUND;
            check(factory->CreateStrokeStyle(
                StrokeStyleProperties(round, round, round, D2D1_LINE_JOIN_ROUND), nullptr, 0, &stroke));
        }
        if (!shapes[code]) {
            ComPtr<ID2D1PathGeometry> path;
            check(factory->CreatePathGeometry(&path));
            Path builder;
            check(path->Open(&builder.sink));
            builder.trace(code);
            check(builder.sink->Close());
            shapes[code] = std::move(path);
        }
        return shapes[code].Get();
    }
};
} // namespace
void Canvas::glyph(UINT code, R r, UINT c, float size) {
    if (!code || code >= Icon::Count)
        return;
    // Geometry belongs to its D2D factory, independent of the render target.
    static thread_local IconSet cache;
    ComPtr<ID2D1Factory> factory;
    t->GetFactory(&factory);
    if (cache.factory.Get() != factory.Get()) {
        cache = IconSet{};
        cache.factory = std::move(factory);
    }
    auto shape = cache.get(code);
    Matrix3x2F before;
    t->GetTransform(&before);
    auto scale = size / 24;
    float x = (r.left + r.right - size) / 2, y = (r.top + r.bottom - size) / 2;
    t->SetTransform(Matrix3x2F::Scale(scale, scale) * Matrix3x2F::Translation(x, y) * before);
    if (code == Icon::StarFill)
        t->FillGeometry(shape, color(c));
    t->DrawGeometry(shape, color(c), 2, cache.stroke.Get());
    t->SetTransform(before);
}
