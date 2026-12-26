#include "gba.h"
#include "tools.h"
#include "app_update.h"
#include <fstream>

extern fs::path dataDir();
int runArcade(HINSTANCE, bool);
extern const wchar_t* panelBrand;

static LRESULT CALLBACK dispatch(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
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
        if (argc > 2 || (!player && argc == 2 && _wcsicmp(file.extension().c_str(), L".gba"))) {
            confirm(nullptr, L"请一次打开一个 .gba 游戏文件或 .apk 安装包。", L"知道了", true);
            return 1;
        }
        showGba(file);
        MSG msg{};
        while (IsWindowVisible(gba::playerWindow()) && GetMessage(&msg, nullptr, 0, 0) > 0) {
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
