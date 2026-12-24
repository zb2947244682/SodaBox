#include "base.h"
#include <shlwapi.h>
static Worker loader;
struct Viewer final : Window {
    Pic pic;
    ComPtr<ID2D1Bitmap> texture;
    ComPtr<ID2D1BitmapBrush> grid;
    wstring notice;
    unsigned exportId = 0;
    bool failed = false;
    void feedback(wstring value, bool error = false) {
        notice = std::move(value);
        failed = error;
        SetTimer(h, 52, 2600, nullptr);
        redraw();
    }
    void backdrop(Canvas& g, R rect) {
        if (!grid) {
            // A small wrapped bitmap keeps the draw cost independent of zoom.
            UINT first = pal.bg == day.bg ? 0xfffdfdff : 0xff272b39;
            UINT second = pal.bg == day.bg ? 0xffe9ecf4 : 0xff323746;
            UINT pixels[4] = {first, second, second, first};
            ComPtr<ID2D1Bitmap> tile;
            check(g.t->CreateBitmap(
                SizeU(2, 2), pixels, 8,
                BitmapProperties(PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE)), &tile));
            check(g.t->CreateBitmapBrush(
                tile.Get(),
                BitmapBrushProperties(D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP,
                                      D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR),
                &grid));
            grid->SetTransform(Matrix3x2F::Scale(10, 10));
        }
        g.fill(box(rect.left - 2, rect.top + 1, width(rect) + 4, height(rect) + 4), 0x050c24, 3, .08f);
        g.t->FillRectangle(rect, grid.Get());
    }
    void saveCopy(const fs::path& dest) {
        auto ticket = ++exportId;
        feedback(L"正在导出…");
        loader.run(
            [this, ticket, dest, source = pic, width = outW, height = outH, rot = rotation, fmt = format] {
                bool ok = false;
                try {
                    saveFile(dest, converted(*source, width, height, rot, fmt));
                    ok = true;
                } catch (...) {
                }
                post([this, ticket, ok] {
                    if (ticket == exportId && IsWindowVisible(h))
                        feedback(ok ? L"图片已保存" : L"保存失败，请检查路径与权限", !ok);
                    else if (!ok)
                        warn(L"图片导出失败，请检查文件路径和权限。");
                });
            });
    }
    fs::path file;
    vector<fs::path> siblings;
    int index = -1;
    float zoom = 1;
    P offset{}, last{};
    int rotation = 0;
    bool fit = true, pan = false, busy = false;
    std::atomic_uint epoch{};
    bool exporting = false, locked = true, editingHeight = false, updating = false;
    UINT outW{}, outH{};
    int format = 0;
    UINT original(bool height) const { return (rotation % 2 != 0) ^ height ? pic->h : pic->w; }
    void fieldValue() {
        updating = true;
        SetWindowText(edit, to_wstring(editingHeight ? outH : outW).c_str());
        updating = false;
        SendMessage(edit, EM_SETSEL, 0, -1);
        SetFocus(edit);
        redraw();
    }
    void change() override {
        if (!exporting || updating)
            return;
        auto s = input();
        UINT value = s.empty() || s.size() > 6 || s.find_first_not_of(L"0123456789") != wstring::npos
                         ? 0
                         : UINT(wcstoul(s.c_str(), nullptr, 10));
        (editingHeight ? outH : outW) = value;
        if (locked)
            (editingHeight ? outW : outH) = UINT(
                std::clamp(std::round(double(value) * original(!editingHeight) / original(editingHeight)),
                           1., 100000000.));
        redraw();
    }
    void dismiss() {
        exporting = false;
        if (edit)
            ShowWindow(edit, SW_HIDE);
        if (h && IsWindowVisible(h))
            SetFocus(h);
        redraw();
    }
    void output(int id) {
        if (id == 10) {
            exporting = true;
            locked = true;
            format = 0;
            editingHeight = false;
            outW = original(false);
            outH = original(true);
            field(box(w / 2 - 166, v / 2 - 4, 110, 23));
            SendMessage(edit, EM_SETLIMITTEXT, 6, 0);
            fieldValue();
        }
        if (id == 11)
            dismiss();
        if (id == 12 || id == 13) {
            editingHeight = id == 13;
            fieldValue();
        }
        if (id == 14) {
            locked = !locked;
            change();
        }
        if (id >= 15 && id <= 17)
            format = id - 15;
        if (id >= 18 && id <= 20) {
            auto pct = id == 18 ? 25 : id == 19 ? 50 : 100;
            outW = std::max(1u, UINT(lround(original(false) * pct / 100.)));
            outH = std::max(1u, UINT(lround(original(true) * pct / 100.)));
            fieldValue();
        }
        if (id == 21 && outW && outH && uint64_t(outW) * outH <= 100000000) {
            auto before = epoch.load();
            auto dest = saveImageAs(h, format);
            if (dest.empty() || before != epoch || !exporting)
                return;
            saveCopy(dest);
            dismiss();
        }
        redraw();
    }
    void sheet(Canvas& g) {
        buttons.clear();
        g.fill(box(0, 0, w, v), 0x030619, 0, .48f);
        float x = (w - 404) / 2, y = (v - 320) / 2;
        g.fill(box(x, y, 404, 320), pal.panel, 18);
        g.stroke(box(x, y, 404, 320), pal.line, 18);
        g.text(L"转换格式与尺寸", box(x + 24, y + 15, 280, 36), pal.ink, 19, true);
        button(g, 11, box(x + 350, y + 15, 34, 32), Icon::Close);
        for (int i = 0; i < 3; i++)
            button(g, 15 + i, box(x + 24 + i * 120, y + 63, 114, 36), 0, format == i,
                   i == 0   ? L"PNG"
                   : i == 1 ? L"JPEG"
                            : L"BMP");
        for (int i = 0; i < 2; i++) {
            float left = x + 24 + i * 210;
            g.text(i ? L"高度  px" : L"宽度  px", box(left, y + 110, 140, 26), pal.sub, 12);
            R r = box(left, y + 140, 146, 40);
            g.stroke(r, editingHeight == bool(i) ? pal.accent : pal.line, 8, 1.5f);
            buttons.emplace_back(12 + i, r);
            if (editingHeight == bool(i))
                field(box(left + 12, y + 149, 120, 24));
            else
                g.text(to_wstring(i ? outH : outW), box(left + 12, y + 140, 122, 40), pal.ink, 15);
        }
        button(g, 14, box(x + 183, y + 142, 38, 36), locked ? Icon::Lock : Icon::Unlock, locked);
        for (int i = 0; i < 3; i++)
            button(g, 18 + i, box(x + 24 + i * 72, y + 194, 68, 30), 0, false,
                   i == 0   ? L"25%"
                   : i == 1 ? L"50%"
                            : L"原尺寸");
        g.text(locked ? L"已锁定比例" : L"自由尺寸", box(x + 270, y + 194, 106, 30), pal.sub, 12, false,
               true);
        bool valid = outW && outH && uint64_t(outW) * outH <= 100000000;
        g.text(!valid   ? L"请输入有效尺寸，最多 1 亿像素"
               : format ? L"透明区域将填充白色"
                        : L"保留透明度",
               box(x + 24, y + 254, 212, 40), valid ? pal.sub : 0xe74560, 12);
        if (valid)
            button(g, 21, box(x + 240, y + 253, 136, 42), Icon::Save, false, L"另存为", true);
    }
    void show(wstring path) {
        shortcutCommand = 3;
        create(L"汽水盒子   /   图片查看器",
               WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_CLIPCHILDREN,
               WS_EX_ACCEPTFILES);
        for (UINT msg : {UINT(WM_DROPFILES), UINT(WM_COPYDATA), 0x49u})
            ChangeWindowMessageFilterEx(h, msg, MSGFLT_ALLOW, nullptr);
        DragAcceptFiles(h, TRUE);
        bool opening = !IsWindowVisible(h) || IsIconic(h);
        if (!IsWindowVisible(h) && !IsZoomed(h)) {
            POINT pt{};
            GetCursorPos(&pt);
            MONITORINFO mi{sizeof(mi)};
            GetMonitorInfo(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi);
            auto r = mi.rcWork;
            SetWindowPos(h, nullptr, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            dpi = GetDpiForWindow(h) / 96.f;
            LONG cx = std::min(LONG(1024 * dpi), r.right - r.left),
                 cy = std::min(LONG(734 * dpi), r.bottom - r.top);
            SetWindowPos(h, nullptr, (r.left + r.right - cx) / 2, (r.top + r.bottom - cy) / 2, cx, cy,
                         SWP_NOACTIVATE | SWP_NOZORDER);
        }
        present(opening ? SW_MAXIMIZE : SW_SHOW);
        if (!path.empty())
            load(path, true);
    }
    void load(fs::path path, bool scan) {
        if (!supported(path))
            return;
        if (exporting)
            dismiss();
        auto rev = ++epoch;
        busy = true;
        redraw();
        loader.run([this, path, rev, scan] {
            if (rev != epoch)
                return;
            Pic img;
            try {
                img = decode(path);
            } catch (...) {
            }
            if (rev != epoch)
                return;
            post([this, img, path, scan, rev] {
                if (rev != epoch)
                    return;
                busy = false;
                if (img) {
                    texture.Reset();
                    pic = img;
                    file = path;
                    rotation = 0;
                    offset = {};
                    fit = true;
                    if (scan) {
                        siblings.clear();
                        index = -1;
                    }
                    notice.clear();
                } else
                    feedback(L"无法打开图片，请检查格式或文件", true);
                redraw();
            });
            if (!scan || !img)
                return;
            vector<fs::path> list;
            std::error_code ec;
            for (fs::directory_iterator it(path.parent_path(), ec), end; !ec && it != end;
                 it.increment(ec)) {
                if (rev != epoch)
                    return;
                if (supported(it->path()) && it->is_regular_file(ec))
                    list.push_back(it->path());
            }
            std::sort(list.begin(), list.end(),
                      [](auto& a, auto& b) { return StrCmpLogicalW(a.c_str(), b.c_str()) < 0; });
            post([this, rev, list = std::move(list)]() mutable {
                if (rev != epoch)
                    return;
                siblings = std::move(list);
                for (int i = 0; i < int(siblings.size()); i++)
                    if (!_wcsicmp(siblings[i].c_str(), file.c_str())) {
                        index = i;
                        break;
                    }
                redraw();
            });
        });
    }
    void hide() override {
        if (exporting)
            dismiss();
        ++epoch;
        ++exportId;
        notice.clear();
        KillTimer(h, 52);
        if (GetCapture() == h)
            ReleaseCapture();
        busy = pan = false;
        Window::hide();
        pic.reset();
        siblings.clear();
        file.clear();
        index = -1;
    }
    void drop() override {
        texture.Reset();
        grid.Reset();
    }
    P center() const { return {w / 2, (v + 56) / 2}; }
    void keepVisible() {
        if (!pic || w < 100 || v < 160)
            return;
        float dx = std::max(0.f, (w + original(false) * zoom / dpi) / 2 - 48);
        float dy = std::max(0.f, (v - 136 + original(true) * zoom / dpi) / 2 - 48);
        offset.x = std::clamp(offset.x, -dx, dx);
        offset.y = std::clamp(offset.y, -dy, dy);
    }
    void scale(P anchor, float factor) {
        if (!pic)
            return;
        auto c = center();
        float next = std::clamp(zoom * factor, .001f, 64.f);
        offset = {(offset.x + c.x - anchor.x) * next / zoom + anchor.x - c.x,
                  (offset.y + c.y - anchor.y) * next / zoom + anchor.y - c.y};
        fit = false;
        zoom = next;
        keepVisible();
        redraw();
    }
    const wchar_t* hint(int id) const override {
        if (id == 31)
            return L"最小化";
        if (id == 32)
            return IsZoomed(h) ? L"还原" : L"最大化";
        if (id == 33)
            return L"关闭";
        if (id == 9)
            return L"打开图片  O";
        if (id == 14)
            return locked ? L"解除比例锁定" : L"锁定宽高比例";
        if (id == 10)
            return L"转换格式与尺寸  Ctrl + S";
        static constexpr const wchar_t* labels[] = {nullptr,        L"打开图片  O", L"上一张  ←",
                                                    L"下一张  →",   L"缩小",        L"放大",
                                                    L"适应窗口  0", L"原始尺寸  1", L"顺时针旋转  R"};
        return id > 0 && id < 9 ? labels[id] : nullptr;
    }
    void action(int id) override {
        if (id == 31) {
            ShowWindow(h, SW_MINIMIZE);
            return;
        }
        if (id == 32) {
            ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE);
            return;
        }
        if (id == 33) {
            hide();
            return;
        }
        if (id == 1 || id == 9) {
            auto path = openImage(h);
            if (!path.empty())
                load(path, true);
            return;
        }
        if (!pic)
            return;
        if (id >= 10) {
            if (!busy)
                output(id);
            return;
        }
        if ((id == 2 || id == 3) && !siblings.empty()) {
            int n = int(siblings.size());
            index = (index + n + (id == 2 ? -1 : 1)) % n;
            load(siblings[index], false);
        }
        if (id == 4)
            scale(center(), .8f);
        if (id == 5)
            scale(center(), 1.25f);
        if (id == 6) {
            fit = true;
            offset = {};
        }
        if (id == 7) {
            fit = false;
            zoom = 1;
            offset = {};
        }
        if (id == 8) {
            rotation = (rotation + 1) % 4;
            offset = {};
        }
        redraw();
    }
    bool key(UINT k) override {
        if (exporting) {
            if (k == VK_ESCAPE)
                dismiss();
            else if (k == VK_RETURN)
                output(21);
            else if (k == VK_TAB)
                output(editingHeight ? 12 : 13);
            else
                return false;
            return true;
        }
        if (k == 'S' && GetKeyState(VK_CONTROL) < 0) {
            action(10);
            return true;
        }
        switch (k) {
        case VK_ESCAPE:
            hide();
            break;
        case VK_OEM_PLUS:
        case VK_ADD:
            action(5);
            break;
        case VK_OEM_MINUS:
        case VK_SUBTRACT:
            action(4);
            break;
        case VK_HOME:
        case VK_END:
            if (!siblings.empty()) {
                index = k == VK_HOME ? 0 : int(siblings.size()) - 1;
                load(siblings[index], false);
            }
            break;
        case VK_LEFT:
            action(2);
            break;
        case VK_RIGHT:
            action(3);
            break;
        case 'R':
            action(8);
            break;
        case 'O':
            action(1);
            break;
        case '0':
            action(6);
            break;
        case '1':
            action(7);
            break;
        default:
            return false;
        }
        return true;
    }
    void paint(Canvas& g) override {
        g.fill(box(0, 0, w, 96), pal.panel);
        g.fill(box(15, 9, 24, 24), 0x5965e8, 7);
        g.glyph(Icon::Picture, box(15, 9, 24, 24), 0xffffff);
        g.text(L"汽水盒子  /  图片", box(49, 0, 103, 42), pal.ink, 13, true);
        g.text(busy  ? L"正在载入…"
               : pic ? file.filename().wstring()
                     : L"",
               box(154, 0, w - 308, 42), pal.sub, 13, false, true);
        button(g, 31, box(w - 132, 4, 40, 34), Icon::Minimize);
        button(g, 32, box(w - 90, 4, 40, 34), IsZoomed(h) ? Icon::Restore : Icon::Maximize);
        auto close = box(w - 48, 4, 40, 34);
        if (hot == 33) {
            g.fill(close, 0xd63950, 8);
            g.glyph(Icon::Close, close, 0xffffff);
            buttons.emplace_back(33, close);
        } else
            button(g, 33, close, Icon::Close);
        g.fill(box(14, 42, w - 28, 1), pal.line);
        button(g, 1, box(14, 51, 86, 36), Icon::Open, false, L"打开", true);
        if (pic && !busy)
            button(g, 10, box(111, 51, 120, 36), Icon::Save, true, L"转换 / 尺寸");
        if (pic) {
            button(g, 4, box(w - 228, 51, 36, 36), Icon::ZoomOut);
            button(g, 5, box(w - 188, 51, 36, 36), Icon::ZoomIn);
            g.fill(box(w - 143, 60, 1, 18), pal.line);
            button(g, 6, box(w - 132, 51, 36, 36), Icon::Fit, fit);
            button(g, 7, box(w - 92, 51, 36, 36), 0, !fit && zoom == 1, L"1:1");
            button(g, 8, box(w - 52, 51, 36, 36), Icon::Rotate);
        }
        g.fill(box(0, 95, w, 1), pal.line);
        auto c = center();
        if (!pic) {
            g.fill(box(c.x - 42, c.y - 114, 84, 84), pal.soft, 24);
            g.glyph(Icon::Picture, box(c.x - 42, c.y - 114, 84, 84), pal.accent, 38);
            g.text(busy ? L"正在打开图片" : L"将图片拖到这里", box(0, c.y - 14, w, 40), pal.ink, 23, true,
                   true);
            g.text(L"PNG    ·    JPEG    ·    BMP    ·    GIF    ·    TIFF", box(0, c.y + 28, w, 26),
                   pal.sub, 13, false, true);
            button(g, 9, box(c.x - 66, c.y + 78, 132, 40), Icon::Open, false, L"选择图片", true);
            if (!notice.empty())
                g.text(notice, box(0, c.y + 123, w, 26), 0xf25666, 13, true, true);
            return;
        }
        if (fit) {
            float x = float(pic->w), y = float(pic->h);
            if (rotation % 2)
                std::swap(x, y);
            zoom = std::min({1.f, (w - 52) * dpi / x, (v - 186) * dpi / y});
            zoom = std::max(.001f, zoom);
        }
        keepVisible();
        float x = pic->w * zoom / dpi, y = pic->h * zoom / dpi;
        c.x += offset.x;
        c.y += offset.y;
        g.t->PushAxisAlignedClip(box(0, 96, w, v - 136), D2D1_ANTIALIAS_MODE_ALIASED);
        g.t->SetTransform(Matrix3x2F::Rotation(rotation * 90.f, c));
        try {
            R dst = box(c.x - x / 2, c.y - y / 2, x, y);
            backdrop(g, dst);
            g.bitmap(*pic, texture, dst);
        } catch (...) {
            g.t->SetTransform(Matrix3x2F::Identity());
            g.t->PopAxisAlignedClip();
            throw;
        }
        g.t->SetTransform(Matrix3x2F::Identity());
        g.t->PopAxisAlignedClip();
        g.fill(box(0, v - 40, w, 40), pal.panel);
        g.text(to_wstring(original(false)) + L" × " + to_wstring(original(true)) + L" px     ·     " +
                   to_wstring(lround(zoom * 100)) + L"%",
               box(18, v - 40, w / 2, 40), pal.sub, 13);
        if (index >= 0)
            g.text(to_wstring(index + 1) + L"  /  " + to_wstring(siblings.size()),
                   box(w - 184, v - 40, 90, 40), pal.sub, 13, false, true);
        if (siblings.size() > 1) {
            button(g, 2, box(w - 88, v - 36, 34, 32), Icon::Prev);
            button(g, 3, box(w - 46, v - 36, 34, 32), Icon::Next);
        }
        if (!notice.empty() && !exporting) {
            float len = failed ? 260.f : 154.f;
            R r = box((w - len) / 2, v - 102, len, 38);
            g.fill(r, failed ? 0x972e41 : 0x121927, 12, .94f);
            g.text(notice, r, 0xffffff, 13, true, true);
        }
        if (exporting)
            sheet(g);
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        P p{GET_X_LPARAM(b) / dpi, GET_Y_LPARAM(b) / dpi};
        if (exporting && (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK || m == WM_MOUSEWHEEL))
            return Window::event(m, a, b);
        switch (m) {
        case WM_TIMER:
            if (a == 52) {
                notice.clear();
                KillTimer(h, a);
                redraw();
                return 0;
            }
            break;
        case WM_THEMECHANGED:
        case WM_SETTINGCHANGE:
            grid.Reset();
            break;
        case WM_NCCALCSIZE:
            return 0;
        case WM_NCHITTEST: {
            POINT q{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            ScreenToClient(h, &q);
            RECT rect;
            GetClientRect(h, &rect);
            int edge = IsZoomed(h) ? 0 : std::max(4, int(dpi * 5));
            bool left = q.x < edge, right = q.x >= rect.right - edge;
            if (q.y < edge)
                return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
            if (q.y >= rect.bottom - edge)
                return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
            if (left)
                return HTLEFT;
            if (right)
                return HTRIGHT;
            if (!exporting && q.y < 42 * dpi && q.x < rect.right - 135 * dpi)
                return HTCAPTION;
            return HTCLIENT;
        }
        case WM_NCLBUTTONDBLCLK:
            if (a == HTCAPTION) {
                action(32);
                return 0;
            }
            break;
        case WM_NCRBUTTONDOWN:
        case WM_NCRBUTTONUP:
            return 0;
        case WM_SYSCOMMAND:
            if ((a & 0xfff0) == SC_KEYMENU || (a & 0xfff0) == SC_MOUSEMENU)
                return 0;
            break;
        case WM_GETMINMAXINFO: {
            auto info = reinterpret_cast<MINMAXINFO*>(b);
            info->ptMinTrackSize = {LONG(540 * dpi), LONG(396 * dpi)};
            MONITORINFO mi{sizeof(mi)};
            if (GetMonitorInfo(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) {
                auto r = mi.rcWork;
                info->ptMaxPosition = {r.left - mi.rcMonitor.left, r.top - mi.rcMonitor.top};
                info->ptMaxSize = {r.right - r.left, r.bottom - r.top};
            }
            return 0;
        }
        case WM_DROPFILES: {
            HDROP d = HDROP(a);
            Finally end{[&] { DragFinish(d); }};
            wstring path(32768, 0);
            path.resize(DragQueryFile(d, 0, path.data(), UINT(path.size())));
            if (!path.empty())
                load(path, true);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            POINT q{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            ScreenToClient(h, &q);
            if (q.y / dpi > 96 && q.y / dpi < v - 40)
                scale({q.x / dpi, q.y / dpi}, powf(1.15f, GET_WHEEL_DELTA_WPARAM(a) / 120.f));
            return 0;
        }
        case WM_LBUTTONDOWN:
            if (pic && !at(p) && p.y > 96 && p.y < v - 40) {
                SetCapture(h);
                last = p;
                pan = true;
                return 0;
            }
            break;
        case WM_LBUTTONDBLCLK:
            if (pic && !at(p) && p.y > 96 && p.y < v - 40) {
                action(fit ? 7 : 6);
                return 0;
            }
            break;
        case WM_MOUSEMOVE:
            if (pan) {
                if (last.x == p.x && last.y == p.y)
                    return 0;
                fit = false;
                offset.x += p.x - last.x;
                offset.y += p.y - last.y;
                last = p;
                keepVisible();
                redraw();
                return 0;
            }
            break;
        case WM_LBUTTONUP:
            if (pan) {
                pan = false;
                ReleaseCapture();
                return 0;
            }
            break;
        case WM_CAPTURECHANGED:
            pan = false;
            break;
        }
        return Window::event(m, a, b);
    }
};
static Viewer viewer;
void viewerShow(wstring path) {
    viewer.show(std::move(path));
}
void stopViewer() {
    if (viewer.h)
        viewer.hide();
    loader.finish();
    viewer.dispose();
}
