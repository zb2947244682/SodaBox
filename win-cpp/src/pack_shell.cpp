#include "pack.h"
#include <shlobj.h>
namespace pack {
namespace {
const wstring classes = LR"(Software\Classes\)";
const wstring prog = L"LiteBox.Archive";
wstring executable() {
    wchar_t buf[32768]{};
    need(GetModuleFileNameW(nullptr, buf, 32768) > 0);
    return L"\"" + wstring(buf) + L"\"";
}
} // namespace
bool supported(const fs::path& p) {
    auto ext = p.extension();
    return !_wcsicmp(ext.c_str(), L".zip") || !_wcsicmp(ext.c_str(), L".7z") ||
           !_wcsicmp(ext.c_str(), L".rar") || !_wcsicmp(ext.c_str(), L".iso");
}
bool installed() {
    wchar_t buf[32768]{};
    DWORD cb = sizeof(buf);
    return RegGetValueW(HKEY_CURRENT_USER, (classes + prog + LR"(\shell\open\command)").c_str(), nullptr,
                        RRF_RT_REG_SZ, nullptr, buf, &cb) == ERROR_SUCCESS &&
           executable() + L" \"%1\"" == buf;
}
void service(bool enable, HKEY root, bool multiSelect) {
    auto exe = executable();
    auto set = [&](wstring key, const wchar_t* name, wstring value) {
        auto result =
            RegSetKeyValueW(root, key.c_str(), name, REG_SZ, value.c_str(), DWORD((value.size() + 1) * 2));
        need(result == ERROR_SUCCESS);
    };
    auto remove = [&](wstring key) {
        auto rc = RegDeleteTreeW(root, key.c_str());
        need(!rc || rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND);
    };
    auto verb = [&](wstring type, wstring action, wstring title) {
        auto key = classes + type + LR"(\shell\LiteBox.)" + action;
        if (!enable) {
            remove(key);
            return;
        }
        set(key, nullptr, title);
        set(key, L"Icon", exe + L",0");
        set(key, L"MultiSelectModel", L"Single");
        set(key + L"\\command", nullptr, exe + L" --" + action + L" \"%1\"");
    };
    for (auto type : {L"*", L"Directory"}) {
        verb(type, L"zip", L"压缩为 ZIP");
        verb(type, L"7z", L"压缩为 7z");
        verb(type, L"pack", L"汽水盒子 · 添加到压缩包…");
    }
    // Static %1 verbs cannot forward a mixed selection. The packaged command receives the full array.
    auto multi = classes + LR"(AllFilesystemObjects\shell\LiteBox.MultiPack)";
    if (enable && multiSelect) {
        set(multi, nullptr, L"汽水盒子 · 添加到压缩包…");
        set(multi, L"Icon", exe + L",0");
        set(multi, L"MultiSelectModel", L"Player");
        set(multi, L"ExplorerCommandHandler", L"{8BDD43AB-6A9B-434D-9623-9131AEF3D240}");
        set(multi, L"SodaBatchExtract", L"1");
    } else
        remove(multi);
    auto caps = LR"(Software\LiteBox\Capabilities)";
    auto app = classes + LR"(Applications\)" +
               fs::path(exe.substr(1, exe.size() - 2)).filename().wstring() + LR"(\SupportedTypes)";
    if (enable)
        for (auto image : {L".jpg", L".jpeg", L".png", L".bmp", L".gif", L".tif", L".tiff", L".webp",
                           L".heic", L".avif"})
            set(app, image, L"");
    for (wstring ext : {L".zip", L".7z", L".rar", L".iso"}) {
        auto type = L"SystemFileAssociations\\" + ext;
        verb(type, L"browse", L"用汽水盒子打开");
        verb(type, L"extract", L"解压到同名文件夹");
        auto key = classes + ext + L"\\OpenWithProgids";
        if (enable) {
            set(app, ext.c_str(), L"");
            set(key, prog.c_str(), L"");
            set(wstring(caps) + L"\\FileAssociations", ext.c_str(), prog);
        } else {
            RegDeleteKeyValueW(root, app.c_str(), ext.c_str());
            RegDeleteKeyValueW(root, key.c_str(), prog.c_str());
        }
    }
    auto registered = LR"(Software\RegisteredApplications)";
    if (enable) {
        set(caps, L"ApplicationName", L"汽水盒子");
        set(caps, L"ApplicationDescription", L"浏览和解压 ZIP、7z、RAR 和 ISO 镜像");
        set(registered, prog.c_str(), caps);
        set(classes + prog, nullptr, L"汽水盒子压缩包");
        set(classes + prog + L"\\DefaultIcon", nullptr, exe + L",0");
        set(classes + prog + LR"(\shell\open\command)", nullptr, exe + L" \"%1\"");
    } else {
        remove(classes + prog);
        remove(caps);
        RegDeleteKeyValueW(root, registered, prog.c_str());
    }
    if (root == HKEY_CURRENT_USER)
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}
} // namespace pack
