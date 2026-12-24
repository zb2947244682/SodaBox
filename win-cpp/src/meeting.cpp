#include "tools.h"
#include "attended.hpp"
#include "qrcodegen.hpp"
#include <WebView2.h>
#include <shlwapi.h>
#include <wincrypt.h>
#include <fstream>
#include <wrl/event.h>
using Microsoft::WRL::Callback;
extern fs::path dataDir();
namespace {
constexpr wchar_t origin[] = L"http://127.0.0.1:19704/";
struct Meeting final : ToolWindow {
    unsigned generation{};
    bool failed{};
    assist::WindowGrant grant;
    bool armed{};
    ULONGLONG deadline{};
    void tell(const wstring& text) {
        ComPtr<ICoreWebView2> web;
        if (controller && SUCCEEDED(controller->get_CoreWebView2(&web)))
            web->PostWebMessageAsString(text.c_str());
    }
    void revoke() {
        if (!armed && !grant.active())
            return;
        armed = false;
        grant.clear();
        UnregisterHotKey(h, 774);
        KillTimer(h, 774);
        tell(L"revoked");
        redraw();
    }
    void command(const wstring& value) {
        // Scope saved access passwords to this Windows account and remote installation.
        if (value.starts_with(L"recall ") || value.starts_with(L"forget ") || value.starts_with(L"store: ")) {
            if (value.size() < 39)
                return;
            auto id = value.substr(7, 32);
            if (id.find_first_not_of(L"0123456789abcdef") != wstring::npos)
                return;
            try {
                auto path = dataDir() / (L"remote-" + id + L".bin");
                DATA_BLOB binding{DWORD(id.size() * sizeof(wchar_t)), reinterpret_cast<BYTE*>(id.data())};
                DATA_BLOB out{};
                Finally release{[&] {
                    if (out.pbData) {
                        SecureZeroMemory(out.pbData, out.cbData);
                        LocalFree(out.pbData);
                    }
                }};
                if (value.starts_with(L"recall ")) {
                    std::error_code ec;
                    auto size = fs::file_size(path, ec);
                    if (ec || !size || size > 65536)
                        return;
                    Bytes bytes(size);
                    if (!std::ifstream(path, std::ios::binary).read(reinterpret_cast<char*>(bytes.data()), size))
                        return;
                    DATA_BLOB src{DWORD(size), bytes.data()};
                    if (CryptUnprotectData(&src, nullptr, &binding, nullptr, nullptr,
                                           CRYPTPROTECT_UI_FORBIDDEN, &out) &&
                        out.cbData <= 256 && out.cbData % sizeof(wchar_t) == 0)
                        tell(L"saved " + id + L" " +
                             wstring(reinterpret_cast<wchar_t*>(out.pbData), out.cbData / sizeof(wchar_t)));
                } else if (value.starts_with(L"forget ")) {
                    fs::remove(path);
                } else if (value.size() >= 48 && value.size() <= 168 && value[39] == L' ') {
                    auto pass = value.substr(40);
                    DATA_BLOB src{DWORD(pass.size() * sizeof(wchar_t)), reinterpret_cast<BYTE*>(pass.data())};
                    need(CryptProtectData(&src, L"Soda Remote", &binding, nullptr, nullptr,
                                          CRYPTPROTECT_UI_FORBIDDEN, &out) != FALSE);
                    saveFile(path, Bytes(out.pbData, out.pbData + out.cbData));
                }
            } catch (...) {
                tell(L"saveFailed");
            }
            return;
        }
        if (((value.starts_with(L"qr ") && value.size() == 35) ||
             (value.starts_with(L"qp ") && value.size() == 67)) &&
            value.find_first_not_of(L"0123456789abcdef", 3) == wstring::npos) {
            const auto key = value.substr(3);
            const auto payload = (value[1] == L'p' ? "soda-remote://v1p/" : "soda-remote://v1/") +
                                 std::string(key.begin(), key.end());
            const auto qr = qrcodegen::QrCode::encodeText(payload.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
            auto reply = value + L" ";
            for (int y = 0; y < qr.getSize(); ++y)
                for (int x = 0; x < qr.getSize(); ++x)
                    reply += qr.getModule(x, y) ? L'1' : L'0';
            tell(reply);
            return;
        }
        if (value == L"clear") {
            revoke();
            return;
        }
        if (value == L"arm" && !armed && !grant.active()) {
            if (!RegisterHotKey(h, 774, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_F11)) {
                tell(L"blocked");
                return;
            }
            armed = true;
            deadline = GetTickCount64() + 30000;
            SetTimer(h, 774, 200, nullptr);
            tell(L"armed");
            redraw();
            return;
        }
        if (value.starts_with(L"input ")) {
            if (!grant.active())
                return;
            assist::Gesture g;
            if (g.parse(value.substr(6)))
                grant.apply(g);
            if (!grant.valid())
                revoke();
            return;
        }
        if (value == L"local5" || value == L"local6") {
            post([this, id = generation, sending = value == L"local5"] {
                if (id == generation && h && IsWindowVisible(h))
                    showRemoteTransfer(h, sending);
            });
        }
    }

    ComPtr<ICoreWebView2Controller> controller;
    RECT previousBounds{};
    bool expanded{}, wasZoomed{};
    void expand(bool on) {
        if (!h || expanded == on)
            return;
        expanded = on;
        RECT r = previousBounds;
        if (on) {
            MONITORINFO mi{sizeof mi};
            GetMonitorInfo(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
            wasZoomed = IsZoomed(h) != 0;
            if (wasZoomed)
                ShowWindow(h, SW_RESTORE);
            GetWindowRect(h, &previousBounds);
            r = mi.rcMonitor;
        }
        SetWindowPos(h, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED);
        if (!on && wasZoomed)
            ShowWindow(h, SW_MAXIMIZE);
        resize();
        redraw();
    }
    void resize() {
        if (!controller || !h)
            return;
        RECT r{};
        GetClientRect(h, &r);
        r.top = expanded ? 0 : std::min(r.bottom, LONG(58 * dpi));
        controller->put_Bounds(r);
    }
    void hide() override {
        expand(false);
        revoke();
        ++generation;
        if (controller)
            controller->Close();
        controller.Reset();
        Window::hide();
    }
    void paint(Canvas& g) override {
        header(g, Icon::Monitor, L"远程协助");
        if (armed || grant.active())
            g.text(armed ? L"切到目标窗口，按 Ctrl + Alt + F11 授权"
                         : L"键鼠已授权 · Ctrl + Alt + F11 收回",
                   box(246, 0, w - 348, 58), pal.ink, 14, true, true);
        if (!controller || failed)
            g.text(failed ? L"远程协助组件无法启动，请检查系统 WebView2 环境" : L"正在准备远程协助…",
                   box(20, 88, w - 40, 48), pal.sub, 16, false, true);
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_HOTKEY && a == 774) {
            if (armed && GetTickCount64() < deadline && grant.allowForeground()) {
                armed = false;
                tell(L"granted");
                redraw();
            } else
                revoke();
            return 0;
        }
        if (m == WM_TIMER && a == 774) {
            if (armed ? GetTickCount64() >= deadline : !grant.valid())
                revoke();
            return 0;
        }
        auto result = ToolWindow::event(m, a, b);
        if (m == WM_SIZE || m == WM_DPICHANGED)
            resize();
        if (m == WM_MOVE && controller)
            controller->NotifyParentWindowPositionChanged();
        return result;
    }
    void load(ICoreWebView2Environment* env, ICoreWebView2Controller* c) {
        controller = c;
        ComPtr<ICoreWebView2> web;
        check(c->get_CoreWebView2(&web));
        ComPtr<ICoreWebView2Settings> settings;
        check(web->get_Settings(&settings));
        check(settings->put_AreDevToolsEnabled(FALSE));
        check(settings->put_AreDefaultContextMenusEnabled(FALSE));
        check(settings->put_AreHostObjectsAllowed(FALSE));
        check(settings->put_AreDefaultScriptDialogsEnabled(FALSE));
        EventRegistrationToken token{};
        check(web->add_ContainsFullScreenElementChanged(
            Callback<ICoreWebView2ContainsFullScreenElementChangedEventHandler>([this, id = generation](
                                                                                    ICoreWebView2* view,
                                                                                    IUnknown*) -> HRESULT {
                BOOL active{};
                if (id == generation && SUCCEEDED(view->get_ContainsFullScreenElement(&active)))
                    expand(active != FALSE);
                return S_OK;
            }).Get(),
            &token));
        check(web->add_WebMessageReceived(
            Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                [this, id = generation](ICoreWebView2*,
                                        ICoreWebView2WebMessageReceivedEventArgs* e) -> HRESULT {
                    LPWSTR url{}, value{};
                    if (id == generation && SUCCEEDED(e->get_Source(&url)) && url &&
                        wcscmp(url, origin) == 0 && SUCCEEDED(e->TryGetWebMessageAsString(&value)) &&
                        value && wcslen(value) < 80)
                        command(value);
                    CoTaskMemFree(url);
                    CoTaskMemFree(value);
                    return S_OK;
                })
                .Get(),
            &token));
        check(web->add_NewWindowRequested(
            Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* e) {
                    return e->put_Handled(TRUE);
                })
                .Get(),
            &token));
        check(web->add_NavigationStarting(
            Callback<ICoreWebView2NavigationStartingEventHandler>(
                [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* e) -> HRESULT {
                    LPWSTR url{};
                    auto hr = e->get_Uri(&url);
                    bool ok = SUCCEEDED(hr) && url && wcscmp(url, origin) == 0;
                    CoTaskMemFree(url);
                    return e->put_Cancel(!ok);
                })
                .Get(),
            &token));
        check(web->AddWebResourceRequestedFilter(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_DOCUMENT));
        ComPtr<ICoreWebView2Environment> keep = env;
        check(web->add_WebResourceRequested(
            Callback<ICoreWebView2WebResourceRequestedEventHandler>(
                [keep](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* e) -> HRESULT {
                    auto res = FindResourceW(nullptr, MAKEINTRESOURCE(112), RT_RCDATA);
                    if (!res)
                        return E_FAIL;
                    auto bytes = static_cast<const BYTE*>(LockResource(LoadResource(nullptr, res)));
                    ComPtr<IStream> stream;
                    stream.Attach(SHCreateMemStream(bytes, SizeofResource(nullptr, res)));
                    if (!stream)
                        return E_FAIL;
                    ComPtr<ICoreWebView2WebResourceResponse> response;
                    HRESULT hr = keep->CreateWebResourceResponse(
                        stream.Get(), 200, L"OK",
                        L"Content-Type: text/html; charset=utf-8\r\nCache-Control: no-store", &response);
                    return FAILED(hr) ? hr : e->put_Response(response.Get());
                })
                .Get(),
            &token));
        resize();
        check(c->put_IsVisible(TRUE));
        check(web->Navigate(origin));
    }
    void show() {
        if (h && IsWindowVisible(h)) {
            if (IsIconic(h))
                ShowWindow(h, SW_RESTORE);
            SetForegroundWindow(h);
            return;
        }
        failed = false;
        open(40, L"汽水盒子 · 远程协助", 920, 760);
        startBrowser();
    }
    void startBrowser() {
        auto id = ++generation;
        auto fail = [this, id] {
            if (id != generation)
                return;
            if (controller)
                controller->Close();
            controller.Reset();
            failed = true;
            redraw();
        };
        if (FAILED(CreateCoreWebView2EnvironmentWithOptions(
                nullptr, (dataDir() / L"Meeting").c_str(), nullptr,
                Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                    [this, id, fail](HRESULT result, ICoreWebView2Environment* env) -> HRESULT {
                        if (id != generation)
                            return S_OK;
                        ComPtr<ICoreWebView2Environment> keep = env;
                        if (FAILED(result) || !env ||
                            FAILED(env->CreateCoreWebView2Controller(
                                h, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                                       [this, id, fail, keep](HRESULT hr,
                                                              ICoreWebView2Controller* c) -> HRESULT {
                                           if (id != generation) {
                                               if (c)
                                                   c->Close();
                                               return S_OK;
                                           }
                                           try {
                                               check(hr);
                                               need(c != nullptr);
                                               load(keep.Get(), c);
                                           } catch (...) {
                                               fail();
                                           }
                                           return S_OK;
                                       })
                                       .Get())))
                            fail();
                        return S_OK;
                    })
                    .Get())))
            fail();
    }
};
Meeting meeting;
} // namespace
void showMeeting() {
    meeting.show();
}
void stopMeeting() {
    if (meeting.h) {
        meeting.hide();
        meeting.dispose();
    }
}
