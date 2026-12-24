// Run only on a new non-interactive desktop with a purpose-built test peer.
#include "../src/attended.hpp"
#include <cstdio>
namespace {
constexpr UINT report = WM_APP + 195;
constexpr auto label = L"SodaIsolatedReceiver";
unsigned seen{};
LRESULT CALLBACK handler(HWND h, UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
    case WM_CHAR:
        if (w == L'田')
            seen |= 1;
        break;
    case WM_LBUTTONDOWN:
        seen |= 2;
        break;
    case WM_LBUTTONUP:
        seen |= 4;
        break;
    case WM_KEYDOWN:
        if (w == VK_LEFT)
            seen |= 8;
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case report:
        return seen;
    }
    return DefWindowProcW(h, msg, w, l);
}
bool privateDesktop(wstring& name) {
    wchar_t current[128]{};
    DWORD len{};
    if (!GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, current,
                                   sizeof(current), &len))
        return false;
    name = current;
    return name.starts_with(L"SodaAssistTest-");
}
int receiver() {
    wstring desk;
    if (!privateDesktop(desk))
        return 77;
    WNDCLASSW cls{};
    cls.lpfnWndProc = handler;
    cls.hInstance = GetModuleHandle(nullptr);
    cls.lpszClassName = label;
    if (!RegisterClassW(&cls))
        return 1;
    auto h = CreateWindowW(label, desk.c_str(), WS_POPUP | WS_VISIBLE, 0, 0, GetSystemMetrics(SM_CXSCREEN),
                           GetSystemMetrics(SM_CYSCREEN), nullptr, nullptr, cls.hInstance, nullptr);
    if (!h)
        return 1;
    SetFocus(h);
    SetForegroundWindow(h);
    SetTimer(h, 1, 12000, nullptr);
    MSG m{};
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (m.message == WM_TIMER && m.hwnd == h && m.wParam == 1)
            break;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return 0;
}
} // namespace
int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && !wcscmp(argv[1], L"--receiver"))
        return receiver();
    const auto name = L"SodaAssistTest-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                      std::to_wstring(GetTickCount64());
    auto desk = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desk || !SetThreadDesktop(desk)) {
        printf("SKIP: private desktop unavailable (%lu)\n", GetLastError());
        return 77;
    }
    wstring verified;
    if (!privateDesktop(verified) || verified != name) {
        puts("SKIP: could not verify private desktop");
        return 77;
    }
    PROCESS_INFORMATION pi{};
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.lpDesktop = verified.data();
    wchar_t path[32768]{};
    if (!GetModuleFileNameW(nullptr, path, 32768))
        return 1;
    auto cmd = L"\"" + wstring(path) + L"\" --receiver";
    if (!CreateProcessW(path, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
        return 1;
    Finally done{[&] {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }};
    HWND h{};
    for (int i = 0; i < 100; ++i) {
        h = FindWindowW(label, name.c_str());
        if (h && GetForegroundWindow() == h)
            break;
        Sleep(40);
    }
    DWORD child{};
    if (!h || !GetWindowThreadProcessId(h, &child) || child != pi.dwProcessId) {
        DWORD code{};
        GetExitCodeProcess(pi.hProcess, &code);
        printf("SKIP: isolated receiver not found (child status %lu)\n", code);
        return code == 1 ? 1 : 77;
    }
    Finally close{[&] {
        PostMessage(h, WM_CLOSE, 0, 0);
        WaitForSingleObject(pi.hProcess, 1000);
    }};
    if (GetForegroundWindow() != h) {
        puts("No foreground in isolated desktop");
        return 77;
    }
    assist::WindowGrant access;
    auto tryEvents = [&] {
        access.apply({assist::Gesture::Text, L'田', 0});
        access.apply({assist::Gesture::LeftDown, 32000, 32000});
        access.apply({assist::Gesture::LeftUp, 32000, 32000});
        access.apply({assist::Gesture::Key, VK_LEFT, 0});
        Sleep(100);
        return SendMessage(h, report, 0, 0);
    };
    if (tryEvents() != 0)
        return 1;
    if (!access.allowForeground()) {
        puts("Can't grant test window");
        return 77;
    }
    auto flags = tryEvents();
    access.clear();
    printf("Window messages seen mask %lld (expected 15)\n", static_cast<long long>(flags));
    return flags == 15 && !access.valid() ? 0 : 1;
}
