#include "tools.h"
#include "batch.h"
#include <shlobj.h>
#include <shlwapi.h>
extern fs::path dataDir();
#include <commctrl.h>
#include <format>
namespace {
using namespace bili;
wstring sizeText(uint64_t n) {
    if (n < 1048576)
        return std::format(L"{:.1f} KB", double(n) / 1024);
    return std::format(L"{:.1f} MB", double(n) / 1048576);
}
fs::path defaultDownloadFolder() {
    PWSTR value{};
    check(SHGetKnownFolderPath(FOLDERID_Downloads, KF_FLAG_DEFAULT, nullptr, &value));
    Finally release{[&] { CoTaskMemFree(value); }};
    return fs::path(value);
}
struct Downloader final : ToolWindow {
    std::unique_ptr<Window> searchWindow;
    HWND search{};
    fs::path folder, lastFolder;
    Selection picks;
    vector<int> filtered;
    vector<Episode> queue;
    vector<Update> states;
    int first = 0, queueFirst = 0, visibleRows = 6, anchor = -1;
    bool queueView = false, stopping = false, numbered = false;
    float thumbGrab = 0;
    size_t completed = 0, failed = 0;
    uint64_t totalBytes = 0;
    void clearList() {
        info = {};
        picks.selected.clear();
        filtered.clear();
        queue.clear();
        states.clear();
        first = queueFirst = 0;
        anchor = -1;
        queueView = false;
        if (search)
            SetWindowText(search, L"");
        drop();
    }
    void filter() {
        wchar_t term[512]{};
        if (search)
            GetWindowText(search, term, 512);
        filtered.clear();
        for (int i = 0; i < int(info.list.items.size()); ++i)
            if (!term[0] || StrStrIW(info.list.items[i].title.c_str(), term))
                filtered.push_back(i);
        first = 0;
        anchor = -1;
        redraw();
    }
    void toggle(int row, bool range) {
        if (row < 0 || row >= int(filtered.size()))
            return;
        int i = filtered[row];
        bool on = !picks.selected.contains(info.list.items[i].url);
        int from = range && anchor >= 0 ? anchor : row;
        for (int j = std::min(from, row); j <= std::max(from, row); ++j)
            picks.mark(info.list, filtered[j], on);
        anchor = row;
        if (!hasTracks() && on && picks.selected.size() == 1)
            read(i);
        redraw();
    }
    Worker worker;
    Cancel task, validation;
    bool expired = false, offline = false, checking = false;
    Video info;
    bool hasTracks() const { return !info.audio.empty() || !info.video.empty(); }
    Pic qr;
    ComPtr<ID2D1Bitmap> texture;
    wstring user, status;
    enum Mode { Idle, Reading, Login, Downloading } mode = Idle;
    bool mp3 = false;
    int vi = 0, ai = 0;

