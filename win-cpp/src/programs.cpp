#include "tools.h"
#include <commctrl.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <exdisp.h>
#include <shldisp.h>
#include <format>
#include <set>
namespace programs {
namespace {
constexpr auto base = LR"(Software\Microsoft\Windows\CurrentVersion\Uninstall)";
struct App {
    HKEY root;
    REGSAM view;
    wstring key, name, publisher, version, date, folder, command, icon;
    uint64_t kb = 0;
    Pic image;
    ComPtr<ID2D1Bitmap> bitmap;
};
struct Launch {
    wstring exe, args;
};
wstring trim(wstring s) {
    auto a = s.find_first_not_of(L" \t");
    if (a == wstring::npos)
        return {};
    return s.substr(a, s.find_last_not_of(L" \t") - a + 1);
}
wstring value(HKEY k, const wchar_t* field) {
    wchar_t buf[8192]{};
    DWORD size = sizeof(buf);
    if (RegGetValueW(k, nullptr, field, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, buf, &size))
        return {};
    return trim(buf);
}
DWORD number(HKEY k, const wchar_t* field) {
    DWORD v = 0, n = sizeof(v);
    return RegGetValueW(k, nullptr, field, RRF_RT_REG_DWORD, nullptr, &v, &n) ? 0 : v;
}
bool local(const wstring& s) {
    return s.size() > 3 && iswalpha(s[0]) && s[1] == L':' && s[2] == L'\\' &&
           s.find_first_of(L"\"\r\n", 3) == wstring::npos && s.find(L':', 2) == wstring::npos;
}
Launch parse(const wstring& cmd) {
    if (cmd.empty() || cmd.find_first_of(L"\r\n") != wstring::npos)
        return {};
    wstring exe, args;
    if (cmd[0] == L'"') {
        auto end = cmd.find(L'"', 1);
        if (end == wstring::npos)
            return {};
        exe = cmd.substr(1, end - 1);
        args = trim(cmd.substr(end + 1));
    } else {
        auto end = cmd.find_first_of(L" \t");
        exe = cmd.substr(0, end);
        if (end != wstring::npos)
            args = trim(cmd.substr(end));
        if (local(cmd) && _wcsicmp(fs::path(exe).extension().c_str(), L".exe")) {
            auto suffix = StrStrIW(cmd.c_str(), L".exe");
            if (!suffix)
                return {};
            auto n = suffix - cmd.c_str() + 4;
            exe = cmd.substr(0, n);
            args = trim(cmd.substr(n));
        }
    }
    auto name = fs::path(exe).filename().wstring();
    if (!_wcsicmp(name.c_str(), L"msiexec.exe") || !_wcsicmp(name.c_str(), L"msiexec")) {
        if (args.size() < 2 || args[0] != L'/' || !wcschr(L"xXiI", args[1]))
            return {};
        auto id = trim(args.substr(2));
        if (id.size() < 38 || id[0] != L'{')
            return {};
        GUID g{};
        id.resize(38);
        if (FAILED(CLSIDFromString(id.c_str(), &g)))
            return {};
        wchar_t system[MAX_PATH]{};
        GetSystemDirectoryW(system, MAX_PATH);
        return {wstring(system) + L"\\msiexec.exe", L"/x " + id};
    }
    if (!local(exe) || _wcsicmp(fs::path(exe).extension().c_str(), L".exe"))
        return {};
    for (auto n : {L"cmd.exe", L"powershell.exe", L"pwsh.exe", L"wscript.exe", L"cscript.exe", L"mshta.exe",
                   L"rundll32.exe"})
        if (!_wcsicmp(n, name.c_str()))
            return {};
    return {exe, args};
}
bool read(App& a) {
    HKEY k{};
    if (RegOpenKeyExW(a.root, a.key.c_str(), 0, KEY_QUERY_VALUE | a.view, &k))
        return false;
    Finally close{[&] { RegCloseKey(k); }};
    if (number(k, L"SystemComponent") || !value(k, L"ParentKeyName").empty())
        return false;
    auto type = value(k, L"ReleaseType");
    if (type == L"Update" || type == L"Hotfix" || type == L"Security Update")
        return false;
    a.name = value(k, L"DisplayName");
    a.command = value(k, L"UninstallString");
    if (a.name.empty() || a.command.empty())
        return false;
    if (number(k, L"NoRemove"))
        a.command.clear();
    a.publisher = value(k, L"Publisher");
    a.version = value(k, L"DisplayVersion");
    a.date = value(k, L"InstallDate");
    a.kb = number(k, L"EstimatedSize");
    if (a.date.size() == 8 && a.date.find_first_not_of(L"0123456789") == wstring::npos) {
        a.date.insert(6, L"-");
        a.date.insert(4, L"-");
    }
    a.folder = value(k, L"InstallLocation");
    a.icon = value(k, L"DisplayIcon");
    if (a.folder.size() > 1 && a.folder.front() == L'"' && a.folder.back() == L'"')
        a.folder = a.folder.substr(1, a.folder.size() - 2);
    return true;
}
Pic appIcon(IWICImagingFactory* factory, const App& a) {
    if (!factory)
        return {};
    auto file = a.icon;
    int index = 0;
    if (!file.empty()) {
        index = PathParseIconLocationW(file.data());
        file.resize(wcslen(file.c_str()));
        PathUnquoteSpacesW(file.data());
        file.resize(wcslen(file.c_str()));
    }
    if (!local(file))
        return {};
    HICON icon{};
    if (PrivateExtractIconsW(file.c_str(), index, 32, 32, &icon, nullptr, 1, 0) != 1 || !icon)
        return {};
    Finally close{[&] { DestroyIcon(icon); }};
    ComPtr<IWICBitmap> bitmap;
    ComPtr<IWICFormatConverter> converted;
    if (FAILED(factory->CreateBitmapFromHICON(icon, &bitmap)) ||
        FAILED(factory->CreateFormatConverter(&converted)) ||
        FAILED(converted->Initialize(bitmap.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                     nullptr, 0, WICBitmapPaletteTypeCustom)))
        return {};
    UINT width{}, height{};
    if (FAILED(converted->GetSize(&width, &height)) || !width || !height || width > 256 || height > 256)
        return {};
    auto image = std::make_shared<Pixels>(width, height);
    if (FAILED(converted->CopyPixels(nullptr, width * 4, UINT(image->data.size()), image->data.data())))
        return {};
    return image;
}
vector<App> enumerate() {
    vector<App> entries;
    std::set<wstring> seen;
    ComPtr<IWICImagingFactory> factory;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    for (auto root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE})
        for (REGSAM view : {KEY_WOW64_64KEY, KEY_WOW64_32KEY}) {
            HKEY parent{};
            if (RegOpenKeyExW(root, base, 0, KEY_READ | view, &parent))
                continue;
            Finally close{[&] { RegCloseKey(parent); }};
            for (DWORD i = 0;; i++) {
                wchar_t buf[256]{};
                DWORD n = 256;
                if (RegEnumKeyExW(parent, i, buf, &n, nullptr, nullptr, nullptr, nullptr))
                    break;
                App a{root, view, wstring(base) + L"\\" + buf};
                if (!read(a) || !seen.insert(a.name + L"\n" + a.command + L"\n" + a.version).second)
                    continue;
                a.image = appIcon(factory.Get(), a);
                entries.push_back(std::move(a));
            }
        }
    return entries;
}
// Launch from the desktop shell so the elevated tray never grants its own
// administrator privileges to a per-user registry command.
void shellLaunch(const Launch& launch) {
    ComPtr<IShellWindows> windows;
    check(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&windows)));
    VARIANT loc{}, empty{};
    loc.vt = VT_I4;
    loc.lVal = CSIDL_DESKTOP;
    long hwnd{};
    ComPtr<IDispatch> disp;
    check(windows->FindWindowSW(&loc, &empty, SWC_DESKTOP, &hwnd, SWFO_NEEDDISPATCH, &disp));
    need(bool(disp));
    ComPtr<IServiceProvider> provider;
    check(disp.As(&provider));
    ComPtr<IShellBrowser> browser;
    check(provider->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser)));
    ComPtr<IShellView> view;
    check(browser->QueryActiveShellView(&view));
    ComPtr<IDispatch> obj;
    check(view->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(&obj)));
    ComPtr<IShellFolderViewDual> folder;
    check(obj.As(&folder));
    ComPtr<IDispatch> app;
    check(folder->get_Application(&app));
    ComPtr<IShellDispatch2> shell;
    check(app.As(&shell));
    BSTR exe = SysAllocString(launch.exe.c_str());
    VARIANT args{};
    args.vt = VT_BSTR;
    args.bstrVal = SysAllocString(launch.args.c_str());
    Finally cleanup{[&] {
        SysFreeString(exe);
        VariantClear(&args);
    }};
    need(exe && args.bstrVal);
    check(shell->ShellExecute(exe, args, empty, empty, empty));
}
wstring sizeText(uint64_t kb) {
    if (!kb)
        return L"—";
    if (kb >= 1048576)
        return std::format(L"{:.2f} GB", kb / 1048576.);
    if (kb >= 1024)
        return std::format(L"{:.1f} MB", kb / 1024.);
    return to_wstring(kb) + L" KB";
}
struct List final : ToolWindow {
    Worker worker;
    vector<App> apps;
    vector<int> visible;
    int first = 0, selected = -1, sort = 0;
    bool reverse = false, busy = false, waiting = false;
    uint64_t total = 0;
    wstring status;
    static constexpr int page = 9;
    void change() override {
        wstring query = edit ? trim(input()) : L"";
        first = 0;
        selected = -1;
        visible.clear();
        total = 0;
        for (int i = 0; i < int(apps.size()); i++) {
            auto& a = apps[i];
            if (!query.empty() &&
                !StrStrIW((a.name + L" " + a.publisher + L" " + a.version).c_str(), query.c_str()))
                continue;
            visible.push_back(i);
            total += a.kb;
        }
        std::sort(visible.begin(), visible.end(), [&](int l, int r) {
            auto& a = apps[l];
            auto& b = apps[r];
            if (sort == 1 && a.kb != b.kb)
                return reverse ? a.kb > b.kb : a.kb < b.kb;
            if (sort == 2 && a.date != b.date)
                return reverse ? a.date > b.date : a.date < b.date;
            int cmp = _wcsicmp(a.name.c_str(), b.name.c_str());
            return reverse ? cmp > 0 : cmp < 0;
        });
        redraw();
    }
    void refresh() {
        if (busy)
            return;
        busy = true;
        waiting = false;
        status = L"正在读取桌面软件…";
        redraw();
        worker.run([this] {
            vector<App> found;
            bool ok = true;
            try {
                found = enumerate();
            } catch (...) {
                ok = false;
            }
            post([this, ok, found = std::move(found)]() mutable {
                busy = false;
                apps = std::move(found);
                status = ok ? L"大小和日期来自安装登记，未提供的显示为 —" : L"读取失败，请刷新";
                change();
            });
        });
    }
    void drop() override {
        for (auto& a : apps)
            a.bitmap.Reset();
    }
    void show() {
        open(23, L"汽水盒子 · 软件卸载", 850, 622);
        refresh();
        if (edit)
            SetFocus(edit);
    }
    void uninstall(App item, const std::function<void(const Launch&)>& start = shellLaunch) {
        auto launch = parse(item.command);
        std::error_code ec;
        if (launch.exe.empty() || !fs::is_regular_file(launch.exe, ec)) {
            if (confirm(h, L"该程序没有可直接启动的卸载命令，打开 Windows 已安装的应用？", L"打开设置"))
                action(5);
            return;
        }
        auto scope = item.root == HKEY_LOCAL_MACHINE ? L"所有用户" : L"当前用户";
        if (!confirm(h, L"启动「" + item.name + L"」的卸载程序？（" + scope + L"）\n" + launch.exe,
                     L"卸载"))
            return;
        App current{item.root, item.view, item.key};
        if (!read(current) || current.name != item.name || current.command != item.command ||
            current.version != item.version) {
            status = L"安装信息已变化，请刷新列表";
            return;
        }
        try {
            start(launch);
            waiting = true;
            status = L"已请求卸载。按卸载向导操作，完成后刷新列表。";
        } catch (...) {
            status = L"未能启动卸载程序，请使用系统设置";
        }
    }
    void action(int id) override {
        if (id == 901 || id == 902) {
            ToolWindow::action(id);
            return;
        }
        if (id >= 100 && id - 100 < int(visible.size()))
            selected = id - 100;
        if (id == 1)
            refresh();
        if (id == 2 || id == 3)
            scroll(id == 2 ? -page : page);
        if (id >= 10 && id <= 12) {
            reverse = sort == id - 10 ? !reverse : id != 10;
            sort = id - 10;
            change();
        }
        if (id == 5)
            ShellExecuteW(h, L"open", L"ms-settings:appsfeatures", nullptr, nullptr, SW_SHOWNORMAL);
        if (selected >= 0 && selected < int(visible.size()) && !busy) {
            auto& a = apps[visible[selected]];
            if (id == 6)
                uninstall(a);
            if (id == 7 && local(a.folder)) {
                std::error_code ec;
                if (!fs::is_directory(a.folder, ec) ||
                    INT_PTR(ShellExecuteW(h, L"open", a.folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <=
                        32)
                    status = L"安装目录不存在或无法打开";
            }
            if (id == 8)
                confirm(h, a.name + L"  " + a.version + L"\n" + a.publisher + L"\n" + a.folder, L"关闭",
                        true);
        }
        redraw();
    }
    void scroll(int d) {
        first = std::clamp(first + d, 0, std::max(0, int(visible.size()) - page));
        if (selected < first || selected >= first + page)
            selected = -1;
        redraw();
    }
    bool key(UINT k) override {
        if (k == VK_ESCAPE) {
            hide();
            return true;
        }
        if (k == VK_F5) {
            refresh();
            return true;
        }
        if (k == VK_UP || k == VK_DOWN) {
            if (!visible.empty()) {
                selected = selected < 0
                               ? first
                               : std::clamp(selected + (k == VK_UP ? -1 : 1), 0, int(visible.size()) - 1);
                first = std::clamp(first, std::max(0, selected - page + 1), selected);
                redraw();
            }
            return true;
        }
        return false;
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_RBUTTONUP && !busy) {
            int i = at({GET_X_LPARAM(b) / dpi, GET_Y_LPARAM(b) / dpi}) - 100;
            if (i >= 0 && i < int(visible.size())) {
                selected = i;
                auto item = apps[visible[i]];
                redraw();
                vector<Option> choices{{8, L"软件详情", Icon::Info}};
                if (local(item.folder))
                    choices.push_back({7, L"打开安装目录", Icon::Folder});
                choices.push_back({6, L"卸载…", Icon::Trash, L"", false, true});
                auto id = contextMenu(h, choices, item.name);
                if (id && selected == i && i < int(visible.size()) && apps[visible[i]].key == item.key)
                    action(id);
            }
            return 0;
        }
        if (m == WM_MOUSEWHEEL) {
            scroll(-GET_WHEEL_DELTA_WPARAM(a) / WHEEL_DELTA * 3);
            return 0;
        }
        if (m == WM_ACTIVATE && LOWORD(a) != WA_INACTIVE && waiting)
            refresh();
        return ToolWindow::event(m, a, b);
    }
    void paint(Canvas& g) override {
        header(g, Icon::Grid, L"软件卸载");
        g.fill(box(22, 68, 442, 40), pal.panel, 9);
        g.glyph(Icon::Search, box(28, 71, 34, 34), pal.sub);
        bool init = !edit;
        field(box(65, 72, 387, 32), 14);
        if (init) {
            SendMessage(edit, EM_SETCUEBANNER, 0, LPARAM(L"搜索名称、发布者或版本"));
            SetFocus(edit);
        }
        button(g, 5, box(563, 68, 156, 40), Icon::Launch, false, L"已安装的应用");
        button(g, 1, box(726, 68, 100, 40), Icon::Refresh, false, L"刷新");
        g.fill(box(22, 119, w - 44, 388), pal.panel, 12);
        for (int i = 0; i < 3; i++)
            button(g, 10 + i,
                   box(i == 0   ? 32.f
                       : i == 1 ? 530.f
                                : 660.f,
                       122, i == 0 ? 148.f : 124.f, 34),
                   0, sort == i,
                   wstring(i == 0   ? L"程序名称"
                           : i == 1 ? L"大小"
                                    : L"安装时间") +
                       (i == sort ? (reverse ? L"  ↓" : L"  ↑") : L""));
        g.text(L"发布者", box(352, 122, 138, 34), pal.sub, 13, true);
        for (int i = first; i < std::min(first + page, int(visible.size())); i++) {
            auto& a = apps[visible[i]];
            float y = 160 + (i - first) * 38.f;
            auto row = box(30, y, w - 60, 37);
            buttons.emplace_back(100 + i, row);
            if (selected == i || hot == 100 + i)
                g.fill(row, selected == i ? pal.soft : pal.hover, 7);
            if (a.image)
                g.bitmap(*a.image, a.bitmap, box(41, y + 7, 23, 23));
            else
                g.glyph(Icon::Grid, box(40, y + 6, 25, 25), pal.sub);
            g.text(a.name, box(76, y, 266, 37), pal.ink, 14, selected == i);
            g.text(a.publisher, box(352, y, 175, 37), pal.sub, 13);
            g.text(sizeText(a.kb), box(530, y, 124, 37), pal.ink, 13, false, true);
            g.text(a.date.empty() ? L"—" : a.date, box(660, y, 124, 37), pal.sub, 13, false, true);
        }
        if (visible.empty())
            g.text(busy ? L"正在读取…" : L"没有匹配的软件", box(22, 240, w - 44, 86), pal.sub, 15, false,
                   true);
        g.text(to_wstring(visible.size()) + L" 个程序    ·    已知大小 " + sizeText(total),
               box(24, 512, 375, 36), pal.ink, 14, true);
        button(g, 2, box(635, 512, 36, 36), Icon::Prev);
        button(g, 3, box(784, 512, 36, 36), Icon::Next);
        g.text(to_wstring(visible.empty() ? 0 : first + 1) + L" – " +
                   to_wstring(std::min(first + page, int(visible.size()))),
               box(674, 512, 108, 36), pal.sub, 13, false, true);
        g.text(status, box(24, 553, 432, 46), pal.sub, 13, false, false, true);
        if (selected >= 0 && !busy) {
            auto& a = apps[visible[selected]];
            button(g, 8, box(463, 554, 92, 40), Icon::Info, false, L"详情");
            if (local(a.folder))
                button(g, 7, box(558, 554, 132, 40), Icon::Folder, false, L"安装目录");
            button(g, 6, box(700, 554, 125, 40), Icon::Trash, false, L"卸载", true);
        }
    }
} list;
} // namespace
void show() {
    list.show();
}
void stop() {
    list.worker.finish();
    list.dispose();
}
} // namespace programs
