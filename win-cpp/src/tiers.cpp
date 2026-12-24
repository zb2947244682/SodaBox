#include "tools.h"
#include <format>
#include <shellscalingapi.h>
#include <cwctype>
namespace tiers {
namespace {
double number(HWND field) {
    wchar_t text[64]{};
    GetWindowTextW(field, text, 64);
    wchar_t* end{};
    double n = wcstod(text, &end);
    while (iswspace(*end))
        ++end;
    return !*end && std::isfinite(n) ? n : 0;
}
wstring fmt(double n) {
    if (n >= 1e15 || n < 1e-4)
        return std::format(L"{:.3e}", n);
    auto s = std::format(L"{:.{}f}", n, n < 10 ? 4 : 2);
    while (s.back() == '0')
        s.pop_back();
    if (s.back() == '.')
        s.pop_back();
    auto len = s.find('.');
    for (int j = int(len == wstring::npos ? s.size() : len) - 3; j > 0; j -= 3)
        s.insert(j, L",");
    return s;
}
struct Row {
    double value, factor;
    UINT color;
    wstring share, tip;
};
struct Chart final : ToolWindow {
    struct Input {
        const wchar_t* label;
        const wchar_t* initial;
        HWND handle{};
        std::unique_ptr<Window> control;
    } fields[3] = {{L"起始值 N", L"5"}, {L"每阶倍数 X", L"2"}, {L"阶数 · 1 至 30", L"9"}};
    vector<Row> rows;
    double total = 0;
    bool logMode = false;
    int first = 0;
    wstring error;
    void calculate(double n, double x, double count) {
        rows.clear();
        total = 0;
        first = 0;
        error.clear();
        if (!(n > 0))
            error = L"请输入大于 0 的起始值。";
        else if (!(x > 0))
            error = L"请输入大于 0 的每阶倍数。";
        else if (count < 1 || count > 30 || count != floor(count))
            error = L"阶数必须是 1 到 30 的整数。";
        if (!error.empty())
            return;
        for (int i = 0; i < int(count); ++i) {
            double factor = std::pow(x, i), value = n * factor;
            total += value;
            if (!std::isfinite(total) || value <= 0 || factor <= 0) {
                rows.clear();
                error = L"结果超出计算范围，请调整起始值、倍数或阶数。";
                return;
            }
            double t = count == 1 ? 0 : i / (count - 1);
            UINT tint = UINT(109 - 73 * t) << 16 | UINT(195 - 92 * t) << 8 | UINT(246 - 52 * t);
            rows.push_back({value, factor, tint});
        }
        int index = 0;
        for (auto& row : rows) {
            double pct = row.value / total * 100;
            row.share = pct < 0.1 ? L"<0.1%" : std::format(L"{:.1f}%", pct);
            row.tip = std::format(L"第 {} 阶   {}   ·   {}", ++index, fmt(row.value), row.share);
        }
    }
    void update() {
        calculate(number(fields[0].handle), number(fields[1].handle), number(fields[2].handle));
        redraw();
    }
    int capacity() const { return std::max(1, int((v - 352) / 43)); }
    void scroll(int delta) {
        first = std::clamp(first + delta, 0, std::max(0, int(rows.size()) - capacity()));
        redraw();
    }
    bool key(UINT k) override {
        if (k == VK_ESCAPE)
            hide();
        else if (k == VK_TAB || k == VK_RETURN) {
            int i = 0;
            while (i < 3 && fields[i].handle != GetFocus())
                ++i;
            HWND next = fields[i == 3 ? 0 : (i + (GetKeyState(VK_SHIFT) < 0 ? 2 : 1)) % 3].handle;
            SetFocus(next);
            SendMessage(next, EM_SETSEL, 0, -1);
        } else if (k == VK_NEXT || k == VK_PRIOR)
            scroll(k == VK_NEXT ? capacity() : -capacity());
        else
            return false;
        return true;
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_COMMAND && HIWORD(a) == EN_CHANGE && fields[2].handle)
            update();
        if (m == WM_MOUSEWHEEL) {
            scroll(GET_WHEEL_DELTA_WPARAM(a) > 0 ? -2 : 2);
            return 0;
        }
        return ToolWindow::event(m, a, b);
    }
    void action(int id) override {
        if (id == 1 || id == 2)
            logMode = id == 2;
        else if (id == 3) {
            logMode = false;
            for (auto& f : fields)
                SetWindowTextW(f.handle, f.initial);
        } else if (id == 4 || id == 5)
            scroll(id == 4 ? -capacity() : capacity());
        else if (id >= 100 && id < 100 + int(rows.size()))
            scroll(id - 100 - first);
        else
            ToolWindow::action(id);
        redraw();
    }
    const wchar_t* hint(int id) const override {
        return id >= 100 && id < 100 + int(rows.size()) ? rows[id - 100].tip.c_str() : nullptr;
    }
    float fraction(int i) const {
        auto peak = std::max(rows.front().value, rows.back().value);
        if (!logMode)
            return float(rows[i].value / peak);
        if (rows.front().value == rows.back().value)
            return 1;
        // log(N X^i) is affine in i, including for decreasing progressions.
        int last = int(rows.size()) - 1;
        return .06f + .94f * (rows.front().value < peak ? i : last - i) / last;
    }
    void paint(Canvas& g) override {
        header(g, Icon::Chart, L"分阶倍数预览");
        button(g, 3, box(w - 217, 10, 116, 38), Icon::Undo, false, L"恢复默认");
        float col = (w - 224) / 3;
        for (int i = 0; i < 3; i++) {
            auto& f = fields[i];
            float x = 22 + i * col;
            g.text(f.label, box(x, 66, col - 12, 24), pal.sub, 13);
            g.fill(box(x, 94, col - 12, 38), pal.panel, 8);
            bool init = !f.handle;
            placeField(f.control, f.handle, box(x + 10, 97, col - 32, 32), 16);
            if (init) {
                SendMessage(f.handle, EM_SETLIMITTEXT, 48, 0);
                SetWindowTextW(f.handle, f.initial);
            }
        }
        g.text(L"柱长刻度", box(w - 180, 66, 158, 24), pal.sub, 13);
        button(g, 1, box(w - 180, 94, 78, 38), 0, !logMode, L"线性");
        button(g, 2, box(w - 100, 94, 78, 38), 0, logMode, L"对数");
        if (rows.empty()) {
            g.text(error, box(22, 160, w - 44, 56), pal.ink, 16, true, true);
            return;
        }
        auto card = [&](int i, const wchar_t* label, const wstring& value) {
            float step = (w - 32) / 3, x = 22 + i * step;
            g.fill(box(x, 148, step - 12, 74), pal.panel, 10);
            g.text(label, box(x + 14, 155, step - 38, 23), pal.sub, 13);
            g.text(value, box(x + 14, 178, step - 38, 36), pal.ink, value.size() > 16 ? 15.f : 20.f, true);
        };
        card(0, L"最高阶", fmt(rows.back().value));
        card(1, L"各阶总和", fmt(total));
        card(2, L"最高阶 ÷ 第一阶", fmt(rows.back().factor) + L" 倍");
        g.text(L"整体比例", box(22, 228, 120, 32), pal.ink, 15, true);
        g.text(L"各阶占总和的比例 · 点击色段定位", box(126, 228, w - 150, 32), pal.sub, 13);
        float left = 22;
        for (int i = 0; i < int(rows.size()); ++i) {
            auto& row = rows[i];
            float span = float(row.value / total) * (w - 44);
            auto r = box(left, 262, span, 26);
            g.fill(r, row.color);
            if (span >= 32)
                g.text(to_wstring(i + 1), r, i * 2 < int(rows.size()) ? 0x10243a : 0xffffff, 13, true,
                       true);
            if (span >= 1)
                buttons.emplace_back(100 + i, r);
            left += span;
        }
        int n = int(rows.size()), limit = capacity();
        first = std::min(first, std::max(0, n - limit));
        g.text(L"逐阶数值", box(22, 297, 102, 36), pal.ink, 15, true);
        g.text(logMode ? L"对数刻度 · 相邻阶间距均匀" : L"线性刻度 · 最大值为满格",
               box(126, 297, w - 340, 36), pal.sub, 13);
        if (n > limit) {
            g.text(std::format(L"{} – {} / {}", first + 1, std::min(first + limit, n), n),
                   box(w - 234, 297, 128, 36), pal.sub, 13, false, true);
            if (first)
                button(g, 4, box(w - 102, 297, 36, 36), Icon::Prev);
            if (first + limit < n)
                button(g, 5, box(w - 60, 297, 36, 36), Icon::Next);
        }
        for (int i = first; i < std::min(n, first + limit); ++i) {
            auto& row = rows[i];
            float y = 337 + (i - first) * 43.f;
            g.text(std::format(L"第 {} 阶", i + 1), box(22, y, 70, 42), pal.ink, 14, true);
            g.fill(box(94, y + 10, w - 400, 22), pal.line, 5);
            g.fill(box(94, y + 10, (w - 400) * std::max(.006f, fraction(i)), 22), row.color, 5);
            g.text(fmt(row.value), box(w - 288, y, 266, 22), pal.ink, 15, true);
            g.text(L"× " + fmt(row.factor) + L"   ·   占 " + row.share, box(w - 288, y + 21, 266, 20),
                   pal.sub, 12);
        }
    }
} chart;
} // namespace
void show() {
    POINT cursor{};
    GetCursorPos(&cursor);
    auto monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    UINT dx = 96, dy = 96;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dx, &dy);
    GetMonitorInfo(monitor, &info);
    auto work = info.rcWork;
    int cx = std::clamp(MulDiv(work.right - work.left, 96, dx), 640, 820);
    int cy = std::clamp(MulDiv(work.bottom - work.top, 96, dy), 410, 740);
    chart.open(33, L"汽水盒子 · 分阶倍数预览", cx, cy);
    UpdateWindow(chart.h);
    SetFocus(chart.fields[0].handle);
}
void stop() {
    for (auto& f : chart.fields)
        f.control.reset();
    chart.dispose();
}
} // namespace tiers
