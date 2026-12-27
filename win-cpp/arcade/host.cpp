#include "gba.h"
#include "titlebar.hpp"
#include "game_input.hpp"
#include "core_package.hpp"
#include "tools.h"
#include "../release.h"
#define ARCADE_WIDE2(x) L##x
#define ARCADE_WIDE(x) ARCADE_WIDE2(x)
#define LITEBOX_VERSION_WIDE ARCADE_WIDE(LITEBOX_VERSION_TEXT)
#include <WebView2.h>
#include <wrl.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <winhttp.h>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

extern fs::path dataDir();
extern int arcadeSkin;
extern fs::path arcadeDownloadFolder;
extern std::function<void(const fs::path&, bool)> arcadeGameChanged;
void openArcadeTool(int);
namespace {
using Microsoft::WRL::Callback;
constexpr wchar_t origin[] = L"https://arcade.invalid/";
constexpr wchar_t home[] = L"https://arcade.invalid/index.html";
const std::map<wstring, wstring> formats{{L"GBA", L".gba"},
                                         {L"NDS", L".nds .dsi"},
                                         {L"PSP", L".iso .cso .pbp .chd"},
                                         {L"PS2", L".iso .bin .chd .cso .gz .elf"},
                                         {L"NES", L".nes .fds .unf"},
                                         {L"PSX", L".cue .chd .pbp .m3u .iso .bin"},
                                         {L"SFC", L".sfc .smc .fig"},
                                         {L"PS3", L".iso .elf .self .bin"}};
wstring lower(wstring s) {
    CharLowerBuffW(s.data(), DWORD(s.size()));
    return s;
}
bool accepts(const wstring& id, const fs::path& p) {
    auto ext = lower(p.extension().wstring());
    if (ext.empty() || !formats.contains(id))
        return false;
    if (id == L"PS3" && ext == L".bin")
        return lower(p.filename().wstring()) == L"eboot.bin";
    return (L" " + formats.at(id) + L" ").find(L" " + ext + L" ") != wstring::npos;
}
vector<wstring> romPlatforms(const fs::path& file) {
    if (lower(file.extension().wstring()) == L".zip")
        return {L"GBA"};
    vector<wstring> choices;
    for (const auto& [id, extensions] : formats)
        if (accepts(id, file)) choices.push_back(id);
    if (choices.size() > 1) {
        for (auto folder = file.parent_path(); !folder.empty() && folder != folder.root_path();
             folder = folder.parent_path()) {
            for (const auto& id : choices)
                if (!_wcsicmp(folder.filename().c_str(), id.c_str())) return {id};
        }
        if (lower(file.filename().wstring()) == L"eboot.bin") return {L"PS3"};
    }
    return choices;
}
fs::path pick(HWND owner, bool folder, const wchar_t* filter = nullptr) {
    ComPtr<IFileOpenDialog> dialog;
    check(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)));
    check(dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_DONTADDTORECENT |
                             (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST)));
    if (filter) {
        COMDLG_FILTERSPEC spec{L"支持的文件", filter};
        check(dialog->SetFileTypes(1, &spec));
    }
    if (dialog->Show(owner) != S_OK)
        return {};
    ComPtr<IShellItem> item;
    check(dialog->GetResult(&item));
    PWSTR raw{};
    check(item->GetDisplayName(SIGDN_FILESYSPATH, &raw));
    Finally freePath{[&] { CoTaskMemFree(raw); }};
    return raw;
}
fs::path defaultRoot(DWORD drives) {
    return (drives & (1u << (L'D' - L'A'))) ? L"D:\\EGAME" : L"C:\\EGAME";
}

