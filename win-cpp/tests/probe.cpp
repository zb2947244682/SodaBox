#include "base.h"
#include <psapi.h>
#include <cstdio>
extern int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int);
static ULONGLONG cpu() {
    FILETIME created, end, k, u;
    need(GetProcessTimes(GetCurrentProcess(), &created, &end, &k, &u) != 0);
    auto ticks = [](FILETIME t) { return (ULONGLONG(t.dwHighDateTime) << 32) + t.dwLowDateTime; };
    return ticks(k) + ticks(u);
}
static bool measured;
void measureIdle() {
    SetTimer(hub, 30, 500, [](HWND hwnd, UINT, UINT_PTR id, DWORD now) {
        KillTimer(hwnd, id);
        static DWORD start;
        static ULONGLONG initial;
        if (id == 30) {
            start = now;
            initial = cpu();
            SetTimer(hwnd, 31, 3000, [](HWND window, UINT, UINT_PTR ident, DWORD time) {
                KillTimer(window, ident);
                auto used = cpu() - initial;
                PROCESS_MEMORY_COUNTERS_EX mem{};
                measured = GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&mem,
                                                sizeof(mem)) != 0;
                printf("elapsed=%lu ms cpu=%.3f ms working_set=%zu private_commit=%zu handles_gdi=%lu\n",
                       time - start, used / 10000., mem.WorkingSetSize, mem.PrivateUsage,
                       GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS));
                PostQuitMessage(0);
            });
        }
    });
}
int main() {
    auto rc = wWinMain(GetModuleHandle(nullptr), nullptr, nullptr, 0);
    if (rc)
        return 77;
    return measured ? 0 : 1;
}
