#include "menus.h"
#include <fstream>
#include <map>
#include <set>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Management.Deployment.h>
#include <winrt/Windows.Storage.h>

namespace menus {
namespace {
constexpr auto blocked = LR"(Software\Microsoft\Windows\CurrentVersion\Shell Extensions\Blocked)";
const wstring tag = L"LiteBox.Menu:";
wstring guid(wstring s) {
    if (s.size() == 36)
        s = L"{" + s + L"}";
    if (s.size() != 38 || s.front() != L'{')
        return {};
    GUID id{};
    wchar_t buf[40]{};
    if (FAILED(CLSIDFromString(s.c_str(), &id)) || IsEqualGUID(id, GUID_NULL))
        return {};
    StringFromGUID2(id, buf, 40);
    return buf;
}
wstring title(const wstring& app, const wstring& verb) {
    if (app.starts_with(L"AndrowsStoreContextMenuApp")) {
        if (verb == L"DesktopWallpaperCommand")
            return L"桌面动态壁纸";
        if (verb == L"DesktopGarbageCleanupCommand")
            return L"垃圾清理";
        if (verb == L"DriveGarbageCleanupCommand")
            return L"垃圾清理";
        if (verb == L"SendFileCommand")
            return L"发送文件 · 应用宝";
        if (verb == L"UninstallCommand")
            return L"安全卸载 · 应用宝";
    }
    if (app == L"JDJY.LiteBox.ArchiveMenu" && verb == L"AddToArchive")
        return L"汽水盒子 · 添加到压缩包 / 解压";
    if ((app == L"JDJY.LiteBox.MarkdownDocument" || app == L"JDJY.LiteBox.MarkdownMenu") &&
        verb == L"MarkdownSave")
        return L"汽水盒子 · 剪贴板生成 MD 文档";
    if (app == L"JDJY.LiteBox.GitMenu")
        return L"汽水盒子 · 查看 Git 仓库";
    if (app == L"JDJY.LiteBox.MarkdownView")
        return L"在文本编辑器中查看";
    if (app == L"JDJY.LiteBox.MarkdownMenu")
        return verb == L"MarkdownClipboard" ? L"汽水盒子 · 剪贴板 MD 转图片" : L"汽水盒子 · Markdown 转图片并复制";
    return app + L" · " + verb;
}
wstring scopeLabel(wstring type) {
    if (type == L"Directory\\Background")
        return L"桌面 / 空白处";
    if (type == L"DesktopBackground")
        return L"桌面";
    if (type == L".lnk")
        return L"快捷方式 (.lnk)";
    if (type == L"Drive")
        return L"磁盘";
    if (type == L"Directory")
        return L"目录";
    if (type == L"*")
        return L"文件";
    return type;
}
struct Verb {
    wstring label, details;
    std::set<wstring> scopes;
};
using Commands = std::map<wstring, Verb>;
void parse(Commands& commands, const wstring& app, const std::string& xml) {
    using namespace winrt::Windows::Data::Xml::Dom;
    XmlDocument doc;
    XmlLoadSettings opts;
    opts.ProhibitDtd(true);
    opts.ResolveExternals(false);
    auto content = std::string_view(xml);
    if (content.starts_with("\xEF\xBB\xBF"))
        content.remove_prefix(3);
    doc.LoadXml(winrt::to_hstring(content), opts);
    for (auto node :
         doc.SelectNodes(L"//*[local-name()='FileExplorerContextMenus']/*[local-name()='ItemType']")) {
        auto type = node.as<XmlElement>().GetAttribute(L"Type");
        for (auto child : node.SelectNodes(L"./*[local-name()='Verb']")) {
            auto verb = child.as<XmlElement>();
            auto id = guid(verb.GetAttribute(L"Clsid").c_str());
            if (id.empty())
                continue;
            auto& info = commands[id];
            if (info.label.empty()) {
                wstring name = verb.GetAttribute(L"Id").c_str();
                info.label = title(app, name);
                info.details = app + L"\n" + name;
            }
            info.scopes.insert(scopeLabel(type.c_str()));
        }
    }
}
wstring readBlock(HKEY root, const wstring& id) {
    wchar_t text[1024]{};
    DWORD cb = sizeof(text);
    auto rc = RegGetValueW(root, blocked, id.c_str(), RRF_RT_REG_SZ, nullptr, text, &cb);
    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND)
        return {};
    return !rc && text[0] ? wstring(text) : L"external";
}
vector<Entry> collect(Commands& commands, HKEY root) {
    // Keep restoration available even after a package is uninstalled.
    HKEY key{};
    if (!RegOpenKeyExW(root, blocked, 0, KEY_QUERY_VALUE, &key)) {
        Finally close{[&] { RegCloseKey(key); }};
        for (DWORD i = 0;; i++) {
            wchar_t buf[256]{};
            DWORD n = 256;
            auto rc = RegEnumValueW(key, i, buf, &n, nullptr, nullptr, nullptr, nullptr);
            if (rc == ERROR_MORE_DATA)
                continue;
            if (rc)
                break;
            auto id = guid(buf);
            if (id.empty() || commands.contains(id))
                continue;
            auto value = readBlock(root, id);
            if (value.starts_with(tag))
                commands[id] = {value.substr(tag.size()), L"未找到原菜单清单", {L"未识别"}};
        }
    }
    vector<Entry> result;
    for (auto& [id, info] : commands) {
        auto state = readBlock(root, id);
        if (!state.empty() && !state.starts_with(tag))
            continue;
        if (root == HKEY_CURRENT_USER && state.empty() && !readBlock(HKEY_LOCAL_MACHINE, id).empty())
            continue;
        auto scope =
            info.scopes.size() == 1 ? *info.scopes.begin() : to_wstring(info.scopes.size()) + L" 种位置";
        if (info.scopes.size() > 1 &&
            (info.scopes.contains(L"桌面") || info.scopes.contains(L"桌面 / 空白处")))
            scope = L"桌面等 " + to_wstring(info.scopes.size()) + L" 处";
        result.push_back({root,
                          blocked,
                          scope,
                          info.label,
                          id,
                          info.details,
                          false,
                          !state.empty(),
                          false,
                          true,
                          {info.scopes.begin(), info.scopes.end()}});
    }
    return result;
}
} // namespace
vector<Entry> modern() {
    Commands commands;
    winrt::Windows::Management::Deployment::PackageManager manager;
    for (auto package : manager.FindPackagesForUser(L"")) {
        try {
            wstring app = package.Id().Name().c_str();
            if (package.IsFramework() || package.IsResourcePackage() || app.starts_with(L"Microsoft.") ||
                app.starts_with(L"Windows."))
                continue;
            auto path = fs::path(package.InstalledLocation().Path().c_str()) / L"AppxManifest.xml";
            std::ifstream in(path, std::ios::binary | std::ios::ate);
            auto len = std::streamoff(in.tellg());
            if (len <= 0 || len > 8 * 1024 * 1024)
                continue;
            std::string xml(size_t(len), '\0');
            in.seekg(0);
            if (in.read(xml.data(), len) && xml.contains("FileExplorerContextMenus"))
                parse(commands, app, xml);
        } catch (...) {
            continue;
        }
    }
    return collect(commands, HKEY_CURRENT_USER);
}
bool changeModern(const Entry& e) {
    if (guid(e.value) != e.value || e.value.empty())
        return false;
    auto state = readBlock(e.root, e.value);
    if (e.hidden) {
        if (!state.starts_with(tag))
            return false;
        return RegDeleteKeyValueW(e.root, blocked, e.value.c_str()) == ERROR_SUCCESS;
    }
    if (!state.empty())
        return false;
    auto text = tag + e.label.substr(0, 250);
    return RegSetKeyValueW(e.root, blocked, e.value.c_str(), REG_SZ, text.c_str(),
                           DWORD((text.size() + 1) * 2)) == ERROR_SUCCESS;
}
} // namespace menus
