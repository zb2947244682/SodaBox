#include "tools.h"
#include "otp.h"
#include "gba.h"
#include "batch.h"
#include <shlobj.h>
bool supported(const fs::path& p) {
    auto ext = p.extension().wstring();
    for (auto e :
         {L".jpg", L".jpeg", L".png", L".bmp", L".gif", L".tif", L".tiff", L".webp", L".heic", L".avif"})
        if (!_wcsicmp(ext.c_str(), e))
            return true;
    return false;
}
namespace {
// The Shell pumps messages during Show. Defer a switching hotkey until the
// owner is enabled again, just as with a LiteBox popup.
IFileDialog* activeFileDialog{};
WPARAM deferredKey{};
constexpr auto cancelled = HRESULT_FROM_WIN32(ERROR_CANCELLED);

bool runDialog(HWND owner, IFileDialog* dialog) {
    // A screenshot of an open picker may itself be saved through a second picker.
    need(!activeFileDialog || (snipOverlay && owner == snipOverlay));
    auto previous = std::exchange(activeFileDialog, dialog);
    Finally reset{[previous] {
        activeFileDialog = previous;
        if (deferredKey)
            PostMessage(hub, WM_HOTKEY, std::exchange(deferredKey, 0), 0);
    }};
    auto hr = dialog->Show(owner);
    if (hr == cancelled || deferredKey)
        return {};
    check(hr);
    return true;
}
fs::path showFileDialog(HWND owner, IFileDialog* dialog) {
    if (!runDialog(owner, dialog))
        return {};
    ComPtr<IShellItem> item;
    check(dialog->GetResult(&item));
    PWSTR value{};
    check(item->GetDisplayName(SIGDN_FILESYSPATH, &value));
    Finally release{[&] { CoTaskMemFree(value); }};
    return fs::path(value);
}
ComPtr<IFileOpenDialog> openDialog(bool folders) {
    ComPtr<IFileOpenDialog> dialog;
    check(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)));
    FILEOPENDIALOGOPTIONS options{};
    check(dialog->GetOptions(&options));
    check(dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR |
                             FOS_DONTADDTORECENT | (folders ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST)));
    return dialog;
}
} // namespace
bool handleFileDialogEvent(WPARAM key) {
    if (!activeFileDialog)
        return false;
    if (key && !deferredKey) {
        deferredKey = key;
        if (FAILED(activeFileDialog->Close(cancelled)))
            deferredKey = 0;
    }
    return true;
}
fs::path openFolder(HWND owner, const fs::path& initial, const wchar_t* title) {
    auto dialog = openDialog(true);
    check(dialog->SetTitle(title));
    ComPtr<IShellItem> folder;
    if (!initial.empty() &&
        SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(), nullptr, IID_PPV_ARGS(&folder))))
        dialog->SetFolder(folder.Get());
    return showFileDialog(owner, dialog.Get());
}
fs::path openVideo(HWND owner) {
    static constexpr COMDLG_FILTERSPEC filters[] = {
        {L"视频文件 (MP4、MKV、MOV、M4V)", L"*.mp4;*.mkv;*.m4v;*.mov"}};
    auto dialog = openDialog(false);
    check(dialog->SetTitle(L"选择要压缩的视频"));
    check(dialog->SetFileTypes(1, filters));
    return showFileDialog(owner, dialog.Get());
}
wstring openImage(HWND owner) {
    static constexpr COMDLG_FILTERSPEC filters[] = {
        {L"图片文件", L"*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.tif;*.tiff;*.webp;*.heic;*.avif"},
        {L"所有文件", L"*.*"}};
    auto dialog = openDialog(false);
    check(dialog->SetTitle(L"打开图片"));
    check(dialog->SetFileTypes(UINT(std::size(filters)), filters));
    ComPtr<IShellItem> pictures;
    if (SUCCEEDED(
            SHGetKnownFolderItem(FOLDERID_Pictures, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&pictures))))
        dialog->SetDefaultFolder(pictures.Get());
    return showFileDialog(owner, dialog.Get()).wstring();
}
static fs::path saveAs(HWND owner, int format, const wstring& title) {
    static constexpr COMDLG_FILTERSPEC filters[] = {
        {L"PNG 图片 (*.png)", L"*.png"}, {L"JPEG 图片 (*.jpg, *.jpeg)", L"*.jpg;*.jpeg"},
        {L"BMP 图片 (*.bmp)", L"*.bmp"}, {L"MP4 视频", L"*.mp4"},
        {L"MP3 音频", L"*.mp3"},         {L"投屏日志", L"*.txt"}};
    static constexpr const wchar_t* extensions[] = {L"png", L"jpg", L"bmp", L"mp4", L"mp3", L"txt"};
    need(format >= 0 && format < int(std::size(filters)));
    ComPtr<IFileSaveDialog> dialog;
    check(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)));
    FILEOPENDIALOGOPTIONS options{};
    check(dialog->GetOptions(&options));
    check(dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_OVERWRITEPROMPT |
                             FOS_STRICTFILETYPES | FOS_NOCHANGEDIR | FOS_DONTADDTORECENT));
    check(dialog->SetFileTypes(1, &filters[format]));
    check(dialog->SetDefaultExtension(extensions[format]));
    ComPtr<IShellItem> pictures;
    if (SUCCEEDED(SHGetKnownFolderItem(format >= 3 ? FOLDERID_Downloads : FOLDERID_Pictures,
                                       KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&pictures))))
        dialog->SetDefaultFolder(pictures.Get());
    SYSTEMTIME t{};
    GetLocalTime(&t);
    wchar_t name[48]{};
    swprintf_s(name, L"LiteBox-%04d%02d%02d-%02d%02d%02d.%s", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
               t.wSecond, extensions[format]);
    check(dialog->SetFileName(format >= 3 ? title.c_str() : name));
    auto result = showFileDialog(owner, dialog.Get());
    if (result.empty())
        return {};
    auto ext = result.extension().wstring();
    if (_wcsicmp(ext.c_str(), (wstring(L".") + extensions[format]).c_str()) &&
        !(format == 1 && !_wcsicmp(ext.c_str(), L".jpeg"))) {
        warn(L"扩展名与所选格式不一致，请重新保存。");
        return {};
    }
    return result;
}
fs::path saveCastLog(HWND owner) {
    return saveAs(owner, 5, L"投屏器日志.txt");
}
fs::path saveImageAs(HWND owner, int format) {
    need(format < 3);
    return saveAs(owner, format, {});
}
fs::path saveMediaAs(HWND owner, bool mp3, const wstring& title) {
    return saveAs(owner, mp3 ? 4 : 3, bili::outputName(title, mp3));
}
fs::path otp::dialog(HWND owner, int format) {
    if (format < 0) {
        auto picker = openDialog(false);
        COMDLG_FILTERSPEC filters[] = {{L"令盾备份、验证器链接或二维码图片",
                                        L"*.tsbk;*.json;*.csv;*.txt;*.png;*.jpg;*.jpeg;*.bmp;*.webp"},
                                       {L"所有文件", L"*.*"}};
        check(picker->SetTitle(L"导入令盾账号"));
        check(picker->SetFileTypes(2, filters));
        return showFileDialog(owner, picker.Get());
    }
    need(format <= Links);
    constexpr const wchar_t* extensions[] = {L"tsbk", L"json", L"csv", L"txt"};
    auto ext = extensions[format];
    wstring pattern = wstring(L"*.") + ext;
    COMDLG_FILTERSPEC filter{format == Encrypted ? L"令盾加密备份" : L"明文备份（包含密钥）",
                             pattern.c_str()};
    ComPtr<IFileSaveDialog> picker;
    check(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&picker)));
    FILEOPENDIALOGOPTIONS flags{};
    check(picker->GetOptions(&flags));
    check(picker->SetOptions(flags | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_OVERWRITEPROMPT |
                             FOS_NOCHANGEDIR | FOS_DONTADDTORECENT | FOS_STRICTFILETYPES));
    check(picker->SetTitle(L"导出令盾账号"));
    check(picker->SetFileTypes(1, &filter));
    check(picker->SetDefaultExtension(ext));
    SYSTEMTIME t{};
    GetLocalTime(&t);
    wchar_t name[64]{};
    swprintf_s(name, L"TokenShield-%04d%02d%02d-%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour,
               t.wMinute, t.wSecond);
    check(picker->SetFileName(name));
    auto path = showFileDialog(owner, picker.Get());
    need(path.empty() || !_wcsicmp(path.extension().c_str(), pattern.c_str() + 1));
    return path;
}
fs::path gba::pickRomZip(HWND owner) {
    auto dialog = openDialog(false);
    COMDLG_FILTERSPEC filter{L"GBA 压缩包", L"*.zip"};
    check(dialog->SetTitle(L"选择含一个 GBA 游戏的 ZIP"));
    check(dialog->SetFileTypes(1, &filter));
    return showFileDialog(owner, dialog.Get());
}
fs::path gba::pickApk(HWND owner, const fs::path& previous) {
    auto dialog = openDialog(false);
    COMDLG_FILTERSPEC filter{L"Android 安装包", L"*.apk"};
    check(dialog->SetTitle(L"选择发送到手机的 APK"));
    check(dialog->SetFileTypes(1, &filter));
    if (!previous.empty()) {
        ComPtr<IShellItem> item;
        if (SUCCEEDED(SHCreateItemFromParsingName(previous.parent_path().c_str(), nullptr,
                                                  IID_PPV_ARGS(&item)))) {
            dialog->SetFolder(item.Get());
            dialog->SetFileName(previous.filename().c_str());
        }
    }
    auto file = showFileDialog(owner, dialog.Get());
    need(file.empty() || !_wcsicmp(file.extension().c_str(), L".apk"));
    return file;
}
fs::path gba::pick(HWND owner, bool save, bool exporting, bool instant, const wstring& base,
                   const fs::path& folder, bool allowZip) {
    auto initial = [&](IFileDialog* d) {
        ComPtr<IShellItem> item;
        if (!folder.empty() &&
            SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(&item))))
            d->SetFolder(item.Get());
    };
    COMDLG_FILTERSPEC filter = instant    ? COMDLG_FILTERSPEC{L"mGBA 即时存档", L"*.state"}
                               : save     ? COMDLG_FILTERSPEC{L"GBA 游戏存档", L"*.sav"}
                               : allowZip ? COMDLG_FILTERSPEC{L"GBA 游戏或分享包", L"*.gba;*.zip"}
                                          : COMDLG_FILTERSPEC{L"Game Boy Advance 游戏", L"*.gba"};
    if (!exporting) {
        auto dialog = openDialog(false);
        initial(dialog.Get());
        check(dialog->SetFileTypes(1, &filter));
        check(dialog->SetTitle(allowZip  ? L"打开 GBA 或导入 ZIP（覆盖同名文件，跳过录像）"
                               : instant ? L"读取即时存档"
                               : save    ? L"导入游戏存档"
                                         : L"打开 GBA 游戏"));
        auto file = showFileDialog(owner, dialog.Get());
        if (allowZip && !_wcsicmp(file.extension().c_str(), L".zip"))
            return file;
        need(file.empty() || !_wcsicmp(file.extension().c_str(), instant ? L".state"
                                                                 : save  ? L".sav"
                                                                         : L".gba"));
        return file;
    }
    ComPtr<IFileSaveDialog> dialog;
    check(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)));
    FILEOPENDIALOGOPTIONS options{};
    check(dialog->GetOptions(&options));
    check(dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_OVERWRITEPROMPT |
                             FOS_NOCHANGEDIR | FOS_DONTADDTORECENT | FOS_STRICTFILETYPES));
    initial(dialog.Get());
    check(dialog->SetTitle(instant ? L"导出即时存档" : L"导出游戏存档"));
    check(dialog->SetFileTypes(1, &filter));
    check(dialog->SetDefaultExtension(instant ? L"state" : L"sav"));
    check(dialog->SetFileName((base + (instant ? L".state" : L".sav")).c_str()));
    auto file = showFileDialog(owner, dialog.Get());
    need(file.empty() || !_wcsicmp(file.extension().c_str(), instant ? L".state" : L".sav"));
    return file;
}
#include "pack.h"
vector<fs::path> pack::choose(HWND owner, bool browse) {
    auto d = openDialog(false);
    if (browse) {
        COMDLG_FILTERSPEC filter{L"压缩包和光盘镜像", L"*.zip;*.7z;*.rar;*.iso"};
        check(d->SetFileTypes(1, &filter));
        auto path = showFileDialog(owner, d.Get());
        if (path.empty())
            return {};
        return {path};
    }
    FILEOPENDIALOGOPTIONS opts{};
    check(d->GetOptions(&opts));
    check(d->SetOptions(opts | FOS_ALLOWMULTISELECT));
    if (!runDialog(owner, d.Get()))
        return {};
    ComPtr<IShellItemArray> items;
    check(d->GetResults(&items));
    DWORD count{};
    check(items->GetCount(&count));
    vector<fs::path> paths;
    for (DWORD i = 0; i < count; i++) {
        ComPtr<IShellItem> item;
        check(items->GetItemAt(i, &item));
        PWSTR p{};
        check(item->GetDisplayName(SIGDN_FILESYSPATH, &p));
        Finally free{[&] { CoTaskMemFree(p); }};
        paths.emplace_back(p);
    }
    return paths;
}
fs::path pack::save(HWND owner, const fs::path& initial) {
    ComPtr<IFileSaveDialog> d;
    check(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)));
    auto ext = initial.extension().wstring();
    auto pattern = L"*" + ext;
    COMDLG_FILTERSPEC filter{L"压缩包", pattern.c_str()};
    check(d->SetFileTypes(1, &filter));
    check(d->SetDefaultExtension(ext.c_str() + 1));
    check(d->SetFileName(initial.filename().c_str()));
    check(d->SetTitle(L"保存压缩包（重名自动编号）"));
    check(d->SetOptions(FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR | FOS_DONTADDTORECENT |
                        FOS_STRICTFILETYPES));
    ComPtr<IShellItem> folder;
    if (SUCCEEDED(
            SHCreateItemFromParsingName(initial.parent_path().c_str(), nullptr, IID_PPV_ARGS(&folder))))
        d->SetFolder(folder.Get());
    return showFileDialog(owner, d.Get());
}

