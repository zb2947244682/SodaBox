#include <fstream>
#include "download_http.h"
#include <shlobj.h>
namespace sodaUpdate {
using namespace sodaHttp;
fs::path downloadProduct(const wstring& name, const fs::path& folder, std::atomic<int>& percent) {
    auto path = encodedResource(L"/downloads/" + name + L".exe");
    HttpHandle session(WinHttpOpen(L"SodaBox", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0));
    need(WinHttpSetTimeouts(session.value, 8000, 10000, 10000, 30000));
    HttpHandle host(WinHttpConnect(session.value, L"8.141.5.105", INTERNET_DEFAULT_HTTP_PORT, 0));
    HttpHandle request(WinHttpOpenRequest(host.value, L"GET", path.c_str(), nullptr, nullptr, nullptr,
                                          WINHTTP_FLAG_ESCAPE_DISABLE | WINHTTP_FLAG_REFRESH));
    auto h = request.value;
    DWORD disabled = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES;
    need(WinHttpSetOption(h, WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof disabled));
    need(WinHttpSendRequest(h, nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(h, nullptr));
    DWORD status{}, length{}, size = sizeof(DWORD);
    need(WinHttpQueryHeaders(h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                             &status, &size, nullptr) && status == 200);
    need(WinHttpQueryHeaders(h, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                             &length, &size, nullptr) && length >= 1024 && length <= (256u << 20));
    Bytes bytes(length);
    for (DWORD offset = 0; offset < length;) {
        DWORD got{};
        need(WinHttpReadData(h, bytes.data() + offset, std::min<DWORD>(65536, length - offset), &got) && got);
        offset += got;
        percent = int(100ULL * offset / length);
    }
    DWORD pe{};
    memcpy(&pe, bytes.data() + 60, sizeof(pe));
    need(bytes[0] == 'M' && bytes[1] == 'Z' && pe <= length - 24 &&
         !memcmp(bytes.data() + pe, "PE\0\0", 4));
    auto temp = folder / std::format(L".{}.{}.part", name, GetTickCount64());
    HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    need(file != INVALID_HANDLE_VALUE);
    Finally cleanup{[&] { DeleteFileW(temp.c_str()); }};
    DWORD written{};
    auto ok = WriteFile(file, bytes.data(), length, &written, nullptr);
    CloseHandle(file);
    need(ok && written == length);
    // Preserve the Internet zone on NTFS. Never launch a downloaded executable.
    std::ofstream zone(fs::path(temp.wstring() + L":Zone.Identifier"), std::ios::binary);
    zone << "[ZoneTransfer]\r\nZoneId=3\r\n";
    zone.close();
    for (int i = 0; i < 10000; ++i) {
        auto target = folder / (i ? std::format(L"{} ({}).exe", name, i) : name + L".exe");
        if (MoveFileW(temp.c_str(), target.c_str()))
            return target;
        auto error = GetLastError();
        need(error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS);
    }
    throw std::runtime_error("desktop full");
}
fs::path downloadLatest(bool rapid, const fs::path& folder, std::atomic<int>& percent) {
    return downloadProduct(rapid ? L"汽水GBA模拟器" : L"汽水盒子", folder, percent);
}
wstring downloadToDesktop(bool rapid, std::atomic<int>& percent) {
    PWSTR desktop{};
    need(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desktop)));
    Finally release{[&] { CoTaskMemFree(desktop); }};
    return downloadLatest(rapid, desktop, percent).wstring();
}

} // namespace sodaUpdate
