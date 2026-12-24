#include "md_share.h"
#include <shlobj.h>
#include <shlwapi.h>

namespace notes {
namespace {
constexpr wchar_t appId[] = L"汽水盒子文本编辑器";
constexpr wchar_t progId[] = L"LiteBox.Text";
constexpr wchar_t caps[] = LR"(Software\LiteBox\TextEditor\Capabilities)";
// A single allowlist for the editor, Open With and Windows Default Apps.
// Never register a wildcard or a shell script handler.
constexpr const wchar_t* extensions[] = {L".txt",
                                         L".log",
                                         L".md",
                                         L".markdown",
                                         L".mdx",
                                         L".rst",
                                         L".tex",
                                         L".adoc",
                                         L".csv",
                                         L".tsv",
                                         L".srt",
                                         L".vtt",
                                         L".lrc",
                                         L".diff",
                                         L".patch",
                                         L".ini",
                                         L".cfg",
                                         L".conf",
                                         L".config",
                                         L".cnf",
                                         L".properties",
                                         L".env",
                                         L".toml",
                                         L".yaml",
                                         L".yml",
                                         L".json",
                                         L".jsonc",
                                         L".json5",
                                         L".jsonl",
                                         L".xml",
                                         L".xsd",
                                         L".xsl",
                                         L".editorconfig",
                                         L".gitignore",
                                         L".gitattributes",
                                         L".gitmodules",
                                         L".npmrc",
                                         L".dockerignore",
                                         L".eslintrc",
                                         L".prettierrc",
                                         L".lockfile",
                                         L".http",
                                         L".graphql",
                                         L".proto",
                                         L".html",
                                         L".htm",
                                         L".xhtml",
                                         L".css",
                                         L".scss",
                                         L".sass",
                                         L".less",
                                         L".vue",
                                         L".svelte",
                                         L".js",
                                         L".jsx",
                                         L".mjs",
                                         L".cjs",
                                         L".ts",
                                         L".tsx",
                                         L".mts",
                                         L".cts",
                                         L".c",
                                         L".h",
                                         L".cpp",
                                         L".hpp",
                                         L".cc",
                                         L".hh",
                                         L".cxx",
                                         L".hxx",
                                         L".inl",
                                         L".cs",
                                         L".csproj",
                                         L".cshtml",
                                         L".razor",
                                         L".xaml",
                                         L".fs",
                                         L".vb",
                                         L".vbproj",
                                         L".vcxproj",
                                         L".java",
                                         L".kt",
                                         L".kts",
                                         L".gradle",
                                         L".scala",
                                         L".go",
                                         L".rs",
                                         L".swift",
                                         L".dart",
                                         L".py",
                                         L".pyi",
                                         L".php",
                                         L".rb",
                                         L".lua",
                                         L".sql",
                                         L".cmake",
                                         L".mk",
                                         L".asm"};
} // namespace

bool supported(const fs::path& path) {
    if (markdownPath(path))
        return true;
    auto name = path.filename().wstring();
    auto ext = path.extension().wstring();
    // std::filesystem treats a name such as ".env" as having no extension.
    if (ext.empty() && name.starts_with(L'.'))
        ext = name;
    for (auto e : extensions)
        if (!_wcsicmp(ext.c_str(), e))
            return true;
    // Allow manual editing without claiming generic extensions such as .local.
    for (auto file : {L".env.local", L".env.example", L".env.development", L".env.production", L".env.test",
                      L"Makefile", L"Dockerfile", L"README", L"LICENSE"})
        if (!_wcsicmp(name.c_str(), file))
            return true;
    return false;
}

static constexpr const wchar_t* mdExtensions[] = {L".md", L".markdown", L".mdown", L".mkd"};
bool markdownPath(const fs::path& path) {
    auto ext = path.extension().wstring();
    for (auto e : mdExtensions)
        if (!_wcsicmp(ext.c_str(), e))
            return true;
    return false;
}
static wstring shareKey(const wchar_t* ext) {
    return wstring(LR"(Software\Classes\SystemFileAssociations\)") + ext +
           LR"(\shell\LiteBox.MarkdownImage)";
}
bool shareInstalled(HKEY root) {
    return RegGetValueW(root, (shareKey(L".md") + LR"(\command)").c_str(), nullptr, RRF_RT_REG_SZ, nullptr,
                        nullptr, nullptr) == ERROR_SUCCESS;
}
static constexpr auto desktopKey = LR"(Software\Classes\DesktopBackground\shell\LiteBox.MarkdownClipboard)";
static constexpr auto saveDesktopKey = LR"(Software\Classes\DesktopBackground\shell\LiteBox.MarkdownSave)";
static constexpr auto saveFolderKey =
    LR"(Software\Classes\Directory\Background\shell\LiteBox.MarkdownSave)";
static constexpr auto viewFolderKey =
    LR"(Software\Classes\Directory\Background\shell\LiteBox.MarkdownView)";
static wstring viewKey(const wchar_t* ext) {
    return LR"(Software\Classes\SystemFileAssociations\)" + wstring(ext) +
           LR"(\shell\LiteBox.MarkdownView)";
}
static wstring shareExe() {
    wchar_t path[32768]{};
    auto length = GetModuleFileNameW(nullptr, path, DWORD(std::size(path)));
    need(length && length < std::size(path));
    return L"\"" + wstring(path) + L"\"";
}
bool upgradeShareService(HKEY root) {
    auto installed = [&](const wchar_t* key) {
        return RegGetValueW(root, (wstring(key) + LR"(\command)").c_str(), nullptr, RRF_RT_REG_SZ, nullptr,
                            nullptr, nullptr) == ERROR_SUCCESS;
    };
    if (!shareInstalled(root) ||
        (installed(desktopKey) && !installed(saveDesktopKey) && installed(saveFolderKey) &&
         installed(viewFolderKey) && installed(viewKey(L".md").c_str()) &&
         RegGetValueW(root, saveFolderKey, L"LiteBoxSplitMenus", RRF_RT_REG_DWORD, nullptr, nullptr,
                      nullptr) == ERROR_SUCCESS))
        return false;
    wchar_t command[32768]{};
    DWORD bytes = sizeof(command);
    if (RegGetValueW(root, (shareKey(L".md") + LR"(\command)").c_str(), nullptr, RRF_RT_REG_SZ, nullptr,
                     command, &bytes) == ERROR_SUCCESS &&
        !_wcsicmp(command, (shareExe() + L" --md-image \"%1\"").c_str())) {
        shareService(true, root);
        return true;
    }
    return false;
}
void shareService(bool enable, HKEY root) {
    auto exe = shareExe();
    auto verb = [&](wstring key, bool desktop, const wchar_t* save = nullptr, bool view = false) {
        if (!enable) {
            auto rc = RegDeleteTreeW(root, key.c_str());
            need(rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND);
            return;
        }
        auto set = [&](const wchar_t* name, const wstring& value) {
            need(RegSetKeyValueW(root, key.c_str(), name, REG_SZ, value.c_str(),
                                 DWORD((value.size() + 1) * 2)) == ERROR_SUCCESS);
        };
        set(nullptr, view      ? L"在文本编辑器中查看"
                     : save    ? L"汽水盒子 · 剪贴板生成 MD 文档"
                     : desktop ? L"汽水盒子 · 剪贴板 MD 转图片"
                               : L"汽水盒子 · Markdown 转图片并复制");
        set(L"Icon", exe + L",0");
        if (!desktop)
            set(L"MultiSelectModel", L"Single");
        key += LR"(\command)";
        set(nullptr, exe + (save ? save : desktop ? L" --md-clipboard" : L" --md-image \"%1\""));
    };
    for (auto ext : mdExtensions) {
        verb(shareKey(ext), false);
        verb(viewKey(ext), false, LR"( "%1")", true);
    }
    verb(viewFolderKey, true, L" --md-view", true);
    verb(desktopKey, true);
    // Directory background verbs also appear on the desktop. Retire the old duplicate.
    auto rc = RegDeleteTreeW(root, saveDesktopKey);
    need(rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND);
    verb(saveFolderKey, true, LR"( --md-save "%V\.")");
    if (enable) {
        DWORD version = 1;
        need(RegSetKeyValueW(root, saveFolderKey, L"LiteBoxSplitMenus", REG_DWORD, &version,
                             sizeof(version)) == ERROR_SUCCESS);
    }
    if (root == HKEY_CURRENT_USER)
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

void registerEditor(HKEY root, const fs::path& path) {
    auto set = [root](const wstring& key, const wchar_t* name, const wstring& value) {
        need(RegSetKeyValueW(root, key.c_str(), name, REG_SZ, value.c_str(),
                             DWORD((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS);
    };
    const wstring classes = LR"(Software\Classes\)";
    const wstring prog = classes + progId;
    const wstring exe = L"\"" + path.wstring() + L"\"";
    const wstring types = classes + LR"(Applications\)" + path.filename().wstring() + LR"(\SupportedTypes)";
    const wstring associations = wstring(caps) + LR"(\FileAssociations)";
    set(prog, nullptr, L"汽水盒子文本文档");
    set(prog + LR"(\DefaultIcon)", nullptr, exe + L",0");
    set(prog + LR"(\Application)", L"ApplicationName", appId);
    set(prog + LR"(\shell\open)", L"MultiSelectModel", L"Single");
    set(prog + LR"(\shell\open\command)", nullptr, exe + L" \"%1\"");
    set(caps, L"ApplicationName", appId);
    set(caps, L"ApplicationIcon", exe + L",0");
    set(caps, L"ApplicationDescription", L"查看和编辑文档、源代码与配置文件，预览 Markdown 和公式");
    for (auto ext : extensions) {
        set(associations, ext, progId);
        set(classes + ext + LR"(\OpenWithProgids)", progId, L"");
        set(types, ext, L"");
    }
    set(LR"(Software\RegisteredApplications)", appId, caps);
}

vector<wstring> editorTypes() {
    return {std::begin(extensions), std::end(extensions)};
}
bool openEditorSettings(HWND owner) {
    wchar_t path[32768]{};
    auto length = GetModuleFileNameW(nullptr, path, DWORD(std::size(path)));
    need(length && length < std::size(path));
    registerEditor(HKEY_CURRENT_USER, path);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    wchar_t escaped[256]{};
    DWORD size = DWORD(std::size(escaped));
    check(UrlEscapeW(appId, escaped, &size, URL_ESCAPE_AS_UTF8));
    auto url = wstring(L"ms-settings:defaultapps?registeredAppUser=") + escaped;
    if (INT_PTR(ShellExecuteW(owner, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32) {
        confirm(owner, L"已注册汽水盒子文本编辑器。请在 Windows 设置 → 应用 → 默认应用中搜索它并选择文件类型。",
                L"知道了", true);
        return false;
    }
    return true;
}
} // namespace notes
