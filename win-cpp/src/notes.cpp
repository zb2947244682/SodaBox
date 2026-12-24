#include "tools.h"
#include "md_share.h"
#include <richedit.h>
#include <commdlg.h>
#include <shlwapi.h>
#include <fstream>
extern ComPtr<IWICImagingFactory> imaging();
fs::path noteFileDialog(HWND, bool, const fs::path&);
namespace notes {
namespace preview {
void capture(std::function<void(Bytes)>);
void resize(RECT);
void close();
void show(HWND, wstring);
void convert(HWND, wstring, std::function<void(Bytes)>);
void cancelConversion();
} // namespace preview
constexpr int limit = 8 * 1024 * 1024;
bool supported(const fs::path&);
bool openEditorSettings(HWND);
vector<wstring> editorTypes();
vector<wstring> applyDefaults(const vector<wstring>&, const std::atomic_bool&);
static Worker associationWorker;
static std::atomic_bool cancelBatch{};
static bool applying = false;
static wstring lastResult;

void startBatch(HWND owner) {
    cancelBatch = false;
    associationWorker.run([owner] {
        wstring status;
        try {
            auto types = editorTypes();
            auto missing = applyDefaults(types, cancelBatch);
            status = L"已设为默认 " + to_wstring(types.size() - missing.size()) + L" / " +
                     to_wstring(types.size());
            if (!missing.empty()) {
                status += L"。未完成";
                for (size_t i = 0; i < std::min<size_t>(missing.size(), 5); ++i)
                    status += L" " + missing[i];
                status += missing.size() > 5 ? L" 等，可重试。" : L"，可重试。";
            }
        } catch (...) {
            status = L"无法核验默认应用，请在系统设置中查看。";
        }
        post([owner, status] {
            applying = false;
            lastResult = status;
            InvalidateRect(owner, nullptr, FALSE);
            if (IsWindowVisible(owner) && !activePanel)
                confirm(owner, status, L"知道了", true);
            else
                showNotice(status, false);
        });
    });
    applying = true;
    InvalidateRect(owner, nullptr, FALSE);
}

struct Defaults final : Panel {
    void paint(Canvas& g) override {
        g.fill(box(0, 0, w, v), pal.panel);
        g.glyph(Icon::Text, box(18, 12, 36, 36), pal.accent);
        g.text(L"设为默认编辑器", box(62, 0, w - 126, 60), pal.ink, 18, true);
        button(g, 2, box(w - 50, 12, 36, 36), Icon::Close);
        g.text(L"批量设置会通过 Windows "
               L"设置自动修改下列类别的默认应用，包括已有其他默认程序的类型。已生效的类型会跳过。",
               box(24, 62, w - 48, 52), pal.sub, 14, false, false, true);
        g.fill(box(24, 126, w - 48, 136), pal.bg, 10);
        auto row = [&](float y, const wchar_t* name, const wchar_t* examples) {
            g.text(name, box(40, y, 92, 30), pal.ink, 14, true);
            g.text(examples, box(144, y, w - 180, 30), pal.sub, 14);
        };
        row(134, L"文档与数据", L".txt   .md   .log   .csv   .json   .xml   …");
        row(164, L"编程与网页", L".ts   .cs   .js   .cpp   .py   .html   .css   …");
        row(194, L"配置文件", L".yaml   .yml   .env   .ini   .toml   .conf   …");
        row(224, L"不关联", L".bat   .cmd   .ps1   .vbs   .sh   .exe   …");
        g.text(L"执行时请保持设置窗口打开。按住 Esc 停止，已完成的关联会保留。", box(24, 268, w - 48, 35),
               pal.sub, 13);
        g.text(lastResult.empty() ? L"只想更改部分类型？请选择「手动设置」。" : lastResult,
               box(24, 303, w - 48, 48), pal.accent, 13, false, false, true);
        button(g, 2, box(22, v - 60, 80, 38), 0, false, L"取消");
        button(g, 3, box(w - 314, v - 60, 120, 38), Icon::Launch, false, L"手动设置");
        button(g, 1, box(w - 186, v - 60, 162, 38), Icon::Check, false, L"一键全部设置", true);
    }
    void action(int id) override { end(id); }
};
bool validUrl(const wstring& url) {
    size_t n = !_wcsnicmp(url.c_str(), L"https://", 8) ? 8 : !_wcsnicmp(url.c_str(), L"http://", 7) ? 7 : 0;
    return n && url.size() > n && url.size() < 8192 &&
           url.find_first_of(L"\\\"<> \t\r\n") == wstring::npos && url.find_first_of(L"/?#", n) != n;
}
void browse(const wstring& url) {
    if (validUrl(url) &&
        INT_PTR(ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        warn(L"无法打开默认浏览器。");
}
enum Encoding { Utf8, Bom, Little, Big, Chinese };
struct Document {
    fs::path path;
    Encoding encoding = Utf8;
    wstring newline = L"\r\n";
    Bytes original;
    static Bytes read(const fs::path& file) {
        std::ifstream in(file, std::ios::binary | std::ios::ate);
        auto length = std::streamoff(in.tellg());
        need(length >= 0 && length <= limit);
        Bytes bytes(static_cast<size_t>(length));
        in.seekg(0);
        if (length)
            need(bool(in.read(reinterpret_cast<char*>(bytes.data()), length)));
        return bytes;
    }
    wstring decode() {
        auto& b = original;
        if (b.empty())
            return {};
        wstring text;
        if (b.size() >= 2 && ((b[0] == 255 && b[1] == 254) || (b[0] == 254 && b[1] == 255))) {
            need(b.size() % 2 == 0);
            encoding = b[0] == 255 ? Little : Big;
            for (size_t i = 2; i < b.size(); i += 2)
                text += wchar_t(encoding == Little ? b[i] + 256 * b[i + 1] : b[i + 1] + 256 * b[i]);
            if (!text.empty())
                need(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), int(text.size()),
                                         nullptr, 0, nullptr, nullptr) > 0);
        } else {
            bool bom = b.size() >= 3 && b[0] == 239 && b[1] == 187 && b[2] == 191;
            encoding = bom ? Bom : Utf8;
            int n = int(b.size()) - (bom ? 3 : 0);
            if (!n)
                return {};
            text.resize(n);
            auto convert = [&](UINT cp) {
                return MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS,
                                           reinterpret_cast<const char*>(b.data()) + (bom ? 3 : 0), n,
                                           text.data(), n);
            };
            int len = convert(CP_UTF8);
            if (!len && !bom) {
                encoding = Chinese;
                len = convert(54936);
            }
            need(len > 0);
            text.resize(len);
        }
        need(text.find(L'\0') == wstring::npos);
        auto e = text.find_first_of(L"\r\n");
        if (e != wstring::npos)
            newline = text.substr(e, text.compare(e, 2, L"\r\n") == 0 ? 2 : 1);
        return text;
    }
    Bytes encode(const wstring& value) const {
        wstring text;
        for (auto c : value) {
            if (c == L'\r')
                text += newline;
            else
                text += c;
        }
        Bytes bytes;
        if (encoding == Little || encoding == Big) {
            bytes = {255, 254};
            for (auto c : text) {
                bytes.push_back(BYTE(c));
                bytes.push_back(BYTE(c >> 8));
            }
            if (encoding == Big)
                for (size_t i = 0; i < bytes.size(); i += 2)
                    std::swap(bytes[i], bytes[i + 1]);
        } else {
            if (encoding == Bom)
                bytes = {239, 187, 191};
            if (!text.empty()) {
                auto offset = bytes.size();
                bytes.resize(offset + 4 * text.size());
                int len = WideCharToMultiByte(encoding == Chinese ? 54936 : CP_UTF8, WC_ERR_INVALID_CHARS,
                                              text.data(), int(text.size()),
                                              reinterpret_cast<char*>(bytes.data() + offset),
                                              int(4 * text.size()), nullptr, nullptr);
                need(len > 0);
                bytes.resize(offset + len);
            }
        }
        need(bytes.size() <= limit);
        return bytes;
    }
};
Pic renderText(wstring text, int zoom, const Palette& colors) {
    need(!text.empty() && text.size() <= 100000);
    std::replace(text.begin(), text.end(), L'\r', L'\n');
    float size = std::clamp(.32f * zoom, 22.f, 96.f);
    ComPtr<IDWriteTextFormat> font;
    check(writing()->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"zh-CN",
                                      &font));
    check(font->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, size * 1.6f, size * 1.18f));
    ComPtr<IDWriteTextLayout> layout;
    check(writing()->CreateTextLayout(text.data(), UINT(text.size()), font.Get(), 1080, 16000, &layout));
    DWRITE_TEXT_METRICS m{};
    check(layout->GetMetrics(&m));
    need(m.height < 15800);
    UINT w = UINT(ceilf(std::max(m.width, 240.f))) + 128, h = UINT(ceilf(m.height)) + 120;
    ComPtr<IWICBitmap> bitmap;
    check(imaging()->CreateBitmap(w, h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap));
    ComPtr<ID2D1Factory> factory;
    check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()));
    ComPtr<ID2D1RenderTarget> rt;
    check(factory->CreateWicBitmapRenderTarget(
        bitmap.Get(),
        RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                               PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96,
                               96),
        &rt));
    {
        Canvas canvas(rt.Get());
        rt->BeginDraw();
        rt->Clear(ColorF(colors.soft));
        canvas.fill(box(18, 18, float(w) - 36, float(h) - 36), colors.panel, 22);
        rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        rt->DrawTextLayout(Point2F(64, 60), layout.Get(), canvas.color(colors.ink),
                           D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        check(rt->EndDraw());
    }
    rt.Reset();
    auto pic = std::make_shared<Pixels>(w, h);
    check(bitmap->CopyPixels(nullptr, w * 4, UINT(pic->data.size()), pic->data.data()));
    return pic;
}
void output(HWND owner, const fs::path& file, const Pixels& image) {
    if (!file.empty()) {
        saveFile(file, png(image));
        return;
    }
    auto data = dib(image);
    need(publish(owner, CF_DIB, data.data(), data.size()));
}
// Never show or reuse the user's editor. The WebView only needs an HWND parent.
struct ShareHost final : Window {
    void paint(Canvas&) override {}
    void finish() {
        if (h)
            KillTimer(h, 1);
        preview::cancelConversion();
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_TIMER && a == 1) {
            finish();
            showNotice(L"Markdown 转图片超时，请分段转换。", true);
            return 0;
        }
        return Window::event(m, a, b);
    }
} shareHost;
wstring markdownText(wstring input, bool file) {
    if (file) {
        fs::path path(input);
        need(path.is_absolute() && markdownPath(path) && fs::is_regular_file(path));
        Document doc;
        doc.original = Document::read(path);
        input = doc.decode();
    }
    need(input.size() <= limit && input.find_first_not_of(L" \t\r\n") != wstring::npos);
    return input;
}
void copyMarkdown(wstring input, bool file, DWORD expectedSequence) {
    try {
        auto text = markdownText(std::move(input), file);
        shareHost.create(L"LiteBox.Markdown", WS_POPUP, WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE);
        shareHost.finish();
        need(SetTimer(shareHost.h, 1, 30000, nullptr) != 0);
        preview::convert(shareHost.h, (isDark() ? L"1" : L"0") + text, [expectedSequence](Bytes data) {
            shareHost.finish();
            try {
                need(!data.empty());
                auto image = dib(*decode({}, &data));
                if (!publish(hub, CF_DIB, image.data(), image.size(), &expectedSequence)) {
                    showNotice(L"剪贴板已更新或正被占用，未复制图片", true);
                    return;
                }
                showNotice(L"Markdown 已转为图片并复制到剪贴板", false);
            } catch (...) {
                showNotice(L"转换失败，请检查 WebView2 或尝试分段转换。", true);
            }
        });
    } catch (...) {
        showNotice(file ? L"请检查 Markdown 文件是否可读且不超过 8 MiB" : L"没有可转换的 Markdown 文本",
                   true);
    }
}
wstring readMarkdownClipboard(bool& file, DWORD& expectedSequence) {
    wstring input;
    file = false;
    {
        need(OpenClipboard(hub) != FALSE);
        Finally close{[] { CloseClipboard(); }};
        if (auto files = HDROP(GetClipboardData(CF_HDROP))) {
            need(DragQueryFileW(files, UINT_MAX, nullptr, 0) == 1);
            auto n = DragQueryFileW(files, 0, nullptr, 0);
            need(n > 0 && n < 32768);
            input.resize(n + 1);
            need(DragQueryFileW(files, 0, input.data(), n + 1) == n);
            input.resize(n);
            file = true;
        } else {
            auto mem = GetClipboardData(CF_UNICODETEXT);
            need(mem != nullptr);
            auto p = static_cast<const wchar_t*>(GlobalLock(mem));
            need(p != nullptr);
            Finally unlock{[&] { GlobalUnlock(mem); }};
            auto capacity = GlobalSize(mem) / sizeof(wchar_t);
            auto n = wcsnlen_s(p, std::min<size_t>(capacity, limit + 1));
            need(n < capacity && n <= limit);
            input.assign(p, n);
        }
        expectedSequence = GetClipboardSequenceNumber();
    }
    return input;
}
fs::path writeMarkdown(const fs::path& folder, const wstring& text, const SYSTEMTIME& time) {
    need(folder.is_absolute() && fs::is_directory(folder));
    Document doc;
    // Clipboard text already includes its original CR/LF sequences.
    doc.newline = L"\r";
    auto bytes = doc.encode(text);
    wchar_t stamp[32]{};
    swprintf_s(stamp, L"%04u-%02u-%02u_%02u-%02u-%02u", time.wYear, time.wMonth, time.wDay, time.wHour,
               time.wMinute, time.wSecond);
    for (int i = 0; i < 1000; ++i) {
        auto path = folder / (wstring(stamp) + (i ? L" (" + to_wstring(i) + L")" : L"") + L".md");
        HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_FILE_EXISTS)
                continue;
            throw L"无法创建 Markdown 文件";
        }
        DWORD written{};
        bool ok = WriteFile(handle, bytes.data(), DWORD(bytes.size()), &written, nullptr) &&
                  written == bytes.size();
        CloseHandle(handle);
        if (!ok)
            DeleteFileW(path.c_str());
        need(ok);
        return path;
    }
    throw L"同名文件过多";
}
void saveClipboardMarkdown(const fs::path& folder) {
    wstring text;
    try {
        bool file{};
        DWORD expectedSequence{};
        auto input = readMarkdownClipboard(file, expectedSequence);
        text = markdownText(std::move(input), file);
    } catch (...) {
        showNotice(L"请先复制文本或单个可读的 Markdown 文件", true);
        return;
    }
    try {
        SYSTEMTIME time{};
        GetLocalTime(&time);
        auto path = writeMarkdown(folder, text, time);
        showNotice(L"已生成 " + path.filename().wstring(), false);
    } catch (...) {
        showNotice(L"无法保存 MD 文档，请检查目录权限和文件大小（最大 8 MiB）", true);
    }
}
void copyClipboardMarkdown() {
    try {
        bool file{};
        DWORD expectedSequence{};
        auto input = readMarkdownClipboard(file, expectedSequence);
        copyMarkdown(std::move(input), file, expectedSequence);
    } catch (...) {
        showNotice(L"请先复制 Markdown 文本或单个 Markdown 文件", true);
    }
}
struct Editor final : ToolWindow {
    Document doc;
    HWND body{};
    WNDPROC original{};
    int zoom = 100, delta = 0;
    bool finding = false, reading = false, dirty = false, busy = false;
    Worker directoryWorker;
    std::atomic_uint directoryVersion{};
    vector<fs::path> siblings;
    size_t position{};
    void scanDocuments() {
        auto version = ++directoryVersion;
        siblings.clear();
        position = 0;
        const auto path = doc.path;
        if (path.empty() || path.extension().empty())
            return;
        directoryWorker.run([this, version, path] {
            if (version != directoryVersion)
                return;
            auto ext = path.extension().wstring();
            vector<fs::path> files;
            std::error_code ec;
            for (fs::directory_iterator it(path.parent_path(), ec), end; !ec && it != end;
                 it.increment(ec)) {
                if (version != directoryVersion)
                    return;
                std::error_code status;
                if (!_wcsicmp(it->path().extension().c_str(), ext.c_str()) && it->is_regular_file(status))
                    files.push_back(it->path());
            }
            if (ec || files.size() < 2 || version != directoryVersion)
                return;
            std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
                return StrCmpLogicalW(a.c_str(), b.c_str()) < 0;
            });
            auto current = std::find_if(files.begin(), files.end(), [&](const auto& file) {
                return !_wcsicmp(file.c_str(), path.c_str());
            });
            if (current == files.end())
                return;
            size_t index = current - files.begin();
            post([this, version, index, files = std::move(files)]() mutable {
                if (version != directoryVersion)
                    return;
                siblings = std::move(files);
                position = index;
                redraw();
            });
        });
    }
    LRESULT send(UINT m, WPARAM a = 0, LPARAM b = 0) const { return SendMessageW(body, m, a, b); }
    wstring content() const {
        GETTEXTLENGTHEX length{GTL_NUMCHARS | GTL_PRECISE, 1200};
        auto n = send(EM_GETTEXTLENGTHEX, WPARAM(&length));
        need(n >= 0 && n <= limit);
        wstring result(n + 1, 0);
        GETTEXTEX get{DWORD(result.size() * 2), GT_DEFAULT, 1200};
        need(send(EM_GETTEXTEX, WPARAM(&get), LPARAM(result.data())) == n);
        result.resize(n);
        return result;
    }
    void colors() {
        auto rgb = [](UINT c) { return RGB(c >> 16, (c >> 8) & 255, c & 255); };
        send(EM_SETBKGNDCOLOR, 0, rgb(pal.panel));
        CHARFORMAT2W style{};
        style.cbSize = sizeof(style);
        style.dwMask = CFM_FACE | CFM_SIZE | CFM_COLOR;
        style.yHeight = 260;
        style.crTextColor = rgb(pal.ink);
        wcscpy_s(style.szFaceName, L"Consolas");
        send(EM_SETCHARFORMAT, SCF_DEFAULT, LPARAM(&style));
    }
    void layout() {
        if (!body || IsIconic(h))
            return;
        RECT r{};
        GetClientRect(h, &r);
        r.top = lround((finding ? 156 : 110) * dpi);
        r.left = lround(16 * dpi);
        r.right -= r.left;
        r.bottom -= lround(40 * dpi);
        MoveWindow(body, r.left, r.top, r.right - r.left, r.bottom - r.top, TRUE);
        preview::resize(r);
    }
    void setZoom(int pct) {
        zoom = std::clamp(pct, 50, 400);
        send(EM_SETZOOM, zoom, 100);
        redraw();
    }
    void search(bool enabled) {
        finding = enabled;
        layout();
        redraw();
        UpdateWindow(h);
        if (edit)
            ShowWindow(edit, finding ? SW_SHOW : SW_HIDE);
        SetFocus(finding ? edit : body);
        if (finding)
            send(EM_HIDESELECTION, FALSE);
    }
    void next() {
        auto query = input();
        if (query.empty())
            return;
        CHARRANGE sel{};
        send(EM_EXGETSEL, 0, LPARAM(&sel));
        FINDTEXTEXW find{{sel.cpMax, -1}, query.data(), {}};
        if (send(EM_FINDTEXTEXW, FR_DOWN, LPARAM(&find)) < 0) {
            find.chrg.cpMin = 0;
            if (send(EM_FINDTEXTEXW, FR_DOWN, LPARAM(&find)) < 0) {
                showNotice(L"没有找到匹配的文本", true);
                return;
            }
        }
        send(EM_EXSETSEL, 0, LPARAM(&find.chrgText));
        send(EM_SCROLLCARET);
    }
    void toggle(bool on, bool refresh = false) {
        if (reading == on && !refresh)
            return;
        if (on) {
            auto md = content();
            std::replace(md.begin(), md.end(), L'\r', L'\n');
            if (finding)
                search(false);
            preview::show(h, (pal.bg == night.bg ? L"1" : L"0") + md);
        } else
            preview::close();
        reading = on;
        ShowWindow(body, on ? SW_HIDE : SW_SHOW);
        SetFocus(on ? h : body);
        redraw();
    }
    bool save(bool as) {
        try {
            fs::path file = as || doc.path.empty() ? noteFileDialog(h, true, doc.path) : doc.path;
            if (file.empty())
                return false;
            if (!supported(file)) {
                warn(L"请使用 .txt、.md 或其他支持的文本扩展名。");
                return false;
            }
            if (file == doc.path && (!fs::exists(file) || Document::read(file) != doc.original) &&
                !confirm(h, L"磁盘上的文件已被修改或删除，仍要覆盖吗？", L"覆盖"))
                return false;
            auto bytes = doc.encode(content());
            saveFile(file, bytes);
            doc.original = std::move(bytes);
            if (doc.path != file) {
                doc.path = file;
                scanDocuments();
            }
            dirty = false;
            send(EM_SETMODIFY, FALSE);
            redraw();
            return true;
        } catch (...) {
            warn(L"保存失败，请检查写入权限、编码和文件大小（上限 8 MiB）。");
            return false;
        }
    }
    bool allow() {
        if (!dirty)
            return true;
        int choice = popupMenu(
            h, {{1, L"保存更改", Icon::Save}, {2, L"放弃更改", Icon::Trash}, {3, L"取消", Icon::Close}},
            L"文档尚未保存");
        return choice == 2 || (choice == 1 && save(false));
    }
    void load(fs::path path, const wstring* draft = nullptr, size_t sibling = SIZE_MAX) {
        if (!allow())
            return;
        try {
            Document d;
            if (!path.empty()) {
                need(supported(path));
                d.path = path;
                d.original = Document::read(path);
            }
            auto text = draft ? *draft : d.decode();
            const bool previewNext = draft || markdownPath(d.path);
            if (!previewNext)
                toggle(false);
            if (finding)
                search(false);
            need(SetWindowTextW(body, text.c_str()) != FALSE);
            send(EM_EMPTYUNDOBUFFER);
            send(EM_SETMODIFY, FALSE);
            doc = std::move(d);
            dirty = draft != nullptr;
            if (sibling < siblings.size() && siblings[sibling] == doc.path)
                position = sibling;
            else
                scanDocuments();
            if (previewNext)
                toggle(true, true);
            redraw();
        } catch (...) {
            if (sibling != SIZE_MAX) {
                scanDocuments();
                redraw();
            }
            warn(L"无法打开。请选择 8 MiB 内的 UTF-8、UTF-16（带 BOM）或 GB18030 文本文件。");
        }
    }
    wstring excerpt() const {
        CHARRANGE sel{};
        send(EM_EXGETSEL, 0, LPARAM(&sel));
        auto text = content();
        if (sel.cpMin == sel.cpMax)
            return text;
        return text.substr(sel.cpMin, sel.cpMax - sel.cpMin);
    }
    void share() {
        CHARRANGE sel{};
        send(EM_EXGETSEL, 0, LPARAM(&sel));
        auto choice =
            popupMenu(h, {{1, L"复制图片到剪贴板", Icon::Copy}, {2, L"保存 PNG 图片…", Icon::Save}},
                      reading                  ? L"分享整篇 Markdown 预览"
                      : sel.cpMin != sel.cpMax ? L"分享选中文字"
                                               : L"分享全文");
        if (choice != 1 && choice != 2)
            return;
        auto file = choice == 2 ? saveImageAs(h) : fs::path{};
        if (choice == 2 && file.empty())
            return;
        auto finish = [this, file](Pic pic) {
            try {
                need(pic != nullptr);
                output(h, file, *pic);
                showNotice(file.empty() ? L"图片已复制到剪贴板" : L"PNG 图片已保存", false);
            } catch (...) {
                showNotice(L"无法输出图片，请检查文件权限或剪贴板占用。", true);
            }
        };
        try {
            if (!reading)
                finish(renderText(excerpt(), zoom, pal));
            else
                preview::capture([finish](Bytes data) {
                    try {
                        need(!data.empty());
                        finish(decode({}, &data));
                    } catch (...) {
                        showNotice(L"预览导出失败，请等待加载完成或分段分享。", true);
                    }
                });
        } catch (...) {
            showNotice(L"请确认内容不为空、预览已加载，长文可选中部分文字分享。", true);
        }
    }
    void action(int id) override {
        if (busy)
            return;
        busy = true;
        Finally resetBusy{[&] { busy = false; }};
        switch (id) {
        case 14:
        case 15:
            if (siblings.size() > 1) {
                auto count = siblings.size();
                auto nextIndex = (position + (id == 14 ? count - 1 : 1)) % count;
                load(siblings[nextIndex], nullptr, nextIndex);
            }
            return;
        case 13: {
            if (applying) {
                cancelBatch = true;
                return;
            }
            Defaults panel;
            auto choice = panel.run(h, L"汽水盒子 · 设为默认编辑器", 560, 430);
            if (choice == 1 || choice == 3) {
                try {
                    if (openEditorSettings(h) && choice == 1)
                        startBatch(h);
                } catch (...) {
                    warn(L"注册文本编辑器失败，请检查当前用户的注册表写入权限。");
                }
            }
            return;
        }
        case 12:
            share();
            break;
        case 1:
            load({});
            break;
        case 2:
            if (auto path = noteFileDialog(h, false, doc.path); !path.empty())
                load(path);
            break;
        case 3:
        case 4:
            save(id == 4);
            break;
        case 5:
            send(EM_UNDO);
            break;
        case 6:
            send(EM_REDO);
            break;
        case 7:
            search(!finding);
            return;
        case 8:
            toggle(!reading);
            return;
        case 9:
            setZoom(100);
            break;
        case 10:
            next();
            return;
        case 11:
            ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE);
            break;
        default:
            ToolWindow::action(id);
            return;
        }
        if (!reading)
            SetFocus(body);
    }
    bool key(UINT k) override {
        if (GetKeyState(VK_CONTROL) < 0) {
            switch (k) {
            case 'N':
                action(1);
                return true;
            case 'O':
                action(2);
                return true;
            case 'S':
                action(GetKeyState(VK_SHIFT) < 0 ? 4 : 3);
                return true;
            case 'F':
                if (!reading)
                    search(true);
                return true;
            case '0':
                setZoom(100);
                return true;
            case VK_OEM_PLUS:
            case VK_ADD:
                setZoom(zoom + 10);
                return true;
            case VK_OEM_MINUS:
            case VK_SUBTRACT:
                setZoom(zoom - 10);
                return true;
            }
        }
        if (k == VK_ESCAPE && finding) {
            search(false);
            return true;
        }
        if (k == VK_ESCAPE && reading) {
            toggle(false);
            return true;
        }
        if ((k == VK_RETURN && GetFocus() == edit) || k == VK_F3) {
            if (!finding)
                search(true);
            else
                next();
            return true;
        }
        return false;
    }
    static LRESULT CALLBACK proc(HWND child, UINT m, WPARAM a, LPARAM b) {
        auto& self = *reinterpret_cast<Editor*>(GetWindowLongPtr(child, GWLP_USERDATA));
        try {
            if (m == WM_MOUSEWHEEL) {
                if (!(GET_KEYSTATE_WPARAM(a) & MK_CONTROL)) {
                    self.delta = 0;
                    return CallWindowProcW(self.original, child, m, a & ~WPARAM(MK_SHIFT), b);
                }
                self.delta += GET_WHEEL_DELTA_WPARAM(a);
                self.setZoom(self.zoom + 10 * (self.delta / WHEEL_DELTA));
                self.delta %= WHEEL_DELTA;
                return 0;
            }
            if (m == WM_KEYDOWN && self.key(UINT(a)))
                return 0;
            if (m == WM_CHAR && (a == 6 || a == 14 || a == 15 || a == 19))
                return 0;
            if (m == WM_DROPFILES)
                return SendMessage(self.h, m, a, b);
            if (m == WM_CONTEXTMENU) {
                int id = contextMenu(child, {{1, L"撤销", Icon::Undo, L"Ctrl+Z"},
                                           {2, L"重做", Icon::Redo, L"Ctrl+Y"},
                                           {3, L"剪切", Icon::Cut, L"Ctrl+X"},
                                           {4, L"复制", Icon::Copy, L"Ctrl+C"},
                                           {5, L"粘贴", Icon::Clipboard, L"Ctrl+V"},
                                           {6, L"全选", Icon::SelectAll, L"Ctrl+A"}});
                if (id == 6)
                    self.send(EM_SETSEL, 0, -1);
                else if (id > 0 && id < 6) {
                    const UINT actions[] = {0, EM_UNDO, EM_REDO, WM_CUT, WM_COPY, WM_PASTE};
                    self.send(actions[id]);
                }
                return 0;
            }
        } catch (...) {
            warn(L"编辑操作失败。");
            return 0;
        }
        return CallWindowProcW(self.original, child, m, a, b);
    }
    void init() {
        static auto engine = LoadLibraryExW(L"Msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        need(engine != nullptr);
        body = CreateWindowExW(0, MSFTEDIT_CLASS, L"",
                               WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL |
                                   ES_WANTRETURN | ES_NOHIDESEL,
                               0, 0, 0, 0, h, nullptr, GetModuleHandle(nullptr), nullptr);
        need(body != nullptr);
        SetWindowLongPtr(body, GWLP_USERDATA, LONG_PTR(this));
        original = WNDPROC(SetWindowLongPtr(body, GWLP_WNDPROC, LONG_PTR(proc)));
        need(!send(EM_SETTEXTMODE, TM_PLAINTEXT | TM_MULTILEVELUNDO));
        send(EM_EXLIMITTEXT, 0, limit);
        send(EM_AUTOURLDETECT, AURL_ENABLEURL | AURL_ENABLEEAURLS);
        send(EM_SETEVENTMASK, 0, ENM_LINK | ENM_CHANGE | ENM_SELCHANGE);
        send(EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(14, 14));
        for (UINT msg : {UINT(WM_DROPFILES), 0x49u})
            ChangeWindowMessageFilterEx(h, msg, MSGFLT_ALLOW, nullptr);
        colors();
        layout();
    }
    void hide() override {
        if (!allow())
            return;
        dirty = false;
        load({});
        Window::hide();
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_GETMINMAXINFO) {
            auto info = reinterpret_cast<MINMAXINFO*>(b);
            info->ptMinTrackSize = {LONG(872 * dpi), LONG(350 * dpi)};
            MONITORINFO mi{sizeof(mi)};
            if (GetMonitorInfo(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) {
                const auto r = mi.rcWork;
                info->ptMaxPosition = {r.left - mi.rcMonitor.left, r.top - mi.rcMonitor.top};
                info->ptMaxSize = {r.right - r.left, r.bottom - r.top};
                info->ptMinTrackSize.x = std::min(info->ptMinTrackSize.x, info->ptMaxSize.x);
                info->ptMinTrackSize.y = std::min(info->ptMinTrackSize.y, info->ptMaxSize.y);
            }
            return 0;
        }
        if (m == WM_DROPFILES) {
            HDROP drop = HDROP(a);
            Finally release{[&] { DragFinish(drop); }};
            wstring path(32768, 0);
            path.resize(DragQueryFileW(drop, 0, path.data(), UINT(path.size())));
            if (!path.empty() && !busy && body) {
                busy = true;
                Finally done{[&] { busy = false; }};
                load(path);
            }
            return 0;
        }
        if (body) {
            if (m == WM_SETFOCUS && !reading)
                SetFocus(body);
            if (m == WM_SIZE)
                layout();
            if (m == WM_COMMAND && HWND(b) == body && HIWORD(a) == EN_CHANGE) {
                dirty = true;
                redraw();
            }
            if (m == WM_NOTIFY && reinterpret_cast<NMHDR*>(b)->hwndFrom == body) {
                auto& link = *reinterpret_cast<ENLINK*>(b);
                if (link.nmhdr.code == EN_SELCHANGE)
                    redraw();
                if (link.nmhdr.code == EN_LINK && link.msg == WM_LBUTTONDOWN &&
                    (link.wParam & MK_CONTROL)) {
                    auto n = link.chrg.cpMax - link.chrg.cpMin;
                    if (n > 0 && n < 8192) {
                        wstring text(n + 1, 0);
                        TEXTRANGEW range{link.chrg, text.data()};
                        if (send(EM_GETTEXTRANGE, 0, LPARAM(&range)) == n) {
                            text.resize(n);
                            if (!_wcsnicmp(text.c_str(), L"www.", 4))
                                text = L"https://" + text;
                            post([text] { browse(text); });
                        }
                    }
                    return 1;
                }
            }
        }
        auto result = ToolWindow::event(m, a, b);
        if (body && (m == WM_THEMECHANGED || m == WM_SETTINGCHANGE))
            colors();
        return result;
    }
    const wchar_t* hint(int id) const override {
        switch (id) {
        case 5:
            return L"撤销  Ctrl+Z";
        case 6:
            return L"重做  Ctrl+Y";
        case 9:
            return L"重置字号  Ctrl+0";
        case 12:
            return L"分享为图片";
        case 14:
            return L"上一篇 · 同目录同扩展名";
        case 15:
            return L"下一篇 · 同目录同扩展名";
        default:
            return nullptr;
        }
    }
    void paint(Canvas& g) override {
        header(g, Icon::Text, L"文本编辑器");
        button(g, 13, box(w - 306, 10, 162, 38), Icon::Document, false,
               applying ? L"停止批量设置" : L"设为默认编辑器");
        button(g, 11, box(w - 134, 10, 38, 38), IsZoomed(h) ? Icon::Restore : Icon::Maximize);
        g.text((dirty ? L"●  " : L"") +
                   (doc.path.empty() ? wstring(L"未命名") : doc.path.filename().wstring()),
               box(190, 0, w - 508, 58), dirty ? pal.accent : pal.sub, 14, true, true);
        button(g, 1, box(16, 65, 76, 36), Icon::Document, false, L"新建");
        button(g, 2, box(94, 65, 76, 36), Icon::Open, false, L"打开");
        button(g, 3, box(172, 65, 76, 36), Icon::Save, false, L"保存");
        button(g, 4, box(250, 65, 76, 36), 0, false, L"另存为");
        const float shift = !reading && siblings.size() > 1 && w < 925 ? 74.f : 0.f;
        if (!reading) {
            button(g, 5, box(344, 65, 36, 36), Icon::Undo);
            button(g, 6, box(382, 65, 36, 36), Icon::Redo);
            button(g, 7, box(422, 65, 76, 36), Icon::Search, finding, L"查找");
            button(g, 9, box(w - 344 + shift, 65, 76, 36), 0, false, to_wstring(zoom) + L"%");
        } else
            g.text(L"正在加载 Markdown 预览…", box(16, 120, w - 32, 80), pal.sub, 16, false, true);
        if (siblings.size() > 1) {
            const float right = w - (reading ? 270 : 348) + shift;
            const float space = right - (reading ? 330 : 502);
            const bool labels = space >= 178;
            const float span = labels ? 88.f : 36.f;
            const auto counter = to_wstring(position + 1) + L" / " + to_wstring(siblings.size());
            const float gap = space >= 2 * span + 94 ? 94.f : 2.f;
            if (space >= 2 * span + gap) {
                button(g, 14, box(right - 2 * span - gap, 65, span, 36), Icon::Prev, false,
                       labels ? L"上一篇" : L"");
                if (gap > 2)
                    g.text(counter, box(right - span - gap, 65, gap, 36), pal.sub, 13, false, true);
                button(g, 15, box(right - span, 65, span, 36), Icon::Next, false, labels ? L"下一篇" : L"");
            }
        }
        button(g, 12, box(w - 266 + shift, 65, 114 - shift, 36), Icon::Picture, false,
               shift > 0 ? L"" : L"分享为图片");
        button(g, 8, box(w - 148, 65, 132, 36), reading ? Icon::Edit : Icon::Web, false,
               reading ? L"返回编辑" : L"MD 预览", true);
        if (finding) {
            g.fill(box(16, 109, w - 178, 38), pal.panel, 8);
            field(box(26, 112, w - 200, 32), 15);
            button(g, 10, box(w - 154, 110, 94, 36), Icon::Next, false, L"下一个");
            button(g, 7, box(w - 54, 110, 36, 36), Icon::Close);
        }
        const wchar_t* names[] = {L"UTF-8", L"UTF-8 BOM", L"UTF-16 LE", L"UTF-16 BE", L"GB18030"};
        g.text(reading ? L"Markdown  ·  Ctrl + 滚轮缩放   ·   Ctrl + 单击打开链接"
                       : L"滚轮滚动   ·   Ctrl + 滚轮缩放   ·   Ctrl + 单击打开链接",
               box(20, v - 40, w - 295, 40), pal.sub, 13);
        if (body) {
            CHARRANGE r{};
            send(EM_EXGETSEL, 0, LPARAM(&r));
            auto line = send(EM_EXLINEFROMCHAR, 0, r.cpMin);
            auto col = r.cpMin - send(EM_LINEINDEX, line);
            g.text(L"行 " + to_wstring(line + 1) + L"   列 " + to_wstring(col + 1) + L"     " +
                       names[doc.encoding] + L"   " +
                       (doc.newline == L"\r\n" ? L"CRLF"
                        : doc.newline == L"\n" ? L"LF"
                                               : L"CR"),
                   box(w - 280, v - 40, 268, 40), pal.sub, 13, false, true);
        }
    }
} editor;
void previewFailed() {
    editor.toggle(false);
    warn(L"预览加载失败，请检查 Microsoft Edge WebView2 运行时。");
}
void show(fs::path path) {
    auto& e = editor;
    if (e.busy)
        return;
    e.create(L"汽水盒子 · 文本编辑器",
             WS_POPUP | WS_THICKFRAME | WS_CLIPCHILDREN | WS_MINIMIZEBOX | WS_MAXIMIZEBOX,
             WS_EX_APPWINDOW | WS_EX_ACCEPTFILES);
    e.open(26, L"汽水盒子 · 文本编辑器", 940, 650, SW_MAXIMIZE);
    if (!e.body)
        e.init();
    if (!path.empty()) {
        e.busy = true;
        Finally reset{[&] { e.busy = false; }};
        e.load(path);
    }
    if (!e.reading)
        SetFocus(e.body);
}
void viewClipboardMarkdown() {
    if (editor.busy) {
        showNotice(L"编辑器正在处理其他操作，请稍后再试", true);
        return;
    }
    try {
        bool file{};
        DWORD expectedSequence{};
        auto input = readMarkdownClipboard(file, expectedSequence);
        if (file) {
            need(markdownPath(input) && fs::is_regular_file(input));
            show(input);
            return;
        }
        auto text = markdownText(std::move(input), false);
        show({});
        editor.busy = true;
        Finally reset{[] { editor.busy = false; }};
        editor.load({}, &text);
    } catch (...) {
        showNotice(L"请先复制 Markdown 文本或单个 Markdown 文件", true);
    }
}
bool canExit() {
    return !editor.busy && editor.allow();
}
void stop() {
    cancelBatch = true;
    ++editor.directoryVersion;
    editor.directoryWorker.finish();
    associationWorker.finish();
    preview::close();
    shareHost.finish();
    shareHost.dispose();
    editor.dispose();
    editor.body = nullptr;
}
} // namespace notes
