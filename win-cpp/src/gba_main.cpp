#include "gba.h"
#include "../arcade/game_input.hpp"
#include "tools.h"
#include "app_update.h"
#include <fstream>

extern fs::path dataDir();
int runArcade(HINSTANCE, bool, const fs::path& = {});
wstring chooseRomPlatform(const fs::path&);
bool needsCore(const wstring&);
extern const wchar_t* panelBrand;

namespace {
constexpr int bossKey = 0x5342;
bool bound = false;
HWND previousFront{};
std::vector<HWND> concealed;

bool foregroundHere() {
    DWORD pid{};
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

// Only keep a system-wide binding while restoring hidden windows or playing.
void updateBinding() {
    bool wanted = previousFront || foregroundHere();
    if (wanted && !bound)
        bound = RegisterHotKey(hub, bossKey, MOD_CONTROL | MOD_NOREPEAT, 'B') != 0;
    else if (!wanted && bound) {
        UnregisterHotKey(hub, bossKey);
        bound = false;
    }
}
void CALLBACK focusChanged(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    updateBinding();
}

// Other console cores run in a separate instance of this same executable.
BOOL CALLBACK collectWindow(HWND h, LPARAM param) {
    if (!IsWindowVisible(h) || GetPropW(h, arcade::bossMarker)) return TRUE;
    DWORD pid{};
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId()) {
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process) return TRUE;
        wchar_t path[32768];
        DWORD size = DWORD(std::size(path));
        BOOL ok = QueryFullProcessImageNameW(process, 0, path, &size);
        CloseHandle(process);
        if (!ok || _wcsicmp(path, reinterpret_cast<const wchar_t*>(param))) return TRUE;
    }
    concealed.push_back(h);
    return TRUE;
}

void restoreWindows() {
    // Activate the original window as it becomes visible, after all the others.
    // Keep the marker until SW_SHOW completes so another process cannot exit
    // its player loop in the middle of the transition.
    for (auto it = concealed.rbegin(); it != concealed.rend(); ++it) {
        HWND h = *it;
        if (h == previousFront || GetPropW(h, arcade::bossMarker) != hub) continue;
        ShowWindow(h, SW_SHOWNA);
        RemovePropW(h, arcade::bossMarker);
    }
    concealed.clear();
    if (GetPropW(previousFront, arcade::bossMarker) == hub) {
        ShowWindow(previousFront, SW_SHOW);
        RemovePropW(previousFront, arcade::bossMarker);
        SetForegroundWindow(previousFront);
        SetActiveWindow(previousFront);
    }
    previousFront = nullptr;
}

void toggleBoss() {
    if (previousFront) {
        restoreWindows();
    } else if (foregroundHere()) {
        wchar_t path[32768];
        if (!GetModuleFileNameW(nullptr, path, DWORD(std::size(path)))) return;
        HWND front = GetForegroundWindow();
        if (!front || !foregroundHere()) return;
        previousFront = front;
        EnumWindows(collectWindow, reinterpret_cast<LPARAM>(path));
        for (HWND h : concealed)
            if (SetPropW(h, arcade::bossMarker, hub))
                ShowWindowAsync(h, SW_HIDE);
    }
}
} // namespace

static LRESULT CALLBACK dispatch(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_HOTKEY && w == bossKey) {
        toggleBoss();
        return 0;
    }
    if (message == WM_TIMER && w == bossKey) {
        updateBinding();
        return 0;
    }
    if (message == ready) {
        deliver();
        return 0;
    }
    return DefWindowProc(hwnd, message, w, l);
}

int runCore(const wstring&,const fs::path&,bool);
static int runApplication(HINSTANCE instance) {
    try {
        Apartment apartment;
        gba::standalone = true;
        panelBrand = L"汽水游戏厅";
        registerUI();
        WNDCLASS wc{};
        wc.hInstance = instance;
        wc.lpfnWndProc = dispatch;
        wc.lpszClassName = L"RapidGBA.Messages";
        need(RegisterClass(&wc) != 0);
        hub = CreateWindow(wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, nullptr);
        need(hub != nullptr);
        Finally cleanup{[] {
            stopGba();
            closeNotice();
            DestroyWindow(hub);
        }};
        int pref{};
        if (std::ifstream(dataDir() / L"theme.txt") >> pref && pref >= 0 && pref <= 2)
            theme = pref;
        int argc{};
        auto argv = CommandLineToArgvW(GetCommandLine(), &argc);
        need(argv != nullptr);
        Finally freeArgs{[&] { LocalFree(argv); }};
        HWINEVENTHOOK focus{};
        if (!(argc > 1 && (!wcscmp(argv[1], L"--check-ui") || !wcscmp(argv[1], L"--test-core")))) {
            focus = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                    focusChanged, 0, 0, WINEVENT_OUTOFCONTEXT);
            // Retry when switching between two instances competing for the key.
            SetTimer(hub, bossKey, 250, nullptr);
        }
        Finally releaseKey{[&] {
            if (focus) UnhookWinEvent(focus);
            KillTimer(hub, bossKey);
            if (bound) UnregisterHotKey(hub, bossKey);
            if (previousFront) restoreWindows();
        }};
        if (argc == 5 && !wcscmp(argv[1], L"--run-core")) {
            theme = _wtoi(argv[4]);
            return runCore(argv[2], argv[3], false);
        }
        if (argc == 4 && !wcscmp(argv[1], L"--test-core"))
            return runCore(argv[2], argv[3], true);
        if (argc == 1 || (argc == 2 && !wcscmp(argv[1], L"--check-ui")))
            return runArcade(instance, argc == 2);
        bool player = argc == 2 && !wcscmp(argv[1], L"--player");
        auto file = argc == 2 && !player ? fs::absolute(argv[1]).lexically_normal() : fs::path{};
        if (!player && argc == 2 && gba::openApk(file))
            return 0;
        if (argc != 2) {
            confirm(nullptr, L"请一次打开一个游戏文件或 APK。", L"知道了", true);
            return 1;
        }
        if (!player) {
            auto id = chooseRomPlatform(file);
            if (id.empty()) return 1;
            if (needsCore(id)) {
                if (!confirm(nullptr, L"此游戏需要 PS3 核心，安装后继续启动？", L"安装")) return 0;
                return runArcade(instance, false, file);
            }
            if (id != L"GBA") return runCore(id, file, false);
        }
        showGba(file);
        MSG msg{};
        while (arcade::playerOpen(gba::playerWindow()) && GetMessage(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        return 0;
    } catch (...) {
        return 1;
    }
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int) {
    return appUpdate::finish(runApplication(instance));
}
