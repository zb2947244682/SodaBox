#include "bindings.h"
#include "md_share.h"
#include "record.h"
#include "tools.h"
#include "gba.h"
#include "app_update.h"
#include "pack.h"
#include "menus.h"
#include <fstream>
#include <shlobj.h>
extern fs::path dataDir();
#ifdef LITEBOX_PROBE
constexpr auto hostClass = L"LiteBox.Measure.47F39E";
void measureIdle();
#else
constexpr auto hostClass = L"LiteBox.Tray.47F39E";
#endif
constexpr UINT trayEvent = WM_APP + 1;
static UINT explorer;
static bool icon(DWORD op) {
    NOTIFYICONDATA n{sizeof(n)};
    n.hWnd = hub;
    n.uID = 1;
    n.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    n.uCallbackMessage = trayEvent;
    n.hIcon = LoadIcon(GetModuleHandle(nullptr), MAKEINTRESOURCE(101));
    wcscpy_s(n.szTip, L"汽水盒子\n单击打开全部功能，右键查看工具和设置");
    return Shell_NotifyIcon(op, &n) != 0;
}
namespace pack {
HRESULT explorerMenu(bool, bool markdown = false, bool git = false);
}
namespace notes {
void show(fs::path path = {});
bool supported(const fs::path&);
bool canExit();
void stop();
} // namespace notes
namespace tiers { void show(); void stop(); }
namespace launcher {
void show(std::function<void(int)>, bool);
void stop();
} // namespace launcher
namespace programs {
void show();
void stop();
} // namespace programs
static void dispatchTool(int cmd);
static Worker startupReader, installWorker;
static bool updatingMenu = false;
static bool updatingMarkdown = false;
static void deployMarkdown(bool enable) {
    updatingMarkdown = true;
    installWorker.run([enable] {
        HRESULT hr = pack::explorerMenu(enable, true);
        if (!enable && SUCCEEDED(hr)) {
            try {
                notes::shareService(false);
            } catch (...) {
                hr = E_FAIL;
            }
        }
        post([enable, hr] {
            updatingMarkdown = false;
            if (FAILED(hr)) {
                wchar_t code[16]{};
                swprintf_s(code, L"0x%08X", unsigned(hr));
                showNotice(wstring(enable ? L"MD 经典菜单可用，一级菜单安装失败 " : L"MD 菜单卸载失败 ") +
                               code,
                           true);
            } else
                showNotice(enable ? L"已安装 MD 查看、生成文档和转图菜单" : L"已卸载 MD 右键服务", false);
        });
    });
}
[[maybe_unused]] static void menu() {
    vector<Option> items{{24, L"全部功能", Icon::Grid, bindings::label(24)},
                         {25, L"快捷键设置", Icon::Keyboard, bindings::label(25)},
                         {},
                         {2, L"截取屏幕", Icon::Capture, bindings::label(2)},
                         {42, L"网络诊断", Icon::Monitor, bindings::label(42)},
                         {41, L"发送 APK", Icon::Document, bindings::label(41)},
                         {40, L"远程协助", Icon::Monitor, bindings::label(40)},
                         {20, L"压缩与解压", Icon::Folder, bindings::label(20)},
                         {23, L"软件卸载", Icon::Trash, bindings::label(23)}};
    if (recording::active())
        items.insert(items.begin(), {30, L"停止屏幕录制", Icon::Close, bindings::label(30)});
    else
        items.insert(items.begin() + 4, {28, L"屏幕录制", Icon::Monitor, bindings::label(28)});
    if (bindings::missing())
        items.push_back({4, L"重试注册快捷键", Icon::Refresh});
    items.push_back({});
    items.push_back({13, L"外观", Icon::Palette,
                     theme == 1   ? L"浅色"
                     : theme == 2 ? L"深色"
                                  : L"跟随系统",
                     false, false, true});
    const size_t index = items.size();
    items.push_back({5, L"登录时启动", Icon::Launch, L"…"});
    items.push_back({});
    items.push_back({6, L"退出汽水盒子", Icon::Power});
    auto rows = std::make_shared<vector<Option>>(std::move(items));
    startupReader.run([weak = std::weak_ptr(rows), index] {
        int state = -1;
        try {
            state = startup();
        } catch (...) {
        }
        post([weak, index, state] {
            if (auto current = weak.lock()) {
                auto& row = current->at(index);
                row.shortcut = state < 0 ? L"不可用" : state ? L"已开启" : L"已关闭";
                row.chosen = state == 1;
                if (activePanel)
                    InvalidateRect(activePanel, nullptr, FALSE);
            }
        });
    });
    SetForegroundWindow(hub);
    int cmd = popupMenu(hub, *rows, L"汽水盒子");
    rows.reset();
    if (cmd == 13)
        cmd = popupMenu(hub,
                        {{10, L"跟随系统", Icon::Monitor, L"", theme == 0},
                         {11, L"浅色", Icon::Sun, L"", theme == 1},
                         {12, L"深色", Icon::Moon, L"", theme == 2}},
                        L"外观");
    PostMessage(hub, WM_NULL, 0, 0);
    dispatchTool(cmd);
}
static void dispatchTool(int cmd) {
    switch (cmd) {
    case 33:
        tiers::show();
        break;
    case 31:
        notes::copyClipboardMarkdown();
        break;
    case 44: {
        if (updatingMenu)
            break;
        bool enable = !gitMenuInstalled();
        if (!confirm(hub, enable ? L"安装文件夹和目录空白处的 Git 经典菜单及 Windows 11 一级菜单？内置未签名 MSIX 需管理员权限。"
                                 : L"移除 Git 右键菜单？已添加的仓库会保留。",
                     enable ? L"安装" : L"卸载"))
            break;
        if (enable)
            gitMenuService(true);
        updatingMenu = true;
        installWorker.run([enable] {
            HRESULT hr = pack::explorerMenu(enable, false, true);
            if (!enable && SUCCEEDED(hr)) {
                try { gitMenuService(false); } catch (...) { hr = E_FAIL; }
            }
            post([enable, hr] {
                updatingMenu = false;
                showNotice(FAILED(hr) ? (enable ? L"Git 经典菜单可用，一级菜单安装失败" : L"Git 菜单卸载失败，请重试")
                                      : (enable ? L"已安装 Git 右键服务" : L"已卸载 Git 右键服务"), FAILED(hr));
            });
        });
        break;
    }
    case 32: {
        if (updatingMarkdown)
            break;
        bool enable = !notes::shareInstalled();
        if (!confirm(
                hub,
                enable ? L"安装桌面、文件夹和 Markdown 文件的经典与一级菜单？内置未签名 MSIX 需管理员权限。"
                       : L"移除 Markdown 查看、生成文档和转图片菜单？",
                enable ? L"安装" : L"卸载"))
            break;
        if (enable)
            notes::shareService(true);
        deployMarkdown(enable);
        break;
    }
    case 25:
        bindings::show();
        break;
    case 24:
        launcher::show(dispatchTool, updatingMenu);
        break;
    case 23:
        programs::show();
        break;
    case 22:
        menus::show();
        break;
    case 20:
        pack::show();
        break;
    case 21: {
        if (updatingMenu)
            break;
        bool enable = !pack::installed();
        if (enable &&
            !confirm(
                hub,
                L"安装经典菜单及 Windows 11 一级菜单？内置未签名 MSIX 需管理员权限，可能影响所有用户。",
                L"安装"))
            break;
        updatingMenu = true;
        installWorker.run([enable] {
            wstring message;
            try {
                auto hr = pack::explorerMenu(enable);
                if (enable)
                    pack::service(true, HKEY_CURRENT_USER, SUCCEEDED(hr));
                if (FAILED(hr)) {
                    wchar_t code[20]{};
                    swprintf_s(code, L"0x%08X", unsigned(hr));
                    message = wstring(enable ? L"单项经典菜单已安装。一级菜单和多选菜单安装失败。"
                                             : L"一级菜单卸载失败，请重试。") +
                              code;
                } else
                    message = enable ? L"压缩菜单已注册。右键文件或文件夹（可多选）选择「汽水盒子 · "
                                       L"添加到压缩包」。若未显示，请重新登录 Windows。"
                                     : L"已移除汽水盒子压缩菜单和打开方式注册。";
                if (!enable && SUCCEEDED(hr))
                    pack::service(false);
            } catch (...) {
                message = L"无法更新压缩服务，请检查注册表权限。";
            }
            post([message] {
                updatingMenu = false;
                confirm(hub, message, L"知道了", true);
            });
        });
        break;
    }
    case 41:
        gba::shareApk(hub, dataDir());
        break;
    case 40:
        showMeeting();
        break;
    case 19:
        showCast();
        break;
    case 17:
        toggleOtp();
        break;
    case 15:
        showBili();
        break;
    case 16:
        showUsb();
        break;
    case 1:
        historyShow();
        break;
    case 2:
        snipShow();
        break;
    case 3:
        viewerShow();
        break;
    case 4:
        bindings::registerKeys();
        break;
    case 5:
        try {
            startup(!startup());
        } catch (...) {
            warn(L"无法更改自启，请检查任务计划程序及管理员权限。");
        }
        break;
    case 7:
        favoritesShow();
        break;
    case 8:
        collect(true);
        break;
    case 9:
        if (confirm(hub, L"清空历史和系统剪贴板，保留常用内容？", L"清空"))
            clearClipboard(true);
        break;
    case 28:
    case 29:
    case 30:
        recording::control(cmd);
        break;
    case 43:
        showCompression();
        break;
    case 42:
        showNetwork();
        break;
    case 27:
        showGit();
        break;
    case 26:
        notes::show();
        break;
    case 6:
        if (notes::canExit())
            PostQuitMessage(0);
        break;
    case 10:
    case 11:
    case 12: {
        theme = cmd - 10;
        EnumThreadWindows(
            GetCurrentThreadId(),
            [](HWND window, LPARAM) -> BOOL {
                PostMessage(window, WM_THEMECHANGED, 0, 0);
                return TRUE;
            },
            0);
        std::ofstream out(dataDir() / L"theme.txt");
        out << theme;
        out.close();
        need(out.good());
        break;
    }
    }
}
static void openPath(const wstring& payload, int mode) {
    auto end = payload.find(L'\0');
    auto path = payload.substr(0, end);
    if (!mode && end == wstring::npos && gba::openApk(path))
        return;
    vector<fs::path> extra;
    while (end != wstring::npos) {
        if (mode != 5 && (mode < 1 || mode > 3))
            return;
        auto start = end + 1;
        end = payload.find(L'\0', start);
        fs::path item = payload.substr(start, end - start);
        if (!item.is_absolute())
            return;
        extra.push_back(std::move(item));
    }
    if (mode == 8)
        showGit(path);
    else if (mode == 7)
        notes::saveClipboardMarkdown(path);
    else if (mode == 6)
        notes::copyMarkdown(path, true, GetClipboardSequenceNumber());
    else if (mode || pack::supported(path))
        pack::show(mode ? mode : 4, path, extra);
    else if (supported(path))
        viewerShow(path);
    else if (notes::supported(path))
        notes::show(path);
}
static LRESULT CALLBACK host(HWND h, UINT m, WPARAM a, LPARAM b) {
    try {
#ifndef LITEBOX_PROBE
        if (m == WM_HOTKEY && bindings::capture(a, b))
            return 0;
        // Capture before any modal hotkey handling closes the subject of the shot.
        if (m == WM_HOTKEY && a >= 1 && a <= bindings::actions.size() &&
            bindings::actions[a - 1].command == 2) {
            snipShow();
            return 0;
        }
        if ((m == trayEvent || (m == WM_HOTKEY && a != 5)) && handleFileDialogEvent(m == WM_HOTKEY ? a : 0))
            return 0;
        if (activePanel && (m == WM_HOTKEY || m == trayEvent)) {
            if (m == WM_HOTKEY && a == 5)
                clearClipboard(true);
            else if (m == WM_HOTKEY && !snipOverlay)
                PostMessage(activePanel, Panel::switchShortcut, a, b);
            return 0;
        }
#endif
        if (explorer && m == explorer) {
            if (icon(NIM_ADD))
                KillTimer(h, 8);
            return 0;
        }
        switch (m) {
        case WM_CLOSE:
            if (notes::canExit())
                PostQuitMessage(0);
            else if (!appUpdate::pending.empty()) {
                DeleteFileW(appUpdate::pending.c_str());
                appUpdate::pending.clear();
            }
            return 0;
        case ready:
            deliver();
            return 0;
        case WM_HOTKEY:
#ifndef LITEBOX_PROBE
            if (a == 5)
                clearClipboard(true);
            else if (a >= 1 && a <= bindings::actions.size()) {
                const auto& binding = bindings::actions[a - 1];
                if (!Window::toggleShortcut(binding.command))
                    dispatchTool(binding.command);
            } else if (a > 100 && a <= 109)
                pasteSlot(int(a) - 100);
#endif
            return 0;
        case WM_TIMER:
            if (a == 3)
                changed();
            if (a == 8) {
                static int retries = 0;
                if (icon(NIM_ADD))
                    KillTimer(h, 8);
                else if (++retries == 20) {
                    KillTimer(h, 8);
                    confirm(nullptr, L"系统托盘不可用，汽水盒子即将退出。", L"关闭", true);
                    PostQuitMessage(1);
                }
            }
            return 0;
        case WM_CLIPBOARDUPDATE:
#ifndef LITEBOX_PROBE
            changed();
#endif
            return 0;
        case trayEvent:
#ifndef LITEBOX_PROBE
            if (b == WM_RBUTTONUP)
                menu();
            if (b == WM_LBUTTONUP)
                dispatchTool(24);
#endif
            return 0;
        case WM_COPYDATA: {
            auto d = (COPYDATASTRUCT*)b;
            if (d && d->dwData == 81 && !d->cbData) {
                post([] { notes::viewClipboardMarkdown(); });
                return TRUE;
            }
            if (d && d->dwData == 79 && !d->cbData) {
                post([] { dispatchTool(24); });
                return TRUE;
            }
            if (d && d->dwData == 78 && !d->cbData) {
                post([] { notes::copyClipboardMarkdown(); });
                return TRUE;
            }
            if (d && ((d->dwData >= 71 && d->dwData <= 77) || d->dwData == 80 || d->dwData == 82) && d->cbData >= 4 &&
                d->cbData <= 65536 && !(d->cbData % 2) && d->lpData &&
                !static_cast<const wchar_t*>(d->lpData)[d->cbData / 2 - 1]) {
                wstring path((wchar_t*)d->lpData, d->cbData / 2 - 1);
                post([path, mode = d->dwData == 82 ? 8 : d->dwData == 80 ? 7 : int(d->dwData - 71)] { openPath(path, mode); });
                return TRUE;
            }
            return FALSE;
        }
        }
    } catch (...) {
        warn(L"无法完成操作，请检查磁盘、权限及系统资源。");
    }
    return DefWindowProc(h, m, a, b);
}
static int runApplication(HINSTANCE instance) {
    try {
        Apartment com;
        wstring path;
        int argc{}, mode{};
        bool clipboardImage = false, clipboardView = false, trayOnly = false;
        auto argv = CommandLineToArgvW(GetCommandLine(), &argc);
        if (argv) {
            Finally freeArgs{[&] { LocalFree(argv); }};
            trayOnly = argc == 2 && !wcscmp(argv[1], L"--tray");
            clipboardView = argc == 2 && !wcscmp(argv[1], L"--md-view");
            clipboardImage = argc == 2 && !wcscmp(argv[1], L"--md-clipboard");
            if (argc >= 3) {
                for (auto verb : {L"--zip", L"--7z", L"--pack", L"--browse", L"--extract", L"--md-image",
                                  L"--md-save", L"--git"}) {
                    ++mode;
                    if (wstring(argv[1]) == verb)
                        break;
                    if (mode == 8)
                        return 1;
                }
            }
            if (mode >= 4 && mode != 5 && argc != 3)
                return 1;
            for (int i = (mode || clipboardImage || clipboardView || trayOnly) ? 2 : 1; i < argc; ++i) {
                if (!*argv[i])
                    return 1;
                if (!path.empty())
                    path += L'\0';
                if ((mode == 7 || mode == 8) && !wcscmp(argv[i], L"@desktop")) {
                    PWSTR desktopPath{};
                    check(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desktopPath));
                    Finally release{[&] { CoTaskMemFree(desktopPath); }};
                    path = desktopPath;
                } else
                    path += fs::absolute(argv[i]).lexically_normal().wstring();
                if (path.size() >= 32768)
                    return 1;
            }
        }
        HANDLE mutex = CreateMutex(nullptr, FALSE, (wstring(L"Local\\") + hostClass).c_str());
        auto status = GetLastError();
        need(mutex != nullptr);
        Finally close{[&] { CloseHandle(mutex); }};
        if (status == ERROR_ALREADY_EXISTS) {
            if (!trayOnly) {
                HWND other{};
                for (int i = 0; i < 60 && !other; i++) {
                    other = FindWindow(hostClass, nullptr);
                    if (!other)
                        Sleep(25);
                }
                DWORD pid{};
                GetWindowThreadProcessId(other, &pid);
                if (pid && !clipboardImage)
                    AllowSetForegroundWindow(pid);
                COPYDATASTRUCT d{ULONG_PTR(mode == 8 ? 82 : mode == 7 ? 80 : 71 + mode), DWORD((path.size() + 1) * 2),
                                 path.data()};
                if (clipboardView)
                    d = {81, 0, nullptr};
                else if (clipboardImage)
                    d = {78, 0, nullptr};
                else if (path.empty())
                    d = {79, 0, nullptr};
                DWORD_PTR accepted{};
                need(other &&
                     SendMessageTimeout(other, WM_COPYDATA, 0, LPARAM(&d), SMTO_ABORTIFHUNG, 3000,
                                        &accepted) &&
                     accepted);
            }
            return 0;
        }
        registerUI();
        WNDCLASS wc{};
        wc.hInstance = instance;
        wc.lpfnWndProc = host;
        wc.lpszClassName = hostClass;
        need(RegisterClass(&wc) != 0);
        explorer = RegisterWindowMessage(L"TaskbarCreated");
        hub =
            CreateWindow(hostClass, L"汽水盒子", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
        need(hub != nullptr);
        ChangeWindowMessageFilterEx(hub, explorer, MSGFLT_ALLOW, nullptr);
        std::ifstream in(dataDir() / L"theme.txt");
        int pref{};
        if (in >> pref && pref >= 0 && pref <= 2)
            theme = pref;
#ifdef LITEBOX_PROBE
        need(icon(NIM_ADD));
#else
        if (!icon(NIM_ADD))
            need(SetTimer(hub, 8, 1000, nullptr) != 0);
#endif
        Finally cleanup{[] {
            RemoveClipboardFormatListener(hub);
            bindings::stop();
            startupReader.finish();
            installWorker.finish();
            stopMeeting();
            stopCast();
            stopOtp();
            icon(NIM_DELETE);
            notes::stop();
            tiers::stop();
            launcher::stop();
            programs::stop();
            menus::stop();
            pack::stop();
            stopUsb();
            recording::shutdown();
            stopCompression();
            stopNetwork();
            stopGit();
            stopBili();
            shutdownModules();
            DestroyWindow(hub);
        }};
#ifdef LITEBOX_PROBE
        measureIdle();
#else
        try {
            if (notes::upgradeShareService())
                deployMarkdown(true);
        } catch (...) {
            showNotice(L"桌面转图菜单更新失败，请重新安装 MD 右键服务", true);
        }
        startupReader.run([] {
            try {
                startup(2);
            } catch (...) {
                post([] { warn(L"无法检查登录启动参数，可重新启用「登录时启动」以修复。"); });
            }
        });
        bindings::load();
        loadSlots();
        bindings::registerKeys();
        if (pack::installed() &&
            RegGetValueW(
                HKEY_CURRENT_USER, LR"(Software\Classes\AllFilesystemObjects\shell\LiteBox.MultiPack)",
                L"SodaBatchExtract", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
            updatingMenu = true;
            installWorker.run([] {
                bool ok = false;
                try {
                    if (SUCCEEDED(pack::explorerMenu(true))) {
                        pack::service(true);
                        ok = true;
                    }
                } catch (...) {
                }
                post([ok] {
                    updatingMenu = false;
                    if (!ok)
                        warn(L"多选压缩与解压菜单升级失败，请从全部功能重新安装压缩服务");
                });
            });
        }
#endif
        if (!AddClipboardFormatListener(hub))
            warn(L"注册剪贴板监听失败。");
        if (clipboardView)
            notes::viewClipboardMarkdown();
        else if (clipboardImage)
            notes::copyClipboardMarkdown();
        else if (!path.empty())
            openPath(path, mode);
#ifndef LITEBOX_PROBE
        else if (!trayOnly)
            dispatchTool(24);
#endif
        MSG msg{};
        while (GetMessage(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        return 0;
    } catch (...) {
#ifndef LITEBOX_PROBE
        try {
            confirm(nullptr, L"汽水盒子启动失败，请检查系统托盘、数据目录及已运行实例。", L"关闭", true);
        } catch (...) {
        }
#endif
        return 1;
    }
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int) {
    return appUpdate::finish(runApplication(instance));
}
