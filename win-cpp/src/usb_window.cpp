#include "tools.h"
#include "usb.h"
#include <format>
namespace {
using namespace usb;
constexpr int rows = 5;
struct UsbWindow final : ToolWindow {
    Worker worker;
    Cancel task;
    vector<Drive> drives;
    vector<int> order;
    vector<wstring> detail;
    vector<float> progress;
    fs::path source = LR"(E:\UFile)";
    wstring status;
    int selected = 0, first = 0, mode = 0, seconds = 0;
    bool busy = false, power = false, loading = false;
    void cancel() {
        if (task)
            *task = true;
        if (h)
            KillTimer(h, 71);
        seconds = 0;
        busy = loading = false;
    }
    void hide() override {
        if (busy && !confirm(h, L"停止尚未完成的复制？正在执行的格式化无法撤销。", L"停止"))
            return;
        cancel();
        power = false;
        mode = 0;
        Window::hide();
    }
    void refresh() {
        cancel();
        loading = true;
        status = L"正在检测可移动 USB 设备…";
        selected = first = 0;
        drives.clear();
        order.clear();
        auto current = task = std::make_shared<std::atomic_bool>();
        worker.run([this, current] {
            auto found = enumerate();
            post([this, current, found] {
                if (*current)
                    return;
                drives = found;
                loading = false;
                detail.assign(drives.size(), {});
                progress.assign(drives.size(), 0);
                status = L"↑ ↓ 移动   空格勾选   A 全选   R 刷新   回车开始";
                redraw();
            });
        });
        redraw();
    }
    void show() {
        bool visible = h && IsWindowVisible(h);
        open(16, L"汽水盒子 · U 盘批量复制", 700, 538);
        if (!visible)
            refresh();
    }
    void finish(wstring message, bool ok) {
        busy = false;
        status = message;
        if (ok && power && SetTimer(h, 71, 1000, nullptr)) {
            seconds = 60;
            ShowWindow(h, SW_RESTORE);
            SetForegroundWindow(h);
        }
        power = false;
        mode = 0;
        redraw();
    }
    void begin() {
        if (source.empty()) {
            action(1);
            return;
        }
        if (order.empty()) {
            status = L"请先勾选目标 U 盘";
            return;
        }
        wstring names;
        for (int i : order)
            names += drives[i].root.substr(0, 2) + L" ";
        auto actionText = mode ? L"格式化后复制" : L"同路径同大小跳过，大小不同覆盖";
        if (!confirm(h, names + L"\n" + actionText + (power ? L"。全部成功后 60 秒关机。" : L"。"),
                     L"继续"))
            return;
        if (mode && !confirm(h,
                             wstring(L"将清空以下分区并快速格式化为 ") + (mode == 1 ? L"NTFS" : L"exFAT") +
                                 L"，无法撤销！\n" + names,
                             L"确认清空"))
            return;
        busy = true;
        status = L"正在检查源目录与目标卷…";
        progress.assign(drives.size(), 0);
        detail.assign(drives.size(), {});
        for (int i : order)
            detail[i] = L"等待";
        auto current = task = std::make_shared<std::atomic_bool>();
        worker.run([this, current, src = source, targets = drives, indices = order, format = mode] {
            bool ok = false;
            wstring message = L"无法读取源目录，请检查权限、链接及文件";
            try {
                auto plan = scan(src, current);
                std::atomic_int failed = 0;
                vector<std::jthread> jobs;
                int ordinal = 0;
                for (int i : indices) {
                    ++ordinal;
                    if (*current)
                        return;
                    jobs.emplace_back([&, i, ordinal] {
                        auto update = [this, current, i](wstring text, float value) {
                            post([this, current, i, text, value] {
                                if (!*current) {
                                    detail[i] = text;
                                    progress[i] = value;
                                    redraw();
                                }
                            });
                        };
                        try {
                            Apartment apt(COINIT_MULTITHREADED);
                            update(format ? L"正在检查并格式化…" : L"正在检查…", 0);
                            size_t skipped = 0;
                            execute(plan, targets[i], format, ordinal, current, [&](State state) {
                                skipped = state.skipped;
                                auto value = plan.total ? float(state.bytes) / float(plan.total) : 0.f;
                                update(std::format(L"{:.0f}%   {:.1f} / {:.1f} MB", 100 * value,
                                                   double(state.bytes) / 1048576,
                                                   double(plan.total) / 1048576),
                                       value);
                            });
                            update(L"完成 · 跳过 " + to_wstring(skipped) + L" 项", 1);
                        } catch (const wchar_t* msg) {
                            ++failed;
                            update(msg, 0);
                        } catch (...) {
                            ++failed;
                            update(L"失败 · 检查设备、源盘或空间", 0);
                        }
                    });
                }
                jobs.clear();
                ok = failed == 0;
                message = ok ? L"复制完成 · 每盘 " + to_wstring(plan.files.size()) + L" 个文件"
                             : to_wstring(failed.load()) + L" 个分区失败，请检查后刷新";
            } catch (const wchar_t* msg) {
                message = msg;
            } catch (...) {
            }
            post([this, current, ok, message] {
                if (!*current)
                    finish(message, ok);
            });
        });
    }
    void action(int id) override {
        ToolWindow::action(id);
        if (loading)
            return;
        if (seconds) {
            if (id == 9) {
                cancel();
                status = L"已取消关机";
            }
            return;
        }
        if (busy) {
            if (id == 9 &&
                confirm(h, L"确认停止复制？已写入文件会保留，正在执行的格式化无法撤销。", L"停止")) {
                cancel();
                refresh();
                power = false;
                mode = 0;
                status = L"已请求停止";
            }
            return;
        }
        if (id == 1) {
            auto dir = openFolder(h, source);
            if (!dir.empty())
                source = dir;
        }
        if (id == 2)
            refresh();
        if (id == 3) {
            order.clear();
            for (int i = 0; i < int(drives.size()); i++)
                order.push_back(i);
        }
        if (id == 4)
            order.clear();
        if (id >= 5 && id <= 7)
            mode = id - 5;
        if (id == 8)
            power = !power;
        if (id == 10)
            begin();
        if (id >= 100 && id - 100 < int(drives.size())) {
            selected = id - 100;
            auto it = std::find(order.begin(), order.end(), selected);
            if (it == order.end())
                order.push_back(selected);
            else
                order.erase(it);
        }
    }
    bool key(UINT k) override {
        if (k == VK_ESCAPE || k == 'Q')
            hide();
        else if (k == 'C' && seconds)
            action(9);
        else if (k == 'R')
            action(2);
        else if (k == 'A')
            action(order.size() == drives.size() ? 4 : 3);
        else if (k == VK_SPACE)
            action(100 + selected);
        else if (k == VK_RETURN)
            action(10);
        else if ((k == VK_DOWN || k == VK_UP) && !drives.empty()) {
            selected = std::clamp(selected + (k == VK_DOWN ? 1 : -1), 0, int(drives.size()) - 1);
            first = std::clamp(first, std::max(0, selected - rows + 1), selected);
        } else
            return false;
        redraw();
        return true;
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_MOUSEWHEEL) {
            first = std::clamp(first + (GET_WHEEL_DELTA_WPARAM(a) > 0 ? -1 : 1), 0,
                               std::max(0, int(drives.size()) - rows));
            redraw();
            return 0;
        }
        if (m == WM_TIMER && a == 71 && seconds) {
            if (!--seconds) {
                KillTimer(h, 71);
                try {
                    usb::shutdown();
                    status = L"已请求关机";
                } catch (...) {
                    status = L"关机失败";
                }
            }
            redraw();
            return 0;
        }
        return ToolWindow::event(m, a, b);
    }
    void paint(Canvas& g) override {
        header(g, Icon::Drive, L"U 盘批量复制");
        if (!busy && !seconds) {
            button(g, 2, box(w - 204, 11, 96, 36), Icon::Refresh, false, L"刷新");
            button(g, 1, box(22, 74, 128, 40), Icon::Folder, true, L"选择源目录");
        }
        g.text(source.empty() ? L"将文件夹中的内容复制到各盘根目录" : source.wstring(),
               box(164, 74, w - 182, 40), pal.ink);
        g.fill(box(22, 130, w - 44, 250), pal.panel, 12);
        g.text(L"目标分区   ·   已选 " + to_wstring(order.size()) + L" / " + to_wstring(drives.size()),
               box(38, 134, 320, 36), pal.sub, 13, true);
        if (!busy && !seconds)
            button(g, order.size() == drives.size() ? 4 : 3, box(w - 124, 134, 88, 34), 0, false,
                   order.size() == drives.size() ? L"取消全选" : L"全选");
        if (drives.empty())
            g.text(loading ? L"正在检测…" : L"未检测到可写的可移动 U 盘，插入后请刷新",
                   box(36, 210, w - 72, 80), pal.sub, 15, false, true);
        for (int i = first; i < std::min(int(drives.size()), first + rows); i++) {
            auto& d = drives[i];
            float y = 171 + (i - first) * 40.f;
            auto row = box(32, y, w - 64, 37);
            auto it = std::find(order.begin(), order.end(), i);
            if (i == selected || hot == 100 + i)
                g.fill(row, pal.hover, 7);
            if (!busy && !seconds)
                buttons.emplace_back(100 + i, row);
            g.stroke(box(45, y + 8, 22, 22), it == order.end() ? pal.line : pal.accent, 5);
            if (it != order.end())
                g.text(to_wstring(it - order.begin() + 1), box(45, y + 8, 22, 22), pal.accent, 13, true,
                       true);
            g.text(d.root.substr(0, 2) + L"   " + d.label, box(82, y, 204, 37), pal.ink, 14, true);
            g.text(std::format(L"{:.1f} / {:.1f} GB 可用", double(d.free) / 1073741824,
                               double(d.capacity) / 1073741824),
                   box(288, y, 176, 37), pal.sub, 13);
            g.text(detail[i], box(466, y, 200, 37), pal.accent, 13);
            if (progress[i])
                g.fill(box(466, y + 34, 184 * progress[i], 3), pal.accent, 1);
        }
        button(g, 5, box(22, 395, 85, 36), 0, mode == 0, L"追加");
        button(g, 6, box(112, 395, 138, 36), 0, mode == 1, L"格式化 · NTFS");
        button(g, 7, box(256, 395, 138, 36), 0, mode == 2, L"格式化 · exFAT");
        button(g, 8, box(w - 226, 395, 204, 36), power ? Icon::Check : Icon::Power, power,
               L"全部成功后关机");
        g.text(mode ? L"清空已选分区，按勾选顺序命名为 U1、U2…"
                    : L"同路径同大小跳过，大小不同则覆盖。其他文件保留。",
               box(24, 434, w - 48, 26), mode ? 0xe05253 : pal.sub, 13);
        g.text(seconds ? to_wstring(seconds) + L" 秒后关机，按 C 取消" : status, box(24, 473, w - 202, 42),
               pal.ink, 13, false, false, true);
        if (!loading)
            button(g, busy || seconds ? 9 : 10, box(w - 164, 473, 142, 42), 0, false,
                   seconds ? L"取消关机"
                   : busy  ? L"停止复制"
                           : L"开始复制",
                   true);
    }
} usbWindow;
} // namespace
void showUsb() {
    usbWindow.show();
}
void stopUsb() {
    usbWindow.cancel();
    usbWindow.worker.finish();
    usbWindow.dispose();
}
