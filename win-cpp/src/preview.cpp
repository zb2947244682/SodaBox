#include "base.h"
#include <WebView2.h>
#include <wrl/event.h>
#include <wincrypt.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <format>
extern fs::path dataDir();
namespace notes {
void browse(const wstring&);
void previewFailed();
namespace preview {
using Microsoft::WRL::Callback;

// Capture the rendered article, including rows outside the viewport.
using Capture = std::function<void(Bytes)>;
struct Renderer {
    unsigned generation = 0;
    std::shared_ptr<wstring> pending;
    ComPtr<ICoreWebView2Controller> controller;
    RECT bounds{};
    bool capturing = false, diagramsRequested = false;
    Capture completion;
    void finishCapture(unsigned, const Capture&, Bytes = {});
    void capture(Capture);
    void resize(RECT);
    void close();
    void fail(unsigned);
    void load(unsigned, ICoreWebView2Controller*, const std::shared_ptr<wstring>&);
    void show(HWND, wstring, Capture = {});
};
static Renderer editorView, quickView;
void Renderer::finishCapture(unsigned id, const Capture& done, Bytes bytes) {
    post([this, done, id, bytes = std::move(bytes)]() mutable {
        if (id != generation)
            return;
        capturing = false;
        ComPtr<ICoreWebView2> view;
        if (controller && SUCCEEDED(controller->get_CoreWebView2(&view)))
            view->ExecuteScript(L"document.getElementById('share-copy')?.remove()", nullptr);
        done(std::move(bytes));
    });
}
void Renderer::capture(Capture done) {
    need(controller && !capturing);
    ComPtr<ICoreWebView2> web;
    check(controller->get_CoreWebView2(&web));
    auto id = generation;
    using winrt::Windows::Data::Json::JsonObject;
    // Capture a separate, content-sized box. The centered preview's margins and
    // percentage padding depend on the viewport, which changes during capture.
    check(web->ExecuteScript(
        LR"JS((()=>{
        const a=document.querySelector('article');
        if(!a || !a.innerText.trim()) return null;
        const copy=a.cloneNode(true);
        copy.id='share-copy';
        copy.inert=true;
        const y=document.documentElement.scrollHeight+16;
        copy.style.top=y+'px';
        document.body.append(copy);
        return {y,w:copy.scrollWidth,h:copy.scrollHeight,d:devicePixelRatio};
    })())JS",
        Callback<ICoreWebView2ExecuteScriptCompletedHandler>([this, done, id](HRESULT hr,
                                                                              LPCWSTR result) -> HRESULT {
            if (id != generation)
                return S_OK;
            try {
                check(hr);
                auto size = JsonObject::Parse(result);
                auto w = size.GetNamedNumber(L"w"), h = size.GetNamedNumber(L"h"),
                     dpi = size.GetNamedNumber(L"d");
                need(w > 0 && h > 0 && dpi > 0);
                double scale = std::min({2., 1600. / w, 15000. / h});
                need(scale >= 0.8);
                auto params = std::format(
                    LR"({{"format":"png","captureBeyondViewport":true,"clip":{{"x":0,"y":{},"width":{},"height":{},"scale":{}}}}})",
                    size.GetNamedNumber(L"y"), w, h, scale / dpi);
                ComPtr<ICoreWebView2> view;
                check(controller->get_CoreWebView2(&view));
                check(view->CallDevToolsProtocolMethod(
                    L"Page.captureScreenshot", params.c_str(),
                    Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(
                        [this, done, id](HRESULT status, LPCWSTR data) -> HRESULT {
                            if (id != generation)
                                return S_OK;
                            Bytes bytes;
                            try {
                                check(status);
                                auto encoded = JsonObject::Parse(data).GetNamedString(L"data");
                                DWORD count = encoded.size();
                                bytes.resize(count);
                                need(CryptStringToBinaryW(encoded.c_str(), count, CRYPT_STRING_BASE64,
                                                          bytes.data(), &count, nullptr, nullptr) != FALSE);
                                bytes.resize(count);
                            } catch (...) {
                                bytes.clear();
                            }
                            finishCapture(id, done, std::move(bytes));
                            return S_OK;
                        })
                        .Get()));
            } catch (...) {
                finishCapture(id, done);
            }
            return S_OK;
        }).Get()));
    capturing = true;
}
void Renderer::resize(RECT r) {
    bounds = r;
    if (controller)
        controller->put_Bounds(bounds);
}
void Renderer::close() {
    ++generation;
    pending.reset();
    completion = {};
    capturing = false;
    if (controller)
        controller->Close();
    controller.Reset();
}
void Renderer::fail(unsigned id) {
    post([this, id] {
        if (id != generation)
            return;
        if (completion) {
            auto done = std::move(completion);
            done({});
        } else
            previewFailed();
    });
}
static wstring previewResource(int resource) {
    auto res = FindResourceW(nullptr, MAKEINTRESOURCE(resource), RT_RCDATA);
    need(res != nullptr);
    auto bytes = static_cast<const char*>(LockResource(LoadResource(nullptr, res)));
    int size = int(SizeofResource(nullptr, res));
    need(bytes && size > 0);
    wstring doc(size, 0);
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes, size, doc.data(), size);
    need(n > 0);
    doc.resize(n);
    return doc;
}
void Renderer::load(unsigned id, ICoreWebView2Controller* c, const std::shared_ptr<wstring>& content) {
    controller = c;
    diagramsRequested = false;
    check(c->put_Bounds(bounds));
    ComPtr<ICoreWebView2> web;
    check(c->get_CoreWebView2(&web));
    ComPtr<ICoreWebView2Settings> settings;
    check(web->get_Settings(&settings));
    check(settings->put_AreDevToolsEnabled(FALSE));
    check(settings->put_AreDefaultContextMenusEnabled(FALSE));
    check(settings->put_AreHostObjectsAllowed(FALSE));
    check(settings->put_AreDefaultScriptDialogsEnabled(FALSE));
    EventRegistrationToken token{};
    check(web->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                                          [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* e) {
                                              return e->put_Handled(TRUE);
                                          })
                                          .Get(),
                                      &token));
    check(web->add_NavigationStarting(
        Callback<ICoreWebView2NavigationStartingEventHandler>(
            // NavigateToString may report a data URI or about:blank. Only this
            // first navigation is ours. No document content has been sent yet.
            [initial = true](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* e) mutable {
                return e->put_Cancel(!std::exchange(initial, false));
            })
            .Get(),
        &token));
    check(web->add_WebMessageReceived(
        Callback<ICoreWebView2WebMessageReceivedEventHandler>(
            [this, id](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* e) -> HRESULT {
                LPWSTR uri{};
                if (id == generation && SUCCEEDED(e->TryGetWebMessageAsString(&uri)) && uri) {
                    Finally freeUri{[&] { CoTaskMemFree(uri); }};
                    post([this, id, url = wstring(uri)] {
                        if (id != generation)
                            return;
                        if (url == L"md-diagrams" && !diagramsRequested && controller) {
                            // Keep the large offline bundle out of NavigateToString and plain documents.
                            diagramsRequested = true;
                            ComPtr<ICoreWebView2> view;
                            try {
                                check(controller->get_CoreWebView2(&view));
                                auto script = previewResource(207) + L"\n;window.drawDiagrams();void 0;";
                                check(view->ExecuteScript(script.c_str(), nullptr));
                            } catch (...) {
                                if (view) view->ExecuteScript(L"window.drawDiagrams()", nullptr);
                                else fail(id);
                            }
                            return;
                        }
                        if (completion) {
                            if (url == L"md-ready" && !capturing) {
                                try {
                                    capture(completion);
                                } catch (...) {
                                    fail(id);
                                }
                            } else if (url == L"md-failed")
                                fail(id);
                        } else if (url.starts_with(L"https://") || url.starts_with(L"http://"))
                            browse(url);
                    });
                }
                return S_OK;
            })
            .Get(),
        &token));
    check(web->add_NavigationCompleted(
        Callback<ICoreWebView2NavigationCompletedEventHandler>(
            [this, id, content, initial = true](
                ICoreWebView2* view, ICoreWebView2NavigationCompletedEventArgs* e) mutable -> HRESULT {
                if (!std::exchange(initial, false))
                    return S_OK;
                BOOL ok{};
                if (id == generation) {
                    pending.reset();
                    if (FAILED(e->get_IsSuccess(&ok)) || !ok ||
                        FAILED(view->PostWebMessageAsString(content->c_str())))
                        fail(id);
                    content->clear();
                }
                return S_OK;
            })
            .Get(),
        &token));
    check(web->NavigateToString(previewResource(107).c_str()));
    check(c->put_IsVisible(TRUE));
}
void Renderer::show(HWND h, wstring text, Capture callback) {
    // Keep the editor surface alive. During startup only the latest document matters.
    if (!callback && !completion && !capturing) {
        if (pending) {
            *pending = std::move(text);
            return;
        }
        ComPtr<ICoreWebView2> web;
        if (controller && SUCCEEDED(controller->get_CoreWebView2(&web)) &&
            SUCCEEDED(web->PostWebMessageAsString(text.c_str())))
            return;
    }
    close();
    completion = std::move(callback);
    auto content = std::make_shared<wstring>(std::move(text));
    pending = content;
    auto id = generation;
    try {
        check(CreateCoreWebView2EnvironmentWithOptions(
            nullptr, (dataDir() / L"Markdown").c_str(), nullptr,
            Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                [this, id, h, content](HRESULT result, ICoreWebView2Environment* env) -> HRESULT {
                    if (id != generation)
                        return S_OK;
                    if (FAILED(result) || !env ||
                        FAILED(env->CreateCoreWebView2Controller(
                            h, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                                   [this, id, content](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
                                       if (id != generation) {
                                           if (c)
                                               c->Close();
                                           return S_OK;
                                       }
                                       try {
                                           check(hr);
                                           need(c != nullptr);
                                           load(id, c, content);
                                       } catch (...) {
                                           fail(id);
                                       }
                                       return S_OK;
                                   })
                                   .Get())))
                        fail(id);
                    return S_OK;
                })
                .Get()));
    } catch (...) {
        fail(id);
    }
}
void show(HWND h, wstring text) {
    editorView.show(h, std::move(text));
}
void capture(Capture done) {
    editorView.capture(std::move(done));
}
void resize(RECT r) {
    editorView.resize(r);
}
void close() {
    editorView.close();
}
void convert(HWND h, wstring text, Capture done) {
    quickView.resize({0, 0, 940, 650});
    quickView.show(h, std::move(text), std::move(done));
}
void cancelConversion() {
    quickView.close();
}
} // namespace preview
} // namespace notes
