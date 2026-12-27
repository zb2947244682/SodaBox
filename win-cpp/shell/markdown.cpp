#include <windows.h>
#include <shlobj.h>
#include <shlguid.h>
#include <shlwapi.h>
#include <wrl.h>
#include <atomic>
#include <string>
using namespace Microsoft::WRL;
using std::wstring;
namespace {
constexpr GUID fileId{0xaef11c80, 0x226a, 0x4c79, {0x87, 0xb7, 0x65, 0xa9, 0x69, 0xd2, 0x76, 0xc2}};
constexpr GUID desktopId{0x4b36623b, 0x9b06, 0x4082, {0x9e, 0x29, 0xe2, 0x37, 0x3d, 0xc4, 0x8c, 0x13}};
constexpr GUID folderId{0xf212e4a3, 0x42e8, 0x4298, {0x9d, 0x96, 0x8b, 0x3c, 0x70, 0x5b, 0x71, 0x1c}};
constexpr GUID viewId{0x4f7c5b19, 0xae47, 0x40f2, {0xa6, 0x17, 0x60, 0x42, 0xcb, 0xb4, 0x47, 0xea}};
constexpr GUID pasteId{0x3c0179a0, 0x55ad, 0x47df, {0x94, 0x57, 0x6f, 0x0f, 0x7d, 0xf7, 0x2b, 0xc2}};
constexpr GUID gitId{0x99ad504a, 0xae47, 0x40f2, {0xa6, 0x17, 0x60, 0x42, 0xcb, 0xb4, 0x47, 0xea}};
constexpr GUID gitBackgroundId{
    0x7c321753, 0x55ad, 0x47df, {0x94, 0x57, 0x6f, 0x0f, 0x7d, 0xf7, 0x2b, 0xc2}};
enum class Kind { File, Desktop, Folder, View, Paste, Git, GitBackground };
bool gitHost = false;
std::atomic<long> active{};
wstring app() {
    wchar_t value[32768]{};
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER,
                     gitHost
                         ? LR"(Software\Classes\Directory\shell\LiteBox.Git\command)"
                         : LR"(Software\Classes\DesktopBackground\shell\LiteBox.MarkdownClipboard\command)",
                     nullptr, RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS)
        return {};
    std::wstring_view suffix = gitHost ? LR"(" --git "%1\.")" : L"\" --md-clipboard";
    wstring cmd = value;
    if (!cmd.starts_with(L"\"") || !cmd.ends_with(suffix) || cmd.size() <= suffix.size() + 1)
        return {};
    return cmd.substr(1, cmd.size() - suffix.size() - 1);
}
wstring arguments(const wchar_t* path, bool view = false) {
    if (!path || wcschr(path, L'"'))
        return {};
    auto ext = PathFindExtensionW(path);
    for (auto type : {L".md", L".markdown", L".mdown", L".mkd"})
        if (!_wcsicmp(type, ext))
            return wstring(view ? L"\"" : L"--md-image \"") + path + L"\"";
    return {};
}
struct Command final : RuntimeClass<RuntimeClassFlags<ClassicCom>, IExplorerCommand, IObjectWithSite> {
    ComPtr<IUnknown> site;
    HRESULT STDMETHODCALLTYPE SetSite(IUnknown* value) override {
        site = value;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetSite(REFIID iid, void** out) override {
        return site ? site.CopyTo(iid, out) : E_FAIL;
    }
    wstring folderArgs() {
        ComPtr<IFolderView> view;
        ComPtr<IPersistFolder2> folder;
        if (!site || FAILED(IUnknown_QueryService(site.Get(), SID_SFolderView, IID_PPV_ARGS(&view))) ||
            FAILED(view->GetFolder(IID_PPV_ARGS(&folder))))
            return {};
        PIDLIST_ABSOLUTE pidl{};
        if (FAILED(folder->GetCurFolder(&pidl)))
            return {};
        if (ILIsEmpty(pidl)) {
            CoTaskMemFree(pidl);
            return gitHost ? L"--git @desktop" : L"--md-save @desktop";
        }
        wchar_t path[32768]{};
        bool ok = SHGetPathFromIDListEx(pidl, path, 32768, GPFIDL_DEFAULT);
        CoTaskMemFree(pidl);
        if (!ok || wcschr(path, L'"'))
            return {};
        return wstring(gitHost ? L"--git \"" : L"--md-save \"") + path + L"\\.\"";
    }
    Kind kind = Kind::File;
    Command() { ++active; }
    ~Command() { --active; }
    wstring args(IShellItemArray* items) {
        if (kind == Kind::Paste)
            return L"--md-view";
        if (kind == Kind::Folder || kind == Kind::GitBackground)
            return folderArgs();
        if (kind == Kind::Desktop)
            return L"--md-clipboard";
        DWORD count{};
        ComPtr<IShellItem> item;
        if (!items || FAILED(items->GetCount(&count)) || count != 1 || FAILED(items->GetItemAt(0, &item)))
            return {};
        PWSTR path{};
        if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
            return {};
        struct Free {
            PWSTR p;
            ~Free() { CoTaskMemFree(p); }
        } cleanup{path};
        if (kind == Kind::Git)
            return wcschr(path, L'"') ? wstring{} : wstring(L"--git \"") + path + L"\\.\"";
        return arguments(path, kind == Kind::View);
    }
    HRESULT STDMETHODCALLTYPE GetTitle(IShellItemArray*, LPWSTR* out) override {
        if (gitHost)
            return SHStrDupW(L"汽水盒子 · 查看 Git 仓库", out);
        if (kind == Kind::View || kind == Kind::Paste)
            return SHStrDupW(L"在文本编辑器中查看", out);
        return SHStrDupW(kind == Kind::Folder    ? L"汽水盒子 · 剪贴板生成 MD 文档"
                         : kind == Kind::Desktop ? L"汽水盒子 · 剪贴板 MD 转图片"
                                                 : L"汽水盒子 · Markdown 转图片并复制",
                         out);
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
        *id = kind == Kind::Git             ? gitId
              : kind == Kind::GitBackground ? gitBackgroundId
              : kind == Kind::View          ? viewId
              : kind == Kind::Paste         ? pasteId
              : kind == Kind::Folder        ? folderId
              : kind == Kind::Desktop       ? desktopId
                                            : fileId;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetState(IShellItemArray* items, BOOL, EXPCMDSTATE* state) override {
        *state = ECS_HIDDEN;
        try {
            if (!app().empty() && !args(items).empty())
                *state = ECS_ENABLED;
            return S_OK;
        } catch (...) {
            return E_OUTOFMEMORY;
        }
    }
    HRESULT STDMETHODCALLTYPE Invoke(IShellItemArray* items, IBindCtx*) override {
        try {
            auto exe = app(), params = args(items);
            if (exe.empty() || params.empty() || exe.size() + params.size() + 4 > 32767)
                return E_INVALIDARG;
            SHELLEXECUTEINFOW info{sizeof(info)};
            info.fMask = SEE_MASK_NOASYNC;
            info.lpFile = exe.c_str();
            info.lpParameters = params.c_str();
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
    Kind kind = Kind::File;
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID iid, void** out) override {
        *out = nullptr;
        if (outer)
            return CLASS_E_NOAGGREGATION;
        auto cmd = Make<Command>();
        if (!cmd)
            return E_OUTOFMEMORY;
        cmd->kind = kind;
        return cmd.CopyTo(iid, out);
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override {
        active += lock ? 1 : -1;
        return S_OK;
    }
};
int run(LPWSTR args) {
    auto file = Make<Factory>(), desktop = Make<Factory>();
    auto folder = Make<Factory>();
    if (!file || !desktop || !folder)
        return 1;
    desktop->kind = Kind::Desktop;
    folder->kind = Kind::Folder;
    if (!wcscmp(args, L"--check")) {
        auto cmd = Make<Command>();
        if (!cmd || !cmd->args(nullptr).empty() || !arguments(L"x.zip").empty() ||
            arguments(LR"(D:\测试 demo.MD)") != LR"(--md-image "D:\测试 demo.MD")")
            return 2;
        cmd->kind = Kind::Paste;
        if (cmd->args(nullptr) != L"--md-view" || !arguments(L"x.exe", true).empty() ||
            arguments(LR"(D:\测试 demo.MD)", true) != LR"("D:\测试 demo.MD")")
            return 7;
        cmd->kind = Kind::Folder;
        if (!cmd->args(nullptr).empty())
            return 6;
        cmd->kind = Kind::Desktop;
        return cmd->args(nullptr) == L"--md-clipboard" ? 0 : 3;
    }
    DWORD a{}, b{};
    bool document = wcsstr(args, L"--document") != nullptr;
    bool view = wcsstr(args, L"--view") != nullptr;
    gitHost = wcsstr(args, L"--git") != nullptr;
    if (gitHost) {
        file->kind = Kind::Git;
        desktop->kind = Kind::GitBackground;
    } else if (view) {
        file->kind = Kind::View;
        desktop->kind = Kind::Paste;
    }
    if (FAILED(CoRegisterClassObject(gitHost    ? gitId
                                     : document ? folderId
                                     : view     ? viewId
                                                : fileId,
                                     document ? folder.Get() : file.Get(), CLSCTX_LOCAL_SERVER,
                                     REGCLS_MULTIPLEUSE, &a)))
        return 4;
    if (!document &&
        FAILED(CoRegisterClassObject(gitHost ? gitBackgroundId
                                     : view  ? pasteId
                                             : desktopId,
                                     desktop.Get(), CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE, &b))) {
        CoRevokeClassObject(a);
        return 5;
    }
    do {
        Sleep(15000);
    } while (active.load() > 0);
    if (b)
        CoRevokeClassObject(b);
    CoRevokeClassObject(a);
    return 0;
}
} // namespace
int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR args, int) {
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)))
        return 1;
    auto rc = run(args);
    CoUninitialize();
    return rc;
}