struct Shelf {
    fs::path dir, root;
    std::set<std::pair<wstring, fs::path>> games;
    std::set<fs::path> downloads;
    explicit Shelf(fs::path location = dataDir() / L"Arcade") : dir(std::move(location)) {
        fs::create_directories(dir);
        std::ifstream in(dir / L"library.txt", std::ios::binary);
        for (std::string line; std::getline(in, line);) {
            auto pos = line.find('\t');
            if (pos == std::string::npos)
                continue;
            wstring key(line.begin(), line.begin() + pos);
            auto p = fs::path(std::u8string(reinterpret_cast<const char8_t*>(line.c_str() + pos + 1)));
            if (!p.is_absolute())
                continue;
            if (key == L"root")
                root = p;
            else if (key.starts_with(L"-") && accepts(key.substr(1), p)) {
                games.emplace(key.substr(1), p);
                downloads.insert(p);
            } else if (accepts(key, p))
                games.emplace(key, p);
        }
    }
    void save() {
        auto tmp = dir / (L"library-" + to_wstring(GetCurrentProcessId()) + L".new");
        Finally clear{[&] { DeleteFileW(tmp.c_str()); }};
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        auto put = [&](const wstring& key, const fs::path& p) {
            out << fs::path(key).string() << '\t' << reinterpret_cast<const char*>(p.u8string().c_str())
                << '\n';
        };
        if (!root.empty())
            put(L"root", root);
        for (auto& [id, p] : games)
            put(downloads.contains(p) ? L"-" + id : id, p);
        out.close();
        need(out.good() &&
             MoveFileEx(tmp.c_str(), (dir / L"library.txt").c_str(), MOVEFILE_REPLACE_EXISTING));
    }
    void setRoot(fs::path path) {
        for (auto& [id, ext] : formats)
            fs::create_directories(path / id);
        root = path;
    }
    void scan(const wstring& id, const fs::path& folder) {
        std::error_code ec;
        for (fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec),
             end;
             it != end && games.size() < 30000; it.increment(ec)) {
            if (it.depth() > 14)
                it.disable_recursion_pending();
            if (accepts(id, it->path()) && it->is_regular_file(ec))
                games.emplace(id, it->path());
        }
    }
    void deleteRom(const wstring& id, const fs::path& path) {
        need(games.contains({id, path}) && accepts(id, path) && path.is_absolute());
        need(fs::is_regular_file(path) && DeleteFileW(path.c_str()));
        std::erase_if(games, [&](const auto& entry) { return entry.second == path; });
        downloads.erase(path);
    }
    void launch(const wstring& id, const fs::path& rom) {
        if (!rom.empty())
            need(games.contains({id, rom}) && fs::is_regular_file(rom));
        if (id == L"GBA") showGba(rom);
        else modules::launch(id,rom);
    }
};