fs::path noteFileDialog(HWND owner, bool save, const fs::path& current) {
    ComPtr<IFileDialog> dialog;
    if (save) {
        check(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)));
        check(dialog->SetOptions(FOS_OVERWRITEPROMPT | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                                 FOS_NOCHANGEDIR | FOS_DONTADDTORECENT));
        check(dialog->SetFileName(current.empty() ? L"未命名.txt" : current.filename().c_str()));
    } else
        dialog = openDialog(false);
    if (!current.empty()) {
        ComPtr<IShellItem> dir;
        if (SUCCEEDED(
                SHCreateItemFromParsingName(current.parent_path().c_str(), nullptr, IID_PPV_ARGS(&dir))))
            dialog->SetFolder(dir.Get());
    }
    COMDLG_FILTERSPEC filters[] = {
        {L"所有文件", L"*.*"}, {L"文本文件", L"*.txt"}, {L"Markdown", L"*.md;*.markdown;*.mdown;*.mkd"}};
    check(dialog->SetFileTypes(3, filters));
    return showFileDialog(owner, dialog.Get());
}

fs::path chooseRemoteFile(HWND owner, bool sending) {
    if (sending) {
        auto picker = openDialog(false);
        check(picker->SetTitle(L"选择本次共享的文件"));
        return showFileDialog(owner, picker.Get());
    }
    ComPtr<IFileSaveDialog> picker;
    check(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&picker)));
    check(picker->SetOptions(FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR |
                             FOS_DONTADDTORECENT));
    check(picker->SetTitle(L"为手机发来的文件指定新文件名和扩展名"));
    return showFileDialog(owner, picker.Get());
}
