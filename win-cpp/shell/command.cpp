#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wrl.h>
#include <atomic>
#include <string>
using namespace Microsoft::WRL;
using std::wstring;
namespace {
constexpr GUID clsid{0x67232ff1, 0x6311, 0x49df, {0x92, 0x19, 0xb9, 0x15, 0xa1, 0x20, 0xd1, 0x7f}};
constexpr GUID multiClsid{0x8bdd43ab, 0x6a9b, 0x434d, {0x96, 0x23, 0x91, 0x31, 0xae, 0xf3, 0xd2, 0x40}};
std::atomic<long> active{};
wstring parseApp(const wstring& value) {
    constexpr std::wstring_view suffix = L"\" \"%1\"";
    if (!value.starts_with(L"\"") || !value.ends_with(suffix) || value.size() <= 1 + suffix.size())
        return {};
    return value.substr(1, value.size() - 1 - suffix.size());
}
wstring app() {
    wchar_t command[32768]{};
    DWORD n = sizeof(command);
    if (RegGetValueW(HKEY_CURRENT_USER, LR"(Software\Classes\LiteBox.Archive\shell\open\command)", nullptr,
                     RRF_RT_REG_SZ, nullptr, command, &n))
        return {};
    return parseApp(command);
}
struct Selection {
    IShellItemArray* selection{};
    DWORD count{};
    PWSTR path{};
    ~Selection() { CoTaskMemFree(path); }
    bool load(IShellItemArray* items) {
        selection = items;
        ComPtr<IShellItem> item;
        return items && SUCCEEDED(items->GetCount(&count)) && count > 0 &&
               SUCCEEDED(items->GetItemAt(0, &item)) &&
               SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path && *path;
    }
    wstring arguments() const {
        wstring args = archive() ? L"--extract" : L"--pack";
        for (DWORD i = 0; i < count; ++i) {
            ComPtr<IShellItem> item;
            PWSTR raw{};
            if (FAILED(selection->GetItemAt(i, &item)) ||
                FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &raw)) || !raw)
                return {};
            struct Free {
                PWSTR p;
                ~Free() { CoTaskMemFree(p); }
            } cleanup{raw};
            if (!*raw || wcschr(raw, L'"'))
                return {};
            args += L" \"";
            args += raw;
            if (args.back() == L'\\')
                args += L'\\';
            args += L'"';
            if (args.size() > 32766)
                break;
        }
        return args;
    }
    static bool supported(PCWSTR path) {
        auto ext = PathFindExtensionW(path);
        return (!_wcsicmp(ext, L".zip") || !_wcsicmp(ext, L".7z") ||
                !_wcsicmp(ext, L".rar") || !_wcsicmp(ext, L".iso")) &&
               !PathIsDirectoryW(path);
    }
    bool archive() const {
        if (!count || !supported(path))
            return false;
        for (DWORD i = 1; i < count; ++i) {
            ComPtr<IShellItem> item;
            PWSTR raw{};
            const bool ok = SUCCEEDED(selection->GetItemAt(i, &item)) &&
                            SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &raw)) && raw && supported(raw);
            CoTaskMemFree(raw);
            if (!ok)
                return false;
        }
        return true;
    }
};
struct Command final : RuntimeClass<RuntimeClassFlags<ClassicCom>, IExplorerCommand> {
    bool multi = false;
    Command() { ++active; }
    ~Command() { --active; }
    HRESULT STDMETHODCALLTYPE GetTitle(IShellItemArray* items, LPWSTR* out) override {
        Selection s;
        return SHStrDupW(
            s.load(items) && s.archive()
                ? (s.count > 1 ? L"汽水盒子 · 分别解压到同名文件夹" : L"汽水盒子 · 解压到同名文件夹")
                : L"汽水盒子 · 添加到压缩包…", out);
    }
    HRESULT STDMETHODCALLTYPE GetIcon(IShellItemArray*, LPWSTR* out) override {
        try {
            return SHStrDupW((app() + L",0").c_str(), out);
        } catch (...) {
            return E_OUTOFMEMORY;
        }
    }
    HRESULT STDMETHODCALLTYPE GetToolTip(IShellItemArray*, LPWSTR* out) override {
        *out = nullptr;
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetCanonicalName(GUID* id) override {
        *id = multi ? multiClsid : clsid;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetState(IShellItemArray* items, BOOL, EXPCMDSTATE* state) override {
        *state = ECS_HIDDEN;
        try {
            Selection s;
            if (s.load(items) && (!multi || s.count > 1) && !app().empty())
                *state = ECS_ENABLED;
            return S_OK;
        } catch (...) {
            return E_OUTOFMEMORY;
        }
    }
    HRESULT STDMETHODCALLTYPE Invoke(IShellItemArray* items, IBindCtx*) override {
        try {
            Selection s;
            if (!s.load(items) || (multi && s.count < 2) || wcschr(s.path, L'"'))
                return E_INVALIDARG;
            auto exe = app();
            if (exe.empty())
                return E_FAIL;
            auto args = s.arguments();
            if (args.empty())
                return E_INVALIDARG;
            if (args.size() + exe.size() + 4 > 32767)
                return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
            SHELLEXECUTEINFOW info{sizeof(info)};
            info.fMask = SEE_MASK_NOASYNC;
            info.lpFile = exe.c_str();
            info.lpParameters = args.c_str();
            info.nShow = SW_SHOWNORMAL;
            return ShellExecuteExW(&info) ? S_OK : HRESULT_FROM_WIN32(GetLastError());
        } catch (...) {
            return E_OUTOFMEMORY;
        }
    }
    HRESULT STDMETHODCALLTYPE GetFlags(EXPCMDFLAGS* flags) override {
        *flags = ECF_DEFAULT;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumSubCommands(IEnumExplorerCommand** out) override {
        *out = nullptr;
        return E_NOTIMPL;
    }
};
struct Factory final : RuntimeClass<RuntimeClassFlags<ClassicCom>, IClassFactory> {
    bool multi = false;
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID iid, void** out) override {
        *out = nullptr;
        if (outer)
            return CLASS_E_NOAGGREGATION;
        auto command = Make<Command>();
        if (command)
            command->multi = multi;
        return command ? command.CopyTo(iid, out) : E_OUTOFMEMORY;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override {
        active += lock ? 1 : -1;
        return S_OK;
    }
};
int run(LPWSTR args) {
    auto factory = Make<Factory>();
    if (!factory)
        return 1;
    if (!wcscmp(args, L"--check")) {
        ComPtr<IExplorerCommand> cmd;
        ComPtr<IShellItem> item;
        ComPtr<IShellItemArray> items;
        wchar_t file[MAX_PATH]{};
        GetModuleFileNameW(nullptr, file, MAX_PATH);
        if (FAILED(factory->CreateInstance(nullptr, IID_PPV_ARGS(&cmd))) ||
            FAILED(SHCreateItemFromParsingName(file, nullptr, IID_PPV_ARGS(&item))) ||
            FAILED(SHCreateShellItemArrayFromShellItem(item.Get(), IID_PPV_ARGS(&items))))
            return 2;
        PWSTR title{};
        auto ok = SUCCEEDED(cmd->GetTitle(items.Get(), &title)) && wcsstr(title, L"添加到压缩包");
        CoTaskMemFree(title);
        if (!ok || parseApp(LR"("E:\Lite Box\汽水盒子.exe" "%1")") != LR"(E:\Lite Box\汽水盒子.exe)")
            return 3;
        Selection selected;
        if (!selected.load(items.Get()) || !selected.arguments().starts_with(L"--pack "))
            return 5;
        PIDLIST_ABSOLUTE ids[] = {ILCreateFromPathW(file), ILCreateFromPathW(L"C:\\")};
        ComPtr<IShellItemArray> many;
        PCIDLIST_ABSOLUTE paths[] = {ids[0], ids[1]};
        auto hr = ids[0] && ids[1] ? SHCreateShellItemArrayFromIDLists(2, paths, &many) : E_FAIL;
        ILFree(ids[0]);
        ILFree(ids[1]);
        Selection mixed;
        if (FAILED(hr) || !mixed.load(many.Get()) || mixed.archive() ||
            mixed.arguments() != wstring(L"--pack \"") + file + L"\" \"C:\\\\\"")
            return 6;
        Selection zip;
        zip.count = 1;
        if (FAILED(SHStrDupW(LR"(C:\fixture example.ZIP)", &zip.path)) || !zip.archive())
            return 7;
        zip.selection = many.Get();
        zip.count = 2;
        if (zip.archive() || !Selection::supported(L"example.7Z") ||
            !Selection::supported(L"example.rar") || !Selection::supported(L"example.iso"))
            return 8;
        return 0;
    }
    DWORD cookie{};
    if (FAILED(
            CoRegisterClassObject(clsid, factory.Get(), CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE, &cookie)))
        return 4;
    auto other = Make<Factory>();
    DWORD second{};
    if (!other)
        return 8;
    other->multi = true;
    if (FAILED(CoRegisterClassObject(multiClsid, other.Get(), CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE,
                                     &second)))
        return 9;
    do {
        Sleep(15000);
    } while (active.load() > 0);
    CoRevokeClassObject(second);
    CoRevokeClassObject(cookie);
    return 0;
}
} // namespace
int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR args, int) {
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)))
        return 1;
    auto result = run(args);
    CoUninitialize();
    return result;
}