struct Arcade {
    HWND window{};
    arcade::TitleBar title;
    Shelf shelf;
    bool storageError{};
    explicit Arcade(const fs::path& folder) : shelf(folder) {}
    fs::path diagnostics;
    unsigned stage{}, verified{};
    bool capturing{};
    void preview() {
        if (capturing || !web)
            return;
        capturing = true;
        static const wchar_t* screens[] = {L"home", L"detail", L"list", L"library", L"cores", L"profile"};
        static const wchar_t* steps[] = {L"document.querySelector('.card')?.click()",
                                         L"go('find');single=true;render()",
                                         L"go('lib')",
                                         L"go('core')",
                                         L"go('me')",
                                         L"void 0"};
        auto file = diagnostics / (wstring(screens[stage]) + L".png");
        ComPtr<IStream> stream;
        check(SHCreateStreamOnFileEx(file.c_str(), STGM_WRITE | STGM_CREATE | STGM_SHARE_EXCLUSIVE,
                                     FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &stream));
        check(web->ExecuteScript(
            L"location.href==='https://arcade.invalid/index.html' && document.fonts.check('17px Mint') && "
            L"!!document.querySelector(['.hero img','.detail img','.list .card img','#platform','.panel "
            L".bar .grow','[data-do=edit]'][window.checkStep=(window.checkStep??-1)+1])",
            Callback<ICoreWebView2ExecuteScriptCompletedHandler>([this](HRESULT, LPCWSTR value) -> HRESULT {
                if (value && !wcscmp(value, L"true"))
                    ++verified;
                return S_OK;
            }).Get()));
        check(web->CapturePreview(
            COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, stream.Get(),
            Callback<ICoreWebView2CapturePreviewCompletedHandler>([this,
                                                                   stream](HRESULT result) -> HRESULT {
                if (FAILED(result) || !web)
                    return S_OK;
                web->ExecuteScript(steps[stage++], nullptr);
                if (stage == std::size(screens))
                    PostMessage(window, WM_CLOSE, 0, 0);
                else
                    capturing = false;
                return S_OK;
            }).Get()));
    }
    ComPtr<ICoreWebView2Environment> env;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> web;
    void send(const wstring& text) {
        if (web)
            web->PostWebMessageAsString(text.c_str());
    }
    void state() {
        wstring data = L"state\t" + shelf.root.wstring() + L"\t" + LITEBOX_VERSION_WIDE;
        for (auto& [id, code] : modules::ids) {
            if (!modules::optionalCore(id)) continue;
            auto file=modules::current(id);
            if(!file.empty()) data+=L"\n+"+id+L"\t"+file.parent_path().filename().wstring();
        }
        for (auto& [id, path] : shelf.games)
            data += L"\n" + id + L"\t" + path.wstring() + (shelf.downloads.contains(path) ? L"\t1" : L"");
        send(data);
    }
    fs::path startupRom;
    bool installing{};
    std::jthread installer;
    void install(const wstring& id,fs::path source,fs::path playAfter={}) {
        need(modules::optionalCore(id));
        if(installing){send(L"error\t请等待当前核心安装完成");return;}
        installing=true;
        send(L"progress\t"+id+L"\t0");
        installer=std::jthread([this,id,source,playAfter]{
            auto message=[this,id](int percent){
                post([this,id,percent]{send(L"progress\t"+id+L"\t"+to_wstring(percent));});
            };
            bool ok=false;
            try{
                auto data=source.empty()?modules::download(id,message):modules::read(source);
                modules::install(id,std::move(data));
                ok=true;
            }catch(...){}
            post([this,id,ok,playAfter]{
                installing=false;
                if(!web)return;
                send(L"progress\t");
                state();
                if(!ok){send(L"error\t"+id+L" 安装失败，请检查网络、平台或核心包签名");return;}
                send(L"error\t"+id+L" 核心安装成功");
                if(!playAfter.empty()) {
                    try{shelf.launch(id,playAfter);send(L"played\t"+playAfter.wstring());}
                    catch(...){send(L"error\t游戏启动失败，请检查游戏文件");}
                }
            });
        });
    }
    void command(const wstring& input) {
        std::wistringstream args(input);
        wstring op, id, value;
        std::getline(args, op, L'\t');
        std::getline(args, id, L'\t');
        std::getline(args, value);
        if (op == L"init") {
            state();
            if (!startupRom.empty()) {
                auto path = startupRom;
                startupRom.clear();
                shelf.games.emplace(L"PS3", path);
                auto pack = modules::bundled(L"PS3");
                install(L"PS3", fs::exists(pack) ? pack : fs::path{}, path);
            }
            if (storageError)
                send(L"error\t游戏根目录不可写，仍可导入本地文件");
            return;
        }
        if (op == L"skin") {
            theme = value == L"dark" ? 2 : 1;
            arcadeSkin = id == L"berry" ? 1 : id == L"ocean" ? 2 : 0;
            arcade::TitleBar::invalidate(window);
            BOOL dark = theme == 2;
            DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
            if (auto player = gba::playerWindow())
                PostMessage(player, WM_THEMECHANGED, 0, 0);
            return;
        }
        if (op == L"lobby") {
            openArcadeTool(30);
            return;
        }
        if (op == L"link") {
            openArcadeTool(26);
            return;
        }
        if (op == L"share") {
            openArcadeTool(25);
            return;
        }
        if (op == L"controls") {
            openArcadeTool(5);
            return;
        }
        if (op == L"transfer") {
            openArcadeTool(43);
            return;
        }
        if (op == L"refresh") {
            refresh();
            return;
        }
        if (op == L"root") {
            need(fs::is_directory(shelf.root));
            need(reinterpret_cast<INT_PTR>(ShellExecuteW(window, L"open", shelf.root.c_str(), nullptr,
                                                         nullptr, SW_SHOWNORMAL)) > 32);
            return;
        } else {
            need(formats.contains(id));
            if (op == L"play") {
                if(modules::optionalCore(id) && modules::current(id).empty()){
                    need(shelf.games.contains({id,value}));
                    auto package=modules::bundled(id);
                    install(id,fs::exists(package)?package:fs::path{},value);
                    return;
                }
                shelf.launch(id, value);
                if (!value.empty() && id!=L"GBA")
                    send(L"played\t" + value);
                return;
            } else if (op == L"core") {
                need(modules::optionalCore(id));
                auto p=pick(window,false,L"*.sodacore");
                if(!p.empty())install(id,p);
                return;
            } else if(op==L"install"){
                auto package=modules::bundled(id);
                install(id,modules::current(id).empty()&&fs::exists(package)?package:fs::path{});
                return;
            } else if(op==L"reset"){
                need(!installing);
                modules::remove(id);
            }
            else if (op == L"deleteRom") {
                need(shelf.games.contains({id, value}) && accepts(id, value));
                if (!confirm(window, L"永久删除此 ROM 原文件？\n" + value +
                          L"\n仅删除此文件，保留存档、截图、录像和其他关联文件。不可撤销。", L"删除 ROM"))
                    return;
                try { shelf.deleteRom(id, value); }
                catch (...) { send(L"error\t删除失败，请检查文件占用和目录权限"); return; }
                send(L"deleted\t" + value);
            }
            else if (op == L"remove") {
                shelf.games.erase({id, value});
                shelf.downloads.erase(value);
            } else if (op == L"scan") {
                auto folder = pick(window, true);
                if (folder.empty())
                    return;
                shelf.scan(id, folder);
            } else if (op == L"sync") {
                need(!shelf.root.empty());
                for (auto& [key, ext] : formats)
                    shelf.scan(key, shelf.root / key);
            } else if (op == L"import") {
                wstring filter;
                std::wistringstream types(formats.at(id));
                for (wstring ext; types >> ext;)
                    filter += (filter.empty() ? L"*" : L";*") + ext;
                auto path = pick(window, false, filter.c_str());
                if (path.empty())
                    return;
                need(accepts(id, path));
                shelf.games.emplace(id, path);
            } else
                return;
        }
        shelf.save();
        state();
    }
    std::jthread worker;
    bool refreshing{};
    void refresh();
    void resize() {
        RECT rc{};
        GetClientRect(window, &rc);
        rc.top = std::min(rc.bottom, arcade::TitleBar::bounds(window).bottom);
        arcade::TitleBar::invalidate(window);
        if (controller)
            controller->put_Bounds(rc);
    }
    HRESULT resource(ICoreWebView2WebResourceRequestedEventArgs* args);
    void setup();
    void failure() {
        if (!diagnostics.empty()) {
            DestroyWindow(window);
            return;
        }
        MessageBoxW(window, L"请安装 Microsoft Edge WebView2 运行时。将打开内置 GBA 播放器。",
                    L"汽水游戏厅", MB_OK);
        showGba({});
        DestroyWindow(window);
    }
};

