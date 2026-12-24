#pragma once
#include "base.h"
#include <winhttp.h>
#include <format>
namespace sodaHttp {
inline wstring encodedResource(const wstring& resource) {
    auto bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, resource.data(), int(resource.size()),
                                     nullptr, 0, nullptr, nullptr);
    need(bytes > 0);
    std::string utf8(bytes, 0);
    need(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, resource.data(), int(resource.size()),
                             utf8.data(), bytes, nullptr, nullptr) == bytes);
    wstring encoded;
    for (unsigned char c : utf8) {
        if (c <= 32 || c >= 127)
            encoded += std::format(L"%{:02X}", c);
        else
            encoded += wchar_t(c);
    }
    return encoded;
}
struct HttpHandle {
    HINTERNET value;
    explicit HttpHandle(HINTERNET p) : value(p) { need(p != nullptr); }
    HttpHandle(const HttpHandle&) = delete;
    ~HttpHandle() { WinHttpCloseHandle(value); }
};
} // namespace sodaHttp
