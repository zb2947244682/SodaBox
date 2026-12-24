#include "file_offer.hpp"
namespace gba {
bool openApk(const fs::path& file) {
    if (_wcsicmp(file.extension().c_str(), L".apk"))
        return false;
    std::error_code ec;
    auto size = fs::file_size(file, ec);
    if (ec || !fs::is_regular_file(file, ec) || size < 192 || size > 1073741824) {
        confirm(nullptr, L"无法读取安装包，请选择有效且不超过 1 GiB 的 APK 文件。", L"知道了", true);
        return true;
    }
    shareFile(nullptr, file, {}, true, true);
    return true;
}
void shareApk(HWND owner, const fs::path& root) {
    auto setting = root / L"last-apk.bin";
    std::error_code ec;
    auto size = fs::file_size(setting, ec);
    fs::path previous;
    if (!ec && size && size <= 65536 && size % sizeof(wchar_t) == 0) {
        wstring path(size / sizeof(wchar_t), 0);
        if (std::ifstream(setting, std::ios::binary).read(reinterpret_cast<char*>(path.data()), size) &&
            path.find(wchar_t(0)) == wstring::npos &&
            !_wcsicmp(fs::path(path).extension().c_str(), L".apk"))
            previous = path;
    }
    auto file = pickApk(owner, previous);
    if (file.empty())
        return;
    auto start = reinterpret_cast<const BYTE*>(file.c_str());
    saveFile(setting, Bytes(start, start + file.native().size() * sizeof(wchar_t)));
    if (fs::file_size(file) > 1073741824) {
        confirm(owner, L"请选择不超过 1 GiB 的 APK。", L"知道了", true);
        return;
    }
    shareFile(owner, file, {}, true);
}
} // namespace gba
