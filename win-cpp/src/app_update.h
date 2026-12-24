#pragma once
#include "base.h"
#include <format>
#include <winver.h>

namespace appUpdate {
inline fs::path pending;
inline fs::path runningFile() {
    wstring name(32768, 0);
    auto n = GetModuleFileNameW(nullptr, name.data(), DWORD(name.size()));
    need(n && n < name.size());
    name.resize(n);
    return name;
}
struct Version {
    unsigned long long number;
    wstring name, label;
};
inline Version inspect(const fs::path& exe) {
    DWORD unused{};
    DWORD size = GetFileVersionInfoSizeW(exe.c_str(), &unused);
    need(size > 0 && size < 1024 * 1024);
    Bytes info(size);
    need(GetFileVersionInfoW(exe.c_str(), 0, size, info.data()));
    UINT n{};
    void* ptr{};
    need(VerQueryValueW(info.data(), L"\\", &ptr, &n) && n >= sizeof(VS_FIXEDFILEINFO));
    auto v = *static_cast<VS_FIXEDFILEINFO*>(ptr);
    need(v.dwSignature == VS_FFI_SIGNATURE && v.dwFileType == VFT_APP);
    need(VerQueryValueW(info.data(), L"\\StringFileInfo\\080404B0\\OriginalFilename", &ptr, &n) && n);
    return {(static_cast<unsigned long long>(v.dwFileVersionMS) << 32) | v.dwFileVersionLS,
            wstring(static_cast<wchar_t*>(ptr), n - 1),
            std::format(L"{}.{}.{}", HIWORD(v.dwFileVersionMS), LOWORD(v.dwFileVersionMS),
                        HIWORD(v.dwFileVersionLS))};
}
inline bool launch(const fs::path& exe) {
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(exe.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr,
                        exe.parent_path().c_str(), &startup, &process))
        return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}
// Called after normal cleanup, including releasing the tray application mutex.
// Use sibling files so both renames are on one volume. Never overwrite a backup.
inline bool replaceAndStart(const fs::path& exe, const fs::path& staged,
                            bool (*start)(const fs::path&) = launch) {
    auto backup = exe;
    backup += std::format(L".{}.{}.bak", GetCurrentProcessId(), GetTickCount64());
    if (!MoveFileW(exe.c_str(), backup.c_str()))
        return false;
    bool moved = MoveFileW(staged.c_str(), exe.c_str()) != FALSE;
    if (moved && start(exe))
        return true;
    if (moved && !MoveFileW(exe.c_str(), staged.c_str()))
        return false;
    if (MoveFileW(backup.c_str(), exe.c_str()))
        start(exe);
    return false;
}
inline int finish(int code) {
    if (pending.empty())
        return code;
    auto staged = std::exchange(pending, fs::path{});
    if (code == 0 && replaceAndStart(runningFile(), staged))
        return 0;
    DeleteFileW(staged.c_str());
    confirm(nullptr, L"更新未完成。请检查程序目录权限和旧版 .bak 备份，下载文件仍在桌面。", L"知道了", true);
    return 1;
}
} // namespace appUpdate
