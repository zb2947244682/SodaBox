#include "menus.h"
#include <shlobj.h>
namespace menus {
namespace {
const wstring marker = L"LiteBox.Hidden:";
wstring get(HKEY root, const wstring& path, const wchar_t* name = nullptr,
            DWORD flags = RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ) {
    wchar_t buf[4096]{};
    DWORD size = sizeof(buf);
    if (RegGetValueW(root, path.c_str(), name, flags, nullptr, buf, &size))
        return {};
    return buf;
}
bool external(const wstring& cmd) {
    if (cmd.empty())
        return false;
    auto start = cmd.front() == L'"' ? 1u : 0u;
    auto end = cmd.find(start ? L'"' : L' ', start);
    auto file = fs::path(cmd.substr(start, end - start)).lexically_normal();
    wchar_t win[MAX_PATH]{};
    GetWindowsDirectoryW(win, MAX_PATH);
    return file.is_absolute() && !file.native().starts_with(L"\\\\") &&
           _wcsnicmp(file.c_str(), win, wcslen(win)) != 0;
}
wstring server(const wstring& guid) {
    if (guid.size() != 38 || guid.front() != L'{')
        return {};
    GUID id{};
    if (FAILED(CLSIDFromString(guid.c_str(), &id)))
        return {};
    return get(HKEY_CLASSES_ROOT, LR"(CLSID\)" + guid + LR"(\InprocServer32)");
}
wstring command(HKEY root, const wstring& path) {
    auto cmd = get(root, path + L"\\command");
    if (cmd.empty())
        cmd = server(get(root, path, L"ExplorerCommandHandler"));
    return cmd;
}
} // namespace
vector<Entry> scan(HKEY root) {
    vector<Entry> out;
    struct Scope {
        const wchar_t* key;
        const wchar_t* title;
    };
    for (auto scope :
         {Scope{L"*", L"文件"}, Scope{L"lnkfile", L"快捷方式 (.lnk)"},
          Scope{LR"(SystemFileAssociations\.lnk)", L"快捷方式 (.lnk)"},
          Scope{L"AllFilesystemObjects", L"文件与目录"}, Scope{L"Directory", L"目录"},
          Scope{LR"(Directory\Background)", L"目录空白处"}, Scope{L"Folder", L"文件夹"},
          Scope{L"Drive", L"磁盘"}, Scope{L"DesktopBackground", L"桌面"},
          Scope{LR"(SystemFileAssociations\.zip)", L"ZIP"}, Scope{LR"(SystemFileAssociations\.7z)", L"7z"},
          Scope{LR"(SystemFileAssociations\.rar)", L"RAR"}, Scope{LR"(SystemFileAssociations\.iso)", L"ISO"}}) {
        for (bool handler : {false, true}) {
            auto base = wstring(LR"(Software\Classes\)") + scope.key +
                        (handler ? LR"(\shellex\ContextMenuHandlers)" : LR"(\shell)");
            HKEY parent{};
            if (RegOpenKeyExW(root, base.c_str(), 0, KEY_READ, &parent))
                continue;
            Finally close{[&] { RegCloseKey(parent); }};
            auto defaultVerb = get(parent, L"");
            for (DWORD i = 0;; i++) {
                wchar_t buf[256]{};
                DWORD length = 256;
                if (RegEnumKeyExW(parent, i, buf, &length, nullptr, nullptr, nullptr, nullptr))
                    break;
                wstring key = buf;
                if (key.empty() || key.front() == L'{' || !_wcsicmp(buf, defaultVerb.c_str()))
                    continue;
                bool protectedKey = false;
                for (auto k : {L"open", L"runas", L"explore", L"find", L"properties", L"New", L"Open With",
                               L"EPP", L"Sharing", L"SendTo", L"EncryptionMenu", L"ModernSharing",
                               L"CopyAsPathMenu", L"FileSyncEx", L"WorkFolders", L"Offline Files",
                               L"PintoStartScreen", L"Library Location", L"Open With EncryptionMenu"})
                    if (!_wcsicmp(buf, k))
                        protectedKey = true;
                if (protectedKey)
                    continue;
                auto path = base + L"\\" + key;
                auto field = handler ? nullptr : L"LegacyDisable";
                DWORD size{};
                auto rc = RegGetValueW(root, path.c_str(), field, RRF_RT_ANY, nullptr, nullptr, &size);
                auto value = get(root, path, field, RRF_RT_REG_SZ);
                bool hidden = value.starts_with(marker);
                if (!handler && rc != ERROR_FILE_NOT_FOUND && value != marker)
                    continue;
                if (!handler)
                    value.clear();
                if (handler && hidden)
                    value.erase(0, marker.size());
                auto cmd = handler ? server(value) : command(root, path);
                if (!hidden && !external(cmd))
                    continue;
                auto label =
                    handler ? get(HKEY_CLASSES_ROOT, LR"(CLSID\)" + value) : get(root, path, L"MUIVerb");
                if (label.empty() && !handler)
                    label = get(root, path);
                if (label.empty() || label.front() == L'@')
                    label = key;
                std::erase(label, L'&');
                out.push_back({root, path, scope.title, label, value, cmd, handler, hidden});
            }
        }
    }
    return out;
}
bool change(const Entry& e) {
    if (e.modern)
        return changeModern(e);
    HKEY key{};
    if (RegOpenKeyExW(e.root, e.path.c_str(), 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &key))
        return false;
    Finally close{[&] { RegCloseKey(key); }};
    auto field = e.handler ? nullptr : L"LegacyDisable";
    DWORD cb{};
    auto rc = RegGetValueW(key, nullptr, field, RRF_RT_ANY, nullptr, nullptr, &cb);
    if (!e.handler && !e.hidden) {
        if (rc != ERROR_FILE_NOT_FOUND || command(e.root, e.path) != e.command)
            return false;
    } else if (rc || get(key, L"", field, RRF_RT_REG_SZ) != (e.hidden ? marker + e.value : e.value))
        return false;
    if (!e.handler && e.hidden)
        return RegDeleteValueW(key, field) == ERROR_SUCCESS;
    auto value = e.hidden ? e.value : marker + e.value;
    return RegSetValueExW(key, field, 0, REG_SZ, (const BYTE*)value.c_str(),
                          DWORD((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}
} // namespace menus
