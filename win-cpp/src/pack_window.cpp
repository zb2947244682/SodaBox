#include "tools.h"
#include "pack.h"
#include <format>
#include <set>
namespace pack {
namespace {
wstring bytes(uint64_t n) {
    if (n < 1024)
        return to_wstring(n) + L" B";
    if (n < 1048576)
        return std::format(L"{:.1f} KiB", n / 1024.);
    return std::format(L"{:.1f} MiB", n / 1048576.);
}
struct PackWindow final : ToolWindow {
    Worker worker;
    std::atomic_bool cancel = false;
    bool busy = false;
    wstring ext = L".zip";
    fs::path source, output;
    float fraction = -1;
    fs::file_time_type stamp{};
    vector<Item> items;
    std::set<int> checked;
    int first = 0;
    wstring status;
    bool browse() const { return !source.empty(); }
    void reset() {
        items.clear();
        checked.clear();
        first = 0;
        source.clear();
        stamp = {};
        output.clear();
        fraction = -1;
        status.clear();
        ext = L".zip";
    }
    void hide() override {
        if (busy) {
            ShowWindow(h, SW_MINIMIZE);
            return;
        }
        reset();
        Window::hide();
    }
    void add(const fs::path& p) {
        if (p.empty())
            return;
        bool folder = fs::is_directory(p);
        if (std::any_of(items.begin(), items.end(), [&](auto& e) { return e.name == p; }))
            return;
        items.push_back({p, folder ? 0 : fs::file_size(p), folder});
        if (output.empty())
            output = p.parent_path() / ((folder ? p.filename() : p.stem()).wstring() + ext);
        first = std::max(0, int(items.size()) - 7);
    }
    void start(bool listing = false, wstring password = {}) {
        if (!browse() && items.empty())
            return;
        busy = true;
        cancel = false;
        fraction = -1;
        SetTimer(h, 87, 60, nullptr);
        uint64_t expectedBytes = 0;
        if (browse() && !listing)
            for (int i = 0; i < int(items.size()); ++i)
                if (checked.empty() || checked.contains(i))
                    expectedBytes += items[i].size;
        bool scan = browse() && !listing && items.empty();
        status = listing ? L"正在读取目录…" : browse() ? L"正在解压…" : L"正在压缩…";
        vector<fs::path> paths;
        if (!browse())
            for (auto& i : items)
                paths.push_back(i.name);
        vector<int> selection(checked.begin(), checked.end());
        worker.run([this, listing, scan, password = std::move(password), expectedBytes, expected = stamp, file = source,
                    dest = listing ? fs::path{} : output, paths = std::move(paths),
                    selection = std::move(selection)]() mutable {
            bool prompt = false, retry = !password.empty();
            wstring error;
            vector<Item> list;
            fs::file_time_type modified{};
            try {
                auto progress = [this, last = ULONGLONG{}, started = false,
                                 extracting = !file.empty()](uint64_t n, uint64_t total) mutable {
                    if (cancel)
                        throw L"已取消";
                    auto now = GetTickCount64();
                    if (now - last >= 75 || (total && !started)) {
                        started = total != 0;
                        last = now;
                        post([this, n, total, extracting] {
                            if (total) {
                                KillTimer(h, 87);
                                fraction = std::min(1.f, float(double(n) / total));
                                status = wstring(extracting ? L"正在解压" : L"正在压缩") + L"   ·   " +
                                         bytes(n) + L" / " + bytes(total);
                                if (n >= total)
                                    status = L"正在完成写入…";
                            } else
                                status = extracting ? L"正在读取压缩包目录…" : L"正在扫描文件…";
                            redraw();
                        });
                    }
                };
                if (file.empty())
                    dest = pack::create(paths, dest, progress);
                else {
                    modified = fs::last_write_time(file);
                    if (!listing && !scan && modified != expected)
                        throw L"压缩包已更改，请重新打开后选择";
                    if (scan) {
                        fs::path none;
                        for (auto& entry : pack::read(file, none, progress, {}, 0, password))
                            expectedBytes += entry.size;
                        if (fs::last_write_time(file) != modified)
                            throw L"压缩包已更改，请重试";
                    }
                    list = pack::read(file, dest, progress, selection, expectedBytes, password);
                }
            } catch (PasswordRequired&) {
                prompt = true;
            } catch (const wchar_t* message) {
                error = message;
            } catch (...) {
                error = L"无法完成，请检查路径、可用空间与读写权限";
            }
            SecureZeroMemory(password.data(), password.size() * sizeof(wchar_t));
            post([this, listing, modified, prompt, retry, error, list = std::move(list)]() mutable {
                KillTimer(h, 87);
                busy = false;
                status = error;
                if (prompt) {
                    wstring value;
                    if (!cancel && askPassword(h, value, retry)) {
                        start(listing, std::move(value));
                        return;
                    }
                    status = L"已取消输入密码";
                    redraw();
                    return;
                }
                if (error.empty()) {
                    stamp = modified;
                    if (listing) {
                        items = std::move(list);
                        status = L"点击文件或目录可多选，未勾选时解压全部";
                    } else {
                        hide();
                        return;
                    }
                }
                redraw();
            });
        });
        redraw();
    }
    void launch(int mode, fs::path path, const vector<fs::path>& extra = {}) {
        if (mode >= 4 && !pack::supported(path))
            return;
        open(20, L"汽水盒子 · 压缩与解压", 760, 568);
        if (!mode)
            return;
        if (busy) {
            warn(L"请等待当前压缩任务结束");
            return;
        }
        reset();
        if (mode >= 4) {
            source = path;
            output = path.parent_path() / path.stem();
            if (output.filename() == L"." || output.filename() == L".." || output.filename().empty())
                output = path.parent_path() / L"解压文件";
            start(mode == 4);
        } else {
            ext = mode == 2 ? L".7z" : L".zip";
            add(path);
            for (auto& p : extra)
                add(p);
            first = 0;
            if (mode != 3)
                start();
        }
        redraw();
    }
    void action(int id) override {
        if (id >= 901 && id <= 902) {
            ToolWindow::action(id);
            return;
        }
        if (busy) {
            if (id == 9)
                cancel = true;
            return;
        }
        if (id == 1)
            reset();
        if (id == 2) {
            auto p = choose(h, true);
            if (!p.empty())
                launch(4, p.front());
            return;
        }
        if (id == 3)
            for (auto& p : choose(h, false))
                add(p);
        if (id == 4)
            add(openFolder(h, {}, L"添加文件夹"));
        if (id == 5) {
            if (browse())
                checked.clear();
            else {
                for (auto i = checked.rbegin(); i != checked.rend(); ++i)
                    items.erase(items.begin() + *i);
                checked.clear();
                first = 0;
                if (items.empty())
                    output.clear();
            }
        }
        if (id == 6 || id == 7 || id == 14) {
            ext = id == 14 ? L".iso" : id == 7 ? L".7z" : L".zip";
            if (!output.empty())
                output.replace_extension(ext);
        }
        if (id == 8 && !output.empty()) {
            if (browse()) {
                auto p = openFolder(h, output.parent_path(), L"选择解压位置（将在其中创建子目录）");
                if (!p.empty())
                    output = p / output.filename();
            } else {
                auto p = save(h, output);
                if (!p.empty())
                    output = p.replace_extension(ext);
            }
        }
        if (id == 10) {
            start();
            return;
        }
        if (id == 12 || id == 13)
            first = std::clamp(first + (id == 12 ? -7 : 7), 0, std::max(0, int(items.size()) - 7));
        if (id >= 1000) {
            int i = id - 1000;
            if (i >= int(items.size()))
                return;
            if (browse() && items[i].folder) {
                const auto prefix = items[i].name.generic_wstring() + L"/";
                bool remove = checked.contains(i);
                for (int j = 0; j < int(items.size()); ++j)
                    if (j == i || items[j].name.generic_wstring().starts_with(prefix)) {
                        if (remove)
                            checked.erase(j);
                        else
                            checked.insert(j);
                    }
                redraw();
                return;
            }
            if (!checked.erase(i))
                checked.insert(i);
        }
        if (id < 9 || id == 14)
            status.clear();
        redraw();
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_TIMER && a == 87) {
            if (busy && !IsIconic(h))
                redraw();
            return 0;
        }
        if (m == WM_MOUSEWHEEL) {
            first = std::clamp(first - GET_WHEEL_DELTA_WPARAM(a) / WHEEL_DELTA * 3, 0,
                               std::max(0, int(items.size()) - 7));
            redraw();
            return 0;
        }
        if (m == WM_KEYDOWN && a == VK_ESCAPE) {
            hide();
            return 0;
        }
        return ToolWindow::event(m, a, b);
    }
    void paint(Canvas& g) override {
        header(g, Icon::Folder, L"压缩与解压");
        if (!busy) {
            button(g, 1, box(390, 11, 125, 36), Icon::Document, false, L"新建压缩包");
            button(g, 2, box(520, 11, 134, 36), Icon::Open, true, L"打开压缩包");
        }
        if (browse())
            g.text(source.filename().wstring(), box(26, 68, 440, 38), pal.ink, 16, true);
        else if (!busy) {
            button(g, 3, box(22, 68, 125, 38), Icon::Document, true, L"添加文件");
            button(g, 4, box(154, 68, 135, 38), Icon::Folder, false, L"添加文件夹");
        }
        if (!busy && !checked.empty())
            button(g, 5, box(w - 155, 68, 132, 38), browse() ? Icon::Clear : Icon::Trash, false,
                   browse() ? L"取消选择" : L"移除所选");
        g.fill(box(22, 116, w - 44, 286), pal.panel, 12);
        g.text((browse() ? L"包内路径" : L"文件与文件夹") + wstring(L"    /    ") +
                   to_wstring(items.size()) + L" 项",
               box(40, 118, 320, 36), pal.sub, 13, true);
        g.text(L"大小", box(593, 118, 90, 36), pal.sub, 13, true);
        if (items.empty())
            g.text(busy       ? (browse() ? L"正在读取压缩包…" : L"正在准备文件…")
                   : browse() ? L"没有可显示的条目"
                              : L"添加文件或文件夹，或打开已有的 ZIP、7z、RAR 或 ISO 镜像",
                   box(36, 215, w - 72, 70), pal.sub, 15, false, true);
        if (items.size() > 7) {
            button(g, 12, box(480, 118, 36, 34), Icon::Prev);
            button(g, 13, box(520, 118, 36, 34), Icon::Next);
        }
        for (int i = first; i < std::min(int(items.size()), first + 7); i++) {
            auto& item = items[i];
            float y = 155 + (i - first) * 34.f;
            auto row = box(31, y, w - 62, 33);
            bool on = checked.contains(i);
            if (hot == 1000 + i || on)
                g.fill(row, pal.hover, 6);
            if (!busy)
                buttons.emplace_back(1000 + i, row);
            g.glyph(on            ? Icon::Check
                    : item.folder ? Icon::Folder
                                  : Icon::Document,
                    box(41, y + 7, 19, 19), on ? pal.accent : pal.sub);
            g.text(item.name.wstring(), box(70, y, 510, 33), pal.ink, 14, on);
            g.text(item.folder ? L"文件夹" : bytes(item.size), box(593, y, 130, 33), pal.sub, 13);
        }
        if (!browse() && !busy) {
            button(g, 6, box(22, 410, 76, 34), 0, ext == L".zip", L"ZIP");
            button(g, 7, box(104, 410, 76, 34), 0, ext == L".7z", L"7z");
            button(g, 14, box(186, 410, 76, 34), 0, ext == L".iso", L"ISO");
        } else
            g.text(browse() ? L"解压位置" : L"保存位置", box(24, 410, 144, 34), pal.ink, 14, true);
        g.text(L"同名自动编号", box(285, 410, 180, 34), pal.sub, 13);
        g.text(output.empty() ? L"添加后自动生成保存路径" : output.wstring(), box(24, 448, w - 166, 37),
               pal.ink);
        if (!busy && !output.empty())
            button(g, 8, box(w - 130, 448, 108, 37), Icon::Folder, false, L"浏览");
        if (busy) {
            float length = w - 222;
            g.text(cancel ? L"正在取消…" : status, box(24, 490, length - 66, 30), pal.ink, 14, true);
            g.fill(box(24, 527, length, 8), pal.line, 4);
            if (fraction >= 0) {
                g.text(to_wstring(int(fraction * 100)) + L"%", box(w - 256, 490, 58, 30), pal.accent, 14,
                       true, true);
                if (fraction > 0)
                    g.fill(box(24, 527, length * fraction, 8), pal.accent, 4);
            } else {
                float phase = std::abs(float(GetTickCount64() % 2000) / 1000 - 1);
                g.fill(box(24 + phase * length * .76f, 527, length * .24f, 8), pal.accent, 4);
            }
        } else
            g.text(status, box(24, 499, w - 210, 46), pal.sub, 13, false, false, true);
        if (busy || !items.empty())
            button(g, busy ? 9 : 10, box(w - 168, 502, 146, 40), busy ? Icon::Close : Icon::Save, false,
                   busy              ? L"取消"
                   : !browse()       ? (ext == L".iso" ? L"创建镜像" : L"开始压缩")
                   : checked.empty() ? L"全部解压"
                                     : L"解压所选 " + to_wstring(checked.size()),
                   true);
    }
} window;
} // namespace
void show(int mode, fs::path path, const vector<fs::path>& extra) {
    window.launch(mode, path, extra);
}
void stop() {
    window.cancel = true;
    window.worker.finish();
    window.dispose();
}
} // namespace pack
