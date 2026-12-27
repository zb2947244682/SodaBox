#include "base.h"
#include <shlobj.h>
#include <shlwapi.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Management.Deployment.h>
extern fs::path dataDir();
namespace pack {
namespace {
using namespace winrt::Windows::Management::Deployment;
struct MenuPackage {
    const wchar_t* name;
    WORD resource;
};
constexpr MenuPackage archiveMenu{L"JDJY.LiteBox.ArchiveMenu", 106};
constexpr MenuPackage imageMenu{L"JDJY.LiteBox.MarkdownMenu", 108};
constexpr MenuPackage viewMenu{L"JDJY.LiteBox.MarkdownView", 110};
constexpr MenuPackage documentMenu{L"JDJY.LiteBox.MarkdownDocument", 109};
winrt::hstring registeredMenu(const PackageManager& manager, MenuPackage menu) {
    for (auto p : manager.FindPackagesForUser(L"")) {
        auto id = p.Id();
        if (id.Name() == menu.name &&
            wstring(id.Publisher()).contains(L"311729368913984317654407730594956997722"))
            return id.FullName();
    }
    return {};
}
void install(const PackageManager& manager, MenuPackage menu) {
    auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(menu.resource), RT_RCDATA);
    need(resource != nullptr);
    auto bytes = SizeofResource(nullptr, resource);
    auto content = LockResource(LoadResource(nullptr, resource));
    need(content && bytes);
    GUID id{};
    check(CoCreateGuid(&id));
    wchar_t name[40]{};
    StringFromGUID2(id, name, 40);
    auto path = dataDir() / (wstring(name) + L".msix");
    auto file =
        CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    need(file != INVALID_HANDLE_VALUE);
    Finally cleanup{[&] { DeleteFileW(path.c_str()); }};
    DWORD written{};
    auto ok = WriteFile(file, content, bytes, &written, nullptr);
    CloseHandle(file);
    need(ok && written == bytes);
    // Keep the verified package read-only throughout deployment.
    file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, nullptr);
    need(file != INVALID_HANDLE_VALUE);
    Finally release{[&] { CloseHandle(file); }};
    Bytes copy(bytes);
    DWORD count{};
    need(GetFileSize(file, nullptr) == bytes && ReadFile(file, copy.data(), bytes, &count, nullptr) &&
         count == bytes && !memcmp(content, copy.data(), bytes));
    wchar_t url[8192]{};
    DWORD length = 8192;
    check(UrlCreateFromPathW(path.c_str(), url, &length, 0));
    AddPackageOptions options;
    options.AllowUnsigned(true);
    auto result = manager.AddPackageByUriAsync(winrt::Windows::Foundation::Uri(url), options).get();
    check(result.ExtendedErrorCode());
    need(!registeredMenu(manager, menu).empty());
}
} // namespace
HRESULT explorerMenu(bool enable, bool markdown, bool git) {
    try {
        PackageManager manager;
        auto update = [&](MenuPackage menu) {
            auto current = registeredMenu(manager, menu);
            if (enable) {
                if ((!markdown && !git) || current.empty() ||
                    (menu.resource == imageMenu.resource &&
                     (wstring(current).contains(L"_1.0.0.0_") || wstring(current).contains(L"_1.1.0.0_") ||
                      wstring(current).contains(L"_1.2.0.0_"))))
                    install(manager, menu);
            } else if (!current.empty()) {
                auto result = manager.RemovePackageAsync(current).get();
                check(result.ExtendedErrorCode());
                need(registeredMenu(manager, menu).empty());
            }
        };
        if (git)
            update({L"JDJY.LiteBox.GitMenu", 113});
        else if (markdown) {
            // Explorer groups commands by app identity. Keep one desktop verb per package.
            update(imageMenu);
            update(documentMenu);
            update(viewMenu);
        } else
            update(archiveMenu);
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        return S_OK;
    } catch (const winrt::hresult_error& e) {
        return e.code();
    } catch (...) {
        return E_FAIL;
    }
}
} // namespace pack
