#include "snip.h"
#include "edges.h"
#include "selection.h"
#include <optional>
extern ComPtr<IWICImagingFactory> imaging();
void drawMark(Canvas& g, const Mark& m) {
    const auto a = m.a, b = m.b;
    const UINT c = m.color, contrast = c == 0x171927 ? 0xffffff : 0x081327;
    const float size = m.size ? m.size : (m.kind == 3 ? 22.f : 3.f);
    if (m.kind == 1) {
        auto r = bounds(a, b);
        if (width(r) < .5f || height(r) < .5f)
            return;
        auto rect = RoundedRect(r, 1.5f + size * .55f, 1.5f + size * .55f);
        g.t->DrawRoundedRectangle(rect, g.color(contrast, .28f), size + 1.5f);
        g.t->DrawRoundedRectangle(rect, g.color(c), size);
    }
    if (m.kind == 2)
        g.arrow(a, b, c, size);
    if (m.kind == 4) {
        P last = a;
        auto cap = [&](P point) {
            g.t->FillEllipse(D2D1::Ellipse(point, size / 2, size / 2), g.color(c));
        };
        cap(last);
        for (P point : m.trail) {
            g.line(last, point, c, size);
            cap(point);
            last = point;
        }
    }
    if (m.kind == 3) {
        auto mode = g.t->GetTextAntialiasMode();
        g.t->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        float d = std::clamp(size * .045f, 1.f, 2.5f);
        for (P offset : {P{-d, 0}, P{d, 0}, P{0, -d}, P{0, d}})
            g.text(m.text, box(a.x + offset.x, a.y + offset.y, 8000, size * 1.5f), contrast, size, true,
                   false, false, .50f);
        g.text(m.text, box(a.x, a.y, 8000, size * 1.5f), c, size, true);
        g.t->SetTextAntialiasMode(mode);
    }
}
Pic crop(const Pixels& src, RECT r, const vector<Mark>& marks, float dpi) {
    need(r.left >= 0 && r.top >= 0 && r.right > r.left && r.bottom > r.top && r.right <= LONG(src.w) &&
         r.bottom <= LONG(src.h));
    auto p = std::make_shared<Pixels>(r.right - r.left, r.bottom - r.top);
    for (UINT i = 0; i < p->h; i++)
        memcpy(p->data.data() + i * p->w * 4, src.data.data() + ((r.top + i) * src.w + r.left) * 4,
               p->w * 4);
    if (marks.empty())
        return p;
    auto f = imaging();
    ComPtr<IWICBitmap> bmp;
    check(f->CreateBitmapFromMemory(p->w, p->h, GUID_WICPixelFormat32bppPBGRA, p->w * 4,
                                    UINT(p->data.size()), p->data.data(), &bmp));
    ComPtr<ID2D1Factory> fac;
    check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, fac.GetAddressOf()));
    ComPtr<ID2D1RenderTarget> rt;
    check(fac->CreateWicBitmapRenderTarget(
        bmp.Get(),
        RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                               PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96,
                               96),
        &rt));
    Canvas g(rt.Get());
    rt->BeginDraw();
    rt->SetTransform(Matrix3x2F(dpi, 0, 0, dpi, -float(r.left), -float(r.top)));
    for (auto& m : marks)
        drawMark(g, m);
    check(rt->EndDraw());
    rt.Reset();
    check(bmp->CopyPixels(nullptr, p->w * 4, UINT(p->data.size()), p->data.data()));
    return p;
}
static Worker writer;
struct Snip final : Window {
    Pic shot;
    HWND previousWindow{}, previousFocus{};
    ComPtr<ID2D1Bitmap> texture;
    vector<Mark> marks;
    // Keep the original layer index. Drag previews and in-progress edits never
    // mutate the annotation being edited, even when capture is interrupted.
    struct Revision {
        size_t index;
        std::optional<Mark> before, after;
    };
    vector<Revision> undo, redo;
    int textIndex = -1, selectedText = -1, hoverText = -1;
    int gripDrag = 0;
    R initial{}, editor{};
    int wheelDelta = 0;
    bool modal = false;
    int gripAt(P p) const {
        if (choosing || typing || picker || textReady || hit(bar, p))
            return 0;
        if (hit(sel, p) && GetKeyState(VK_SPACE) < 0)
            return selection::Move;
        return selection::handleAt(sel, p);
    }
    void clearMarks() {
        marks.clear();
        undo.clear();
        redo.clear();
        textIndex = selectedText = hoverText = -1;
    }
    void apply(const Revision& change, bool forward) {
        auto it = marks.begin() + change.index;
        auto& from = forward ? change.before : change.after;
        auto& to = forward ? change.after : change.before;
        if (!to)
            marks.erase(it);
        else if (!from)
            marks.insert(it, *to);
        else
            *it = *to;
        selectedText = hoverText = -1;
    }
    void fitText(Mark& mark) const {
        mark.a.x = std::clamp(mark.a.x, sel.left, std::max(sel.left, sel.right - mark.extent));
        mark.a.y = std::clamp(mark.a.y, sel.top, std::max(sel.top, sel.bottom - mark.size * 1.5f));
    }
    void revise(size_t index, std::optional<Mark> next, bool wheel = false) {
        if (next && next->kind == 3) {
            next->extent = textWidth(next->text, next->size, true);
            if (index == marks.size() || marks[index].text != next->text || marks[index].size != next->size)
                fitText(*next);
            if (index < marks.size()) {
                const auto& old = marks[index];
                if (old.a.x == next->a.x && old.a.y == next->a.y && old.text == next->text &&
                    old.size == next->size && old.color == next->color)
                    return;
            }
        }
        if (wheel && !undo.empty() && undo.back().index == index && undo.back().after) {
            undo.back().after = std::move(next);
            marks[index] = *undo.back().after;
        } else {
            std::optional<Mark> prior;
            if (index < marks.size())
                prior = marks[index];
            undo.push_back({index, std::move(prior), std::move(next)});
            apply(undo.back(), true);
        }
        redo.clear();
    }
    void record(Mark m) { revise(marks.size(), std::move(m)); }
    void step(bool forward) {
        auto& from = forward ? redo : undo;
        auto& to = forward ? undo : redo;
        if (from.empty())
            return;
        apply(from.back(), forward);
        to.push_back(std::move(from.back()));
        from.pop_back();
    }
    static R textBounds(const Mark& m) {
        return box(m.a.x - 3, m.a.y - 1, m.extent + 6, m.size * 1.5f + 2);
    }
    int textAt(P p) const {
        if (choosing || typing || picker || !hit(sel, p) || hit(bar, p))
            return -1;
        for (int i = int(marks.size()) - 1; i >= 0; --i)
            if (marks[i].kind == 3 && hit(textBounds(marks[i]), p))
                return i;
        return -1;
    }
    void selectText(int index) {
        selectedText = index;
        tool = 3;
        textReady = false;
        sizes[3] = marks[index].size;
        for (int i = 0; i < 6; ++i)
            if (colors[i] == marks[index].color)
                color = i;
    }
    void cancelDrag() {
        if (gripDrag)
            sel = initial;
        drag = false;
        gripDrag = 0;
        textIndex = -1;
        if (GetCapture() == h)
            ReleaseCapture();
        redraw();
    }
    Mark draft{};
    P start{};
    R sel{}, bar{};
    int tool = 1, color = 0;
    bool rgb = false, picker = false, moved = false, textReady = false;
    POINT cursor{};
    static constexpr int penButton = 18;
    float sizes[5] = {0, 3, 3, 22, 3};
    void locate(POINT pt) {
        cursor = pt;
        if (choosing && !drag) {
            auto r = detectEdges(*shot, pt, windowRegion(h, pt));
            sel = {r.left / dpi, r.top / dpi, r.right / dpi, r.bottom / dpi};
        }
        redraw();
    }
    void textField() {
        auto size = draft.size;
        auto label = edit ? input() : draft.text;
        auto advance = label.empty() ? 0.f : textWidth(label, size, true);
        auto maxWidth = std::min(std::max(1.f, w - 16), std::clamp(advance + size, 110.f, 510.f));
        float ht = size * 1.5f;
        editor = box(std::clamp(draft.a.x, 8.f, std::max(8.f, w - maxWidth - 8)),
                     std::clamp(draft.a.y, 8.f, std::max(8.f, v - ht - 8)), maxWidth, ht);
        // Keep the child field clear of the pointer until the first character.
        if (label.empty() && textIndex < 0) {
            float gap = 6 + GetSystemMetrics(SM_CYDOUBLECLK) / dpi;
            float y = editor.bottom + gap <= v ? editor.top + gap : editor.top - ht - gap;
            editor = box(editor.left, y, maxWidth, ht);
        }
        if (editor.bottom + 6 > bar.top && editor.top - 6 < bar.bottom && editor.left < bar.right &&
            editor.right > bar.left) {
            float y = bar.top >= ht + 16 ? bar.top - ht - 10 : bar.bottom + 10;
            editor = box(editor.left, y, maxWidth, ht);
        }
        field(editor, size);
        redraw();
    }
    void change() override {
        if (typing)
            textField();
    }
    void adjust(int step) {
        if (gripDrag || picker || (drag && textIndex >= 0))
            return;
        auto& size = sizes[tool];
        size = std::clamp(size + step * (tool == 3 ? 2.f : 1.f), tool == 3 ? 10.f : 1.f,
                          tool == 3 ? 96.f : 22.f);
        if (typing || drag) {
            draft.size = size;
            if (typing)
                textField();
        } else if (!marks.empty()) {
            int i = selectedText >= 0 ? selectedText : int(marks.size()) - 1;
            if (marks[i].kind == tool) {
                auto mark = marks[i];
                mark.size = size;
                bool selected = selectedText >= 0;
                revise(i, std::move(mark), true);
                if (selected)
                    selectText(i);
            }
        }
        redraw();
    }
    void copyColor() {
        auto value = colorLabel(sample(*shot, cursor.x, cursor.y), rgb);
        if (publish(h, CF_UNICODETEXT, value.c_str(), (value.size() + 1) * 2))
            hide();
        else
            warn(L"剪贴板正忙，请重试");
    }
    void loupe(Canvas& g) {
        P p{cursor.x / dpi, cursor.y / dpi};
        if (!choosing && hit(bar, p))
            return;
        auto display = selection::monitorBounds(h, p, dpi);
        auto c = sample(*shot, cursor.x, cursor.y);
        float x = p.x + 22, y = p.y + 24;
        if (x + 200 > display.right)
            x = p.x - 214;
        if (y + 174 > display.bottom)
            y = p.y - 190;
        x = std::max(display.left + 4, x);
        y = std::max(display.top + 4, y);
        g.fill(box(x - 2, y + 3, 196, 169), 0, 16, .20f);
        g.fill(box(x, y, 192, 166), 0x131927, 14, .98f);
        g.stroke(box(x, y, 192, 166), 0x465068, 14);
        R view = box(x + 11, y + 10, 170, 90);
        g.fill(view, 0x1c2434);
        int ox = cursor.x - 8, oy = cursor.y - 4;
        R src{float(std::max(0, ox)), float(std::max(0, oy)), float(std::min(int(shot->w), ox + 17)),
              float(std::min(int(shot->h), oy + 9))};
        if (width(src) > 0 && height(src) > 0) {
            auto dst = box(view.left + (src.left - ox) * 10, view.top + (src.top - oy) * 10,
                           width(src) * 10, height(src) * 10);
            g.t->DrawBitmap(texture.Get(), dst, 1, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR, src);
        }
        g.fill(box(x + 91, y + 10, 10, 90), 0x5965e8, 0, .15f);
        g.fill(box(x + 11, y + 50, 170, 10), 0x5965e8, 0, .15f);
        auto centerCell = box(x + 91, y + 50, 10, 10);
        g.fill(centerCell, c);
        g.stroke(centerCell, 0x111827, 0, 3);
        g.stroke(centerCell, 0xffffff, 0, 1.4f);
        g.fill(box(x + 12, y + 111, 18, 18), c, 5);
        g.stroke(box(x + 12, y + 111, 18, 18), 0xd3dcea, 5);
        g.text(colorLabel(c, rgb), box(x + 40, y + 104, 148, 32), 0xffffff, 15, true);
        g.text(L"C 复制颜色    ·    Shift 切换格式", box(x, y + 133, 192, 24), 0xcbd5ec, 11, false, true);
    }
    bool choosing = true, drag = false, typing = false;
    static constexpr UINT colors[] = {0xff495b, 0xffbb29, 0x14c990, 0x388aff, 0xffffff, 0x171927};
    void show() {
        if (shot) {
            if (!modal)
                hide();
            return;
        }
        int x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN),
            cx = GetSystemMetrics(SM_CXVIRTUALSCREEN), cy = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        // Freeze the desktop while the original windows, focus and notices are intact.
        auto frozen = screen({x, y, x + cx, y + cy});
        create(L"汽水盒子 · 截图", WS_POPUP | WS_CLIPCHILDREN, WS_EX_TOPMOST | WS_EX_TOOLWINDOW);
        begin(std::move(frozen), x, y);
    }
    void begin(Pic p, int x, int y) {
        int cx = p->w, cy = p->h;
        need(SetWindowPos(h, HWND_TOPMOST, x, y, cx, cy, SWP_NOACTIVATE) != 0);
        shot = p;
        dpi = GetDpiForWindow(h) / 96.f;
        sel = bar = {};
        choosing = true;
        gripDrag = 0;
        textReady = false;
        wheelDelta = 0;
        tool = 1;
        picker = false;
        POINT pt{};
        GetCursorPos(&pt);
        ScreenToClient(h, &pt);
        locate(pt);
        DWM_WINDOW_CORNER_PREFERENCE pref = DWMWCP_DONOTROUND;
        DwmSetWindowAttribute(h, DWMWA_WINDOW_CORNER_PREFERENCE, &pref, sizeof(pref));
        previousWindow = GetActiveWindow();
        previousFocus = GetFocus();
        snipOverlay = h;
        present();
        fade = 1;
        KillTimer(h, 44);
    }
    void drop() override { texture.Reset(); }
    void hide() override {
        typing = false;
        if (GetCapture() == h)
            ReleaseCapture();
        if (edit) {
            ShowWindow(edit, SW_HIDE);
            SetWindowText(edit, L"");
        }
        bool restore = snipOverlay == h && GetActiveWindow() == h;
        Window::hide();
        if (snipOverlay == h)
            snipOverlay = nullptr;
        if (restore && IsWindowVisible(previousWindow) && IsWindowEnabled(previousWindow)) {
            SetActiveWindow(previousWindow);
            if (IsWindowVisible(previousFocus) && GetAncestor(previousFocus, GA_ROOT) == previousWindow)
                SetFocus(previousFocus);
        }
        previousWindow = previousFocus = nullptr;
        shot.reset();
        clearMarks();
        gripDrag = 0;
        drag = false;
        draft = {};
    }
    RECT region() const {
        return {lround(sel.left * dpi), lround(sel.top * dpi), lround(sel.right * dpi),
                lround(sel.bottom * dpi)};
    }
    void editText(int index, P point) {
        if (index >= 0) {
            selectText(index);
            draft = marks[index];
        } else
            draft = {3, point, point, colors[color], {}, sizes[3]};
        textReady = false;
        selectedText = hoverText = -1;
        textIndex = index;
        typing = true;
        textField();
        SetWindowText(edit, draft.text.c_str());
        SetFocus(edit);
    }
    void commit(bool accept = true) {
        if (!typing)
            return;
        typing = false;
        textReady = tool == 3;
        if (accept) {
            draft.text = input();
            if (!draft.text.empty())
                revise(textIndex < 0 ? marks.size() : size_t(textIndex), draft);
            else if (textIndex >= 0)
                revise(textIndex, std::nullopt);
        }
        textIndex = -1;
        ShowWindow(edit, SW_HIDE);
        SetWindowText(edit, L"");
        SetFocus(h);
        redraw();
    }
    void action(int id) override {
        if (id == 9) {
            hide();
            return;
        }
        if (id >= 10 && id < 16) {
            color = id - 10;
            picker = false;
            if (typing)
                draft.color = colors[color];
            else if (selectedText >= 0) {
                int index = selectedText;
                auto mark = marks[index];
                mark.color = colors[color];
                revise(index, std::move(mark));
                selectText(index);
            }
            redraw();
            return;
        }
        commit();
        selectedText = hoverText = -1;
        if ((id >= 1 && id <= 3) || id == penButton) {
            tool = id == penButton ? 4 : id;
            picker = false;
            textReady = id == 3;
        }
        if (id == 8)
            picker = !picker;
        if (id == 16) {
            rgb = !rgb;
            picker = true;
        }
        if (id == 4 || id == 17)
            step(id == 17);
        if (id == 5) {
            clearMarks();
            textReady = false;
            tool = 1;
            choosing = true;
            sel = bar = {};
            picker = false;
            locate(cursor);
        }
        if ((id == 6 || id == 7) && !choosing && shot) {
            modal = true;
            Finally restoreModal{[this] { modal = false; }};
            auto path = id == 6 ? saveImageAs(h) : fs::path{};
            if (!shot || (id == 6 && path.empty()))
                return;
            auto image = crop(*shot, region(), marks, dpi);
            if (id == 6)
                writer.run([image, path] { saveFile(path, png(*image)); });
            else {
                auto data = dib(*image);
                if (!publish(h, CF_DIB, data.data(), data.size())) {
                    warn(L"剪贴板被占用，请重试。");
                    return;
                }
            }
            hide();
            return;
        }
        redraw();
    }
    bool key(UINT k) override {
        if (k == VK_ESCAPE) {
            if (typing)
                commit(false);
            else if (drag)
                cancelDrag();
            else
                hide();
            return true;
        }
        if (drag)
            return true;
        if (GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0) {
            if (k >= VK_NUMPAD1 && k <= VK_NUMPAD4)
                k = '1' + (k - VK_NUMPAD1);
            if (k >= '1' && k <= '4') {
                action(k == '3' ? penButton : k == '4' ? 3 : int(k - '0'));
                return true;
            }
            if (k == 'S' && !choosing) {
                action(6);
                return true;
            }
        }
        if (k == VK_RETURN) {
            if (typing) {
                commit();
            } else
                action(7);
            return true;
        }
        if (typing)
            return false;
        if (selectedText >= 0 && k == VK_F2) {
            editText(selectedText, {});
            return true;
        }
        if (selectedText >= 0 && k == VK_DELETE) {
            revise(selectedText, std::nullopt);
            redraw();
            return true;
        }
        if (GetKeyState(VK_CONTROL) < 0) {
            if (k == 'Z')
                action(GetKeyState(VK_SHIFT) < 0 ? 17 : 4);
            else if (k == 'Y')
                action(17);
            else if (k == 'C')
                action(7);
            else
                return false;
            return true;
        }
        if (k == 'C' && shot) {
            copyColor();
            return true;
        }
        if (k == VK_SHIFT && (choosing || picker)) {
            rgb = !rgb;
            redraw();
            return true;
        }
        return false;
    }
    const wchar_t* hint(int id) const override {
        if (id == penButton)
            return L"画笔  Ctrl + 3  ·  滚轮调线宽";
        if (id == 17)
            return L"重做  Ctrl + Y";
        if (id == 8)
            return L"取色器  C 复制";
        if (id == 16)
            return L"切换格式  Shift";
        static constexpr const wchar_t* labels[] = {nullptr,
                                                    L"矩形框选  Ctrl + 1  ·  滚轮调线宽",
                                                    L"箭头  Ctrl + 2  ·  滚轮调大小",
                                                    L"文字  Ctrl + 4  ·  双击编辑",
                                                    L"撤销  Ctrl + Z",
                                                    L"重新选区",
                                                    L"保存 PNG  Ctrl + S",
                                                    L"复制并完成  Enter",
                                                    nullptr,
                                                    L"取消  Esc",
                                                    L"珊瑚红",
                                                    L"琥珀黄",
                                                    L"薄荷绿",
                                                    L"湖蓝",
                                                    L"白色",
                                                    L"黑色"};
        return id > 0 && id < 16 ? labels[id] : nullptr;
    }
    void toolbar(Canvas& g) {
        auto display = selection::monitorBounds(h, {sel.right - 1 / dpi, sel.bottom - 1 / dpi}, dpi);
        bar = selection::toolbarRect(sel, display);
        bool compact = height(bar) > 60;
        auto x = bar.left, y = bar.top;
        for (int i = 5; i >= 1; --i)
            g.fill(box(x - i, y + 3 - i, width(bar) + i * 2, height(bar) + i * 2), 0x030816, 14.f + i,
                   .042f);
        g.fill(bar, pal.panel, 14);
        g.stroke(bar, pal.line, 14);
        float left = x + (compact ? 28.f : 10.f), top = y + 9;
        auto divider = [&] {
            g.fill(box(left + 6, top + 7, 1, 22), pal.line);
            left += 14;
        };
        auto item = [&](int id, UINT icon, bool active = false, bool enabled = true) {
            R r = box(left, top, 32, 36);
            if (enabled)
                button(g, id, r, icon, active);
            else {
                g.glyph(icon, r, pal.sub);
                g.fill(r, pal.panel, 0, .56f);
            }
            left += 34;
        };
        item(1, Icon::Rectangle, !picker && tool == 1);
        item(2, Icon::Arrow, !picker && tool == 2);
        item(penButton, Icon::Edit, !picker && tool == 4);
        item(3, Icon::Type, !picker && tool == 3);
        divider();
        for (int i = 0; i < 6; i++, left += 26) {
            R dot = box(left + 4, top + 9, 18, 18);
            g.fill(dot, colors[i], 9);
            g.stroke(dot, pal.line, 9);
            if (i == color || hot == 10 + i)
                g.stroke(box(left + 1, top + 6, 24, 24), i == color ? pal.accent : pal.sub, 12, 1.6f);
            if (i == color) {
                UINT ink = i == 4 || i == 1 ? 0x13213a : 0xffffff;
                g.glyph(Icon::Check, dot, ink, 14);
            }
            buttons.emplace_back(i + 10, box(left, top, 26, 36));
        }
        if (compact) {
            left = x + 10;
            top += 42;
        } else
            divider();
        item(8, Icon::Dropper, picker);
        button(g, 16, box(left, top, 44, 36), 0, picker, rgb ? L"RGB" : L"HEX");
        left += 44;
        divider();
        item(4, Icon::Undo, false, !marks.empty() || typing);
        item(17, Icon::Redo, false, !redo.empty() && !typing);
        item(5, Icon::Refresh);
        item(6, Icon::Save);
        item(9, Icon::Close);
        button(g, 7, box(left + 2, top, bar.right - left - 11, 36), Icon::Check, false, L"完成", true);
    }
    void frame(Canvas& g) {
        constexpr UINT accent = 0x42d4eb;
        g.stroke(sel, 0x10293b, 0, 2.5f);
        g.stroke(sel, accent, 0, 1.5f);
        if (!choosing && !drag && !picker) {
            for (int grip : selection::grips) {
                P p = selection::anchor(sel, grip);
                R dot = box(p.x - 3.5f, p.y - 3.5f, 7, 7);
                g.fill(dot, 0xffffff, 2);
                g.stroke(dot, 0x128dab, 2, 1.3f);
            }
        }
        RECT r = region();
        auto display = selection::monitorBounds(h, {sel.left, sel.top}, dpi);
        auto text = to_wstring(r.right - r.left) + L" × " + to_wstring(r.bottom - r.top) + L" px";
        bool style = !choosing && !picker && !gripDrag;
        bool textHint = style && (typing || selectedText >= 0 || hoverText >= 0);
        float len = textHint ? 366.f : style ? 230.f : 132.f;
        float x =
            std::clamp(sel.left, display.left + 6, std::max(display.left + 6, display.right - len - 6));
        float y = sel.top - display.top >= 40 ? sel.top - 38 : sel.top + 10;
        if (!choosing && !drag && y < bar.bottom && y + 28 > bar.top && x < bar.right && x + len > bar.left)
            y = sel.top + 10;
        y = std::min(y, display.bottom - 34);
        g.fill(box(x, y, len, 28), 0x0f172a, 8, .94f);
        g.text(text, box(x, y, 132, 28), 0xffffff, 12, true, true);
        if (style) {
            g.fill(box(x + 131, y + 7, 1, 14), 0x47516a);
            g.fill(box(x + 144, y + 9, 10, 10), colors[color], 5);
            g.text(wstring(tool == 3 ? L"字号 " : L"线宽 ") + to_wstring(int(sizes[tool])),
                   box(x + 162, y, 67, 28), 0xe1e9fa, 12);
            if (textHint)
                g.text(typing ? L"单击空白处结束编辑" : L"拖动移位  ·  双击编辑", box(x + 222, y, 140, 28),
                       0xa9eaff, 12);
        }
    }
    void paint(Canvas& g) override {
        if (!shot)
            return;
        g.bitmap(*shot, texture, box(0, 0, w, v));
        auto shade = [&](R r) { g.fill(r, 0x091024, 0, .48f); };
        shade({0, 0, w, sel.top});
        shade({0, sel.bottom, w, v});
        shade({0, sel.top, sel.left, sel.bottom});
        shade({sel.right, sel.top, w, sel.bottom});
        g.t->PushAxisAlignedClip(sel, D2D1_ANTIALIAS_MODE_ALIASED);
        for (int i = 0; i < int(marks.size()); ++i) {
            if (typing && i == textIndex)
                continue;
            auto& mark = drag && i == textIndex ? draft : marks[i];
            drawMark(g, mark);
        }
        int guide = textIndex >= 0 ? textIndex : hoverText >= 0 ? hoverText : selectedText;
        if (!typing && !picker && guide >= 0 && (!drag || textIndex >= 0)) {
            auto r = textBounds(drag ? draft : marks[guide]);
            g.stroke(r, 0x10293b, 3, 2.5f);
            g.stroke(r, 0x69e1f5, 3, 1.25f);
        }
        if (!choosing && drag && moved && !gripDrag && textIndex < 0)
            drawMark(g, draft);
        g.t->PopAxisAlignedClip();
        if (!choosing && !drag)
            toolbar(g);
        frame(g);
        if (typing) {
            g.fill(box(editor.left - 6, editor.top - 5, width(editor) + 12, height(editor) + 10), pal.panel,
                   7);
            g.stroke(box(editor.left - 6, editor.top - 5, width(editor) + 12, height(editor) + 10),
                     colors[color], 7, 2);
        }
        if ((choosing || picker) && !drag)
            loupe(g);
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        P p{GET_X_LPARAM(b) / dpi, GET_Y_LPARAM(b) / dpi};
        if (m == WM_DISPLAYCHANGE && shot) {
            hide();
            return 0;
        }
        if (m == WM_DPICHANGED)
            return 0;
        if (m == WM_SETCURSOR && LOWORD(b) == HTCLIENT) {
            POINT pt{};
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            P local{pt.x / dpi, pt.y / dpi};
            int edge = gripDrag ? gripDrag : gripAt(local);
            bool overText = (drag && textIndex >= 0) || (!drag && !edge && textAt(local) >= 0);
            SetCursor(LoadCursor(nullptr, hot         ? IDC_HAND
                                          : overText  ? IDC_SIZEALL
                                          : textReady ? IDC_IBEAM
                                                      : selection::pointer(edge)));
            return TRUE;
        }
        if (m == WM_RBUTTONDOWN && shot) {
            if (drag)
                cancelDrag();
            else if (typing)
                commit(false);
            else if (choosing)
                hide();
            else if (picker)
                action(8);
            else if (!marks.empty())
                action(4);
            else
                action(5);
            return 0;
        }
        if (m == WM_KEYDOWN && a == VK_SHIFT && (b & (1LL << 30)))
            return 0;
        if (m == WM_MOUSEMOVE && shot && !drag) {
            cursor = {GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            int index = gripAt(p) ? -1 : textAt(p);
            if (index != hoverText) {
                hoverText = index;
                redraw();
            }
            if (choosing || picker)
                locate(cursor);
        }
        if (m == WM_MOUSELEAVE)
            hoverText = -1;
        if (m == WM_MOUSEWHEEL && shot && !choosing) {
            wheelDelta += GET_WHEEL_DELTA_WPARAM(a);
            int ticks = wheelDelta / WHEEL_DELTA;
            wheelDelta %= WHEEL_DELTA;
            if (ticks)
                adjust(ticks);
            return 0;
        }
        if ((m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK) && shot && (choosing || !hit(bar, p))) {
            // A new empty field can be the first click of a double-click.
            if (typing && m == WM_LBUTTONDBLCLK && textIndex < 0 && input().empty() && hit(sel, p)) {
                action(7);
                return 0;
            }
            if (typing) {
                commit();
                return 0;
            }
            locate({GET_X_LPARAM(b), GET_Y_LPARAM(b)});
            selectedText = hoverText = -1;
            if ((gripDrag = gripAt(p)) != 0) {
                initial = sel;
                start = p;
                drag = true;
                hot = 0;
                SetCapture(h);
                redraw();
                return 0;
            }
            if (!choosing && !hit(sel, p))
                return 0;
            if (picker) {
                if (m == WM_LBUTTONDBLCLK)
                    copyColor();
                return 0;
            }
            start = p;
            moved = false;
            int index = textAt(p);
            if (!choosing && m == WM_LBUTTONDBLCLK) {
                if (index >= 0)
                    editText(index, p);
                else
                    action(7);
                return 0;
            }
            if (index >= 0) {
                selectText(index);
                textIndex = index;
                draft = marks[index];
            } else if (!choosing && tool == 3 && textReady) {
                editText(-1, p);
                return 0;
            } else {
                if (!choosing && tool == 3)
                    tool = 1;
                draft = {tool, p, p, colors[color], {}, sizes[tool]};
            }
            drag = true;
            hot = 0;
            SetCapture(h);
            redraw();
            return 0;
        }
        if (drag && (m == WM_MOUSEMOVE || m == WM_LBUTTONUP)) {
            p = {std::clamp(p.x, 0.f, w), std::clamp(p.y, 0.f, v)};
            if (gripDrag) {
                sel = selection::resize(initial, gripDrag, {p.x - start.x, p.y - start.y}, w, v, 6 / dpi);
                if (m == WM_LBUTTONUP) {
                    drag = false;
                    gripDrag = 0;
                    ReleaseCapture();
                }
                redraw();
                return 0;
            }
            moved = moved || fabsf(p.x - start.x) >= 3 || fabsf(p.y - start.y) >= 3;
            if (textIndex >= 0) {
                const auto& original = marks[textIndex];
                if (moved) {
                    draft.a = {original.a.x + p.x - start.x, original.a.y + p.y - start.y};
                    fitText(draft);
                }
                if (m == WM_LBUTTONUP) {
                    drag = false;
                    int index = std::exchange(textIndex, -1);
                    ReleaseCapture();
                    if (moved)
                        revise(index, draft);
                    selectText(index);
                }
                redraw();
                return 0;
            }
            if (choosing && moved)
                sel = bounds(start, p);
            else if (!choosing && tool == 4) {
                if (p.x != draft.b.x || p.y != draft.b.y) {
                    draft.trail.push_back(p);
                    draft.b = p;
                }
            } else
                draft.b = GetKeyState(VK_SHIFT) < 0 ? selection::constrained(start, p, tool) : p;
            if (m == WM_LBUTTONUP) {
                drag = false;
                ReleaseCapture();
                if (choosing) {
                    auto r = region();
                    if (r.right > r.left && r.bottom > r.top)
                        choosing = false;
                } else if (moved)
                    record(std::move(draft));
            }
            redraw();
            return 0;
        }
        if (m == WM_CAPTURECHANGED && drag)
            cancelDrag();
        return Window::event(m, a, b);
    }
};
static Snip snip;
void snipShow() {
    snip.show();
}
extern void stopHistory();
extern void stopViewer();
void shutdownModules() {
    stopHistory();
    stopViewer();
    if (snip.h)
        snip.hide();
    writer.finish();
    snip.dispose();
}
