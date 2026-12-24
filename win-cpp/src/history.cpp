#include "bindings.h"
#include "md_share.h"
#include "store.h"
#include <shlobj.h>
#include <commctrl.h>
#include <shlobj_core.h>
static UINT htmlFormat() {
    static UINT fmt = RegisterClipboardFormat(L"HTML Format");
    return fmt;
}
void collect(bool favorite);
static bool restore(HWND h, const Store::Content& c, const Bytes& image) {
    if (c.kind == 4)
        return !c.payload.empty() && publish(h, CF_HDROP, c.payload.data(), c.payload.size());
    if (!image.empty())
        return publish(h, CF_DIB, image.data(), image.size());
    if (!publish(h, CF_UNICODETEXT, c.first.c_str(), (c.first.size() + 1) * 2))
        return false;
    if (c.kind == 2 && !c.payload.empty() && OpenClipboard(h)) {
        Finally close{[] { CloseClipboard(); }};
        if (GetClipboardOwner() == h) {
            auto mem = GlobalAlloc(GMEM_MOVEABLE, c.payload.size());
            if (mem) {
                auto dst = GlobalLock(mem);
                if (dst) {
                    memcpy(dst, c.payload.data(), c.payload.size());
                    GlobalUnlock(mem);
                }
                if (!dst || !SetClipboardData(htmlFormat(), mem))
                    GlobalFree(mem);
            }
        }
    }
    return true;
}
extern fs::path dataDir();
static Store store;
static Worker storage;
static Store& db() {
    static auto path = dataDir() / L"history.db";
    store.open(path);
    return store;
}
static int64_t slots[10]{};
static void applySlots(const vector<std::pair<int, int64_t>>& bindings) {
    int64_t next[10]{};
    for (auto [i, id] : bindings)
        next[i] = id;
    for (int i = 1; i <= 9; i++) {
        if (slots[i] && !next[i])
            UnregisterHotKey(hub, 100 + i);
        if (!slots[i] && next[i] &&
            !RegisterHotKey(hub, 100 + i, MOD_NOREPEAT | MOD_CONTROL | MOD_ALT, '0' + i)) {
            warn(L"快捷粘贴组合键已被其他应用占用。");
            continue;
        }
        slots[i] = next[i];
    }
}
static void syncSlots() {
    post([values = db().bindings()] { applySlots(values); });
}
void loadSlots() {
    if (fs::exists(dataDir() / L"history.db"))
        storage.run(syncSlots);
}
// UI thread token. A pending read may finish after Ctrl+F9 or a newer paste.
static unsigned restoreGeneration{};
static bool savePending{};
static int readRetries{};
static HWND pendingTarget{};
static DWORD sequence{};
static int attempts{};
static void paste(HWND dest) {
    if (!IsWindow(dest) || !SetForegroundWindow(dest) || GetForegroundWindow() != dest) {
        warn(L"已复制，目标窗口无法激活，请手动粘贴。");
        return;
    }
    for (int key : {VK_CONTROL, VK_SHIFT, VK_MENU, VK_LWIN, VK_RWIN})
        if (GetAsyncKeyState(key) & 0x8000) {
            if (++attempts <= 30) {
                pendingTarget = dest;
                sequence = GetClipboardSequenceNumber();
                SetTimer(hub, 111, 20, [](HWND hwnd, UINT, UINT_PTR id, DWORD) {
                    KillTimer(hwnd, id);
                    if (sequence == GetClipboardSequenceNumber() && pendingTarget == GetForegroundWindow())
                        paste(pendingTarget);
                });
                return;
            }
            GUITHREADINFO info{sizeof(info)};
            if (GetGUIThreadInfo(GetWindowThreadProcessId(dest, nullptr), &info) && info.hwndFocus)
                PostMessage(info.hwndFocus, WM_PASTE, 0, 0);
            return;
        }
    INPUT keys[4]{};
    int i = 0;
    for (int vk : {VK_CONTROL, int('V'), int('V'), VK_CONTROL}) {
        keys[i].type = INPUT_KEYBOARD;
        keys[i].ki.wVk = WORD(vk);
        keys[i].ki.wScan = WORD(MapVirtualKey(vk, MAPVK_VK_TO_VSC));
        if (i >= 2)
            keys[i].ki.dwFlags = KEYEVENTF_KEYUP;
        i++;
    }
    if (SendInput(4, keys, sizeof(INPUT)) != 4)
        warn(L"内容已复制，请手动粘贴。");
}
struct History final : Window {
    vector<Row> rows;
    int selected = 0, first = 0, visible = 6;
    HWND dest{};
    unsigned epoch = 0;
    bool favorites = false, menuOpen = false, loading = false;
    int wheel = 0;
    wstring status;
    void feedback(wstring text) {
        if (!h || !IsWindowVisible(h))
            return;
        status = std::move(text);
        SetTimer(h, 46, 1650, nullptr);
        redraw();
    }
    int filter = 0, limit = 200;
    int64_t naming = 0;
    wstring previous;
    void show(bool fav = false) {
        bool open = h && IsWindowVisible(h);
        if (open && favorites == fav) {
            dismiss();
            return;
        }
        status.clear();
        wheel = 0;
        favorites = fav;
        filter = 0;
        naming = 0;
        rows.clear();
        create(L"汽水盒子 · 剪贴板", WS_POPUP | WS_CLIPCHILDREN, WS_EX_TOOLWINDOW | WS_EX_TOPMOST);
        HWND fg = GetForegroundWindow();
        if (!open && fg != h)
            dest = fg;
        if (!open) {
            POINT pt;
            GetCursorPos(&pt);
            MONITORINFO mi{sizeof(mi)};
            auto monitor = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
            GetMonitorInfo(monitor, &mi);
            auto r = mi.rcWork;
            SetWindowPos(h, HWND_TOPMOST, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
            dpi = GetDpiForWindow(h) / 96.f;
            LONG x = std::min(LONG(568 * dpi), r.right - r.left),
                 y = std::min(LONG(638 * dpi), r.bottom - r.top);
            SetWindowPos(h, HWND_TOPMOST, r.left + (r.right - r.left - x) / 2,
                         r.top + (r.bottom - r.top - y) / 2, x, y, SWP_NOACTIVATE);
            DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
            DwmSetWindowAttribute(h, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
            field(box(57, 75, x / dpi - 90, 24));
        }
        SendMessage(edit, EM_SETCUEBANNER, TRUE, LPARAM(L"搜索标题、内容或文件路径"));
        SetWindowText(edit, L"");
        selected = first = 0;
        if (!open)
            present();
        else {
            dismissTooltip();
            hot = down = 0;
            buttons.clear();
            redraw();
        }
        SetFocus(edit);
        refresh();
    }
    void dismiss() {
        auto original = dest;
        hide();
        if (IsWindow(original) && !IsIconic(original))
            SetForegroundWindow(original);
    }
    void hide() override {
        naming = 0;
        ++epoch;
        KillTimer(h, 46);
        loading = false;
        status.clear();
        previous.clear();
        Window::hide();
        if (edit)
            SetWindowText(edit, L"");
        KillTimer(h, 2);
        rows.clear();
    }
    void drop() override {
        for (auto& r : rows)
            r.bitmap.Reset();
    }
    void refresh() {
        if (naming || !h || !IsWindowVisible(h))
            return;
        KillTimer(h, 2);
        loading = true;
        storage.run([this, s = input(), kind = filter, fav = favorites, ticket = ++epoch] {
            try {
                auto data = db().find(s, kind, fav);
                auto cap = db().cap();
                post([this, ticket, cap, data = std::move(data)]() mutable {
                    if (ticket == epoch) {
                        loading = false;
                        limit = cap;
                        rows = std::move(data);
                        select(selected);
                    }
                });
            } catch (...) {
                post([this, ticket] {
                    if (ticket == epoch) {
                        loading = false;
                        feedback(L"历史记录读取失败");
                    }
                });
            }
        });
    }
    void change() override {
        if (naming || !IsWindowVisible(h))
            return;
        selected = first = 0;
        rows.clear();
        loading = true;
        redraw();
        ++epoch;
        SetTimer(h, 2, 100, nullptr);
    }
    void select(int i) {
        selected = std::clamp(i, 0, std::max(0, int(rows.size()) - 1));
        first = std::clamp(first, std::max(0, selected - visible + 1), selected);
        redraw();
    }
    void take(bool copyOnly = false) {
        if (selected >= int(rows.size()))
            return;
        auto id = rows[selected].id;
        auto prev = dest;
        hide();
        retrieve(id, prev, copyOnly);
    }
    void retrieve(int64_t id, HWND prev, bool copyOnly) {
        KillTimer(hub, 111);
        pendingTarget = nullptr;
        storage.run([id, prev, copyOnly, owner = hub, request = ++restoreGeneration] {
            auto content = db().read(id);
            Bytes data;
            if (content.second) {
                data = dib(*content.second);
                content.second.reset();
            }
            post([content = std::move(content), data = std::move(data), owner, prev, copyOnly, request] {
                if (request != restoreGeneration)
                    return;
                if (!restore(owner, content, data))
                    warn(L"剪贴板正忙，复制失败。");
                else if (!copyOnly) {
                    attempts = 0;
                    KillTimer(hub, 111);
                    paste(prev);
                }
            });
        });
    }
    void erase(int i) {
        if (i >= int(rows.size()))
            return;
        auto id = rows[i].id;
        ++epoch;
        loading = false;
        rows.erase(rows.begin() + i);
        select(i);
        storage.run([id, fav = favorites] {
            if (fav) {
                db().star(id, false);
                syncSlots();
            } else
                db().remove(id);
        });
    }
    void toggle(int i) {
        if (i >= int(rows.size()))
            return;
        auto id = rows[i].id;
        bool on = !rows[i].star;
        if (favorites) {
            erase(i);
            return;
        }
        ++epoch;
        loading = false;
        rows[i].star = on;
        if (!on) {
            rows[i].label.clear();
            rows[i].slot = 0;
        }
        redraw();
        storage.run([id, on] {
            db().star(id, on);
            if (!on)
                syncSlots();
        });
    }
    void rename(bool save) {
        if (!naming) {
            if (selected >= int(rows.size()) || !rows[selected].star)
                return;
            ++epoch;
            previous = input();
            naming = rows[selected].id;
            SetWindowText(edit, rows[selected].label.c_str());
            SendMessage(edit, EM_SETCUEBANNER, TRUE, LPARAM(L"输入常用内容标题，Enter 保存"));
            SetFocus(edit);
            SendMessage(edit, EM_SETSEL, 0, -1);
        } else {
            if (save)
                storage.run([id = naming, label = input().substr(0, 120)] { db().rename(id, label); });
            SetWindowText(edit, previous.c_str());
            naming = 0;
            SendMessage(edit, EM_SETCUEBANNER, TRUE, LPARAM(L"搜索标题、内容或文件路径"));
            refresh();
        }
        redraw();
    }
    void options(bool row) {
        menuOpen = true;
        Finally close{[&] {
            menuOpen = false;
            if (IsWindowVisible(h)) {
                if (GetForegroundWindow() == h)
                    SetFocus(edit);
                else
                    hide();
            }
        }};
        vector<Option> choices;
        auto idBefore = row ? rows[selected].id : 0;
        if (row) {
            choices = {{1, L"复制并粘贴", Icon::Clipboard, L"Enter"},
                       {2, L"只复制", Icon::Copy, L"Ctrl + Enter"},
                       {3, rows[selected].star ? L"取消收藏" : L"加入常用内容", Icon::Star, L"Ctrl + D"}};
            auto& item = rows[selected];
            if (item.kind == 1 || item.kind == 2 ||
                (item.kind == 4 && item.title.find(L'|') == wstring::npos &&
                 notes::markdownPath(item.title)))
                choices.push_back({22, L"Markdown 转图片并复制", Icon::Picture});
            if (rows[selected].star) {
                choices.push_back({4, L"修改标题", Icon::Edit, L"F2"});
                choices.push_back({20, L"快捷粘贴", Icon::Keyboard, L"", false, false, true});
            }
            choices.push_back({});
            choices.push_back(
                {5, favorites ? L"移除常用内容" : L"删除历史记录", Icon::Trash, L"Delete", false, true});
        } else {
            choices = {{6, L"收藏当前剪贴板", Icon::Star, bindings::label(8)},
                       {21, L"历史保留上限", Icon::History, to_wstring(limit) + L" 条", false, false, true},
                       {},
                       {7, L"仅清空系统剪贴板", Icon::Clear},
                       {8, favorites ? L"清空常用内容…" : L"清空历史…", Icon::Trash, L"", false, true},
                       {9, L"清空剪贴板和历史…", Icon::Trash, bindings::label(9), false, true}};
        }
        int cmd = row ? contextMenu(h, choices) : popupMenu(h, choices);
        if (cmd == 20 && selected < int(rows.size())) {
            vector<Option> keys{{30, L"解除绑定", Icon::Close}};
            for (int n = 1; n <= 9; n++)
                keys.push_back({30 + n, L"Ctrl + Alt + " + to_wstring(n), Icon::Keyboard,
                                slots[n] && slots[n] != idBefore ? L"已分配" : L"",
                                rows[selected].slot == n});
            cmd = popupMenu(h, keys, L"快捷粘贴");
        }
        if (cmd == 21) {
            vector<Option> caps;
            for (int n : {50, 100, 200, 500})
                caps.push_back({n, to_wstring(n) + L" 条", 0, L"", limit == n});
            cmd = popupMenu(h, caps, L"历史保留上限");
        }
        if (row && (selected >= int(rows.size()) || rows[selected].id != idBefore))
            return;
        if (cmd == 22 && row) {
            hide();
            storage.run([idBefore, seq = GetClipboardSequenceNumber()] {
                auto content = db().read(idBefore);
                post([text = std::move(content.first), file = content.kind == 4, seq] {
                    notes::copyMarkdown(text, file, seq);
                });
            });
            return;
        }
        if (cmd == 1 || cmd == 2)
            take(cmd == 2);
        if (cmd == 3)
            toggle(selected);
        if (cmd == 4)
            rename(false);
        if (cmd == 5)
            erase(selected);
        if (cmd >= 30 && cmd <= 39 && selected < int(rows.size())) {
            auto id = rows[selected].id;
            int n = cmd - 30;
            if (n && slots[n] && slots[n] != id && !confirm(h, L"将此快捷键分配给当前收藏？", L"重新分配"))
                return;
            if (n && !slots[n]) {
                if (!RegisterHotKey(hub, 100 + n, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, '0' + n)) {
                    warn(L"此快捷键已被占用");
                    return;
                }
                UnregisterHotKey(hub, 100 + n);
            }
            storage.run([n, id] {
                db().bind(id, n);
                syncSlots();
            });
            refresh();
        }
        if (cmd == 6)
            collect(true);
        if (cmd == 8 || cmd == 9 || cmd >= 50) {
            if ((cmd < 50 || cmd < limit) && !confirm(h,
                                                      cmd >= 50   ? L"超出上限的旧历史将被移除，继续吗？"
                                                      : cmd == 9  ? L"清空历史和系统剪贴板，保留常用内容？"
                                                      : favorites ? L"确定清空常用内容？"
                                                                  : L"确定清空历史？收藏将保留。",
                                                      cmd >= 50 ? L"调整上限" : L"清空"))
                return;
            if (cmd == 9) {
                clearClipboard(true);
                return;
            }
            storage.run([cmd, fav = favorites] {
                if (cmd >= 50)
                    db().capacity(cmd);
                else {
                    db().clear(cmd == 8 && fav);
                    syncSlots();
                }
            });
            refresh();
        }
        if (cmd == 7)
            clearClipboard(false);
    }
    bool key(UINT k) override {
        if (naming) {
            if (k == VK_ESCAPE || k == VK_RETURN) {
                rename(k == VK_RETURN);
                return true;
            }
            return false;
        }
        if (k == 'A' && GetKeyState(VK_CONTROL) < 0) {
            SendMessage(edit, EM_SETSEL, 0, -1);
            return true;
        }
        if (k == VK_F2) {
            rename(false);
            return true;
        }
        if (k == 'D' && GetKeyState(VK_CONTROL) < 0) {
            toggle(selected);
            return true;
        }
        if (k == VK_TAB) {
            action(10 + (filter + (GetKeyState(VK_SHIFT) < 0 ? 4 : 1)) % 5);
            return true;
        }
        switch (k) {
        case VK_PRIOR:
            select(selected - visible);
            break;
        case VK_NEXT:
            select(selected + visible);
            break;
        case VK_HOME:
        case VK_END:
            if (!input().empty())
                return false;
            select(k == VK_HOME ? 0 : int(rows.size()) - 1);
            break;
        case VK_UP:
            select(selected - 1);
            break;
        case VK_DOWN:
            select(selected + 1);
            break;
        case VK_RETURN:
            take(GetKeyState(VK_CONTROL) < 0);
            break;
        case VK_ESCAPE:
            dismiss();
            break;
        case VK_DELETE:
            if (!input().empty() && GetKeyState(VK_CONTROL) >= 0)
                return false;
            erase(selected);
            break;
        default:
            return false;
        }
        return true;
    }
    const wchar_t* hint(int id) const override {
        if (id >= 200000)
            return L"切换收藏  Ctrl + D";
        if (id >= 100000)
            return favorites ? L"移除收藏" : L"删除记录";
        if (id == 5)
            return L"清除搜索";
        if (id == 2 && naming)
            return L"保存标题  Enter";
        if (id == 4)
            return L"管理与清理";
        if (id == 1)
            return L"关闭  Esc";
        if (id == 2)
            return L"只复制  Ctrl + Enter";
        return nullptr;
    }
    void action(int id) override {
        if (naming) {
            rename(id == 2);
            return;
        }
        if (id == 3)
            show(!favorites);
        else if (id == 4)
            options(false);
        else if (id == 5) {
            SetWindowText(edit, L"");
            SetFocus(edit);
        } else if (id >= 10 && id <= 14) {
            filter = id - 10;
            rows.clear();
            selected = first = 0;
            refresh();
            redraw();
        } else if (id >= 200000)
            toggle(id - 200000);
        else if (id == 1)
            dismiss();
        else if (id >= 100000)
            erase(id - 100000);
        else if (id >= 100)
            select(id - 100);
        else if (id == 2)
            take(true);
    }
    void paint(Canvas& g) override {
        g.fill(box(18, 16, 34, 34), favorites ? 0xda8420 : 0x5965e8, 10);
        g.glyph(favorites ? Icon::StarFill : Icon::Clipboard, box(18, 16, 34, 34), 0xffffff);
        g.text(favorites ? L"常用内容" : L"剪贴板", box(64, 11, 110, 42), pal.ink, 19, true);
        auto count = box(favorites ? 154.f : 134.f, 22, 52, 23);
        g.fill(count, pal.soft, 11);
        g.text(loading && rows.empty() ? L"…" : to_wstring(rows.size()) + L" 条", count, pal.accent, 11,
               true, true);
        button(g, 3, box(w - 296, 16, 116, 32), favorites ? Icon::Clipboard : Icon::Star, false,
               favorites ? L"剪贴历史" : L"常用内容");
        button(g, 4, box(w - 175, 16, 36, 32), Icon::More);
        button(g, 2, box(w - 130, 16, 72, 32), naming ? Icon::Check : Icon::Copy, false,
               naming ? L"保存" : L"复制");
        button(g, 1, box(w - 49, 16, 32, 32), Icon::Close);
        R search = box(16, 64, w - 32, 44);
        g.fill(search, pal.panel, 10);
        g.stroke(search, pal.line, 10);
        if (GetFocus() == edit)
            g.stroke(search, pal.accent, 10, 1.5f);
        g.glyph(naming ? Icon::Edit : Icon::Search, box(20, 64, 36, 44), pal.sub);
        field(box(57, 75, w - 118, 24));
        if (!naming && GetWindowTextLength(edit))
            button(g, 5, box(w - 53, 70, 31, 31), Icon::Close);
        static constexpr UINT icons[] = {Icon::Grid, Icon::Text, Icon::Web, Icon::Picture, Icon::Folder};
        static constexpr const wchar_t* types[] = {L"全部", L"文本", L"网页", L"图片", L"文件"};
        for (int j = 0; j < 5; j++)
            button(g, 10 + j, box(16 + j * (w - 32) / 5, 118, (w - 32) / 5 - 3, 32), icons[j], j == filter,
                   types[j]);
        visible = std::max(1, int((v - 196) / 63));
        float stride = std::clamp((v - 196) / visible, 62.f, 70.f);
        selectLayout();
        if (rows.empty() && !loading) {
            g.fill(box(w / 2 - 32, v * .45f - 7, 64, 64), pal.soft, 18);
            g.glyph(filter || GetWindowTextLength(edit) ? Icon::Search
                    : favorites                         ? Icon::Star
                                                        : Icon::Clipboard,
                    box(0, v * .45f, w, 50), pal.accent, 27);
            g.text(input().empty() && !filter
                       ? (favorites ? L"点击历史记录旁的星标即可收藏" : L"复制的内容会出现在这里")
                       : L"没有匹配的记录",
                   box(0, v * .45f + 67, w, 30), pal.sub, 14, false, true);
        }
        for (int i = first; i < std::min(int(rows.size()), first + visible); i++) {
            auto& r = rows[i];
            float y = 158.f + (i - first) * stride;
            R card = box(16, y, w - 32, stride - 5);
            bool sel = i == selected, over = hot == 100 + i || hot == 100000 + i || hot == 200000 + i;
            g.fill(card, sel ? pal.soft : over ? pal.hover : pal.panel, 10);
            if (sel)
                g.fill(box(16, y + 15, 3, 28), pal.accent, 1.5f);
            if (down == 100 + i)
                g.fill(card, pal.ink, 10, .06f);
            y += (stride - 65) * .5f;
            if (r.thumb) {
                float z = 38.f / std::max(r.thumb->w, r.thumb->h);
                float x = r.thumb->w * z, t = r.thumb->h * z;
                g.bitmap(*r.thumb, r.bitmap, box(46 - x / 2, y + 30 - t / 2, x, t));
            } else {
                R tile = box(28, y + 12, 36, 36);
                g.fill(tile, sel ? pal.panel : pal.bg, 10);
                UINT tone = r.kind == 4   ? 0xd38a22
                            : r.kind == 2 ? (pal.bg == day.bg ? 0x008574 : 0x50d9c2)
                                          : pal.accent;
                g.glyph(icons[std::clamp(r.kind, 1, 4)], tile, tone);
            }
            g.text(r.label.empty() ? r.title : r.label, box(76, y + 6, w - 176, 26), pal.ink, 14, true);
            g.text((r.slot ? L"Ctrl+Alt+" + to_wstring(r.slot) + L"   ·   " : L"") +
                       wstring(types[std::clamp(r.kind, 1, 4)]) + L"   ·   " + r.time +
                       (r.label.empty() ? L"" : L"   ·   " + r.title),
                   box(76, y + 31, w - 176, 22), pal.sub, 11);
            if (sel || over)
                button(g, 100000 + i, box(w - 56, y + 13, 32, 34), Icon::Trash);
            auto star = box(w - 92, y + 13, 32, 34);
            button(g, 200000 + i, star, 0);
            g.glyph(r.star ? Icon::StarFill : Icon::Star, star, r.star ? 0xf69d18 : pal.sub);
            buttons.emplace_back(100 + i, card);
        }
        if (int(rows.size()) > visible) {
            auto track = visible * stride - 5;
            auto thumb = std::max(14.f, track * visible / rows.size());
            auto offset = (track - thumb) * first / (rows.size() - visible);
            g.fill(box(w - 9, 158 + offset, 3, thumb), pal.sub, 1.5f, .48f);
        }
        g.line({18, v - 35}, {w - 18, v - 35}, pal.line);
        g.text(naming            ? L"编辑收藏标题      Enter 保存      Esc 取消"
               : !status.empty() ? status
                                 : L"方向键  选择       Enter  粘贴       Ctrl + Enter  复制       Ctrl + "
                                   L"D  收藏       Esc  收起",
               box(12, v - 34, w - 24, 32), status.empty() ? pal.sub : pal.accent, 11, !status.empty(),
               true);
    }
    void selectLayout() { first = std::clamp(first, std::max(0, selected - visible + 1), selected); }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_TIMER && a == 46) {
            KillTimer(h, 46);
            status.clear();
            redraw();
            return 0;
        }
        if (m == WM_TIMER && a == 2) {
            KillTimer(h, 2);
            refresh();
            return 0;
        }
        if (m == WM_ACTIVATE && !menuOpen && !activePanel && !snipOverlay && LOWORD(a) == WA_INACTIVE &&
            IsWindowVisible(h)) {
            hide();
            return 0;
        }
        if (m == WM_MOUSEWHEEL) {
            if (naming)
                return 0;
            wheel += GET_WHEEL_DELTA_WPARAM(a);
            if (abs(wheel) >= WHEEL_DELTA) {
                select(selected - wheel / WHEEL_DELTA);
                wheel %= WHEEL_DELTA;
            }
            return 0;
        }
        if (m == WM_LBUTTONDOWN &&
            hit(box(16, 64, w - 32, 44), {GET_X_LPARAM(b) / dpi, GET_Y_LPARAM(b) / dpi}) &&
            !at({GET_X_LPARAM(b) / dpi, GET_Y_LPARAM(b) / dpi})) {
            SetFocus(edit);
            SendMessage(edit, EM_SETSEL, 0, -1);
            return 0;
        }
        if (m == WM_RBUTTONUP && !naming) {
            int id = at({GET_X_LPARAM(b) / dpi, GET_Y_LPARAM(b) / dpi});
            if (id >= 100 && id < 100000 && id - 100 < int(rows.size())) {
                select(id - 100);
                options(true);
            }
            return 0;
        }
        if (m == WM_LBUTTONDBLCLK && !naming) {
            int id = at({GET_X_LPARAM(b) / dpi, GET_Y_LPARAM(b) / dpi});
            if (id >= 100 && id < 100000) {
                select(id - 100);
                take();
            }
            return 0;
        }
        return Window::event(m, a, b);
    }
};
static History history;
void historyShow() {
    history.show();
}
void pasteSlot(int slot) {
    if (slot >= 1 && slot <= 9 && slots[slot]) {
        auto prev = GetForegroundWindow();
        if (prev == history.h) {
            prev = history.dest;
            history.hide();
        }
        history.retrieve(slots[slot], prev, false);
    }
}
// The system clipboard can be locked by another process. Retry only for the
// original sequence, so a newer copy can never be erased by a delayed clear.
static struct ClearRequest {
    enum class Result { Pending, Done, Failed, Newer };
    DWORD version{};
    int remaining{};
    bool includeHistory{};
    Result system = Result::Pending, database = Result::Pending;
    void report() {
        if (system == Result::Pending || database == Result::Pending)
            return;
        bool failed = system == Result::Failed || database == Result::Failed;
        wstring text;
        if (database == Result::Failed)
            text = system == Result::Done ? L"剪贴板已清空，历史记录清理失败" : L"清理未完成，请重试";
        else if (system == Result::Failed)
            text = includeHistory ? L"历史已清空，系统剪贴板仍被占用" : L"系统剪贴板仍被占用，请重试";
        else if (system == Result::Newer)
            text = includeHistory ? L"历史已清空，已保留新复制的内容" : L"已保留新复制的内容";
        else
            text = includeHistory ? L"剪贴板和历史已清空，常用内容已保留" : L"已清空系统剪贴板";
        if (IsWindowVisible(history.h) && !history.naming && !activePanel)
            history.feedback(text);
        else
            showNotice(text, failed);
    }
    void finish(Result state) {
        system = state;
        remaining = 0;
        report();
    }
    void attempt() {
        KillTimer(hub, 112);
        if (!remaining)
            return;
        if (version != GetClipboardSequenceNumber())
            return finish(Result::Newer);
        if (OpenClipboard(hub)) {
            bool newer = version != GetClipboardSequenceNumber();
            bool success = !newer && EmptyClipboard();
            CloseClipboard();
            if (newer || success)
                return finish(newer ? Result::Newer : Result::Done);
        }
        if (--remaining && SetTimer(hub, 112, 40, [](HWND, UINT, UINT_PTR, DWORD) { clearRetry(); }))
            return;
        finish(Result::Failed);
    }
    static void clearRetry();
} clearing;
static unsigned clearGeneration{};
void ClearRequest::clearRetry() {
    clearing.attempt();
}
static void clearLocalHistory() {
    ++history.epoch;
    if (history.h && IsWindowVisible(history.h) && !history.favorites) {
        history.naming = 0;
        history.rows.clear();
        history.selected = history.first = 0;
        SetWindowText(history.edit, L"");
        SendMessage(history.edit, EM_SETCUEBANNER, TRUE, LPARAM(L"搜索标题、内容或文件路径"));
        history.redraw();
    }
    storage.run([ticket = clearGeneration] {
        auto result = ClearRequest::Result::Done;
        try {
            db().clear(false);
        } catch (...) {
            result = ClearRequest::Result::Failed;
        }
        post([ticket, result] {
            if (ticket != clearGeneration)
                return;
            clearing.database = result;
            clearing.report();
        });
    });
    history.refresh();
}
void clearClipboard(bool clearHistory) {
    ++restoreGeneration;
    ++clearGeneration;
    KillTimer(hub, 111);
    pendingTarget = nullptr;
    KillTimer(hub, 3);
    readRetries = 0;
    savePending = false;
    clearing = {GetClipboardSequenceNumber(), 12, clearHistory};
    if (clearHistory)
        clearLocalHistory();
    else
        clearing.database = ClearRequest::Result::Done;
    clearing.attempt();
}
void stopHistory() {
    closeNotice();
    KillTimer(hub, 112);
    KillTimer(hub, 111);
    KillTimer(hub, 3);
    applySlots({});
    storage.finish();
    if (history.h)
        history.hide();
    history.dispose();
}
void favoritesShow() {
    history.show(true);
}
void changed() {
    collect(false);
}
void collect(bool favorite) {
    if (clearing.remaining && clearing.version == GetClipboardSequenceNumber())
        return;

    KillTimer(hub, 3);
    if (!OpenClipboard(hub)) {
        savePending |= favorite;
        if (++readRetries < 8)
            SetTimer(hub, 3, 40, nullptr);
        else {
            readRetries = 0;
            savePending = false;
            warn(L"剪贴板正忙，读取失败。");
        }
        return;
    }
    favorite |= std::exchange(savePending, false);
    readRetries = 0;
    Finally close{[] { CloseClipboard(); }};
    static UINT excluded = RegisterClipboardFormat(L"ExcludeClipboardContentFromMonitorProcessing");
    static UINT allowed = RegisterClipboardFormat(L"CanIncludeInClipboardHistory");
    static UINT pngFormat = RegisterClipboardFormat(L"PNG");
    if (IsClipboardFormatAvailable(excluded))
        return;
    if (auto flag = GetClipboardData(allowed)) {
        auto val = (DWORD*)GlobalLock(flag);
        if (val) {
            bool skip = GlobalSize(flag) >= 4 && !*val;
            GlobalUnlock(flag);
            if (skip)
                return;
        }
    }
    if (auto files = GetClipboardData(CF_HDROP)) {
        auto count = DragQueryFile(HDROP(files), UINT_MAX, nullptr, 0);
        if (!count || count > 4096)
            return;
        wstring names, title;
        for (UINT i = 0; i < count; i++) {
            auto n = DragQueryFile(HDROP(files), i, nullptr, 0);
            if (!n || n > 32767 || names.size() + n > 2000000)
                return;
            wstring name(n + 1, 0);
            if (DragQueryFile(HDROP(files), i, name.data(), n + 1) != n)
                return;
            names += name;
            name.pop_back();
            if (i)
                title += L" | ";
            title += name;
        }
        DROPFILES df{};
        df.pFiles = sizeof(df);
        df.fWide = TRUE;
        Bytes payload(sizeof(df) + (names.size() + 1) * 2);
        memcpy(payload.data(), &df, sizeof(df));
        memcpy(payload.data() + sizeof(df), names.data(), names.size() * 2);
        storage.run([favorite, title = std::move(title), payload = std::move(payload)] {
            db().put(title, {}, 4, payload, favorite);
            post([] { history.refresh(); });
        });
        return;
    }
    Bytes html;
    if (auto mem = GetClipboardData(htmlFormat())) {
        auto n = GlobalSize(mem);
        if (n && n <= 16 * 1024 * 1024)
            if (auto p = (BYTE*)GlobalLock(mem)) {
                Finally unlock{[&] { GlobalUnlock(mem); }};
                html.assign(p, std::find(p, p + n, BYTE(0)));
                html.push_back(0);
            }
    }
    for (UINT fmt : {pngFormat, UINT(CF_DIB), UINT(CF_DIBV5), UINT(CF_UNICODETEXT)}) {
        auto mem = GetClipboardData(fmt);
        if (!mem)
            continue;
        size_t n = GlobalSize(mem);
        if (!n || n > (fmt == CF_UNICODETEXT ? 4ull : 128ull) * 1024 * 1024)
            continue;
        auto p = (BYTE*)GlobalLock(mem);
        if (!p)
            continue;
        Finally unlock{[&] { GlobalUnlock(mem); }};
        Bytes data(p, p + n);
        storage.run([fmt, favorite, html = std::move(html), data = std::move(data)] {
            if (fmt == CF_UNICODETEXT) {
                auto s = (const wchar_t*)data.data();
                wstring val(s, wcsnlen_s(s, data.size() / 2));
                if (val.empty() ||
                    FindStringOrdinal(FIND_FROMSTART, val.c_str(), -1, L"otpauth://", -1, TRUE) >= 0 ||
                    FindStringOrdinal(FIND_FROMSTART, val.c_str(), -1, L"otpauth-migration://", -1, TRUE) >=
                        0)
                    return;
                db().put(val, {}, html.empty() ? 1 : 2, html, favorite);
            } else
                db().put({}, fmt == pngFormat ? decode({}, &data) : fromDib(data.data(), data.size()), 3,
                         {}, favorite);
            post([] { history.refresh(); });
        });
        return;
    }
}
