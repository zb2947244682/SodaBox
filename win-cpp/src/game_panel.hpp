#pragma once
#include "cheats.h"
namespace cheats {
struct GamePanel : Panel {
    Channel& channel;
    wstring note;
    int offset{}, total{}, rows{};
    float split{};
    explicit GamePanel(Channel& c) : channel(c) {}
    virtual void command(int id) = 0;
    bool key(UINT k) override {
        if (k == VK_ESCAPE) {
            hide();
            return true;
        }
        return false;
    }
    void scroll(int delta) {
        offset = std::clamp(offset + delta, 0, std::max(0, total - rows));
        redraw();
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_MOUSEWHEEL) {
            scroll(GET_WHEEL_DELTA_WPARAM(a) > 0 ? -3 : 3);
            return 0;
        }
        return Panel::event(m, a, b);
    }
    void action(int id) override {
        try {
            if (id == 901 || id == 904) {
                hide();
                return;
            }
            if (id == 902 || id == 903) {
                scroll(id == 902 ? -rows : rows);
                return;
            }
            command(id);
        } catch (const wchar_t* why) {
            confirm(h, why, L"知道了", true);
        } catch (...) {
            confirm(h, L"操作失败，请检查文件内容及存档目录权限。", L"知道了", true);
        }
        redraw();
    }
    void heading(Canvas& g, UINT icon, const wstring& title, const wstring& game) {
        g.fill(box(0, 0, w, 58), pal.panel);
        g.glyph(icon, box(15, 10, 38, 38), pal.accent);
        g.text(title, box(58, 0, 86, 58), pal.ink, 18, true);
        g.text(game, box(146, 0, w - 212, 58), pal.sub, 13);
        button(g, 901, box(w - 53, 10, 38, 38), Icon::Close);
        g.text(note, box(22, v - 52, w - 155, 48), pal.sub, 13, false, false, true);
        button(g, 904, box(w - 119, v - 45, 101, 34), Icon::Prev, false, L"返回游戏");
    }
    template <class Label>
    void list(Canvas& g, float top, int count, int selected, const wstring& title, const wstring& empty,
              Label label) {
        split = std::clamp(w * .34f, 206.f, 290.f);
        total = count;
        auto bottom = v - 56;
        rows = std::max(1, int((bottom - top - 54) / 38));
        offset = std::clamp(offset, 0, std::max(0, total - rows));
        g.fill(box(18, top, split - 18, bottom - top), pal.panel, 12);
        g.text(title, box(33, top + 6, split - 120, 36), pal.ink, 14, true);
        if (total > rows) {
            button(g, 902, box(split - 77, top + 8, 30, 30), Icon::Prev);
            button(g, 903, box(split - 41, top + 8, 30, 30), Icon::Next);
        } else
            g.text(to_wstring(count), box(split - 50, top + 6, 38, 36), pal.sub, 13, false, true);
        if (!count) {
            float mid = (top + bottom) / 2;
            g.glyph(Icon::Document, box(18, mid - 30, split - 18, 32), pal.sub, 25);
            g.text(empty, box(28, mid + 4, split - 38, 48), pal.sub, 13, false, true, true);
        }
        for (int i = offset; i < std::min(total, offset + rows); i++) {
            auto r = box(26, top + 46 + 38.f * (i - offset), split - 34, 35);
            buttons.emplace_back(1000 + i, r);
            if (i == selected || hot == 1000 + i)
                g.fill(r, i == selected ? pal.soft : pal.hover, 8);
            g.text(label(i), box(r.left + 9, r.top, width(r) - 18, 35),
                   i == selected ? pal.accent : pal.ink, 13, i == selected);
        }
        g.fill(box(split + 14, top, w - split - 32, bottom - top), pal.panel, 12);
    }
    void outline(Canvas& g, R r, HWND handle) {
        g.stroke(r, handle && GetFocus() == handle ? pal.accent : pal.line, 8);
    }
    void nameField(Canvas& g, R r, const wstring& initial, unsigned limit) {
        bool first = !edit;
        field(box(r.left + 10, r.top + 4, width(r) - 20, height(r) - 8));
        if (first) {
            SendMessage(edit, EM_SETLIMITTEXT, limit, 0);
            SetWindowText(edit, initial.c_str());
        }
        outline(g, r, edit);
    }
};
} // namespace cheats
