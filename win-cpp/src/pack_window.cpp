#include "tools.h"
#include "pack.h"
#include <format>
#include <set>
#include <map>
#include <shlobj.h>
namespace pack {
namespace {
wstring bytes(uint64_t n) {
    if (n < 1024)
        return to_wstring(n) + L" B";
    if (n < 1048576)
        return std::format(L"{:.1f} KiB", n / 1024.);
    return std::format(L"{:.1f} MiB", n / 1048576.);
}
// Keep the original reader indices, including for archives without explicit directory entries.
struct Row {
    fs::path name;
    bool folder;
    vector<int> members;
    size_t selected = 0;
};
struct DragFiles {
    fs::path dir, name;
    explicit DragFiles(fs::path entry) : name(std::move(entry)) {
        GUID id{};
        check(CoCreateGuid(&id));
        wchar_t guid[40]{};
        StringFromGUID2(id, guid, 40);
        dir = fs::temp_directory_path() / (wstring(L"SodaDrag-") + guid);
        need(fs::create_directory(dir));
    }
    ~DragFiles() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    fs::path path() const { return dir / L"contents" / name; }
    ComPtr<IDataObject> shellData() const {
        ComPtr<IShellItem> item;
        check(SHCreateItemFromParsingName(path().c_str(), nullptr, IID_PPV_ARGS(&item)));
        ComPtr<IDataObject> data;
        check(item->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data)));
        ComPtr<IDataObjectAsyncCapability> async;
        if (SUCCEEDED(data.As(&async)))
            check(async->SetAsyncMode(FALSE));
        return data;
    }
    void copy(HWND owner) const {
        check(OleInitialize(nullptr));
        Finally done{[] { OleUninitialize(); }};
        auto data = shellData();
        DWORD effect{};
        check(SHDoDragDrop(owner, data.Get(), nullptr, DROPEFFECT_COPY, &effect));
    }
};
struct PackWindow final : ToolWindow {
    Worker worker;
    std::atomic_bool cancel = false;
    bool busy = false;
    wstring ext = L".zip";
    fs::path source, output;
    vector<fs::path> batch;
    size_t current = 0, failures = 0;
    wstring problems;
    bool customOutput = false;
    float fraction = -1;
    fs::file_time_type stamp{};
    vector<Item> items;
    std::set<int> checked;
    vector<Row> rows;
    fs::path folder;
    POINT pressed{};
    std::shared_ptr<DragFiles> prepared;
    int first = 0;
    int count() const { return int(browse() ? rows.size() : items.size()); }
    void navigate(fs::path next) {
        folder = std::move(next);
        rows.clear();
        first = 0;
        hot = down = 0;
        std::map<fs::path, size_t> directories;
        for (int i = 0; i < int(items.size()); ++i) {
            auto& item = items[i];
            auto it = item.name.begin();
            auto parent = folder.begin();
            while (parent != folder.end() && it != item.name.end() && *it == *parent) {
                ++it;
                ++parent;
            }
            if (parent != folder.end() || it == item.name.end())
                continue;
            auto name = folder / *it;
            bool directory = ++it != item.name.end() || item.folder;
            size_t index = rows.size();
            if (directory)
                index = directories.try_emplace(name, index).first->second;
            if (index == rows.size())
                rows.push_back({name, directory, {}});
            rows[index].members.push_back(i);
            rows[index].selected += checked.contains(i);
        }
        std::stable_partition(rows.begin(), rows.end(), [](auto& row) { return row.folder; });
        status = L"双击进入文件夹 · 勾选解压 · 按住拖出到资源管理器";
        redraw();
    }
    void dragReady() {
        if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
            status = L"已准备好，请再次拖出该项";
            return;
        }
        busy = true;
        Finally done{[&] {
            busy = false;
            prepared.reset();
            redraw();
        }};
        status.clear();
        try {
            prepared->copy(h);
        } catch (...) {
            status = L"无法拖出，请使用解压所选";
        }
    }
    wstring status;
    bool browse() const { return !source.empty(); }
    void reset() {
        folder.clear();
        rows.clear();
        prepared.reset();
        items.clear();
        checked.clear();
        first = 0;
        source.clear();
        batch.clear();
        current = failures = 0;
        problems.clear();
        stamp = {};
        output.clear();
        customOutput = false;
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
        bool isDir = fs::is_directory(p);
        if (std::any_of(items.begin(), items.end(), [&](auto& e) { return e.name == p; }))
            return;
        items.push_back({p, isDir ? 0 : fs::file_size(p), isDir});
        if (!customOutput && items.size() <= 2)
            output = defaultArchivePath(items, ext);
        first = std::max(0, int(items.size()) - 7);
    }
    void extract(const fs::path& path, bool listing = false) {
        source = path;
        output = path.parent_path() / path.stem();
        if (output.filename() == L"." || output.filename() == L".." || output.filename().empty())
            output = path.parent_path() / L"解压文件";
        start(listing);
    }
    void advance(const wstring& error) {
        if (!error.empty() && !cancel) {
            ++failures;
            problems += L"\n" + source.filename().wstring() + L" · " + error;
        }
        if (!cancel || error.empty())
            ++current;
        if (!cancel && current < batch.size()) {
            extract(batch[current]);
            return;
        }
        if (failures || cancel) {
            auto done = current - failures;
            auto summary = L"已解压 " + to_wstring(done) + L" 个，失败 " + to_wstring(failures) +
                           L" 个，未完成 " + to_wstring(batch.size() - done - failures) + L" 个";
            busy = true;
            showDetails(h, L"批量解压结果", summary + problems);
            busy = false;
        }
        hide();
    }
    void start(bool listing = false, wstring password = {}, int drag = -1) {
        if (!browse() && items.empty())
            return;
        if (drag >= 0) {
            if (prepared && prepared->name == rows[drag].name && fs::last_write_time(source) == stamp) {
                dragReady();
                return;
            }
            prepared = std::make_shared<DragFiles>(rows[drag].name);
        } else
            prepared.reset();
        busy = true;
        cancel = false;
        fraction = -1;
        SetTimer(h, 87, 60, nullptr);
        uint64_t expectedBytes = 0;
        if (drag >= 0) {
            for (int i : rows[drag].members)
                expectedBytes += items[i].size;
        } else if (browse() && !listing)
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
        if (drag >= 0)
            selection = rows[drag].members;
        worker.run([this, listing, drag, staging = prepared, scan, password = std::move(password),
                    expectedBytes, expected = stamp, file = source,
                    dest = listing    ? fs::path{}
                           : prepared ? prepared->dir / L"contents"
                                      : output,
                    paths = std::move(paths), selection = std::move(selection)]() mutable {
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
                    dest = pack::create(paths, dest, progress, Layout::AvoidDuplicateRoot);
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
                    list = pack::read(file, dest, progress, selection, expectedBytes, password,
                                      drag >= 0 ? Layout::Preserve : Layout::AvoidDuplicateRoot);
                }
            } catch (PasswordRequired&) {
                prompt = true;
            } catch (const wchar_t* message) {
                error = message;
            } catch (...) {
                error = L"无法完成，请检查路径、可用空间与读写权限";
            }
            SecureZeroMemory(password.data(), password.size() * sizeof(wchar_t));
            post([this, listing, drag, modified, prompt, retry, error, list = std::move(list)]() mutable {
                KillTimer(h, 87);
                busy = false;
                status = error;
                if (prompt || !error.empty())
                    prepared.reset();
                if (prompt) {
                    wstring value;
                    busy = true;
                    bool accepted = !cancel && askPassword(h, value, retry);
                    busy = false;
                    if (accepted) {
                        start(listing, std::move(value), drag);
                        return;
                    }
                    if (!batch.empty())
                        return advance(L"已跳过密码输入");
                    status = L"已取消输入密码";
                    redraw();
                    return;
                }
                if (!batch.empty())
                    return advance(error);
                if (error.empty()) {
                    stamp = modified;
                    if (listing) {
                        items = std::move(list);
                        navigate({});
                    } else if (drag >= 0) {
                        dragReady();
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
        if (mode >= 4 && (!pack::supported(path) ||
            std::any_of(extra.begin(), extra.end(), [](const auto& p) { return !pack::supported(p); })))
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
            if (mode == 5 && !extra.empty()) {
                batch.push_back(path);
                batch.insert(batch.end(), extra.begin(), extra.end());
            }
            extract(path, mode == 4);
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
            if (p.size() == 1)
                launch(4, p.front());
            else if (!p.empty() && confirm(h, L"将 " + to_wstring(p.size()) +
                L" 个压缩包分别解压到各自所在位置的同名文件夹。已有目录将自动编号。", L"分别解压"))
                launch(5, p.front(), vector<fs::path>(p.begin() + 1, p.end()));
            return;
        }
        if (id == 3)
            for (auto& p : choose(h, false))
                add(p);
        if (id == 4)
            add(openFolder(h, {}, L"添加文件夹"));
        if (id == 5) {
            if (browse()) {
                checked.clear();
                for (auto& row : rows)
                    row.selected = 0;
            } else {
                for (auto i = checked.rbegin(); i != checked.rend(); ++i)
                    items.erase(items.begin() + *i);
                checked.clear();
                first = 0;
                if (items.empty())
                    customOutput = false;
                if (!customOutput)
                    output = defaultArchivePath(items, ext);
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
                if (!p.empty()) {
                    output = p.replace_extension(ext);
                    customOutput = true;
                }
            }
        }
        if (id == 10) {
            start();
            return;
        }
        if (id == 15 && !folder.empty())
            return navigate(folder.parent_path());
        if (id == 16 && browse()) {
            action(5);
            return start();
        }
        if (id == 12 || id == 13)
            first = std::clamp(first + (id == 12 ? -7 : 7), 0, std::max(0, count() - 7));
        if (id >= 1000) {
            int i = id - 1000;
            if (i >= count())
                return;
            if (browse()) {
                auto& row = rows[i];
                bool remove = row.selected == row.members.size();
                for (int member : row.members)
                    if (remove)
                        checked.erase(member);
                    else
                        checked.insert(member);
                row.selected = remove ? 0 : row.members.size();
            } else if (!checked.erase(i))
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
        if (!busy && browse()) {
            if ((m == WM_KEYDOWN && a == VK_BACK) || (m == WM_SYSKEYDOWN && a == VK_UP)) {
                action(15);
                return 0;
            }
            if (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK) {
                pressed = {GET_X_LPARAM(b), GET_Y_LPARAM(b)};
                P pt{pressed.x / dpi, pressed.y / dpi};
                int i = at(pt) - 1000;
                if (m == WM_LBUTTONDBLCLK && i >= 0 && i < count() && rows[i].folder && pt.x >= 68) {
                    navigate(rows[i].name);
                    return 0;
                }
            }
            if (down >= 1000 && down - 1000 < count()) {
                int i = down - 1000;
                if (m == WM_MOUSEMOVE && (a & MK_LBUTTON) &&
                    (abs(GET_X_LPARAM(b) - pressed.x) >= GetSystemMetrics(SM_CXDRAG) ||
                     abs(GET_Y_LPARAM(b) - pressed.y) >= GetSystemMetrics(SM_CYDRAG))) {
                    down = 0;
                    ReleaseCapture();
                    start(false, {}, i);
                    return 0;
                }
                if (m == WM_LBUTTONUP && rows[i].folder && pressed.x / dpi >= 68) {
                    down = 0;
                    ReleaseCapture();
                    redraw();
                    return 0;
                }
            }
        }
        if (m == WM_MOUSEWHEEL) {
            first = std::clamp(first - GET_WHEEL_DELTA_WPARAM(a) / WHEEL_DELTA * 3, 0,
                               std::max(0, count() - 7));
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
        if (browse()) {
            if (!busy && !folder.empty())
                button(g, 15, box(22, 68, 112, 38), Icon::Prev, false, L"上一级");
            float left = folder.empty() ? 26.f : 144.f;
            auto label = (source.filename() / folder).wstring();
            if (label.size() > 36)
                label = L"…" + label.substr(label.size() - 35);
            g.text(label, box(left, 68, w - 164 - left, 38), pal.ink, 15, true);
        } else if (!busy) {
            button(g, 3, box(22, 68, 125, 38), Icon::Document, true, L"添加文件");
            button(g, 4, box(154, 68, 135, 38), Icon::Folder, false, L"添加文件夹");
        }
        if (!busy && !checked.empty())
            button(g, 5, box(w - 155, 68, 132, 38), browse() ? Icon::Clear : Icon::Trash, false,
                   browse() ? L"取消选择" : L"移除所选");
        g.fill(box(22, 116, w - 44, 286), pal.panel, 12);
        g.text((browse() ? L"名称" : L"文件与文件夹") + wstring(L"    /    ") + to_wstring(count()) +
                   L" 项",
               box(40, 118, 320, 36), pal.sub, 13, true);
        g.text(L"大小", box(593, 118, 90, 36), pal.sub, 13, true);
        if (!count())
            g.text(!batch.empty() ? L"分别解压到同名文件夹    " + to_wstring(current + 1) +
                                      L" / " + to_wstring(batch.size()) + L"    ·    失败 " + to_wstring(failures)
                   : busy       ? (browse() ? L"正在读取压缩包…" : L"正在准备文件…")
                   : browse() ? L"没有可显示的条目"
                              : L"添加文件或文件夹，或打开已有的 ZIP、7z、RAR 或 ISO 镜像",
                   box(36, 215, w - 72, 70), pal.sub, 15, false, true);
        if (count() > 7) {
            button(g, 12, box(480, 118, 36, 34), Icon::Prev);
            button(g, 13, box(520, 118, 36, 34), Icon::Next);
        }
        for (int i = first; i < std::min(count(), first + 7); i++) {
            auto* entry = browse() ? &rows[i] : nullptr;
            auto& item = items[entry ? entry->members.front() : i];
            bool directory = entry ? entry->folder : item.folder;
            float y = 155 + (i - first) * 34.f;
            auto row = box(31, y, w - 62, 33);
            bool on = entry ? entry->selected != 0 : checked.contains(i);
            if (hot == 1000 + i || on)
                g.fill(row, pal.hover, 6);
            if (!busy)
                buttons.emplace_back(1000 + i, row);
            if (entry) {
                g.fill(box(41, y + 8, 17, 17), on ? pal.accent : pal.line, 4);
                if (on && entry->selected == entry->members.size())
                    g.glyph(Icon::Check, box(42, y + 9, 15, 15), pal.panel);
                else if (on)
                    g.fill(box(45, y + 15, 9, 3), pal.panel);
                else
                    g.fill(box(42, y + 9, 15, 15), pal.panel, 3);
            }
            g.glyph(!entry && on ? Icon::Check
                    : directory  ? Icon::Folder
                                 : Icon::Document,
                    box(entry ? 70.f : 41.f, y + 7, 19, 19), directory || on ? pal.accent : pal.sub);
            g.text(entry ? entry->name.filename().wstring() : item.name.wstring(),
                   box(entry ? 100.f : 70.f, y, entry ? 480.f : 510.f, 33), pal.ink, 14, on);
            g.text(directory ? L"文件夹" : bytes(item.size), box(593, y, 130, 33), pal.sub, 13);
        }
        if (browse() && !busy && !checked.empty())
            button(g, 16, box(w - 160, 410, 138, 34), Icon::Save, false, L"全部解压");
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
