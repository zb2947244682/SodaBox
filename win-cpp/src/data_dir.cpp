#include "base.h"
#include <shlobj.h>
fs::path dataDir() {
    PWSTR p{};
    check(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p));
    Finally guard{[&] { CoTaskMemFree(p); }};
    auto folder = fs::path(p) / L"LiteBox";
    fs::create_directories(folder);
    return folder;
}
