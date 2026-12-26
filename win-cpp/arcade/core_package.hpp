#pragma once
#include "base.h"
#include "download_http.h"
#include <archive.h>
#include <archive_entry.h>
#include <bcrypt.h>
#include <fstream>
#include <map>
#include <string_view>
#include "release_key.hpp"

extern fs::path dataDir();
namespace modules {
inline constexpr size_t limit = 384u << 20;
inline const std::map<wstring, wstring> ids{{L"NES", L"nes"}, {L"NDS", L"nds"}, {L"SFC", L"sfc"},
                                            {L"PSX", L"psx"}, {L"PSP", L"psp"}, {L"PS2", L"ps2"},
                                            {L"PS3", L"ps3"}};
inline bool optionalCore(const wstring& id) { return id == L"PSP" || id == L"PS3"; }
inline Bytes embedded(const wstring& id, HMODULE exe = nullptr) {
    need(!optionalCore(id));
    auto name = ids.at(id) + L"_sodacore";
    auto resource = FindResourceW(exe, name.c_str(), RT_RCDATA);
    need(resource != nullptr);
    auto size = SizeofResource(exe, resource);
    auto bytes = static_cast<const BYTE*>(LockResource(LoadResource(exe, resource)));
    need(bytes && size > 96 && size <= limit);
    return Bytes(bytes, bytes + size);
}
inline fs::path folder(const wstring& id) {
    return dataDir() / L"Arcade" / L"Cores" / ids.at(id);
}
inline fs::path executable() {
    wchar_t self[32768]{};
    DWORD n = GetModuleFileName(nullptr, self, 32768);
    need(n && n < 32768);
    return self;
}
inline fs::path bundled(const wstring& id) {
    return executable().parent_path() / L"游戏厅核心" / L"win64" / (ids.at(id) + L".sodacore");
}
inline bool version(const std::string& text) {
    return text.size() == 16 && text.find_first_not_of("0123456789ABCDEF") == std::string::npos;
}
inline fs::path current(const wstring& id) {
    std::string tag;
    std::ifstream(folder(id) / "current.txt") >> tag;
    if (!version(tag))
        return {};
    auto path = folder(id) / tag / "core.dll";
    return fs::is_regular_file(path) ? path : fs::path{};
}
inline void remove(const wstring& id) {
    need(optionalCore(id));
    auto dir = folder(id);
    if (!fs::exists(dir))
        return;
    fs::remove(dir / "current.txt");
    for (auto& entry : fs::directory_iterator(dir)) {
        if (version(entry.path().filename().string()) &&
            !(GetFileAttributesW(entry.path().c_str()) & FILE_ATTRIBUTE_REPARSE_POINT))
            fs::remove_all(entry.path());
    }
}
inline Bytes read(const fs::path& path, size_t maxSize = limit) {
    auto n = fs::file_size(path);
    need(n && n <= maxSize);
    Bytes data(static_cast<size_t>(n));
    std::ifstream in(path, std::ios::binary);
    need(bool(in.read(reinterpret_cast<char*>(data.data()), data.size())));
    return data;
}
inline Bytes download(const wstring& id, const std::function<void(int)>& progress) {
    using namespace sodaHttp;
    HttpHandle session(
        WinHttpOpen(L"SodaArcade", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0));
    need(WinHttpSetTimeouts(session.value, 6000, 8000, 8000, 25000));
    HttpHandle host(WinHttpConnect(session.value, L"8.141.5.105", INTERNET_DEFAULT_HTTP_PORT, 0));
    auto path = L"/downloads/" + ids.at(id) + L".sodacore";
    HttpHandle request(WinHttpOpenRequest(host.value, L"GET", path.c_str(), nullptr, nullptr, nullptr, 0));
    DWORD redirects = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    need(WinHttpSetOption(request.value, WINHTTP_OPTION_REDIRECT_POLICY, &redirects, sizeof(redirects)));
    need(WinHttpSendRequest(request.value, nullptr, 0, nullptr, 0, 0, 0) &&
         WinHttpReceiveResponse(request.value, nullptr));
    DWORD size = sizeof(DWORD), status{}, n{};
    need(WinHttpQueryHeaders(request.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                             &status, &size, nullptr) &&
         status == 200);
    need(WinHttpQueryHeaders(request.value, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                             nullptr, &n, &size, nullptr) &&
         n > 96 && n <= limit);
    Bytes data(n);
    int percent = -1;
    for (DWORD pos = 0; pos < n;) {
        DWORD got{};
        need(WinHttpReadData(request.value, data.data() + pos, std::min<DWORD>(n - pos, 65536), &got) &&
             got);
        pos += got;
        int value = int(pos * 100ull / n);
        if (value != percent)
            progress(percent = value);
    }
    return data;
}
inline void verify(Bytes& data) {
    need(data.size() > 96 && data.size() <= limit);
    BCRYPT_ALG_HANDLE alg{};
    need(BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) >= 0);
    Finally close{[&] { BCryptCloseAlgorithmProvider(alg, 0); }};
    BCRYPT_KEY_HANDLE key{};
    BYTE publicKey[] = SODA_PUBLIC_KEY;
    need(BCryptImportKeyPair(alg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, publicKey, sizeof(publicKey), 0) >=
         0);
    Finally free{[&] { BCryptDestroyKey(key); }};
    BYTE digest[32]{};
    ULONG n = ULONG(data.size() - 64);
    need(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, data.data(), n, digest, sizeof(digest)) >= 0);
    need(BCryptVerifySignature(key, nullptr, digest, sizeof(digest), data.data() + n, 64, 0) >= 0);
}
inline fs::path install(const wstring& id, Bytes data, fs::path base = {}) {
    verify(data);
    if (base.empty())
        base = folder(id);
    std::string header = "SODA1 " + std::string(id.begin(), id.end()) + " ";
    std::string_view signedPart(reinterpret_cast<const char*>(data.data()), data.size() - 64);
    need(signedPart.starts_with(header));
    std::string tag(signedPart.substr(header.size(), 16));
    need(version(tag) && signedPart[header.size() + 16] == '\n');
    signedPart.remove_prefix(header.size() + 17);
    auto packed = archive_read_new();
    need(packed != nullptr);
    Finally release{[&] { archive_read_free(packed); }};
    archive_read_support_format_zip(packed);
    need(archive_read_open_memory(packed, signedPart.data(), signedPart.size()) == ARCHIVE_OK);
    auto dir = base / tag;
    if (!optionalCore(id) && fs::is_regular_file(dir / "core.dll"))
        return dir / "core.dll";
    fs::create_directories(base);
    auto stage =
        base / (L"stage-" + to_wstring(GetCurrentProcessId()) + L"-" + to_wstring(GetTickCount64()));
    need(fs::create_directory(stage));
    auto pointer = stage;
    pointer += L".txt";
    Finally discard{[&] {
        std::error_code ec;
        fs::remove_all(stage, ec);
        fs::remove(pointer, ec);
    }};
    archive_entry* e{};
    size_t remaining = 1024ull << 20;
    int rc;
    while ((rc = archive_read_next_header(packed, &e)) == ARCHIVE_OK) {
        need(archive_entry_filetype(e) == AE_IFREG && !archive_entry_symlink(e) &&
             !archive_entry_hardlink(e));
        auto raw = archive_entry_pathname_utf8(e);
        need(raw != nullptr);
        std::string name(raw);
        need(!name.empty() && name.size() < 240 && name[0] != '/' && name.find("..") == std::string::npos &&
             name.find_first_of("\\:") == std::string::npos);
        auto path = stage / fs::path(reinterpret_cast<const char8_t*>(raw));
        fs::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary);
        char buffer[65536];
        for (;;) {
            auto n = archive_read_data(packed, buffer, sizeof(buffer));
            if (n == 0)
                break;
            need(n > 0 && size_t(n) <= remaining);
            remaining -= size_t(n);
            out.write(buffer, n);
        }
        out.close();
        need(out.good());
    }
    need(rc == ARCHIVE_EOF && fs::is_regular_file(stage / "core.dll"));
    auto module = LoadLibraryExW((stage / "core.dll").c_str(), nullptr,
                                 LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    need(module != nullptr);
    bool valid = GetProcAddress(module, "retro_run") && GetProcAddress(module, "retro_load_game") &&
                 GetProcAddress(module, "retro_init");
    FreeLibrary(module);
    need(valid);
    if (!fs::exists(dir))
        fs::rename(stage, dir);
    std::ofstream(pointer) << tag << std::endl;
    need(MoveFileExW(pointer.c_str(), (base / "current.txt").c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH));
    return dir / "core.dll";
}
inline void launch(const wstring& id, const fs::path& rom) {
    need(ids.contains(id) && (!optionalCore(id) || !current(id).empty()) && !rom.empty());
    auto exe = executable();
    wstring cmd = L"\"" + exe.wstring() + L"\" --run-core " + id + L" \"" + rom.wstring() + L"\" " +
                  to_wstring(theme);
    STARTUPINFO si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    need(CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        exe.parent_path().c_str(), &si, &pi));
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}
} // namespace modules
