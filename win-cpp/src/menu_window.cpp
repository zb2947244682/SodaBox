#include "menus.h"
#include "tools.h"
#include <shlobj.h>
#include <commctrl.h>
#include <shlwapi.h>
#include <sstream>
namespace menus {
namespace {
struct Manager final : ToolWindow {
    vector<Entry> catalog, rows;
    bool restore = false, descending = false;
    int first = 0, place = 0, category = 0, account = 0, order = 0;
    wstring status;
    Worker scanner;
    unsigned generation = 0;
    bool loading = false;
    static constexpr const wchar_t* places[] = {L"全部位置", L"桌面 / 空白处", L"快捷方式", L"文件",
                                                L"文件夹",   L"磁盘",          L"压缩包"};
    static constexpr const wchar_t* kinds[] = {L"全部类型", L"现代菜单", L"经典命令", L"经典扩展"};
    static constexpr const wchar_t* accounts[] = {L"全部用户范围", L"当前用户", L"所有用户"};
    static int kind(const Entry& e) { return e.modern ? 1 : e.handler ? 3 : 2; }
    static int owner(const Entry& e) { return e.root == HKEY_CURRENT_USER ? 1 : 2; }
    static bool atPlace(const wstring& where, int location) {
        switch (location) {
        case 1:
            return where.contains(L"桌面") || where == L"目录空白处";
        case 2:
            return where.contains(L"快捷方式") || where == L".lnk";
        case 3:
            return where == L"文件" || where == L"文件与目录" || where.starts_with(L".") ||
                   where.contains(L"快捷方式") || atPlace(where, 6);
        case 4:
            return where == L"目录" || where == L"文件夹" || where == L"文件与目录";
        case 5:
            return where == L"磁盘";
        case 6:
            for (auto ext : {L"ZIP", L"7z", L"RAR", L"ISO", L".zip", L".7z", L".iso", L".rar", L".tar", L".gz"})
                if (!_wcsicmp(where.c_str(), ext))
                    return true;
            return false;
        default:
            return true;
        }
    }
    void sortRows() {
        first = 0;
        std::stable_sort(rows.begin(), rows.end(), [&](auto& a, auto& b) {
            int diff = 0;
            if (order == 0 || order == 3)
                diff = kind(a) - kind(b);
            if (order == 2)
                diff = StrCmpLogicalW(a.scope.c_str(), b.scope.c_str());
            if (order == 4)
                diff = owner(a) - owner(b);
            if (!diff)
                diff = StrCmpLogicalW(a.label.c_str(), b.label.c_str());
            if (!diff)
                diff = StrCmpLogicalW(a.scope.c_str(), b.scope.c_str());
            return descending ? diff > 0 : diff < 0;
        });
        redraw();
    }
    void change() override {
        std::wistringstream query(edit ? input() : L"");
        vector<wstring> words;
        for (wstring word; query >> word;)
            words.push_back(word);
        rows.clear();
        for (auto& e : catalog) {
            if (e.hidden != restore || (category && category != kind(e)) ||
                (account && owner(e) != account))
                continue;
            if (!atPlace(e.scope, place) && !std::any_of(e.locations.begin(), e.locations.end(),
                                                         [&](auto& s) { return atPlace(s, place); }))
                continue;
            auto fields = e.label + L" " + e.scope + L" " + kinds[kind(e)] + L" " + accounts[owner(e)] +
                          L" " + e.command + L" " + e.value + L" " + e.path;
            for (auto& location : e.locations)
                fields += L" " + location;
            if (std::all_of(words.begin(), words.end(),
                            [&](auto& term) { return StrStrIW(fields.c_str(), term.c_str()) != nullptr; }))
                rows.push_back(e);
        }
        if (!loading)
            status.clear();
        sortRows();
    }
    void refresh(wstring feedback = {}) {
        catalog.clear();
        rows.clear();
        first = 0;
        auto request = ++generation;
        loading = true;
        status = L"正在扫描…";
        redraw();
        scanner.run([this, request, feedback] {
            vector<Entry> found;
            bool partial = false;
            try {
                for (auto root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE})
                    for (auto& e : scan(root))
                        found.push_back(std::move(e));
                for (auto& e : modern())
                    found.push_back(std::move(e));
            } catch (...) {
                partial = true;
            }
            post([this, request, feedback, partial, found = std::move(found)]() mutable {
                if (request != generation)
                    return;
                catalog = std::move(found);
                loading = false;
                change();
                status = partial ? L"部分菜单扫描失败，请刷新" : feedback;
            });
        });
    }
    template <size_t N> void choose(int& index, const wchar_t* const (&names)[N], const wchar_t* title) {
        vector<Option> options;
        for (int i = 0; i < int(N); i++)
            options.push_back({i + 1, names[i], 0, L"", i == index});
        int picked = popupMenu(h, options, title);
        if (picked && picked != index + 1) {
            index = picked - 1;
            change();
        }
    }
    bool key(UINT k) override {
        if (k == VK_ESCAPE) {
            if (edit && !input().empty())
                SetWindowTextW(edit, L"");
            else
                hide();
            return true;
        }
        if (k == VK_NEXT || k == VK_PRIOR) {
            scroll(k == VK_NEXT ? 8 : -8);
            return true;
        }
        if (k == VK_F5) {
            refresh();
            return true;
        }
        return false;
    }
    void scroll(int delta) {
        first = std::clamp(first + delta, 0, std::max(0, int(rows.size()) - 8));
        redraw();
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_MOUSEWHEEL) {
            scroll(-3 * GET_WHEEL_DELTA_WPARAM(a) / WHEEL_DELTA);
            return 0;
        }
        return ToolWindow::event(m, a, b);
    }
    void action(int id) override {
        if (id == 901 || id == 902) {
            ToolWindow::action(id);
            return;
        }
        if (id == 7) {
            place = place == 1 ? 0 : 1;
            change();
            return;
        }
        if (id == 8) {
            choose(place, places, L"适用位置");
            return;
        }
        if (id == 9) {
            choose(category, kinds, L"菜单类型");
            return;
        }
        if (id == 10) {
            choose(account, accounts, L"用户范围");
            return;
        }
        if (id == 11) {
            place = category = account = order = 0;
            descending = false;
            SetWindowTextW(edit, L"");
            change();
            return;
        }
        if (id >= 12 && id <= 15) {
            int column = id - 11;
            descending = order == column && !descending;
            order = column;
            sortRows();
            return;
        }
        if (id == 1 || id == 2) {
            if (restore != (id == 2)) {
                restore = id == 2;
                change();
            }
            return;
        }
        if (id == 3) {
            refresh();
            return;
        }
        if (id == 4 || id == 5) {
            scroll(id == 4 ? -8 : 8);
            return;
        }
        if (id >= 20000 && id - 20000 < int(rows.size())) {
            auto e = rows[id - 20000];
            confirm(h, e.modern ? e.command + L"\n" + e.value : e.path + L"\n" + e.command, L"关闭", true);
            return;
        }
        if (id >= 1000 && id - 1000 < int(rows.size())) {
            auto& row = rows[id - 1000];
            row.selected = !row.selected;
        }
        if (id == 6) {
            vector<Entry> chosen;
            bool machine = false;
            for (auto& e : rows)
                if (e.selected) {
                    chosen.push_back(e);
                    machine |= e.root == HKEY_LOCAL_MACHINE;
                }
            if (chosen.empty())
                return;
            auto question = wstring(restore ? L"恢复" : L"隐藏") + to_wstring(chosen.size()) +
                            L" 个已选菜单项？\n" +
                            (machine ? L"含影响这台电脑所有用户的项目。" : L"仅影响当前用户。");
            if (!confirm(h, question, restore ? L"恢复" : L"确认清理"))
                return;
            int count = 0;
            for (auto& e : chosen)
                if (menus::change(e))
                    count++;
            if (count)
                SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
            refresh(L"设置成功 " + to_wstring(count) + L" 项，失败 " + to_wstring(chosen.size() - count) +
                    (count == int(chosen.size()) ? L" 项。部分菜单需重新登录后生效。"
                                                 : L" 项。请检查权限或菜单是否已变更。"));
        }
        redraw();
    }
    void paint(Canvas& g) override {
        header(g, Icon::Trash, L"右键菜单清理");
        button(g, 1, box(20, 66, 96, 36), 0, !restore, L"可清理");
        button(g, 2, box(121, 66, 109, 36), Icon::Undo, restore, L"已隐藏");
        g.fill(box(244, 65, 441, 38), pal.panel, 9);
        g.glyph(Icon::Search, box(250, 67, 34, 34), pal.sub);
        bool init = !edit;
        field(box(286, 68, 390, 32), 14);
        if (init) {
            SendMessage(edit, EM_SETCUEBANNER, 0, LPARAM(L"搜索菜单、软件、扩展名或路径，例如 安全卸载"));
            SetFocus(edit);
        }
        button(g, 3, box(694, 66, 106, 36), Icon::Refresh, false, L"刷新");
        button(g, 8, box(20, 110, 157, 34), Icon::Folder, place != 0, places[place]);
        button(g, 9, box(181, 110, 134, 34), Icon::Grid, category != 0, kinds[category]);
        button(g, 10, box(320, 110, 153, 34), Icon::SelectAll, account != 0, accounts[account]);
        button(g, 7, box(482, 110, 111, 34), place == 1 ? Icon::Check : 0, place == 1, L"桌面空白");
        button(g, 11, box(688, 110, 112, 34), Icon::Undo, false, L"重置");
        g.fill(box(20, 154, w - 40, 366), pal.panel, 12);
        auto heading = [&](int column, float x, float width, const wchar_t* name) {
            button(g, 11 + column, box(x, 156, width, 34), 0, order == column,
                   wstring(name) + (order == column ? (descending ? L"  ↓" : L"  ↑") : L""));
        };
        heading(1, 56, 134, L"菜单名称");
        heading(2, 344, 130, L"适用位置");
        heading(3, 494, 106, L"类型");
        heading(4, 601, 123, L"用户范围");
        if (rows.empty())
            g.text(loading   ? L"正在扫描…"
                   : restore ? L"没有匹配的已隐藏菜单，可尝试重置筛选"
                             : L"没有匹配的菜单，可尝试重置筛选",
                   box(32, 240, w - 64, 72), pal.sub, 15, false, true);
        for (int i = first; i < std::min(first + 8, int(rows.size())); i++) {
            auto& e = rows[i];
            float y = 192 + 40.f * (i - first);
            auto r = box(30, y, w - 60, 39);
            buttons.emplace_back(1000 + i, box(30, y, 690, 39));
            if (e.selected || hot == 1000 + i)
                g.fill(r, pal.hover, 7);
            g.stroke(box(40, y + 11, 20, 20), e.selected ? pal.accent : pal.line, 4);
            if (e.selected)
                g.glyph(Icon::Check, box(40, y + 11, 20, 20), pal.accent);
            g.text(e.label, box(72, y, 262, 39), pal.ink, 14, true);
            g.text(e.scope, box(340, y, 138, 39), pal.sub, 13, false, true);
            g.text(kinds[kind(e)], box(494, y, 106, 39), pal.sub, 13, false, true);
            g.text(e.root == HKEY_CURRENT_USER ? L"当前用户" : L"所有用户", box(601, y, 123, 39), pal.sub,
                   13, false, true);
            button(g, 20000 + i, box(735, y + 2, 52, 35), Icon::Info);
        }
        auto n = std::count_if(rows.begin(), rows.end(), [](auto& e) { return e.selected; });
        auto count = std::count_if(rows.begin(), rows.end(), [](auto& e) { return e.modern; });
        g.text(status.empty() ? L"匹配 " + to_wstring(rows.size()) + L" 项    ·    现代 " +
                                    to_wstring(count) + L"    经典 " + to_wstring(rows.size() - count)
                              : status,
               box(24, 524, 404, 34), pal.sub, 13);
        button(g, 4, box(438, 527, 34, 32), Icon::Prev);
        g.text(to_wstring(rows.empty() ? 0 : first + 1) + L" – " +
                   to_wstring(std::min(first + 8, int(rows.size()))) + L" / " + to_wstring(rows.size()),
               box(473, 527, 112, 32), pal.sub, 13, false, true);
        button(g, 5, box(585, 527, 34, 32), Icon::Next);
        g.text(L"更改筛选或搜索会清空勾选。部分现代菜单可能忽略屏蔽设置。", box(24, 560, w - 200, 28),
               pal.sub, 13);
        if (n)
            button(g, 6, box(w - 166, 535, 144, 42), restore ? Icon::Undo : Icon::Trash, false,
                   wstring(restore ? L"恢复所选 " : L"清理所选 ") + to_wstring(n), true);
    }
} manager;
} // namespace
void show() {
    manager.open(22, L"汽水盒子 · 右键菜单清理", 820, 602);
    manager.refresh();
}
void stop() {
    ++manager.generation;
    manager.scanner.finish();
    manager.dispose();
}
} // namespace menus