void Arcade::refresh() {
    if (refreshing)
        return;
    refreshing = true;
    worker = std::jthread([this] {
        wstring result = L"error\t服务暂时不可用，继续使用本地目录";
        try {
            auto session =
                WinHttpOpen(L"SodaArcade", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
            need(session != nullptr);
            Finally a{[&] { WinHttpCloseHandle(session); }};
            WinHttpSetTimeouts(session, 3000, 4000, 5000, 6000);
            auto conn = WinHttpConnect(session, L"8.141.5.105", 80, 0);
            need(conn != nullptr);
            Finally b{[&] { WinHttpCloseHandle(conn); }};
            auto req =
                WinHttpOpenRequest(conn, L"GET", L"/api/v1/arcade/games", nullptr, nullptr, nullptr, 0);
            need(req != nullptr);
            Finally c{[&] { WinHttpCloseHandle(req); }};
            DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
            need(WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy)));
            need(WinHttpSendRequest(req, nullptr, 0, nullptr, 0, 0, 0) &&
                 WinHttpReceiveResponse(req, nullptr));
            std::string json;
            DWORD count{};
            char buf[8192];
            do {
                need(WinHttpReadData(req, buf, sizeof(buf), &count));
                json.append(buf, count);
                need(json.size() <= 524288);
            } while (count);
            wstring data(json.size(), 0);
            int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, json.data(), int(json.size()),
                                          data.data(), int(data.size()));
            need(len > 0);
            data.resize(len);
            result = L"catalog\t" + data;
        } catch (...) {
        }
        post([this, result] {
            refreshing = false;
            send(result);
        });
    });
}
HRESULT Arcade::resource(ICoreWebView2WebResourceRequestedEventArgs* args) {
    ComPtr<ICoreWebView2WebResourceRequest> request;
    PWSTR uri{};
    check(args->get_Request(&request));
    check(request->get_Uri(&uri));
    Finally freeUri{[&] { CoTaskMemFree(uri); }};
    wstring url(uri);
    auto key = url.starts_with(origin) ? url.substr(wcslen(origin)) : L"";
    static const std::map<wstring, wstring> mime{{L".html", L"text/html; charset=utf-8"},
                                                 {L".js", L"text/javascript; charset=utf-8"},
                                                 {L".css", L"text/css; charset=utf-8"},
                                                 {L".webp", L"image/webp"},
                                                 {L".ttf", L"font/ttf"},
                                                 {L".json", L"application/json"}};
    ComPtr<ICoreWebView2WebResourceResponse> response;
    auto ext = fs::path(key).extension().wstring();
    std::replace(key.begin(), key.end(), L'.', L'_');
    auto res = mime.contains(ext) ? FindResourceW(nullptr, key.c_str(), RT_RCDATA) : nullptr;
    if (res) {
        auto raw = static_cast<const BYTE*>(LockResource(LoadResource(nullptr, res)));
        ComPtr<IStream> stream;
        stream.Attach(SHCreateMemStream(raw, SizeofResource(nullptr, res)));
        auto headers = L"Content-Type: " + mime.at(ext) +
                       L"\r\nContent-Security-Policy: default-src 'self'; object-src 'none'; frame-src "
                       L"'none'; base-uri 'none'; form-action 'none'\r\nCache-Control: no-store";
        check(env->CreateWebResourceResponse(stream.Get(), 200, L"OK", headers.c_str(), &response));
    } else
        check(env->CreateWebResourceResponse(nullptr, 404, L"Not Found", L"", &response));
    return args->put_Response(response.Get());
}
void Arcade::setup() {
    check(controller->get_CoreWebView2(&web));
    ComPtr<ICoreWebView2Settings> settings;
    check(web->get_Settings(&settings));
    settings->put_AreDefaultContextMenusEnabled(FALSE);
    settings->put_AreDevToolsEnabled(FALSE);
    settings->put_IsStatusBarEnabled(FALSE);
    EventRegistrationToken token{};
    check(web->AddWebResourceRequestedFilter(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL));
    check(web->add_WebResourceRequested(
        Callback<ICoreWebView2WebResourceRequestedEventHandler>([this](auto*, auto* args) -> HRESULT {
            try {
                return resource(args);
            } catch (...) {
                return E_FAIL;
            }
        }).Get(),
        &token));
    check(web->add_NavigationStarting(
        Callback<ICoreWebView2NavigationStartingEventHandler>([](auto*, auto* args) -> HRESULT {
            PWSTR url{};
            if (FAILED(args->get_Uri(&url)))
                return args->put_Cancel(TRUE);
            bool block = wcscmp(url, home) != 0;
            CoTaskMemFree(url);
            return args->put_Cancel(block);
        }).Get(),
        &token));
    check(web->add_NewWindowRequested(
        Callback<ICoreWebView2NewWindowRequestedEventHandler>([](auto*, auto* args) -> HRESULT {
            return args->put_Handled(TRUE);
        }).Get(),
        &token));
    check(web->add_WebMessageReceived(
        Callback<ICoreWebView2WebMessageReceivedEventHandler>([this](auto*, auto* args) -> HRESULT {
            PWSTR source{}, msg{};
            Finally clean{[&] {
                CoTaskMemFree(source);
                CoTaskMemFree(msg);
            }};
            if (SUCCEEDED(args->get_Source(&source)) && !wcscmp(source, home) &&
                SUCCEEDED(args->TryGetWebMessageAsString(&msg))) {
                post([this, text = wstring(msg)] {
                    try {
                        if (web)
                            command(text);
                    } catch (...) {
                        send(L"error\t操作失败，请检查文件、目录权限或核心路径");
                    }
                });
            }
            return S_OK;
        }).Get(),
        &token));
    resize();
    check(controller->put_IsVisible(TRUE));
    check(web->Navigate(home));
}
LRESULT CALLBACK process(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCALCSIZE) {
        // Creation sends a plain RECT before the first full NCCALCSIZE_PARAMS.
        auto& rc = w ? reinterpret_cast<NCCALCSIZE_PARAMS*>(l)->rgrc[0] : *reinterpret_cast<RECT*>(l);
        auto top = rc.top;
        DefWindowProc(h, m, w, l);
        rc.top = top + (IsZoomed(h) ? GetSystemMetricsForDpi(SM_CYSIZEFRAME, GetDpiForWindow(h)) +
                                          GetSystemMetricsForDpi(SM_CXPADDEDBORDER, GetDpiForWindow(h))
                                    : 0);
        return 0;
    }
    auto app = reinterpret_cast<Arcade*>(GetWindowLongPtr(h, GWLP_USERDATA));
    if (app)
        switch (m) {
        case WM_NCHITTEST:
            return arcade::TitleBar::hit(h, l);
        case WM_NCLBUTTONDBLCLK:
            if (w == HTCAPTION) {
                ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE);
                return 0;
            }
            break;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_CAPTURECHANGED:
        case WM_MOUSEMOVE:
        case WM_MOUSELEAVE:
            return app->title.mouse(h, m, l);
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            auto dc = BeginPaint(h, &ps);
            try {
                app->title.paint(h, dc, arcadeSkin);
            } catch (...) {
            }
            EndPaint(h, &ps);
            return 0;
        }
        case WM_PRINTCLIENT:
            try {
                app->title.paint(h, reinterpret_cast<HDC>(w), arcadeSkin);
            } catch (...) {
            }
            return 0;
        case WM_MOVE:
            if (app->controller)
                app->controller->NotifyParentWindowPositionChanged();
            break;
        case WM_TIMER:
            if (w == 197 && !app->diagnostics.empty() && app->stage < 6) {
                try {
                    app->preview();
                } catch (...) {
                    DestroyWindow(h);
                }
            }
            return 0;
        case WM_DPICHANGED: {
            auto rect = reinterpret_cast<RECT*>(l);
            SetWindowPos(h, nullptr, rect->left, rect->top, rect->right - rect->left,
                         rect->bottom - rect->top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_SIZE:
            if (w != SIZE_MINIMIZED)
                app->resize();
            return 0;
        case WM_SETFOCUS:
            if (app->controller)
                app->controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
            return 0;
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {800, 560};
            return 0;
        case WM_DESTROY:
            if (app->controller)
                app->controller->Close();
            app->web.Reset();
            app->controller.Reset();
            return 0;
        }
    return DefWindowProc(h, m, w, l);
}
} // namespace
void previewHandheld(const fs::path&);
wstring chooseRomPlatform(const fs::path& file) {
    auto choices = romPlatforms(file);
    if (choices.empty() || !fs::is_regular_file(file)) {
        confirm(nullptr, L"文件不存在或格式不支持。请打开游戏 ROM、GBA ZIP 或 APK。", L"知道了", true);
        return {};
    }
    if (choices.size() == 1) return choices.front();
    vector<Option> options;
    for (auto& id : choices) options.push_back({int(options.size()+1), id, Icon::Grid});
    options.push_back({-1, L"取消"});
    auto index = popupMenu(nullptr, options, L"选择游戏平台");
    return index > 0 ? choices.at(index-1) : wstring{};
}
bool needsCore(const wstring& id) {
    return modules::optionalCore(id) && modules::current(id).empty();
}
int runArcade(HINSTANCE instance, bool test, const fs::path& startupRom) {
    auto location =
        test ? fs::temp_directory_path() / (L"SodaArcade-check-" + to_wstring(GetCurrentProcessId()))
             : dataDir() / L"Arcade";
    if (test)
        need(fs::create_directory(location));
    if (test) previewHandheld(location);
    Arcade app(location);
    app.startupRom = startupRom;
    auto root = test ? location / L"EGAME" : defaultRoot(GetLogicalDrives());
    bool fresh = app.shelf.root != root;
    app.shelf.root = root;
    try {
        app.shelf.setRoot(root);
        if (fresh) {
            for (auto& [id, ext] : formats)
                app.shelf.scan(id, root / id);
            app.shelf.save();
        }
    } catch (const std::exception&) {
        app.storageError = true;
    }
    arcadeDownloadFolder = root / L"GBA";
    Finally releaseFolder{[] { arcadeDownloadFolder.clear(); }};
    arcadeGameChanged = [&](const fs::path& path, bool played) {
        if (!app.web || !accepts(L"GBA", path))
            return;
        try {
            bool changed = app.shelf.games.emplace(L"GBA", path).second;
            if (!played && app.shelf.downloads.insert(path).second)
                changed = true;
            if (changed) {
                app.shelf.save();
                app.state();
            }
            if (played)
                app.send(L"played\t" + path.wstring());
        } catch (...) {
            app.send(L"error\t无法更新游戏库");
        }
    };
    Finally resetGameCallback{[] { arcadeGameChanged = {}; }};
    WNDCLASS wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = process;
    wc.hIcon = LoadIcon(instance, MAKEINTRESOURCE(101));
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"SodaArcade";
    need(RegisterClass(&wc) != 0);
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO monitor{sizeof(monitor)};
    need(GetMonitorInfo(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &monitor));
    auto area = monitor.rcWork;
    // Create on the destination monitor first, then measure in its actual DPI.
    app.window = CreateWindow(wc.lpszClassName, L"汽水游戏厅", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                              area.left, area.top, 800, 560, nullptr, nullptr, instance, nullptr);
    need(app.window != nullptr);
    arcade::useDirectKeys(app.window);
    if (test) need(ImmGetContext(app.window) == nullptr);
    SetWindowLongPtr(app.window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&app));
    int dpi = GetDpiForWindow(app.window);
    int width = std::min<int>((area.right - area.left) * 9 / 10, MulDiv(1280, dpi, 96));
    int height = std::min<int>((area.bottom - area.top) * 9 / 10, MulDiv(860, dpi, 96));
    int left = area.left + (area.right - area.left - width) / 2;
    int top = area.top + (area.bottom - area.top - height) / 2;
    need(SetWindowPos(app.window, nullptr, left, top, width, height,
                      SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED));
    if (test) {
        RECT normal{};
        POINT originPoint{};
        need(GetWindowRect(app.window, &normal) && ClientToScreen(app.window, &originPoint));
        need(normal.top == originPoint.y && abs(normal.left + normal.right - area.left - area.right) <= 1 &&
             abs(normal.top + normal.bottom - area.top - area.bottom) <= 1);
    }
    ShowWindow(app.window, SW_SHOWMAXIMIZED);
    // Shell shortcuts can override the first ShowWindow call with SW_SHOWNORMAL.
    if (!IsZoomed(app.window) && (test || IsWindowVisible(app.window)))
        ShowWindow(app.window, SW_MAXIMIZE);
    if (test) {
        RECT client{};
        need(IsZoomed(app.window) && GetClientRect(app.window, &client));
        MapWindowPoints(app.window, nullptr, reinterpret_cast<POINT*>(&client), 2);
        need(abs(client.left - area.left) <= 1 && abs(client.top - area.top) <= 1 &&
             abs(client.right - area.right) <= 1 && abs(client.bottom - area.bottom) <= 1);
        auto checkHit = [&](int x, int expected) {
            POINT point{x, arcade::TitleBar::px(app.window, 24)};
            need(ClientToScreen(app.window, &point));
            need(SendMessage(app.window, WM_NCHITTEST, 0, MAKELPARAM(point.x, point.y)) == expected);
        };
        auto bar = arcade::TitleBar::bounds(app.window);
        for (int x : {28, 88, 180})
            checkHit(arcade::TitleBar::px(app.window, x), HTCAPTION);
        for (int x : {24, 72, 120})
            checkHit(bar.right - arcade::TitleBar::px(app.window, x), HTCLIENT);
        app.diagnostics = location;
        SetTimer(app.window, 197, 2000, nullptr);
    }
    auto hr = CreateCoreWebView2EnvironmentWithOptions(
        nullptr, ((dataDir() / L"Arcade") / (test ? L"TestWebView" : L"WebView")).c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [&](HRESULT result, ICoreWebView2Environment* env) -> HRESULT {
                if (!IsWindow(app.window))
                    return S_OK;
                if (FAILED(result) || !env) {
                    app.failure();
                    return S_OK;
                }
                app.env = env;
                auto created = env->CreateCoreWebView2Controller(
                    app.window, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                                    [&](HRESULT result, ICoreWebView2Controller* controller) -> HRESULT {
                                        if (!IsWindow(app.window))
                                            return S_OK;
                                        try {
                                            check(result);
                                            need(controller != nullptr);
                                            app.controller = controller;
                                            app.setup();
                                        } catch (...) {
                                            app.failure();
                                        }
                                        return S_OK;
                                    })
                                    .Get());
                if (FAILED(created))
                    app.failure();
                return S_OK;
            })
            .Get());
    if (FAILED(hr))
        app.failure();
    MSG msg{};
    while ((IsWindow(app.window) || IsWindowVisible(gba::playerWindow())) &&
           GetMessage(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return test && (app.stage != 6 || app.verified != 6) ? 1 : 0;
}
