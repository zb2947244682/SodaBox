#include "bindings.h"
#include "tools.h"
#include <fstream>
extern fs::path dataDir();
namespace bindings {
// First six IDs are also used by modal dialog forwarding.
vector<Binding> actions = {{1, L"剪贴板历史", {0, VK_F9}},
                           {2, L"截取屏幕", {0, VK_F1}},
                           {7, L"常用内容", {0, VK_F8}},
                           {8, L"收藏当前剪贴板", {MOD_CONTROL, VK_F8}},
                           {9, L"清空剪贴板和历史", {MOD_CONTROL, VK_F9}},
                           {17, L"令盾验证码", {0, VK_F7}},
                           {24, L"全部功能", {0, VK_F6}},
                           {25, L"快捷键设置", {}},
                           {3, L"图片查看器", {}},
                           {20, L"压缩与解压", {}},
                           {15, L"哔哩哔哩下载", {}},
                           {19, L"投屏器", {}},
                           {41, L"发送 APK", {}},
                           {40, L"远程协助", {}},
                           {16, L"U 盘批量复制", {}},
                           {22, L"右键菜单清理", {}},
                           {23, L"软件卸载", {}},
                           {26, L"文本编辑器", {}},
                           {27, L"Git 仓库", {}},
                           {28, L"屏幕录制", {}},
                           {29, L"开始录制", {MOD_CONTROL | MOD_ALT, 'R'}},
                           {30, L"停止录制", {MOD_CONTROL | MOD_ALT, 'S'}},
                           {31, L"剪贴板 MD 转图片", {}},
                           {33, L"分阶倍数预览", {}},
                           {42, L"网络诊断", {}},
                           {43, L"视频压缩", {}}};
namespace {
wstring text(Key k) {
    if (!k.code)
        return L"未绑定";
    wstring result;
    if (k.modifiers & MOD_CONTROL)
        result += L"Ctrl + ";
    if (k.modifiers & MOD_ALT)
        result += L"Alt + ";
    if (k.modifiers & MOD_SHIFT)
        result += L"Shift + ";
    if (k.modifiers & MOD_WIN)
        result += L"Win + ";
    if (k.code >= VK_F1 && k.code <= VK_F24)
        return result + L"F" + to_wstring(k.code - VK_F1 + 1);
    wchar_t buf[80]{};
    auto scan = MapVirtualKeyW(k.code, MAPVK_VK_TO_VSC_EX);
    if (GetKeyNameTextW(LONG(((scan & 255) << 16) | (scan > 255 ? 1 << 24 : 0)), buf, 80))
        return result + buf;
    return result + L"VK " + to_wstring(k.code);
}
bool valid(Key k) {
    if (!k.code)
        return !k.modifiers;
    if (k.modifiers > 15 || k.code < 8 || k.code > 254 || k.code == VK_ESCAPE || k.code == VK_F12 ||
        (k.modifiers == MOD_ALT && k.code == VK_F4) || k.code == VK_PACKET || k.code == VK_PROCESSKEY)
        return false;
    if ((k.code >= VK_SHIFT && k.code <= VK_MENU) || k.code == VK_LWIN || k.code == VK_RWIN ||
        (k.code >= VK_LSHIFT && k.code <= VK_RMENU))
        return false;
    return (k.code >= VK_F1 && k.code <= VK_F24) || (k.modifiers & (MOD_ALT | MOD_CONTROL | MOD_WIN));
}
bool apply(int i, Key k) {
    return k.code && RegisterHotKey(hub, i + 1, k.modifiers | MOD_NOREPEAT, k.code);
}
void restoreDefaults() {
    for (auto& b : actions)
        b.key = b.original;
}
struct Init {
    Init() { restoreDefaults(); }
} init;
} // namespace
wstring label(int command) {
    for (auto& b : actions)
        if (b.command == command)
            return b.key.code ? text(b.key) + (b.active ? L"" : L" (占用)") : L"";
    return {};
}
bool missing() {
    for (auto& b : actions)
        if (b.key.code && !b.active)
            return true;
    return false;
}
static void loadFile(const fs::path& path) {
    restoreDefaults();
    std::ifstream file(path);
    int cmd;
    Key k;
    while (file >> cmd >> k.modifiers >> k.code)
        if (valid(k))
            for (auto& b : actions)
                if (b.command == cmd)
                    b.key = k;
}
void load() {
    loadFile(dataDir() / L"hotkeys.txt");
}
void registerKeys() {
    wstring conflicts;
    for (int i = 0; i < int(actions.size()); i++) {
        auto& b = actions[i];
        if (!b.active && b.key.code) {
            b.active = apply(i, b.key);
            if (!b.active)
                conflicts += text(b.key) + L" ";
        }
    }
    if (!conflicts.empty())
        warn((conflicts + L"已被占用，请打开快捷键设置。").c_str());
}
void release() {
    for (int i = 0; i < int(actions.size()); i++)
        if (actions[i].active) {
            UnregisterHotKey(hub, i + 1);
            actions[i].active = false;
        }
}
namespace {
wstring commit(const vector<Key>& keys, const fs::path& file) {
    if (keys.size() != actions.size())
        return L"设置无效";
    for (int i = 0; i < int(keys.size()); i++) {
        if (!valid(keys[i]))
            return L"该按键不可用";
        for (int j = 0; j < i; j++)
            if (keys[i].code && keys[i] == keys[j])
                return wstring(actions[i].name) + L" 与 " + actions[j].name + L" 重复";
    }
    auto old = actions;
    bool done = false;
    Finally rollback{[&] {
        if (!done) {
            release();
            actions = old;
            for (int i = 0; i < int(actions.size()); i++)
                if (actions[i].active)
                    actions[i].active = apply(i, actions[i].key);
        }
    }};
    release();
    for (int i = 0; i < int(keys.size()); i++) {
        auto& b = actions[i];
        b.key = keys[i];
        if (b.key.code && !(b.active = apply(i, b.key)))
            return text(b.key) + L" 已被其他程序占用";
    }
    auto temp = file;
    temp += L".tmp";
    std::ofstream out(temp, std::ios::trunc);
    for (auto& b : actions)
        out << b.command << ' ' << b.key.modifiers << ' ' << b.key.code << '\n';
    out.close();
    if (!out.good() ||
        !MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return L"保存失败，已保留原有设置";
    done = true;
    return {};
}
struct Editor final : ToolWindow {
    vector<Key> draft;
    int recording = -1;
    wstring status;
    void show() {
        if (!h || !IsWindowVisible(h)) {
            draft.clear();
            for (auto& b : actions)
                draft.push_back(b.key);
            recording = -1;
            status = L"点击按键框录入，Esc 取消录入。普通按键需要搭配 Ctrl、Alt 或 Win。";
        }
        open(25, L"汽水盒子 · 快捷键设置", 812, 600);
    }
    void record(Key k) {
        if (recording < 0)
            return;
        if (!valid(k)) {
            status = L"请换一个组合键，F12 为系统保留键";
            return;
        }
        for (int j = 0; j < int(draft.size()); j++)
            if (j != recording && draft[j] == k) {
                status = text(k) + L" 已绑定「" + actions[j].name + L"」，可先解除原绑定";
                return;
            }
        draft[recording] = k;
        recording = -1;
        status = L"已修改，点击保存后生效";
    }
    void hide() override {
        recording = -1;
        Window::hide();
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_ACTIVATE && LOWORD(a) == WA_INACTIVE && recording >= 0) {
            recording = -1;
            redraw();
        }
        if (m == WM_KEYDOWN || m == WM_SYSKEYDOWN) {
            if (a == VK_ESCAPE) {
                if (recording >= 0) {
                    recording = -1;
                    status = L"已取消录入";
                    redraw();
                } else
                    hide();
                return 0;
            }
            if (recording >= 0) {
                if (a == VK_CONTROL || a == VK_MENU || a == VK_SHIFT || a == VK_LWIN || a == VK_RWIN ||
                    b & (1 << 30))
                    return 0;
                UINT mods = 0;
                if (GetKeyState(VK_CONTROL) < 0)
                    mods |= MOD_CONTROL;
                if (GetKeyState(VK_MENU) < 0)
                    mods |= MOD_ALT;
                if (GetKeyState(VK_SHIFT) < 0)
                    mods |= MOD_SHIFT;
                if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0)
                    mods |= MOD_WIN;
                record({mods, UINT(a)});
                redraw();
                return 0;
            }
        }
        return ToolWindow::event(m, a, b);
    }
    void action(int id) override {
        if (id >= 100 && id < 100 + int(draft.size())) {
            recording = id - 100;
            status = L"请按下新快捷键，Esc 取消";
            redraw();
            return;
        }
        recording = -1;
        if (id >= 200 && id < 200 + int(draft.size())) {
            draft[id - 200] = {};
            status = L"保存后解除绑定";
        }
        if (id == 1) {
            for (int i = 0; i < int(actions.size()); i++)
                draft[i] = actions[i].original;
            status = L"已填入默认值，保存后生效";
        }
        if (id == 2) {
            auto msg = commit(draft, dataDir() / L"hotkeys.txt");
            status = msg.empty() ? L"已保存并生效" : msg;
        }
        ToolWindow::action(id);
        if (IsWindowVisible(h))
            redraw();
    }
    void paint(Canvas& g) override {
        header(g, Icon::Keyboard, L"快捷键设置");
        for (int i = 0; i < int(draft.size()); i++) {
            float x = 20 + 390.f * (i / 13), y = 64 + 35.5f * (i % 13);
            auto r = box(x, y, 380, 35);
            g.fill(r, pal.panel, 9);
            bool conflict = draft[i].code && draft[i] == actions[i].key && !actions[i].active;
            g.text(actions[i].name, box(x + 12, y, 143, 35), conflict ? 0xe05253 : pal.ink, 14, true);
            button(g, 100 + i, box(x + 154, y + 2, 180, 31), 0, i == recording,
                   i == recording ? L"按下组合键…" : text(draft[i]));
            if (draft[i].code)
                button(g, 200 + i, box(x + 338, y + 2, 36, 31), Icon::Close);
        }
        g.text(status, box(22, 529, w - 293, 56), pal.sub, 13, false, false, true);
        button(g, 1, box(w - 264, 536, 122, 40), Icon::Undo, false, L"恢复默认");
        button(g, 2, box(w - 134, 536, 110, 40), Icon::Save, false, L"保存", true);
    }
} editor;
} // namespace
bool capture(WPARAM id, LPARAM value) {
    if (!editor.h || !IsWindowVisible(editor.h) || GetForegroundWindow() != editor.h)
        return false;
    if (editor.recording >= 0) {
        if (id > 100)
            editor.status = L"该组合键已绑定常用内容";
        else
            editor.record({UINT(LOWORD(value) & 15), HIWORD(value)});
        editor.redraw();
        return true;
    }
    return false;
}
void show() {
    editor.show();
}
void stop() {
    release();
    editor.dispose();
}
} // namespace bindings