    void drop() override {
        texture.Reset();
        if (searchWindow)
            searchWindow->reset();
    }
    void cancel() {
        if (task)
            *task = true;
        mode = Idle;
        qr.reset();
        drop();
        EnableWindow(edit, TRUE);
    }
    void hide() override {
        if (mode == Downloading && !confirm(h, L"关闭将取消当前下载。也可以最小化继续下载。", L"取消下载"))
            return;
        cancel();
        if (validation)
            *validation = true;
        clearList();
        if (search)
            ShowWindow(search, SW_HIDE);
        Window::hide();
    }
    void show() {
        bool visible = h && IsWindowVisible(h);
        open(15, L"汽水盒子 · 哔哩哔哩下载", 908, 626);
        if (visible)
            return;
        if (folder.empty()) {
            try {
                folder = readDirectory(dataDir() / L"bili.folder");
            } catch (...) {
            }
            if (folder.empty())
                folder = defaultDownloadFolder();
        }
        field(box(64, 82, 684, 26));
        SendMessage(edit, EM_SETCUEBANNER, TRUE, LPARAM(L"粘贴 B 站分享文案、短链、视频链接或 BV 号"));
        SetFocus(edit);
        SendMessage(edit, EM_SETSEL, 0, -1);
        status = L"粘贴链接后点击“解析”，或按回车";
        validate();
    }
    void validate() {
        if (validation)
            *validation = true;
        checking = true;
        redraw();
        auto current = validation = std::make_shared<std::atomic_bool>();
        worker.run([this, current] {
            if (*current)
                return;
            wstring name;
            bool invalid = false, unknown = false;
            try {
                if (saved()) {
                    name = account(current);
                    invalid = name.empty();
                }
            } catch (...) {
                unknown = true;
            }
            post([this, current, name, invalid, unknown] {
                if (!*current) {
                    checking = false;
                    user = name;
                    expired = invalid;
                    offline = unknown;
                    if (mode == Idle && !name.empty() && !hasTracks())
                        status = L"已登录 · 点击“解析”或按回车";
                    if (mode == Idle && expired)
                        status = L"登录已失效，请重新扫码";
                    if (mode == Idle && offline)
                        status = L"暂时无法验证登录，已保留会话";
                    redraw();
                }
            });
        });
    }
    template <class F> void start(Mode state, wstring message, F job) {
        cancel();
        mode = state;
        status = message;
        EnableWindow(edit, state == Reading);
        auto current = task = std::make_shared<std::atomic_bool>();
        redraw();
        worker.run([this, current, job, state] {
            if (*current && state != Downloading)
                return;
            wstring error;
            try {
                job(current);
                return;
            } catch (const wchar_t* msg) {
                error = msg;
            } catch (...) {
                error = L"操作失败，请检查网络、登录状态和保存位置";
            }
            post([this, current, error] {
                if (!*current) {
                    cancel();
                    status = error;
                    redraw();
                }
            });
        });
    }
    void change() override {
        if (mode == Login || mode == Downloading)
            return;
        cancel();
        clearList();
        status = L"点击“解析”或按回车";
        redraw();
    }
    void read(int choice = -1, int page = 1) {
        if (mode != Idle)
            return;
        auto url = choice >= 0 ? info.list.items.at(choice).url : input();
        auto startPos = url.find_first_not_of(L" \t\r\n");
        if (startPos == wstring::npos) {
            status = L"请先粘贴链接或输入 BV 号";
            SetFocus(edit);
            redraw();
            return;
        }
        url = url.substr(startPos, url.find_last_not_of(L" \t\r\n") - startPos + 1);
        queueView = false;
        start(Reading, L"正在解析视频…", [this, url, choice, page](Cancel current) {
            auto result = resolve(
                url, current,
                [this, current](wstring name) {
                    post([this, current, name] {
                        if (!*current) {
                            expired = name.empty();
                            offline = false;
                            user = name;
                            redraw();
                        }
                    });
                },
                page);
            post([this, current, choice, result = std::move(result), url]() mutable {
                if (*current)
                    return;
                cancel();
                bool initial = info.list.items.empty();
                if (choice >= 0) {
                    result.list = std::move(info.list);
                    result.list.selected = choice;
                } else if (result.list.items.empty()) {
                    result.list.items.push_back({result.title, url});
                    result.list.selected = 0;
                    result.list.label = L"单个视频";
                }
                if (choice < 0 && result.list.selected < 0 && hasTracks()) {
                    info.list = std::move(result.list);
                } else {
                    info = std::move(result);
                    vi = ai = 0;
                    if (initial || info.audio.empty())
                        mp3 = !info.audio.empty() && info.video.empty();
                }
                if (choice < 0) {
                    if (search)
                        SetWindowText(search, L"");
                    filter();
                    auto i = info.list.selected;
                    if (i >= 0) {
                        if (initial && info.restriction.empty())
                            picks.mark(info.list, i, true);
                        first = std::max(0, i - 2);
                    }
                }
                status = !info.restriction.empty() ? info.restriction
                         : expired                 ? L"登录已失效，请重新扫码"
                                                   : L"勾选要下载的视频，可按住 Shift 连选";
                redraw();
            });
        });
    }
    void sign() {
        if (checking)
            return;
        bool clear = !user.empty();
        if (offline) {
            auto choice = popupMenu(h, {{1, L"重新验证"}, {2, L"清除本机登录信息"}}, L"暂时无法验证");
            if (choice == 1)
                validate();
            if (choice != 2)
                return;
            clear = true;
        }
        if (validation)
            *validation = true;
        if (clear && !confirm(h, L"清除此电脑上保存的哔哩哔哩登录信息？", L"退出登录"))
            return;
        clearList();
        start(Login, clear ? L"正在退出登录…" : L"正在获取登录二维码…", [this, clear](Cancel current) {
            wstring name;
            if (clear)
                logout();
            else {
                login(current, [this, current](Pic image, wstring message) {
                    post([this, current, image, message] {
                        if (!*current) {
                            qr = image;
                            status = message;
                            redraw();
                        }
                    });
                });
                name = L"已扫码";
            }
            post([this, current, name] {
                if (!*current) {
                    cancel();
                    user = name;
                    expired = offline = false;
                    validate();
                    change();
                    status = name.empty() ? L"已退出登录" : L"扫码完成，正在验证登录";
                    redraw();
                }
            });
        });
    }
    uint64_t estimate() const {
        return (info.audio.empty() ? 0 : info.audio[ai].bytes) +
               (mp3 || info.video.empty() ? 0 : info.video[vi].bytes);
    }
    void chooseFolder() {
        auto next = openFolder(h, folder, L"选择固定下载目录");
        if (next.empty())
            return;
        try {
            storeDirectory(dataDir() / L"bili.folder", next);
            folder = next;
            status = L"已记住下载目录";
        } catch (...) {
            status = L"无法保存下载目录，请重试";
        }
    }
    const fs::path& displayedFolder() const { return queueView ? lastFolder : folder; }
    void reveal() {
        const auto path = displayedFolder();
        std::error_code error;
        if (!path.is_absolute() || !fs::is_directory(path, error)) {
            status = L"目录不可用，请更改下载位置";
            return;
        }
        // Open the folder itself. Selecting it in its parent can land on the virtual desktop.
        SHELLEXECUTEINFOW open{sizeof(open)};
        open.hwnd = h;
        open.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
        open.lpVerb = L"open";
        open.lpFile = path.c_str();
        open.nShow = SW_SHOWNORMAL;
        if (!ShellExecuteExW(&open))
            status = L"无法打开下载目录";
    }
    void progress(size_t i, Update next) {
        auto& row = states.at(i);
        if (next.stage == Stage::Resolving)
            queueFirst = std::max(0, int(i) - 1);
        row = std::move(next);
        if (row.stage == Stage::Complete) {
            ++completed;
            totalBytes += row.bytes;
            picks.selected.erase(queue[i].choice.url);
        }
        if (row.stage == Stage::Failed)
            ++failed;
        if (!stopping) {
            status = std::format(L"第 {} / {} 项    {}", i + 1, queue.size(), row.detail);
            if (row.stage == Stage::Receiving)
                status += L"    已下载 " + sizeText(row.bytes);
        }
        redraw();
    }
    void finishBatch() {
        for (auto& row : states)
            if (row.stage != Stage::Complete && row.stage != Stage::Failed)
                row = {Stage::Cancelled, L"已取消"};
        cancel();
        status = std::format(L"{}完成 {} 项    失败 {} 项    共 {}", stopping ? L"已停止 · " : L"",
                             completed, failed, sizeText(totalBytes));
        stopping = false;
        redraw();
    }
    void save(bool as = false, bool retry = false) {
        Batch batch;
        if (retry) {
            for (size_t i = 0; i < queue.size(); ++i)
                if (states[i].stage == Stage::Failed || states[i].stage == Stage::Cancelled)
                    batch.items.push_back(queue[i]);
        } else
            batch.items = picks.ordered();
        if (batch.items.empty()) {
            status = L"请先勾选要下载的视频";
            return;
        }
        if (!retry)
            numbered = batch.items.size() > 1;
        batch.numbered = numbered;
        batch.directory = retry ? lastFolder : folder;
        batch.audioOnly = mp3;
        if (!info.video.empty())
            batch.videoQuality = info.video.at(vi).quality;
        if (!info.audio.empty())
            batch.audioQuality = info.audio.at(ai).quality;
        if (as) {
            if (batch.items.size() != 1)
                return;
            batch.explicitFile = saveMediaAs(h, mp3, batch.items.front().choice.title);
            if (batch.explicitFile.empty())
                return;
            batch.directory = batch.explicitFile.parent_path();
        }
        lastFolder = batch.directory;
        queue = batch.items;
        states.assign(queue.size(), {});
        queueView = true;
        stopping = false;
        queueFirst = 0;
        completed = failed = totalBytes = 0;
        start(Downloading, L"正在准备下载…", [this, batch = std::move(batch)](Cancel current) {
            runBatch(batch, current, [this, current](size_t i, Update event) {
                post([this, current, i, event = std::move(event)] {
                    if (task == current && mode == Downloading)
                        progress(i, event);
                });
            });
            post([this, current] {
                if (task == current && mode == Downloading)
                    finishBatch();
            });
        });
    }
    void action(int id) override {
        ToolWindow::action(id);
        if (id == 11) {
            reveal();
            return;
        }
        if (id == 7) {
            if (mode == Downloading) {
                stopping = true;
                *task = true;
                status = L"正在停止，已完成的文件会保留";
            } else {
                bool wasLogin = mode == Login;
                cancel();
                if (wasLogin)
                    validate();
                status = L"已取消";
            }
            redraw();
            return;
        }
        if (mode == Downloading || mode == Login)
            return;
        if (id == 1) {
            sign();
            return;
        }
        if (id == 2) {
            read();
            return;
        }
        if (id == 10) {
            chooseFolder();
            return;
        }
        if (mode != Idle)
            return;
        if (id == 12) {
            queueView = !queueView;
            return;
        }
        if (id == 13) {
            save(false, true);
            return;
        }
        if (id == 8 || id == 9) {
            save(id == 9);
            return;
        }
        if (id == 5 || id == 6) {
            if (id == 6 && info.audio.empty() && !info.video.empty()) {
                status = L"该视频没有音轨，无法导出 MP3";
                return;
            }
            mp3 = id == 6;
            return;
        }
        if (id == 3 || id == 4) {
            auto& tracks = id == 3 ? info.video : info.audio;
            int& i = id == 3 ? vi : ai;
            vector<Option> items;
            for (int j = 0; j < int(tracks.size()); j++)
                items.push_back({j + 1, tracks[j].label, 0, {}, i == j});
            auto choice = popupMenu(h, items, id == 3 ? L"视频清晰度" : L"源音频码率");
            if (choice)
                i = choice - 1;
            return;
        }
        if (id == 14 || id == 15) {
            for (int i : filtered)
                picks.mark(info.list, i, id == 14 || !picks.selected.contains(info.list.items[i].url));
            anchor = -1;
            if (!hasTracks() && !picks.selected.empty() && !filtered.empty()) {
                for (int i : filtered)
                    if (picks.selected.contains(info.list.items[i].url)) {
                        read(i);
                        break;
                    }
            }
        }
        if (id == 16) {
            picks.selected.clear();
            anchor = -1;
        }
        if (id == 17 && info.list.page > 1)
            read(-1, info.list.page - 1);
        if (id == 18 && info.list.page < info.list.pages)
            read(-1, info.list.page + 1);
        if (id >= 100 && id < 200)
            toggle(first + id - 100, GetKeyState(VK_SHIFT) < 0);
        if (id >= 200 && id < 300 && first + id - 200 >= 0 && first + id - 200 < int(filtered.size()))
            read(filtered[first + id - 200]);
    }
    bool key(UINT k) override {
        if (k == VK_ESCAPE)
            hide();
        else if (k == VK_PRIOR || k == VK_NEXT)
            scrollBy(k == VK_NEXT ? visibleRows : -visibleRows);
        else if (k == VK_RETURN) {
            if (GetFocus() == search) {
                if (!filtered.empty() && mode == Idle)
                    toggle(first, false);
            } else
                read();
        } else if (k == 'F' && GetKeyState(VK_CONTROL) < 0 && search && IsWindowVisible(search))
            SetFocus(search);
        else if (k == VK_TAB && search && IsWindowVisible(search))
            SetFocus(GetFocus() == search ? edit : search);
        else
            return false;
        return true;
    }
    const wchar_t* hint(int id) const override {
        if (id >= 300 && id < 307 && queueFirst + id - 300 < int(states.size())) {
            auto i = queueFirst + id - 300;
            return states[i].stage == Stage::Failed ? states[i].detail.c_str()
                                                    : queue[i].choice.title.c_str();
        }
        if (id >= 200 && id < 300)
            return L"查看该集封面与可用清晰度";
        if (id >= 100 && id < 200 && first + id - 100 >= 0 && first + id - 100 < int(filtered.size()))
            return info.list.items[filtered[first + id - 100]].title.c_str();
        if (id == 9)
            return L"仅本次更改名称或保存位置";
        if (id == 14)
            return L"选中本页所有搜索结果";
        if (id == 16)
            return L"清空所有页面的勾选";
        if (id == 11)
            return L"在资源管理器中打开目录";
        return nullptr;
    }
    int maxOffset() const {
        return std::max(0, int(queueView ? queue.size() : filtered.size()) - visibleRows);
    }
    void scrollBy(int step) {
        auto& pos = queueView ? queueFirst : first;
        pos = std::clamp(pos + step, 0, maxOffset());
        dismissTooltip();
        redraw();
    }
    void dragScroll(float y, bool begin) {
        int limit = maxOffset();
        if (!limit)
            return;
        auto& pos = queueView ? queueFirst : first;
        const float length = visibleRows * (queueView ? 41.f : 37.f);
        auto thumb = std::max(18.f, length * visibleRows / (limit + visibleRows));
        float track = length - thumb;
        y -= queueView ? 195.f : 227.f;
        if (begin) {
            auto d = y - track * pos / limit;
            thumbGrab = d >= 0 && d <= thumb ? d : thumb / 2;
        }
        pos = int(std::lround(std::clamp((y - thumbGrab) / track, 0.f, 1.f) * limit));
        redraw();
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_LBUTTONDOWN && at({GET_X_LPARAM(b) / dpi, GET_Y_LPARAM(b) / dpi}) == 20) {
            down = 20;
            SetCapture(h);
            dragScroll(GET_Y_LPARAM(b) / dpi, true);
            return 0;
        }
        if (m == WM_MOUSEMOVE && down == 20) {
            dragScroll(GET_Y_LPARAM(b) / dpi, false);
            return 0;
        }
        if (m == WM_COMMAND && search && HWND(b) == search && HIWORD(a) == EN_CHANGE) {
            filter();
            return 0;
        }
        if (m == WM_MOUSEWHEEL) {
            scrollBy(GET_WHEEL_DELTA_WPARAM(a) > 0 ? -3 : 3);
            return 0;
        }
        if ((m == WM_THEMECHANGED || m == WM_SETTINGCHANGE) && searchWindow)
            searchWindow->setTheme();
        return ToolWindow::event(m, a, b);
    }
    void drawPreview(Canvas& g) {
        g.fill(box(22, 134, 312, 358), pal.panel, 14);
        auto r = box(38, 150, 280, 128);
        g.fill(r, pal.bg, 9);
        if (auto image = info.cover) {
            float scale = std::min(width(r) / image->w, height(r) / image->h);
            g.bitmap(*image, texture,
                     box(178 - image->w * scale / 2, 214 - image->h * scale / 2, image->w * scale,
                         image->h * scale));
        } else {
            g.glyph(Icon::Picture, box(156, 172, 44, 42), pal.accent, 32);
            g.text(info.title.empty() ? L"视频预览" : L"暂无封面", box(38, 220, 280, 26), pal.sub, 13,
                   false, true);
        }
        if (info.seconds) {
            auto duration = std::format(L"{}:{:02}", info.seconds / 60, info.seconds % 60);
            g.fill(box(244, 246, 66, 24), 0x111727, 6, .84f);
            g.text(duration, box(244, 246, 66, 24), 0xffffff, 12, true, true);
        }
        auto title = info.title.empty()
                         ? (info.list.items.empty() ? L"点击“解析”查看视频" : L"点击列表右侧查看视频")
                         : info.title;
        g.text(title, box(38, 286, 280, 46), pal.ink, 15, true, false, true);
        g.text(info.author.empty() ? L"普通视频、合集、番剧与空间投稿" : info.author, box(38, 332, 158, 23),
               pal.sub, 12);
        if (mp3 ? !info.audio.empty() : !info.video.empty())
            g.text(L"约 " + sizeText(mp3 ? uint64_t(info.seconds) * 24000 : estimate()),
                   box(198, 332, 121, 23), pal.accent, 13, true, true);
        g.line({38, 365}, {318, 365}, pal.line);
        g.text(L"导出格式", box(38, 376, 76, 38), pal.sub, 13);
        g.fill(box(122, 376, 196, 38), pal.bg, 8);
        button(g, 5, box(124, 378, 95, 34), 0, !mp3, L"MP4 视频");
        button(g, 6, box(221, 378, 95, 34), 0, mp3, L"MP3 音频");
        g.text(mp3 ? L"输出码率" : L"视频清晰度", box(38, 419, 130, 22), pal.sub, 12);
        g.text(L"源音频", box(184, 419, 130, 22), pal.sub, 12);
        auto track = [&](int id, float x, const wstring& label, bool enabled) {
            auto rect = box(x, 444, 134, 34);
            g.fill(rect, enabled && hot == id ? pal.hover : pal.bg, 7);
            g.text(label, box(x + 10, 444, enabled ? 96.f : 115.f, 34), pal.ink, 13, true);
            if (enabled) {
                g.glyph(Icon::Next, box(x + 105, 444, 24, 34), pal.sub, 16);
                if (mode == Idle && !queueView)
                    buttons.emplace_back(id, rect);
            }
        };
        track(3, 38,
              mp3                  ? L"192 kbps"
              : info.video.empty() ? L"最高可用"
                                   : info.video[vi].label,
              !mp3 && !info.video.empty());
        track(4, 184,
              info.audio.empty() ? (info.video.empty() ? L"最高可用" : L"无音轨") : info.audio[ai].label,
              !info.audio.empty());
    }
    void scrollBar(Canvas& g, int count, int offset, float top, float rowHeight) {
        if (count <= visibleRows)
            return;
        float heightPx = visibleRows * rowHeight, thumb = std::max(18.f, heightPx * visibleRows / count);
        buttons.emplace_back(20, box(w - 38, top, 15, heightPx));
        g.fill(box(w - 33, top + (heightPx - thumb) * offset / (count - visibleRows), 5, thumb),
               hot == 20 || down == 20 ? pal.accent : pal.sub, 2.5f, .7f);
    }
    void drawList(Canvas& g) {
        bool idle = mode == Idle;
        auto& list = info.list;
        auto count = int(filtered.size());
        g.text(list.label.empty() ? L"视频选集" : list.label, box(368, 144, w - 612, 35), pal.ink, 16,
               true);
        if (!queue.empty() && idle)
            button(g, 12, box(w - 147, 144, 108, 32), Icon::History, true, L"下载记录");
        g.text(L"已选 " + to_wstring(picks.selected.size()) + L" 项", box(w - 240, 144, 92, 35), pal.accent,
               13, true, true);
        if (list.items.empty()) {
            g.glyph(Icon::Grid, box((w + 324) / 2 - 22, 240, 44, 44), pal.accent, 34);
            g.text(mode == Reading ? L"正在解析链接…" : L"解析后在这里勾选视频", box(360, 291, w - 394, 34),
                   pal.ink, 16, true, true);
            g.text(L"可搜索、跨页多选，也可以按住 Shift 连选", box(360, 326, w - 394, 28), pal.sub, 13,
                   false, true);
            return;
        }
        auto fieldRect = box(366, 185, w - 615, 34);
        g.stroke(fieldRect, GetFocus() == search ? pal.accent : pal.line, 8);
        g.glyph(Icon::Search, box(370, 185, 30, 34), pal.sub, 17);
        bool fresh = !search;
        placeField(searchWindow, search, box(402, 190, w - 664, 24), 13);
        if (fresh)
            SendMessage(search, EM_SETCUEBANNER, TRUE, LPARAM(L"搜索本页标题"));
        if (idle) {
            button(g, 14, box(w - 245, 185, 85, 34), 0, false, list.pages > 1 ? L"全选本页" : L"全选");
            button(g, 15, box(w - 159, 185, 55, 34), 0, false, L"反选");
            button(g, 16, box(w - 103, 185, 66, 34), 0, false, L"清空");
        }
        visibleRows = 6;
        first = std::clamp(first, 0, std::max(0, count - visibleRows));
        if (!count)
            g.text(L"没有匹配的标题", box(368, 274, w - 408, 60), pal.sub, 14, false, true);
        for (int row = 0; row < visibleRows && first + row < count; ++row) {
            int i = filtered[first + row];
            auto& item = list.items[i];
            bool checked = picks.selected.contains(item.url);
            float y = 227 + row * 37.f;
            auto area = box(362, y, w - 401, 35);
            if (hot == 100 + row || hot == 200 + row || checked)
                g.fill(area, checked ? pal.soft : pal.hover, 7);
            auto square = box(372, y + 9, 17, 17);
            if (checked) {
                g.fill(square, pal.accent, 4);
                g.glyph(Icon::Check, square, pal.panel, 15);
            } else
                g.stroke(square, pal.sub, 4);
            g.text(to_wstring((list.page - 1) * 30 + i + 1), box(394, y, 48, 35), pal.sub, 12, false, true);
            g.text(item.title, box(445, y, w - 534, 35), pal.ink, 13, i == list.selected);
            if (idle) {
                buttons.emplace_back(100 + row, box(362, y, w - 442, 35));
                button(g, 200 + row, box(w - 78, y, 36, 35), Icon::Picture, i == list.selected);
            }
        }
        scrollBar(g, count, first, 227, 37);
        g.line({366, 452}, {w - 38, 452}, pal.line);
        g.text(std::format(L"{} 条  ·  可拖动滚动条", count), box(369, 454, 156, 34), pal.sub, 12);
        if (list.pages > 1) {
            g.text(std::format(L"第 {} / {} 页", list.page, list.pages), box(w - 250, 454, 120, 34),
                   pal.sub, 13, false, true);
            if (idle && list.page > 1)
                button(g, 17, box(w - 122, 454, 36, 34), Icon::Prev);
            if (idle && list.page < list.pages)
                button(g, 18, box(w - 77, 454, 36, 34), Icon::Next);
        } else
            g.text(L"右侧图片按钮可切换预览", box(w - 221, 454, 182, 34), pal.sub, 12, false, true);
    }
    void drawQueue(Canvas& g) {
        g.text(std::format(L"下载队列    {} / {}", completed + failed, queue.size()),
               box(368, 143, 245, 40), pal.ink, 16, true);
        g.text(std::format(L"成功 {}    失败 {}", completed, failed), box(w - 214, 143, 172, 40), pal.sub,
               13, true, true);
        g.line({366, 188}, {w - 38, 188}, pal.line);
        visibleRows = 7;
        queueFirst = std::clamp(queueFirst, 0, std::max(0, int(queue.size()) - visibleRows));
        for (int row = 0; row < visibleRows && row + queueFirst < int(queue.size()); ++row) {
            int i = row + queueFirst;
            auto& s = states[i];
            float y = 195 + row * 41.f;
            buttons.emplace_back(300 + row, box(366, y, w - 412, 36));
            auto color = s.stage == Stage::Failed     ? (pal.bg == day.bg ? 0xbf3949u : 0xff93a3u)
                         : s.stage == Stage::Complete ? (pal.bg == day.bg ? 0x137956u : 0x74dbb2u)
                                                      : pal.accent;
            g.text(to_wstring(queue[i].number), box(364, y, 50, 33), pal.sub, 12, false, true);
            g.text(queue[i].choice.title, box(419, y, w - 636, 33), pal.ink, 13);
            g.text(s.detail.empty() ? L"等待中" : s.detail, box(w - 210, y, 166, 33),
                   s.stage == Stage::Waiting ? pal.sub : color, 12, true, true);
            g.fill(box(419, y + 34, w - 465, 3), pal.bg, 1);
            if (s.fraction > 0)
                g.fill(box(419, y + 34, (w - 465) * s.fraction, 3), color, 1);
        }
        scrollBar(g, int(queue.size()), queueFirst, 195, 41);
    }
    void paint(Canvas& g) override {
        header(g, Icon::Download, L"哔哩哔哩下载");
        g.text(L"仅下载自有或获准下载的内容，禁止商用", box(216, 0, w - 506, 58), pal.sub, 13);
        bool busy = mode == Login || mode == Downloading;
        if (!busy)
            button(g, 1, box(w - 282, 11, 178, 36), 0, true,
                   checking       ? L"正在验证登录…"
                   : offline      ? L"暂时无法验证"
                   : expired      ? L"已失效 · 重新扫码"
                   : user.empty() ? L"扫码登录"
                                  : user.substr(0, 8) + L" · 退出");
        g.fill(box(22, 73, w - 152, 44), pal.panel, 10);
        g.stroke(box(22, 73, w - 152, 44), GetFocus() == edit ? pal.accent : pal.line, 10);
        g.glyph(Icon::Web, box(28, 73, 34, 44), pal.sub);
        field(box(64, 82, w - 206, 26));
        if (!busy)
            button(g, 2, box(w - 118, 73, 96, 44), Icon::Search, false,
                   mode == Reading ? L"解析中" : L"解析", true);
        if (search && (queueView || mode == Login || info.list.items.empty()))
            ShowWindow(search, SW_HIDE);
        if (mode == Login) {
            g.fill(box(22, 134, w - 44, 358), pal.panel, 14);
            g.text(status, box(30, 151, w - 60, 42), pal.ink, 17, true, true);
            if (qr) {
                if (!texture)
                    check(g.t->CreateBitmap(SizeU(qr->w, qr->h), qr->data.data(), qr->w * 4,
                                            BitmapProperties(PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                                                         D2D1_ALPHA_MODE_PREMULTIPLIED)),
                                            &texture));
                float len = std::floor(264 * dpi / qr->w) * qr->w / dpi;
                g.t->DrawBitmap(texture.Get(), box((w - len) / 2, 329 - len / 2, len, len), 1,
                                D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
            }
        } else {
            drawPreview(g);
            g.fill(box(350, 134, w - 372, 358), pal.panel, 14);
            if (queueView)
                drawQueue(g);
            else
                drawList(g);
        }
        g.fill(box(22, 506, w - 44, 48), pal.panel, 10);
        g.glyph(Icon::Folder, box(32, 506, 34, 48), pal.accent);
        g.text(queueView ? L"本次目录" : L"固定目录", box(70, 506, 72, 48), pal.ink, 13, true);
        g.text(displayedFolder().wstring(), box(145, 506, w - 395, 48), pal.sub, 13);
        if (!busy && !queueView)
            button(g, 10, box(w - 234, 513, 80, 34), 0, false, L"更改");
        button(g, 11, box(w - 150, 513, 114, 34), Icon::Open, true, L"打开目录");
        g.text(status, box(25, 565, w - 355, 46), pal.sub, 13, false, false, true);
        if (busy)
            button(g, 7, box(w - 176, 567, 154, 42), 0, true,
                   mode == Login ? L"取消登录"
                   : stopping    ? L"正在停止…"
                                 : L"停止下载");
        else if (mode == Reading)
            button(g, 7, box(w - 176, 567, 154, 42), 0, true, L"取消解析");
        else if (queueView) {
            if (completed < queue.size())
                button(g, 13, box(w - 310, 567, 126, 42), Icon::Refresh, true, L"重试未完成");
            button(g, 12, box(w - 174, 567, 152, 42), Icon::Grid, false, L"返回选集", true);
        } else if (!picks.selected.empty()) {
            if (picks.selected.size() == 1)
                button(g, 9, box(w - 293, 567, 101, 42), 0, false, L"另存为");
            button(g, 8, box(w - 182, 567, 160, 42), Icon::Download, false,
                   std::format(L"下载 {} 项", picks.selected.size()), true);
        } else {
            g.fill(box(w - 182, 567, 160, 42), pal.hover, 8);
            g.text(L"请选择视频", box(w - 182, 567, 160, 42), pal.sub, 13, true, true);
        }
    }
} downloader;
} // namespace
void showBili() {
    downloader.show();
}
void stopBili() {
    if (downloader.h)
        downloader.cancel();
    if (downloader.validation)
        *downloader.validation = true;
    downloader.worker.finish();
    downloader.searchWindow.reset();
    downloader.dispose();
}
