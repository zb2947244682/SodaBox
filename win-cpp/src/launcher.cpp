#include "bindings.h"
#include "md_share.h"
#include "tools.h"
#include "support.h"
#include "pack.h"
#include <commctrl.h>
#include <shlwapi.h>
namespace launcher {
struct Tile {
    int id;
    UINT icon;
    wstring name, description;
};
struct Panel final : ToolWindow {
    vector<Tile> tiles;
    vector<int> visible;
    int cursor = 0;
    std::function<void(int)> launch;
    vector<Option> clipboardOptions() const {
        return {{1, L"剪贴板历史", Icon::History, bindings::label(1)},
                {7, L"常用内容", Icon::Star, bindings::label(7)},
                {8, L"收藏剪贴板", Icon::StarFill, bindings::label(8)},
                {31, L"剪贴板 MD 转图片", Icon::Picture, bindings::label(31)},
                {9, L"清空历史（保留收藏）", Icon::Trash, bindings::label(9), false, true}};
    }
    void change() override {
        auto query = edit ? input() : L"";
        visible.clear();
        cursor = 0;
        for (int i = 0; i < int(tiles.size()); ++i) {
            auto& t = tiles[i];
            if (t.id == 32 && query.empty())
                continue;
            auto keywords = t.name + L" " + t.description;
            if (t.id == 42)
                keywords += L" Telnet Telent 测端口 监听";
            if (t.id == 34)
                for (auto& opt : clipboardOptions())
                    keywords += L" " + opt.name + L" " + opt.shortcut;
            if (query.empty() || StrStrIW(keywords.c_str(), query.c_str()))
                visible.push_back(i);
        }
        redraw();
    }
    void show(std::function<void(int)> callback, bool pending) {
        launch = std::move(callback);
        tiles = {{34, Icon::Clipboard, L"剪贴板", L"历史 · 收藏 · 更多"},
                 {26, Icon::Text, L"文本编辑器", L"TXT · Markdown 预览"},
                 {33, Icon::Chart, L"分阶倍数预览", L"数值 · 占比 · 对数"},
                 {27, Icon::Folder, L"Git 仓库", L"提交历史 · 拉取与推送"},
                 {2, Icon::Capture, L"截取屏幕", L"截图与标注"},
                 {3, Icon::Picture, L"图片查看器", L"浏览、旋转与另存"},
                 {15, Icon::Download, L"哔哩哔哩下载", L"B站 · MP4 / MP3"},
                 {19, Icon::Monitor, L"投屏器", L"局域网发送与接收"},
                 {20, Icon::Folder, L"压缩与解压", L"ZIP / 7z / RAR / ISO"},
                 {21, Icon::Launch,
                  pending             ? L"正在更新压缩服务"
                  : pack::installed() ? L"卸载压缩服务"
                                      : L"安装压缩服务",
                  L"资源管理器右键菜单"},
                 {40, Icon::Monitor, L"远程协助", L"连接电脑 · 局域网 · 文件传输"},
                 {16, Icon::Drive, L"U 盘批量复制", L"USB · 多盘写入"},
                 {22, Icon::Edit, L"右键菜单清理", L"隐藏与恢复菜单"},
                 {23, Icon::Trash, L"软件卸载", L"已安装的桌面程序"},
                 {17, Icon::Lock, L"令盾验证码", L"两步验证"},
                 {28, Icon::Monitor, L"屏幕录制", L"录屏 · MP4 / H.264"},
                 {43, Icon::Monitor, L"视频压缩", L"MKV 转 MP4 · H.264 / HEVC · 分辨率"},
                 {42, Icon::Monitor, L"网络诊断", L"Ping · TCP · 端口扫描"},
                 {41, Icon::Document, L"发送 APK", L"安卓手机扫码接收安装包"},
                 {44, Icon::Launch, gitMenuInstalled() ? L"卸载 Git 右键服务" : L"安装 Git 右键服务",
                  L"文件夹 · 目录空白处"},
                 {32, Icon::Launch, notes::shareInstalled() ? L"卸载 MD 右键服务" : L"安装 MD 右键服务",
                  L"查看 · 生成文档 · 转图片"}};
        for (auto& tile : tiles) {
            auto key = bindings::label(tile.id);
            if (!key.empty())
                tile.description = key + L" · " + tile.description;
        }
        if (edit)
            SetWindowTextW(edit, L"");
        open(24, L"汽水盒子 · 全部功能", 796, 624);
        change();
        if (edit)
            SetFocus(edit);
    }
    bool key(UINT k) override {
        if (k == VK_ESCAPE) {
            hide();
            return true;
        }
        if (visible.empty())
            return false;
        if (k == VK_RETURN) {
            action(100 + cursor);
            return true;
        }
        int delta = k == VK_UP     ? -4
                    : k == VK_DOWN ? 4
                    : k == VK_TAB  ? (GetKeyState(VK_SHIFT) < 0 ? -1 : 1)
                                   : 0;
        if (!delta)
            return false;
        int n = int(visible.size());
        cursor = abs(delta) == 1 ? (cursor + n + delta) % n : std::clamp(cursor + delta, 0, n - 1);
        redraw();
        return true;
    }
    void action(int id) override {
        if (id == 89)
            return showSupport(h);
        if (id == 88)
            return showAbout(h, false);
        if (id == 25 || id == 32) {
            hide();
            post([call = launch, id] { call(id); });
            return;
        }
        if (id >= 100 && id - 100 < int(visible.size())) {
            int cmd = tiles[visible[id - 100]].id;
            if (cmd == 34) {
                cmd = popupMenu(h, clipboardOptions(), L"剪贴板");
                if (!cmd)
                    return;
            }
            hide();
            post([call = launch, cmd] { call(cmd); });
            return;
        }
        ToolWindow::action(id);
    }
    void paint(Canvas& g) override {
        header(g, Icon::Grid, L"全部功能");
        supportButton(*this, g, 89, box(w - 608, 10, 84, 38));
        button(g, 88, box(w - 518, 10, 86, 38), Icon::Info, false, L"关于");
        button(g, 32, box(w - 426, 10, 184, 38), Icon::Launch, false, tiles.back().name);
        button(g, 25, box(w - 236, 10, 132, 38), Icon::Keyboard, false, L"快捷键设置");
        g.fill(box(22, 69, w - 44, 42), pal.panel, 10);
        g.glyph(Icon::Search, box(30, 73, 34, 34), pal.sub);
        bool init = !edit;
        field(box(69, 74, w - 104, 32), 15);
        if (init) {
            SendMessage(edit, EM_SETCUEBANNER, 0, LPARAM(L"搜索功能、快捷键或关键词"));
            SetFocus(edit);
        }
        const wchar_t* groups[] = {L"效率工具", L"图像与影音", L"文件与菜单", L"应用与工具"};
        bool searching = edit && !input().empty();
        if (visible.empty())
            g.text(L"没有匹配的功能，试试其他关键词", box(22, 216, w - 44, 72), pal.sub, 15, false, true);
        for (int i = 0; i < int(visible.size()); ++i) {
            auto& item = tiles[visible[i]];
            const int row = i / 4;
            // Additional tools continue in the last group without an extra heading.
            float x = 22 + 190.f * (i % 4);
            float y = 144 + 80.f * row + 22.f * (searching ? 0 : std::min(row, 3));
            if (i % 4 == 0 && (i == 0 || (!searching && row < int(std::size(groups)))))
                g.text(searching ? L"搜索结果" : groups[i / 4], box(25, y - 30, 240, 30), pal.sub, 13,
                       true);
            auto r = box(x, y, 182, 72);
            buttons.emplace_back(100 + i, r);
            bool over = hot == 100 + i;
            g.fill(r, over ? pal.soft : pal.panel, 11);
            if (i == cursor)
                g.stroke(r, pal.accent, 11, 1.4f);
            g.fill(box(x + 10, y + 18, 35, 35), pal.soft, 10);
            g.glyph(item.icon, box(x + 10, y + 18, 35, 35), pal.accent);
            g.text(item.name, box(x + 53, y + 9, 128, 27), pal.ink, 14, true);
            g.text(item.description, box(x + 53, y + 36, 128, 24), pal.sub, 12);
        }
    }
} panel;
void show(std::function<void(int)> callback, bool pending) {
    panel.show(std::move(callback), pending);
}
void stop() {
    panel.dispose();
}
} // namespace launcher
