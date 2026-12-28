#include "tools.h"
#include "git.h"
#include <commctrl.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <cmath>
#include <fstream>
#include <map>
#include <set>
extern fs::path dataDir();
namespace gitbox {
struct RemotePanel;
struct RemoteInfo {
    vector<Remote> items;
    wstring lfs;
    bool loading{}, failed{};
    ULONGLONG loaded{};
    std::weak_ptr<RemotePanel> viewer;
};
struct RemotePanel final : Panel {
    bool autoPull = false;
    std::shared_ptr<RemoteInfo> data;
    Job reload;
    int top = 0, offset = 0;
    wstring note = L"Shift + 滚轮查看长地址";
    void action(int id) override {
        if (id == 5 && !data->loading) {
            top = offset = 0;
            reload();
            redraw();
            return;
        }
        if (id == 1) {
            hide();
            return;
        }
        if (id == 2) {
            autoPull = !autoPull;
            redraw();
            return;
        }
        if (id == 4) {
            end(2);
            return;
        }
        if (id == 3) {
            end(1);
            return;
        }
        if (id >= 100 && id - 100 < int(data->items.size())) {
            auto& s = data->items[id - 100].url;
            note = publish(h, CF_UNICODETEXT, s.c_str(), (s.size() + 1) * sizeof(wchar_t)) ? L"已复制地址"
                                                                                           : L"复制失败";
            redraw();
        }
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_MOUSEWHEEL) {
            int delta = GET_WHEEL_DELTA_WPARAM(a) > 0 ? -1 : 1;
            if (GetKeyState(VK_SHIFT) < 0)
                offset = std::max(0, offset + delta * 10);
            else
                top = std::clamp(top + delta, 0, std::max(0, int(data->items.size()) - 7));
            redraw();
            return 0;
        }
        return Panel::event(m, a, b);
    }
    void paint(Canvas& g) override {
        g.fill(box(0, 0, w, v), pal.bg);
        g.fill(box(0, 0, w, 54), pal.panel);
        g.text(L"仓库设置   /   远程仓库", box(22, 0, w - 80, 54), pal.ink, 17, true);
        button(g, 1, box(w - 48, 8, 38, 38), Icon::Close);
        g.text(L"名称", box(22, 56, 110, 34), pal.sub, 13);
        g.text(L"用途", box(135, 56, 60, 34), pal.sub, 13);
        g.text(L"远程地址", box(195, 56, 180, 34), pal.sub, 13);
        if (!data->loading)
            button(g, 5, box(w - 156, 9, 100, 36), Icon::Refresh, false, L"刷新");
        else
            g.text(L"读取中…", box(w - 154, 9, 98, 36), pal.sub, 13, false, true);
        if (data->items.empty())
            g.text(data->loading  ? L"正在读取仓库配置…"
                   : data->failed ? L"读取失败，请点击刷新重试"
                                  : L"此仓库尚未配置远程地址",
                   box(0, 150, w, 60), pal.sub, 15, false, true);
        for (int i = top; i < std::min(top + 7, int(data->items.size())); ++i) {
            float y = 92 + (i - top) * 38.f;
            auto& r = data->items[i];
            g.fill(box(12, y, w - 24, 36), pal.panel, 6);
            g.text(r.name, box(22, y, 108, 36), pal.ink, 13, true);
            g.text(r.push ? L"推送" : L"获取", box(135, y, 60, 36), pal.sub, 13);
            g.text(r.url.substr(std::min(size_t(offset), r.url.size())), box(195, y, w - 261, 36), pal.ink,
                   13);
            button(g, 100 + i, box(w - 56, y + 2, 36, 32), Icon::Copy);
        }
        g.text(data->lfs, box(22, v - 143, w - 44, 34), pal.ink, 13, true);
        button(g, 2, box(16, v - 103, 180, 38), autoPull ? Icon::Check : Icon::Rectangle, autoPull,
               L"自动拉取当前仓库");
        g.text(L"打开或切换到此仓库时，仅快进拉取当前分支。未跟踪远程分支时仅获取。",
               box(210, v - 103, w - 224, 38), pal.sub, 13);
        g.text(data->failed ? L"刷新失败，请重试" : note, box(20, v - 54, w - 340, 44), pal.sub, 13);
        button(g, 4, box(w - 304, v - 51, 174, 36), Icon::Trash, false, L"还原并清理仓库");
        button(g, 3, box(w - 118, v - 51, 96, 36), 0, false, L"确定", true);
    }
};
struct CleanupPanel final : Panel {
    Args rows;
    wstring path, head;
    int top = 0, offset = 0;
    bool acknowledged = false;
    int capacity() const { return std::max(1, int((v - 246) / 24)); }
    void action(int id) override {
        if (id == 1)
            hide();
        if (id == 2) {
            acknowledged = !acknowledged;
            redraw();
        }
        if (id == 3 && acknowledged)
            end(1);
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_MOUSEWHEEL) {
            int delta = GET_WHEEL_DELTA_WPARAM(a) > 0 ? -1 : 1;
            if (GetKeyState(VK_SHIFT) < 0)
                offset = std::max(0, offset + delta * 10);
            else
                top = std::clamp(top + delta * 3, 0, std::max(0, int(rows.size()) - capacity()));
            redraw();
            return 0;
        }
        return Panel::event(m, a, b);
    }
    void paint(Canvas& g) override {
        g.fill(box(0, 0, w, v), pal.bg);
        g.text(L"还原并清理仓库  ·  HEAD " + head.substr(0, 12), box(20, 8, w - 82, 34), pal.ink, 17, true);
        button(g, 1, box(w - 50, 6, 40, 38), Icon::Close);
        g.text(path.substr(std::min(size_t(offset), path.size())), box(20, 45, w - 40, 26), pal.sub, 13);
        g.text(L"丢弃暂存和未暂存的修改，恢复当前本地提交。保留提交历史和已登记的子模块。",
               box(20, 77, w - 40, 24), pal.ink, 13);
        g.text(L"永久删除所有未跟踪内容，包括忽略文件、.env、目录及其中的独立仓库。不经过回收站。",
               box(20, 102, w - 40, 25), 0xe86859, 13, true);
        g.text(L"预览  ·  " + to_wstring(rows.size()) +
                   L" 项    目录包含全部内容    Shift + 滚轮查看长路径",
               box(20, 130, w - 40, 24), pal.sub, 12);
        g.fill(box(16, 158, w - 32, v - 229), pal.panel, 7);
        for (int i = top; i < std::min(int(rows.size()), top + capacity()); ++i)
            g.text(rows[i].substr(std::min(size_t(offset), rows[i].size())),
                   box(26, 164 + (i - top) * 24.f, w - 52, 24), pal.ink, 13);
        button(g, 2, box(16, v - 55, 282, 38), acknowledged ? Icon::Check : Icon::Rectangle, acknowledged,
               L"我确认丢弃修改并永久删除上述内容");
        button(g, 1, box(w - 256, v - 55, 86, 38), 0, false, L"取消");
        auto r = box(w - 160, v - 55, 144, 38);
        if (acknowledged)
            button(g, 3, r, Icon::Trash, false, L"还原并清理", true);
        else
            g.text(L"还原并清理", r, pal.sub, 13, true, true);
    }
};
struct BranchInput final : Panel {
    wstring title, value;
    void action(int id) override {
        if (id == 1) {
            value = input();
            if (value.empty() || value.starts_with(L"-"))
                return;
        }
        end(id);
    }
    bool key(UINT k) override {
        if (k == VK_RETURN) {
            action(1);
            return true;
        }
        if (k == VK_ESCAPE) {
            hide();
            return true;
        }
        return false;
    }
    void paint(Canvas& g) override {
        g.fill(box(0, 0, w, v), pal.bg);
        g.text(title, box(20, 0, w - 40, 54), pal.ink, 16, true);
        g.fill(box(20, 60, w - 40, 40), pal.panel, 7);
        bool init = !edit;
        field(box(28, 64, w - 56, 32));
        if (init) {
            SetWindowText(edit, value.c_str());
            SetFocus(edit);
        }
        button(g, 2, box(w - 210, 120, 90, 36), 0, false, L"取消");
        button(g, 1, box(w - 110, 120, 90, 36), 0, false, L"确定", true);
    }
};
enum class View { Home, Clone, History, Work };
static bool storeFailure(const wstring& error) {
    return error.contains(L"Unable to persist credentials") && error.contains(L"wincredman");
}

template <class Run>
bool runTransfer(const Args& args, const std::atomic_bool& cancel, Run run) {
    try {
        run(args);
        return false;
    } catch (const wstring& first) {
        if (args.front() != L"fetch" || cancel || !storeFailure(first))
            throw;
        Args retry{L"-c", L"credential.interactive=false"};
        retry.insert(retry.end(), args.begin(), args.end());
        try {
            run(retry);
            return true;
        } catch (const wstring& second) {
            throw first + L"\n\n重试获取失败\n" + second;
        }
    }
}

static bool pushMatches(Client& client, const fs::path& p, const Args& args) {
    if (args.size() != 6 || args.front() != L"push" || args[3] != L"--" || client.cancel)
        return false;
    const auto& remote = args[4];
    auto colon = args.back().find(L':');
    if (colon == wstring::npos)
        return false;
    auto local = args.back().substr(0, colon), target = args.back().substr(colon + 1);
    if (!local.starts_with(L"refs/heads/") || !target.starts_with(L"refs/heads/"))
        return false;
    try {
        auto url = client.run(p, {L"remote", L"get-url", L"--all", L"--", remote});
        if (url.empty() || url.find(L'\n') != url.size() - 1 ||
            url != client.run(p, {L"remote", L"get-url", L"--push", L"--all", L"--", remote}))
            return false;
        auto refs = client.run(p, {L"-c", L"credential.interactive=false", L"ls-remote", L"--refs",
                                   L"--", remote, target});
        auto hash = client.run(p, {L"rev-parse", L"--verify", local});
        return !hash.empty() && hash.back() == L'\n' &&
               refs == hash.substr(0, hash.size() - 1) + L"\t" + target + L"\n";
    } catch (...) {
        return false;
    }
}

struct SyncIssue {
    wstring summary, details;
    bool fetch;
};

struct Browser final : ToolWindow {
    Client git;
    // One Git command at a time, including local reads requested during a transfer.
    Worker worker;
    Client settingsClient;
    Worker settingsWorker;
    std::map<fs::path, std::shared_ptr<RemoteInfo>> settingsCache;
    void readSettings(const fs::path& path, const std::shared_ptr<RemoteInfo>& data) {
        if (data->loading)
            return;
        data->loading = true;
        data->failed = false;
        settingsWorker.run([this, path, data] {
            vector<Remote> items;
            wstring lfs;
            bool ok = false;
            try {
                items = settingsClient.remotes(path);
                lfs = settingsClient.lfsStatus(path);
                ok = true;
            } catch (...) {
            }
            post([data, items = std::move(items), lfs = std::move(lfs), ok]() mutable {
                data->loading = false;
                data->failed = !ok;
                if (ok) {
                    data->items = std::move(items);
                    data->lfs = std::move(lfs);
                    data->loaded = GetTickCount64();
                }
                if (auto panel = data->viewer.lock()) {
                    panel->top = std::min(panel->top, std::max(0, int(data->items.size()) - 7));
                    panel->redraw();
                }
            });
        });
    }
    void settings() {
        const auto path = root;
        auto& entry = settingsCache[path];
        if (!entry)
            entry = std::make_shared<RemoteInfo>();
        auto panel = std::make_shared<RemotePanel>();
        panel->data = entry;
        entry->viewer = panel;
        panel->reload = [this, path, data = entry] { readSettings(path, data); };
        if (!entry->loaded || entry->failed || GetTickCount64() - entry->loaded > 60000)
            panel->reload();
        panel->autoPull = autoPullRoots.contains(path);
        int choice = panel->run(h, L"仓库设置", 780, 510);
        if (choice == 2 && root == path)
            previewCleanup();
        if (choice == 1 && panel->autoPull != autoPullRoots.contains(path)) {
            if (panel->autoPull)
                autoPullRoots.insert(path);
            else
                autoPullRoots.erase(path);
            save();
        }
    }
    static constexpr UINT_PTR syncTimer = 715;
    static int syncButton(const wstring& command) {
        return command == L"fetch" ? 13 : command == L"pull" ? 14 : command == L"push" ? 15 : 0;
    }
    struct Transfer {
        int button = 0;
        Client client;
        wstring label, progress;
    };
    std::shared_ptr<Transfer> transfer;
    std::map<fs::path, SyncIssue> networkErrors;
    // A network completion must not replace a selection while its diff is loading.
    fs::path pendingFolder;
    bool pendingRefresh = false;
    bool syncing() const { return bool(transfer); }
    bool syncDisabled() const { return busy || syncing(); }
    void sync(Args args, wstring label) {
        if (syncDisabled())
            return;
        auto task = std::make_shared<Transfer>();
        task->label = root.filename().wstring() + L" · " + label;
        task->button = syncButton(args.front());
        transfer = task;
        SetTimer(h, syncTimer, 75, nullptr);
        networkErrors.erase(root);
        redraw();
        worker.run([this, p = root, task, args = std::move(args)] {
            task->client.progress = [this, weak = std::weak_ptr(task)](wstring text) {
                post([this, weak, text = std::move(text)] {
                    if (!transfer || transfer != weak.lock())
                        return;
                    auto end = text.find_last_not_of(L"\r\n ");
                    if (end == wstring::npos)
                        return;
                    auto start = text.find_last_of(L"\r\n", end) + 1;
                    transfer->progress = text.substr(start, end - start + 1);
                    redraw();
                });
            };
            wstring error;
            bool retried = false, matched = false;
            try {
                if (!fs::exists(p / L".git"))
                    throw wstring(L"仓库已移动或删除");
                retried = runTransfer(args, task->client.cancel, [&](const Args& cmd) {
                    task->client.run(p, cmd);
                });
            } catch (const wstring& e) {
                error = e;
                matched = pushMatches(task->client, p, args);
            } catch (...) {
                error = L"远程操作失败";
            }
            post([this, p, error = std::move(error), task, retried, matched, fetch = args.front() == L"fetch"] {
                if (transfer != task)
                    return;
                KillTimer(h, syncTimer);
                transfer.reset();
                redraw();
                if (!error.empty()) {
                    auto summary = task->label + (matched ? L"命令异常，目标分支与本地一致" : L"未完成");
                    if (storeFailure(error))
                        summary += L" · Windows 凭据保存失败，请查看详情";
                    networkErrors[p] = {summary, summary + L"\n\n" + error, fetch};
                }
                if (root != p || !repo())
                    return;
                if (busy)
                    pendingRefresh = true;
                else
                    refresh(retried ? L"重试获取成功" : (!fetch && error.empty() ? task->label + L"成功" : L""));
            });
        });
    }
    void fetchRemote() { sync({L"fetch", L"--all", L"--prune", L"--progress"}, L"获取"); }
    View view = View::Home;
    vector<fs::path> roots;
    std::set<fs::path> autoPullRoots;
    fs::path root, parent;
    std::map<fs::path, wstring> drafts;
    State state;
    vector<File> files;
    Args lines, info;
    vector<LineNumber> numbers;
    vector<GraphRow> graph;
    std::map<int, Args> pageLanes;
    int infoTop = 0, graphLeft = 0;
    bool remote = true, topo = false;
    wstring status, hash, detail, output;
    int page = 0, first = 0, fileTop = 0, lineTop = 0, selected = -1, tab = 0, homeTop = 0, horizontal = 0;
    bool busy = false, all = true, loaded = false, failed = false;
    int generation = 0, branchTop = 0, remoteTop = 0;
    int stagedCount = 0, pendingTop = 0;
    std::unique_ptr<Window> nameField;
    HWND name{};
    fs::path projectsFile;
    fs::path database() {
        if (projectsFile.empty())
            projectsFile = dataDir() / L"git-projects.txt";
        return projectsFile;
    }
    void saveProjects(const fs::path& file) {
        // Older versions ignore non-absolute lines. Keep the tab order unchanged.
        wstring text;
        auto it = std::find(roots.begin(), roots.end(), root);
        if (it != roots.end())
            text = L"@" + to_wstring(it - roots.begin()) + L"\n";
        for (const auto& p : roots) {
            if (autoPullRoots.contains(p))
                text += L"!pull\n";
            text += p.native() + L"\n";
        }
        auto bytes = reinterpret_cast<const BYTE*>(text.data());
        saveFile(file, Bytes(bytes, bytes + text.size() * sizeof(wchar_t)));
    }
    void loadProjects(const fs::path& file) {
        autoPullRoots.clear();
        bool pull = false;
        std::ifstream in(file, std::ios::binary);
        wchar_t c;
        wstring s;
        size_t index = 0;
        while (in.read(reinterpret_cast<char*>(&c), sizeof(c)) && roots.size() < 1000) {
            if (c == '\n') {
                if (s.starts_with(L"@") && roots.empty())
                    index = wcstoul(s.c_str() + 1, nullptr, 10);
                else if (fs::path(s).is_absolute()) {
                    roots.emplace_back(s);
                    if (pull)
                        autoPullRoots.insert(roots.back());
                }
                pull = s == L"!pull";
                s.clear();
            } else if (s.size() < 32768)
                s += c;
        }
        if (!roots.empty())
            root = roots[index < roots.size() ? index : 0];
    }
    void save() {
        try {
            saveProjects(database());
        } catch (...) {
            warn(L"无法保存仓库列表和上次打开的仓库");
        }
    }
    void openFolderRepo(fs::path folder) {
        if (busy) {
            pendingFolder = std::move(folder);
            return;
        }
        std::error_code ec;
        if (!fs::is_directory(folder, ec))
            return warn(L"目录不存在或无法访问");
        while (!fs::exists(folder / L".git", ec)) {
            if (ec || folder == folder.parent_path())
                return warn(L"此目录及其上级目录中没有可访问的 Git 工作区");
            folder = folder.parent_path();
        }
        for (const auto& known : roots)
            if (known == folder || fs::equivalent(known, folder, ec))
                return enter(known);
        add(folder);
    }
    void show(fs::path folder = {}) {
        bool opening = !h || !IsWindowVisible(h);
        open(27, L"汽水盒子 · Git 仓库", 1100, 690, SW_MAXIMIZE);
        if (!loaded) {
            loadProjects(database());
            loaded = true;
        }
        if (!folder.empty())
            openFolderRepo(std::move(folder));
        else if (!busy && opening && !roots.empty()) {
            if (view != View::History)
                switchTo(View::History);
            if (root.empty())
                root = roots.front();
            revealTab();
            refresh({}, true);
        } else if (!busy && repo())
            refresh();
        redraw();
    }
    void clearDetail() {
        files.clear();
        lines.clear();
        info.clear();
        infoTop = 0;
        detail.clear();
        hash.clear();
        selected = -1;
        stagedCount = pendingTop = fileTop = lineTop = horizontal = 0;
    }
    void switchTo(View next) {
        if (edit && view == View::Work)
            drafts[root] = input();
        view = next;
        first = page = homeTop = 0;
        status.clear();
        failed = false;
        clearDetail();
        if (edit)
            SetWindowText(edit, view == View::Work ? drafts[root].c_str() : L"");
        if (name && next != View::Clone)
            ShowWindow(name, SW_HIDE);
        redraw();
    }
    void change() override {
        if (view == View::Clone && name)
            SetWindowText(name, defaultName(input()).c_str());
        if (view == View::Home)
            homeTop = 0;
        redraw();
    }
    void run(wstring message, std::function<Job()> work, bool lockEditor = false) {
        busy = true;
        failed = false;
        status = message;
        output.clear();
        int token = ++generation;
        git.cancel = false;
        if (edit && (!repo() || lockEditor))
            EnableWindow(edit, FALSE);
        if (name)
            EnableWindow(name, FALSE);
        redraw();
        worker.run([this, token, work = std::move(work)] {
            git.progress = [this, token](wstring s) {
                post([this, token, s = std::move(s)] {
                    if (token != generation || !busy)
                        return;
                    output = s;
                    std::replace(output.begin(), output.end(), L'\r', L'\n');
                    redraw();
                });
            };
            Job finish;
            wstring error;
            try {
                finish = work();
            } catch (const wstring& e) {
                error = e;
            } catch (...) {
                error = L"操作失败，请检查目录、权限和 Git 安装";
            }
            post([this, token, finish = std::move(finish), error = std::move(error)] {
                if (token != generation)
                    return;
                busy = false;
                if (edit)
                    EnableWindow(edit, TRUE);
                if (name)
                    EnableWindow(name, TRUE);
                status.clear();
                if (finish)
                    finish();
                else {
                    failed = true;
                    status = error;
                    std::replace(status.begin(), status.end(), L'\n', L' ');
                    std::replace(status.begin(), status.end(), L'\r', L' ');
                }
                if (!busy && !pendingFolder.empty())
                    openFolderRepo(std::exchange(pendingFolder, fs::path{}));
                if (!busy && std::exchange(pendingRefresh, false) && repo())
                    refresh();
                redraw();
            });
        });
    }
    void selectFile(int i) {
        if (i < 0 || i >= int(files.size()))
            return;
        selected = i;
        lines.clear();
        lineTop = horizontal = 0;
        run(L"正在读取差异…", [this, p = root, id = hash, f = files[i]] {
            auto data = git.diff(p, id, f);
            auto nums = numberDiff(data);
            return [this, data = std::move(data), nums = std::move(nums)]() mutable {
                lines = std::move(data);
                numbers = std::move(nums);
            };
        });
    }
    void selectCommit(int i) {
        if (i < 0 || i >= int(state.commits.size()))
            return;
        clearDetail();
        describe(state.commits[i]);
        run(L"正在读取提交…", [this, p = root, id = hash] {
            auto list = git.changes(p, id);
            return [this, list = std::move(list)]() mutable {
                files = std::move(list);
                selectFile(0);
            };
        });
    }
    void describe(const Commit& c) {
        hash = c.hash;
        detail = c.title + L"   ·   " + c.author + L"   " + c.date.substr(0, 16) + L"   " + c.refs;
        info = {L"提交    " + hash, L"父级    " + (c.parents.empty() ? L"无" : c.parents),
                L"作者    " + c.author + L" <" + c.email + L">",
                L"日期    " + c.date.substr(0, 16) + L"     提交者    " + c.committer, c.title};
        for (auto& line : split(c.body, L'\n'))
            info.push_back(std::move(line));
    }
    // Build the entire replacement off the UI thread, including the selected diff.
    struct Snapshot {
        State state;
        vector<File> files;
        Args lines;
        vector<LineNumber> numbers;
        int selected = -1, commit = -1, staged = 0;
        wstring warning;
    };
    void refresh(wstring note = {}, bool restore = false, bool fetch = false) {
        pendingRefresh = false;
        bool hasFile = selected >= 0 && selected < int(files.size());
        auto path = hasFile ? files[selected].path : wstring{};
        bool staged = hasFile && files[selected].staged;
        run(L"正在刷新仓库…",
            [this, p = root, n = page, branches = all, note, path, staged, fetch = fetch || restore,
             rem = remote, history = view == View::History, previous = hash, order = topo,
             candidates = restore ? roots : vector<fs::path>{}]() mutable -> Job {
                if (!candidates.empty()) {
                    auto available = [this](const fs::path& dir) {
                        if (git.cancel)
                            throw wstring(L"已取消");
                        std::error_code ec;
                        return fs::exists(dir / L".git", ec);
                    };
                    if (!available(p)) {
                        auto it = std::find_if(candidates.begin(), candidates.end(), available);
                        if (it == candidates.end())
                            return [this] {
                                switchTo(View::Home);
                                status = L"已保存的仓库均不可用，请检查路径或添加仓库";
                            };
                        p = *it;
                    }
                }
                Snapshot next;
                next.state = git.read(p, n, branches, rem, order);
                try {
                    if (history && !next.state.commits.empty()) {
                        next.commit = 0;
                        for (int i = 0; i < std::min(100, int(next.state.commits.size())); ++i)
                            if (next.state.commits[i].hash == previous)
                                next.commit = i;
                        next.files = git.changes(p, next.state.commits[next.commit].hash);
                    } else if (!history) {
                        next.files = std::move(next.state.files);
                        next.staged = int(std::partition_point(next.files.begin(), next.files.end(),
                                                               [](const File& f) { return f.staged; }) -
                                          next.files.begin());
                    }
                    if (!next.files.empty()) {
                        next.selected = preferredFile(next.files, next.staged, path, staged);
                        next.lines =
                            git.diff(p, next.commit < 0 ? wstring{} : next.state.commits[next.commit].hash,
                                     next.files[next.selected]);
                        next.numbers = numberDiff(next.lines);
                    }
                } catch (const wstring& e) {
                    if (git.cancel)
                        throw;
                    next.warning = e;
                }
                return [this, next = std::move(next), note, path, staged, p, fetch]() mutable {
                    if (root != p) {
                        root = p;
                        revealTab();
                    }
                    bool sameCommit =
                        next.commit < 0 ? hash.empty() : hash == next.state.commits[next.commit].hash;
                    bool sameFile = sameCommit && next.selected >= 0 &&
                                    next.files[next.selected].path == path &&
                                    next.files[next.selected].staged == staged;
                    state = std::move(next.state);
                    graph.clear();
                    if (!page)
                        pageLanes.clear();
                    files = std::move(next.files);
                    selected = next.selected;
                    stagedCount = next.staged;
                    lines = std::move(next.lines);
                    numbers = std::move(next.numbers);
                    hash.clear();
                    info.clear();
                    detail.clear();
                    if (!sameCommit) {
                        infoTop = fileTop = first = graphLeft = 0;
                    }
                    if (!sameFile)
                        lineTop = horizontal = 0;
                    if (view == View::History) {
                        auto lanes = pageLanes[page];
                        for (int i = 0; i < std::min(100, int(state.commits.size())); ++i)
                            graph.push_back(advanceGraph(lanes, state.commits[i]));
                        graphLeft = std::min(graphLeft, std::max(0, int(lanes.size()) - historyBranchLimit));
                        pageLanes[page + 1] = std::move(lanes);
                        if (next.commit >= 0)
                            describe(state.commits[next.commit]);
                        first = std::min(first, std::max(0, int(graph.size()) - historyRows()));
                        fileTop = std::min(fileTop, std::max(0, int(files.size()) - listRows()));
                    } else {
                        fileTop = std::min(fileTop, std::max(0, stagedCount - groupRows()));
                        pendingTop = std::min(pendingTop,
                                              std::max(0, int(files.size()) - stagedCount - groupRows()));
                        if (selected >= 0 && !sameFile) {
                            int& offset = files[selected].staged ? fileTop : pendingTop;
                            offset = std::max(0, selected - (files[selected].staged ? 0 : stagedCount) -
                                                     groupRows() + 1);
                        }
                    }
                    lineTop = std::min(lineTop, std::max(0, int(lines.size()) - rows(21)));
                    failed = !next.warning.empty();
                    status = failed ? next.warning : note;
                    if (fetch && !state.remoteNames.empty()) {
                        if (autoPullRoots.contains(root) && !state.branches.empty() &&
                            state.branches.front().current && !state.branches.front().remote.empty() &&
                            state.branches.front().remote != L"." && !state.branches.front().target.empty())
                            sync({L"pull", L"--ff-only", L"--no-rebase", L"--no-autostash", L"--progress"},
                                 L"自动拉取");
                        else
                            fetchRemote();
                    }
                };
            });
    }
    static constexpr float tabStart = 178, tabStep = 148;
    int tabCapacity() const { return std::max(1, int((w - tabStart - 220) / tabStep)); }
    int maxTabOffset() const { return std::max(0, int(roots.size()) - tabCapacity()); }
    void revealTab() {
        auto it = std::find(roots.begin(), roots.end(), root);
        int index = int(it - roots.begin());
        tab = std::clamp(tab, std::max(0, index - tabCapacity() + 1), index);
    }
    void enter(fs::path path) {
        bool changedRoot = root != path;
        bool opening = changedRoot || !repo();
        if (changedRoot || view != View::History)
            switchTo(View::History);
        if (changedRoot) {
            state = {};
            graph.clear();
            branchTop = remoteTop = graphLeft = 0;
        }
        root = path;
        if (std::find(roots.begin(), roots.end(), path) == roots.end())
            roots.push_back(path);
        revealTab();
        if (changedRoot)
            save();
        refresh({}, false, opening);
    }
    void add(fs::path path, bool clone = false, wstring source = {}) {
        if (path.empty())
            return;
        if (!confirm(h,
                     L"汽水盒子以管理员权限运行，Git 可能执行仓库配置和钩子。请仅打开可信项目。\n" +
                         path.wstring(),
                     clone ? L"克隆" : L"添加"))
            return;
        run(clone ? L"正在克隆到 " + path.wstring() : L"正在检查工作区…", [this, path, clone, source] {
            if (clone)
                git.run(path.parent_path(), {L"clone", L"--progress", L"--", source, path.wstring()});
            if (!fs::exists(path / L".git") ||
                git.run(path, {L"rev-parse", L"--is-inside-work-tree"}) != L"true\n")
                throw wstring(L"请选择 Git 工作区根目录");
            return [this, path] { enter(path); };
        });
    }
    void pushLocal(Branch b, wstring message = {}) {
        if (state.remoteNames.empty()) {
            status = L"没有可用的远程仓库，请先配置远程地址";
            return;
        }
        if (b.remote.empty() || b.remote == L"." || b.target.empty()) {
            b.remote = state.remoteNames.front();
            if (state.remoteNames.size() > 1) {
                vector<Option> options;
                for (auto& remoteName : state.remoteNames)
                    options.push_back({int(options.size() + 1), remoteName});
                int choice = popupMenu(h, options, L"选择推送仓库");
                if (choice <= 0)
                    return;
                b.remote = state.remoteNames[choice - 1];
            }
            BranchInput prompt;
            prompt.title = L"远程分支名 · " + b.remote;
            prompt.value = b.name;
            if (prompt.run(h, prompt.title.c_str(), 440, 178) != 1)
                return;
            b.target = prompt.value;
        }
        if (b.target.find_first_of(L":*") != wstring::npos ||
            std::find(state.remoteNames.begin(), state.remoteNames.end(), b.remote) ==
                state.remoteNames.end()) {
            status = L"请检查远程仓库和分支名";
            return;
        }
        if (!confirm(h, b.name + L" → " + b.remote + L"/" + b.target + L"\n推送成功后将跟踪此分支",
                     message.empty() ? L"推送" : L"提交并推送"))
            return;
        auto args = pushBranch(b.name, b.remote, b.target);
        if (message.empty())
            execute(args, L"推送");
        else
            execute({L"commit", L"-m", message}, L"提交", args);
    }
    void pushCurrent(wstring message = {}) {
        if (!state.branches.empty() && state.branches.front().current)
            pushLocal(state.branches.front(), message);
        else if (!message.empty() && !state.head.empty())
            pushLocal(Branch{state.head}, message);
        else
            status = L"请先切换到本地分支";
    }
    void previewCleanup() {
        if (syncDisabled())
            return;
        run(L"正在预览仓库清理…", [this, p = root] {
            auto plan = git.previewCleanup(p);
            return [this, p, plan = std::move(plan)] {
                if (!IsWindowVisible(h) || root != p || syncDisabled())
                    return;
                if (plan.empty()) {
                    status = L"仓库已干净，无需清理";
                    return;
                }
                CleanupPanel panel;
                panel.path = plan.root.wstring();
                panel.head = plan.head;
                auto append = [&](const wstring& label, const wstring& data, bool staged = false) {
                    for (auto& row : split(data, L'\n')) {
                        if (staged && row.starts_with(L"A\t")) {
                            panel.rows.push_back(L"删除（暂存新增）    " + row.substr(2));
                            continue;
                        }
                        if (row.starts_with(L"Would remove "))
                            row.erase(0, 13);
                        std::replace(row.begin(), row.end(), L'\t', L' ');
                        panel.rows.push_back(label + row);
                    }
                };
                append(L"已暂存    ", plan.staged, true);
                append(L"未暂存    ", plan.modified);
                append(L"删除       ", plan.removed);
                if (panel.run(h, L"还原并清理仓库", 780, 520) != 1 || root != p || syncDisabled())
                    return;
                run(L"正在还原并清理仓库…", [this, plan] {
                    git.cleanup(plan);
                    return [this] { refresh(L"已还原并清理仓库"); };
                });
            };
        });
    }
    void execute(Args args, wstring label, Args push = {}) {
        if (syncDisabled())
            return;
        if (args.front() == L"pull" || args.front() == L"push") {
            sync(std::move(args), label);
            return;
        }
        bool commit = args.front() == L"commit";
        run(
            label + L"中…",
            [this, p = root, args = std::move(args), label, commit, push] {
                if (!fs::exists(p / L".git"))
                    throw wstring(L"仓库已移动或删除，请重新添加");
                if (!push.empty())
                    git.run(p, {L"check-ref-format", push.back().substr(push.back().find(L':') + 1)});
                git.run(p, args);
                return [this, label, commit, push] {
                    if (commit) {
                        networkErrors.erase(root);
                        SetWindowText(edit, L"");
                    }
                    if (!push.empty())
                        sync(push, L"本地提交成功，推送");
                    else
                        refresh(commit ? L"本地提交成功，尚未推送" : label + L"完成");
                };
            },
            commit);
    }
    static constexpr int localBase = 100, remoteBase = 500;
    int availableRows() const { return std::clamp(int((v - 456) / 29), 2, 400); }
    int localRows() const {
        int total = availableRows();
        if (branchRatio > 0)
            return std::clamp(int(roundf(total * branchRatio)), 1, total - 1);
        int reserved = std::clamp(int(state.remoteBranches.size()), 1, total / 2);
        return std::clamp(int(state.branches.size()), 1, total - reserved);
    }
    float remoteY() const { return 284 + 29.f * localRows(); }
    const Branch* branchAt(int id) const {
        if (!repo() || id < localBase || id >= 900)
            return nullptr;
        bool isRemote = id >= remoteBase;
        int i = isRemote ? remoteTop + id - remoteBase : branchTop + id - localBase;
        auto& items = isRemote ? state.remoteBranches : state.branches;
        return i < int(items.size()) ? &items[i] : nullptr;
    }
    const wchar_t* hint(int id) const override {
        if (auto b = branchAt(id))
            return b->name.c_str();
        return ToolWindow::hint(id);
    }
    void compareBranch(const wstring& ref) {
        run(L"正在比较分支…", [this, p = root, ref] {
            auto summary = git.run(p, {L"diff", L"--shortstat", L"HEAD", ref, L"--"});
            return [this, summary, ref] {
                confirm(h, L"HEAD → " + ref + L"\n" + (summary.empty() ? L"文件内容一致" : summary),
                        L"关闭", true);
            };
        });
    }
    void remoteMenu(Branch b) {
        auto branchName = b.name;
        auto ref = L"refs/remotes/" + branchName;
        vector<Option> items = {{1, L"新建并切换到本地跟踪分支"},
                                {3, L"与当前分支比较"},
                                {4, L"获取远程更新", Icon::Refresh},
                                {5, L"复制分支名", Icon::Copy}};
        if (!b.remote.empty()) {
            items.insert(items.begin() + 1, Option{2, L"拉取到当前分支（仅快进）", Icon::Download});
            items.push_back({6, L"删除远程分支", Icon::Trash, L"", false, true});
            items.push_back({7, L"强制删除远程分支", Icon::Trash, L"", false, true});
        }
        int choice = contextMenu(h, items, branchName);
        if (choice == 1) {
            BranchInput prompt;
            prompt.title = L"新建本地分支并跟踪 " + branchName;
            prompt.value = b.target;
            if (prompt.run(h, prompt.title.c_str(), 440, 178) == 1)
                execute({L"switch", L"-c", prompt.value, L"--track", L"--", ref}, L"创建跟踪分支");
        }
        if (choice == 2 && confirm(h, L"将 " + branchName + L" 拉取到当前分支？\n" + state.branch, L"拉取"))
            execute(pullBranch(b), L"拉取");
        if ((choice == 6 || choice == 7) &&
            confirm(h,
                    (choice == 7 ? L"强制删除远程分支，未合并的提交可能丢失！\n"
                                 : L"从服务器删除已合并的分支？\n") +
                        branchName,
                    choice == 7 ? L"强制删除" : L"删除")) {
            run(L"正在删除远程分支…", [this, p = root, b, force = choice == 7] {
                if (!fs::exists(p / L".git"))
                    throw wstring(L"仓库已移动或删除");
                git.deleteRemote(p, b, force);
                return [this] { refresh(L"已删除远程分支"); };
            });
        }
        if (choice == 3)
            compareBranch(ref);
        if (choice == 4)
            action(13);
        if (choice == 5)
            status =
                publish(h, CF_UNICODETEXT, branchName.c_str(), (branchName.size() + 1) * sizeof(wchar_t))
                    ? L"已复制分支名"
                    : L"复制失败";
    }
    void branchMenu(int id) {
        auto item = branchAt(id);
        if (busy || !item)
            return;
        if (syncing()) {
            auto branchName = item->name;
            int choice = contextMenu(h, {{1, L"与当前分支比较"}, {2, L"复制分支名", Icon::Copy}}, branchName);
            if (choice == 1 && !busy)
                compareBranch((id >= remoteBase ? L"refs/remotes/" : L"refs/heads/") + branchName);
            if (choice == 2)
                publish(h, CF_UNICODETEXT, branchName.c_str(), (branchName.size() + 1) * sizeof(wchar_t));
            return;
        }
        if (id >= remoteBase)
            return remoteMenu(*item);
        auto b = *item;
        vector<Option> options;
        if (!b.current) {
            options.push_back({1, L"切换到此分支"});
            options.push_back({2, L"快进合并到当前分支"});
            options.push_back({3, L"与当前分支比较"});
        }
        options.push_back({4, L"获取远程更新", Icon::Refresh});
        if (b.current) {
            if (!b.upstream.empty())
                options.push_back({5, L"拉取  " + b.upstream, Icon::Download});
            options.push_back({6, L"推送", Icon::Up});
        }
        options.push_back({7, L"从此分支新建分支"});
        options.push_back({8, L"重命名"});
        options.push_back({9, L"设置跟踪分支"});
        options.push_back({10, L"复制分支名", Icon::Copy});
        if (!b.current)
            options.push_back({11, L"删除本地分支", Icon::Trash, L"", false, true});
        if (!b.current)
            options.push_back({12, L"强制删除本地分支", Icon::Trash, L"", false, true});
        if (!b.current)
            options.push_back({13, L"推送到远程分支", Icon::Up});
        int choice = contextMenu(h, options, b.name);
        if (choice == 12 && !b.current &&
            confirm(h, L"强制删除本地分支，未合并的提交可能丢失！\n" + b.name, L"强制删除"))
            execute({L"branch", L"-D", L"--", b.name}, L"强制删除");
        if (choice == 13)
            pushLocal(b);
        auto ref = L"refs/heads/" + b.name;
        if (choice == 1 && confirm(h, L"切换到 " + b.name + L"？工作区将随之更新。", L"切换"))
            execute({L"switch", L"--", b.name}, L"切换分支");
        if (choice == 2 && confirm(h, L"将 " + b.name + L" 快进合并到当前分支？", L"合并"))
            execute({L"merge", L"--ff-only", L"--", ref}, L"快进合并");
        if (choice == 3)
            compareBranch(ref);
        if (choice >= 4 && choice <= 6)
            action(choice + 9);
        if (choice >= 7 && choice <= 9) {
            BranchInput prompt;
            prompt.title = choice == 7   ? L"新建本地分支"
                           : choice == 8 ? L"重命名分支"
                                         : L"跟踪远程分支（如 origin/main）";
            prompt.value = choice == 8 ? b.name : choice == 9 ? b.upstream : L"";
            if (prompt.run(h, prompt.title.c_str(), 440, 178) != 1)
                return;
            if (choice == 7)
                execute({L"branch", L"--", prompt.value, ref}, L"新建分支");
            if (choice == 8)
                execute({L"branch", L"-m", L"--", b.name, prompt.value}, L"重命名");
            if (choice == 9)
                execute({L"branch", L"--set-upstream-to=" + prompt.value, L"--", b.name}, L"设置跟踪");
        }
        if (choice == 10)
            status = publish(h, CF_UNICODETEXT, b.name.c_str(), (b.name.size() + 1) * sizeof(wchar_t))
                         ? L"已复制分支名"
                         : L"复制失败";
        if (choice == 11 && confirm(h, L"删除本地分支 " + b.name + L"？远程分支将保留。", L"删除"))
            execute({L"branch", L"-d", L"--", b.name}, L"删除分支");
        redraw();
    }
    void action(int id) override {
        if (id == 901 || id == 902) {
            ToolWindow::action(id);
            return;
        }
        if (id == 903) {
            ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE);
            return;
        }
        if (id == 29 && repo() && !root.empty()) {
            settings();
            return;
        }
        if (id == 98 && syncing()) {
            transfer->client.cancel = true;
            redraw();
            return;
        }
        if (busy) {
            if (id == 99)
                git.cancel = true;
            return;
        }
        if (repo() && syncing() && (id < 0 || id == 9 || (id >= 13 && id <= 15) || (id >= 20 && id <= 24)))
            return;
        if (id >= 100 && id < 900) {
            branchMenu(id);
            return;
        }
        if (id < 0 && work()) {
            int i = -id - 1;
            if (i < int(files.size())) {
                selected = i;
                action(20);
            }
            return;
        }
        if (id >= 10000) {
            selectFile(id - 10000);
            return;
        }
        if (id >= 3000) {
            selectCommit(id - 3000);
            return;
        }
        if (id >= 1000) {
            int i = id - 1000;
            if (i < int(roots.size()))
                enter(roots[i]);
            return;
        }
        switch (id) {
        case 1:
            switchTo(View::Home);
            break;
        case 2:
            add(openFolder(h, {}, L"选择本地 Git 仓库"));
            break;
        case 3:
            switchTo(View::Clone);
            break;
        case 4: {
            auto p = openFolder(h, parent, L"选择克隆到的父目录");
            if (!p.empty())
                parent = p;
            break;
        }
        case 5: {
            auto src = input(), folder = fieldValue(*nameField);
            if (src.empty() || src.starts_with(L"-") || src.find(L"::") != wstring::npos ||
                parent.empty() || folder.empty() || folder == L"." || folder == L".." ||
                folder.find_first_of(L"\\/:*?\"<>|") != wstring::npos || folder.back() == '.' ||
                folder.back() == ' ') {
                status = L"请填写有效源地址、父目录和项目名";
                break;
            }
            add(parent / folder, true, src);
            break;
        }
        case 6: {
            auto p = openFolder(h, {}, L"选择源仓库");
            if (!p.empty())
                SetWindowText(edit, p.c_str());
            break;
        }
        case 7:
            if (tab > 0)
                --tab;
            break;
        case 8:
            if (tab < maxTabOffset())
                ++tab;
            break;
        case 9:
            if (confirm(h, L"仅从列表移除该项目，保留本地文件？", L"移除")) {
                std::erase(roots, root);
                networkErrors.erase(root);
                autoPullRoots.erase(root);
                settingsCache.erase(root);
                root.clear();
                tab = 0;
                switchTo(View::Home);
                save();
            }
            break;
        case 10:
            if (view != View::History)
                switchTo(View::History);
            refresh();
            break;
        case 11:
            if (!work())
                switchTo(View::Work);
            refresh();
            break;
        case 12:
            refresh();
            break;
        case 33:
        case 13:
            fetchRemote();
            break;
        case 14:
            execute({L"pull", L"--ff-only", L"--progress"}, L"拉取");
            break;
        case 15:
            pushCurrent();
            break;
        case 16:
            ShellExecute(h, L"open", root.c_str(), nullptr, nullptr, SW_SHOW);
            break;
        case 27:
            remote = !remote;
            page = 0;
            refresh();
            break;
        case 28:
            topo = !topo;
            page = 0;
            refresh();
            break;
        case 17:
            all = !all;
            page = 0;
            refresh();
            break;
        case 18:
            if (page) {
                --page;
                refresh();
            }
            break;
        case 19:
            if (state.commits.size() > 100) {
                ++page;
                refresh();
            }
            break;
        case 20:
            if (selected >= 0) {
                auto& f = files[selected];
                if (f.nested()) {
                    if (confirm(h, L"该目录有自己的 Git 仓库，无法直接暂存其中的文件。作为独立仓库打开？",
                                L"打开"))
                        add(root / f.path.substr(0, f.path.size() - 1));
                    break;
                }
                execute({f.staged ? L"reset" : L"add", L"--", f.path}, f.staged ? L"取消暂存" : L"暂存");
            }
            break;
        case 21: {
            auto args = stageAll(files);
            bool skip = args.size() > 2;
            if (confirm(h,
                        skip ? L"暂存所有修改、删除和未跟踪文件？将跳过未跟踪的独立仓库。"
                             : L"暂存整个仓库的修改、删除和未跟踪文件？",
                        L"全部暂存"))
                execute(std::move(args), skip ? L"暂存其他文件" : L"全部暂存");
            break;
        }
        case 22:
            execute({L"reset", L"--", L"."}, L"全部取消暂存");
            break;
        case 23:
        case 24: {
            auto msg = input();
            if (msg.find_first_not_of(L" \t\r\n") == wstring::npos) {
                status = L"请填写提交说明";
                break;
            }
            if (files.empty() || !files.front().staged) {
                status = L"请先暂存需要提交的文件";
                break;
            }
            if (id == 23)
                execute({L"commit", L"-m", msg}, L"提交");
            else
                pushCurrent(msg);
            break;
        }
        case 26:
            for (const auto& c : state.commits)
                if (c.hash == hash) {
                    auto text = c.title + L"\n\n提交    " + c.hash + L"\n父级    " +
                                (c.parents.empty() ? L"无" : c.parents) + L"\n作者    " + c.author + L" <" +
                                c.email + L">\n日期    " + c.date + L"\n提交者    " + c.committer;
                    if (!c.refs.empty())
                        text += L"\n引用    " + c.refs;
                    if (!c.body.empty())
                        text += L"\n\n" + c.body;
                    showDetails(h, L"提交详情", text);
                    break;
                }
            break;
        case 32:
            if (networkErrors.contains(root)) {
                showDetails(h, L"同步详情", networkErrors.at(root).details);
                networkErrors.erase(root);
            }
            break;
        case 25:
            showDetails(h, L"操作详情", status);
            break;
        }
        redraw();
    }

    bool work() const { return view == View::Work; }
    bool repo() const { return work() || view == View::History; }
    enum class Divider { None, Sidebar, Branches, History, Files, Info };
    Divider hovered = Divider::None;
    float sidebarWidth = 170, branchRatio = 0, grabOffset = 0;
    float sidebar() const { return std::clamp(sidebarWidth, 150.f, std::max(170.f, w - 720)); }
    bool highlighted(Divider d) const { return (dragging == Divider::None ? hovered : dragging) == d; }
    Divider dragging = Divider::None;
    float heightRatio = .54f, widthRatio = .50f;
    int customRows = 0;
    float splitY() const {
        return work() ? 120 : std::clamp(roundf(v * heightRatio), 200.f, std::max(200.f, v - 180.f));
    }
    float mid() const {
        float minimum = sidebar() + 250;
        return std::clamp(sidebar() + (w - sidebar()) * widthRatio, minimum, std::max(minimum, w - 220.f));
    }
    Divider divider(float x, float y) const {
        if (!repo() || y < 116 || y > v - 36)
            return Divider::None;
        if (std::abs(x - sidebar()) <= 7)
            return Divider::Sidebar;
        if (x < sidebar())
            return std::abs(y - remoteY() + 2) <= 6 ? Divider::Branches : Divider::None;
        if (y > v - (work() ? 102 : 40))
            return Divider::None;
        if (!work() && std::abs(y - splitY()) <= 5)
            return Divider::History;
        if (y >= splitY() && std::abs(x - mid()) <= 5)
            return Divider::Files;
        if (!work() && x < mid() && std::abs(y - listY() + 2) <= 5)
            return Divider::Info;
        return Divider::None;
    }
    int rows(int heightDip) const {
        return std::max(1, int((v - (work() ? 102 : 40) - splitY() - 43) / heightDip));
    }
    int infoRows() const {
        if (customRows)
            return std::clamp(customRows, 2, std::max(2, int((v - splitY() - 110) / 19)));
        return std::clamp(int((v - splitY() - 86) / 38), 2, 8);
    }
    float listY() const { return splitY() + 45 + infoRows() * 19.f; }
    int listRows() const { return std::max(1, int((v - 38 - listY()) / 25)); }
    int historyRows() const { return std::max(1, int((splitY() - 152) / 24)); }
    vector<int> matches() {
        vector<int> found;
        auto q = edit ? input() : L"";
        for (int i = 0; i < int(roots.size()); ++i)
            if (q.empty() || StrStrIW(roots[i].c_str(), q.c_str()))
                found.push_back(i);
        return found;
    }
    bool key(UINT k) override {
        if (busy)
            return false;
        if (k == VK_F5 && repo()) {
            action(12);
            return true;
        }
        if (k == VK_RETURN && work() && GetKeyState(VK_CONTROL) < 0) {
            action(23);
            return true;
        }
        return false;
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_TIMER && a == syncTimer) {
            if (syncing() && repo() && IsWindowVisible(h) && !IsIconic(h))
                redraw();
            return 0;
        }
        if (m == WM_MOUSELEAVE || m == WM_CAPTURECHANGED) {
            hovered = Divider::None;
            if (m == WM_CAPTURECHANGED)
                dragging = Divider::None;
            redraw();
        }
        if (m == WM_LBUTTONUP && dragging != Divider::None) {
            dragging = Divider::None;
            ReleaseCapture();
            redraw();
            return 0;
        }
        if (m == WM_MOUSEMOVE || m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK) {
            float x = GET_X_LPARAM(b) / dpi, y = GET_Y_LPARAM(b) / dpi;
            auto hit = dragging == Divider::None ? divider(x, y) : dragging;
            if (hovered != hit) {
                hovered = hit;
                redraw();
            }
            if (hit != Divider::None && !down) {
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, h};
                TrackMouseEvent(&track);
                bool resizeWidth = hit == Divider::Files || hit == Divider::Sidebar;
                SetCursor(LoadCursor(nullptr, resizeWidth ? IDC_SIZEWE : IDC_SIZENS));
                if (m == WM_LBUTTONDBLCLK) {
                    if (hit == Divider::Sidebar)
                        sidebarWidth = 170;
                    if (hit == Divider::Branches)
                        branchRatio = 0;
                    if (hit == Divider::Files)
                        widthRatio = .50f;
                    if (hit == Divider::History)
                        heightRatio = .54f;
                    if (hit == Divider::Info)
                        customRows = 0;
                } else if (m == WM_LBUTTONDOWN) {
                    grabOffset = hit == Divider::Sidebar ? x - sidebar() : y - (remoteY() - 2);
                    dragging = hit;
                    SetCapture(h);
                } else if (dragging != Divider::None) {
                    if (hit == Divider::Sidebar) {
                        sidebarWidth = x - grabOffset;
                        sidebarWidth = sidebar();
                    }
                    if (hit == Divider::Branches) {
                        int total = availableRows();
                        int rows = std::clamp(int(roundf((y - grabOffset - 282) / 29)), 1, total - 1);
                        branchRatio = float(rows) / total;
                    }
                    if (hit == Divider::Files)
                        widthRatio = std::clamp((x - sidebar()) / (w - sidebar()), 0.f, 1.f);
                    if (hit == Divider::History)
                        heightRatio = std::clamp(y / v, 0.f, 1.f);
                    if (hit == Divider::Info)
                        customRows = std::max(2, int(roundf((y - splitY() - 43) / 19)));
                }
                hot = 0;
                redraw();
                return 0;
            }
        }
        if (m == WM_RBUTTONUP && repo() && !busy) {
            int id = at({GET_X_LPARAM(b) / dpi, GET_Y_LPARAM(b) / dpi});
            if (id >= 100 && id < 900)
                branchMenu(id);
            return 0;
        }
        if (m == WM_GETMINMAXINFO) {
            MONITORINFO mi{sizeof(mi)};
            GetMonitorInfo(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
            auto& boundsInfo = *reinterpret_cast<MINMAXINFO*>(b);
            boundsInfo.ptMaxPosition = {mi.rcWork.left - mi.rcMonitor.left,
                                        mi.rcWork.top - mi.rcMonitor.top};
            boundsInfo.ptMaxSize = {mi.rcWork.right - mi.rcWork.left, mi.rcWork.bottom - mi.rcWork.top};
            return 0;
        }
        if (m == WM_COMMAND && HWND(b) == name && HIWORD(a) == EN_CHANGE)
            redraw();
        if (m == WM_MOUSEWHEEL && (!busy || repo())) {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            ScreenToClient(h, &p);
            int delta = GET_WHEEL_DELTA_WPARAM(a) > 0 ? -3 : 3;
            auto scroll = [&](int& start, int n) { start = std::clamp(start + delta, 0, std::max(0, n)); };
            if (view == View::Home)
                scroll(homeTop, int(matches().size()) - int((v - 280) / 60));
            else if (repo() && p.x / dpi < sidebar()) {
                if (p.y / dpi >= remoteY())
                    scroll(remoteTop, int(state.remoteBranches.size()) - (availableRows() - localRows()));
                else
                    scroll(branchTop, int(state.branches.size()) - localRows());
            } else if (view == View::History && p.y / dpi < splitY()) {
                if (GetKeyState(VK_SHIFT) < 0)
                    scroll(graphLeft, int(pageLanes[page + 1].size()) - historyBranchLimit);
                else
                    scroll(first, std::min(100, int(state.commits.size())) - historyRows());
            } else if (work() && p.x / dpi < mid()) {
                if (p.y / dpi < splitY() + groupHeight())
                    scroll(fileTop, stagedCount - groupRows());
                else
                    scroll(pendingTop, int(files.size()) - stagedCount - groupRows());
            } else if (p.x / dpi < mid()) {
                if (p.y / dpi < listY())
                    scroll(infoTop, int(info.size()) - infoRows());
                else
                    scroll(fileTop, int(files.size()) - listRows());
            } else if (GetKeyState(VK_SHIFT) < 0)
                horizontal = std::max(0, horizontal + delta * 5);
            else
                scroll(lineTop, int(lines.size()) - rows(21));
            redraw();
            return 0;
        }
        return ToolWindow::event(m, a, b);
    }
    void inputBox(Canvas& g, R r, const wchar_t* cue) {
        g.fill(r, pal.panel, 5);
        g.stroke(r, pal.line, 5);
        field(box(r.left + 8, r.top + 3, width(r) - 16, height(r) - 6), 14);
        SendMessage(edit, EM_SETCUEBANNER, 0, LPARAM(cue));
    }
    void home(Canvas& g) {
        float x = 52, ww = std::min(720.f, w - 170);
        g.text(view == View::Clone ? L"克隆仓库" : L"本地仓库", box(x, 126, 400, 54), pal.ink, 29, true);
        if (view == View::Home) {
            inputBox(g, box(x, 192, ww, 38), L"按项目名或路径搜索");
            auto found = matches();
            if (found.empty())
                g.text(roots.empty() ? L"添加已有工作区，或从远程地址克隆仓库。" : L"没有匹配的仓库",
                       box(x, 252, ww, 36), pal.sub);
            for (int i = homeTop; i < int(found.size()); ++i) {
                float y = 244 + 60.f * (i - homeTop);
                if (y + 56 > v - 36)
                    break;
                int n = found[i];
                auto r = box(x, y, ww, 56);
                buttons.emplace_back(1000 + n, r);
                if (hot == 1000 + n)
                    g.fill(r, pal.hover, 6);
                g.glyph(Icon::Folder, box(x + 6, y, 42, 56), pal.accent, 24);
                g.text(roots[n].filename().wstring(), box(x + 54, y + 3, ww - 60, 25), pal.ink, 15, true);
                g.text(roots[n].wstring(), box(x + 54, y + 27, ww - 60, 23), pal.sub, 13);
            }
        } else {
            g.text(L"源地址   ·   HTTPS / SSH / 本地路径", box(x, 184, ww, 28), pal.sub);
            inputBox(g, box(x, 215, ww, 38), L"git@github.com:owner/project.git");
            button(g, 6, box(x + ww + 8, 215, 76, 38), 0, false, L"浏览");
            g.text(L"父目录", box(x, 267, ww, 28), pal.sub);
            g.fill(box(x, 298, ww, 38), pal.panel, 5);
            g.text(parent.empty() ? L"选择本地保存位置" : parent.wstring(), box(x + 8, 298, ww - 16, 38),
                   pal.ink);
            button(g, 4, box(x + ww + 8, 298, 76, 38), 0, false, L"浏览");
            g.text(L"项目名", box(x, 348, ww, 28), pal.sub);
            g.fill(box(x, 380, ww, 38), pal.panel, 5);
            placeField(nameField, name, box(x + 8, 383, ww - 16, 32), 14);
            if (!parent.empty())
                g.text(L"目标   " + (parent / fieldValue(*nameField)).wstring(), box(x, 424, ww, 34),
                       pal.sub);
            button(g, 5, box(x, 478, 120, 39), Icon::Download, false, L"克隆", true);
        }
    }
    float graphWidth() const {
        auto next = pageLanes.find(page + 1);
        int lanes = next == pageLanes.end() ? 0 : int(next->second.size());
        return 6.f + 12.f * std::clamp(lanes, 7, historyBranchLimit);
    }
    void drawGraph(Canvas& g, const GraphRow& row, float y, float graphSpace) {
        constexpr UINT dark[] = {0x78bafa, 0xf18ba7, 0x89cf88, 0xf5bc60, 0xb6a4ff, 0x53cdc5};
        constexpr UINT light[] = {0x2366b0, 0xbb3656, 0x398036, 0xa46105, 0x7651bb, 0x087f7b};
        auto color = [&](int n) { return (pal.bg == night.bg ? dark : light)[n % 6]; };
        auto pos = [&](int lane) { return sidebar() + 13 + (lane - graphLeft) * 12.f; };
        g.t->PushAxisAlignedClip(box(sidebar() + 7, y, graphSpace - 6, 24), D2D1_ANTIALIAS_MODE_ALIASED);
        for (int n : row.through)
            g.line({pos(n), y}, {pos(n), y + 24}, color(n), 1.7f);
        float x = pos(row.lane);
        if (row.incoming)
            g.line({x, y}, {x, y + 12}, color(row.lane), 1.7f);
        for (int n : row.outgoing)
            g.line({x, y + 12}, {pos(n), y + 24}, color(n), 1.7f);
        g.fill(box(x - 4, y + 8, 8, 8), color(row.lane), 4);
        g.t->PopAxisAlignedClip();
    }
    void history(Canvas& g) {
        float side = sidebar();
        g.fill(box(side, 116, w - side, 35), pal.panel);
        g.text(L"图谱", box(side + 10, 116, 72, 35), pal.sub, 13);
        button(g, 17, box(side + 87, 118, 88, 30), 0, true, all ? L"最近15分支" : L"当前分支");
        if (all)
            button(g, 27, box(side + 179, 118, 95, 30), remote ? Icon::Check : 0, remote, L"远程分支");
        button(g, 28, box(side + 278, 118, 90, 30), 0, false, topo ? L"拓扑排序" : L"日期排序");
        if (w - side > 810)
            g.text(L"提交说明", box(side + 382, 116, w - side - 738, 35), pal.sub, 13);
        g.text(L"日期", box(w - 350, 116, 140, 35), pal.sub, 13);
        g.text(L"作者", box(w - 211, 116, 100, 35), pal.sub, 13);
        g.text(L"提交", box(w - 88, 116, 80, 35), pal.sub, 13);
        if (edit && IsWindowVisible(edit))
            ShowWindow(edit, SW_HIDE);
        const float graphSpace = graphWidth();
        for (int i = first; i < std::min({100, int(state.commits.size()), first + historyRows()}); ++i) {
            auto& c = state.commits[i];
            float y = 152 + 24.f * (i - first);
            auto r = box(side, y, w - side, 24);
            buttons.emplace_back(3000 + i, r);
            bool active = hash == c.hash;
            if (active || hot == 3000 + i)
                g.fill(r, active ? pal.soft : pal.hover);
            if (i < int(graph.size()))
                drawGraph(g, graph[i], y, graphSpace);
            float x = side + 8 + graphSpace;
            if (!c.refs.empty()) {
                float length = std::min(std::clamp(w - 438.f - x, 48.f, 155.f), textWidth(c.refs, 11, true) + 14);
                g.fill(box(x, y + 2, length, 20), pal.accent, 4);
                g.text(c.refs, box(x + 5, y + 2, length - 10, 20), pal.bg, 11, true);
                x += length + 8;
            }
            g.text(c.title, box(x, y, w - 358 - x, 24), pal.ink, 13, active);
            g.text(c.date.substr(0, 16), box(w - 350, y, 137, 24), pal.sub, 13);
            g.text(c.author, box(w - 211, y, 116, 24), pal.ink, 13);
            g.text(c.hash.substr(0, 8), box(w - 88, y, 84, 24), pal.accent, 13);
        }
        if (state.commits.empty() && !busy)
            g.text(L"暂无提交", box(side, 155, w - side, 80), pal.sub, 15, false, true);
    }
    float groupHeight() const { return (v - 102 - splitY()) / 2; }
    int groupRows() const { return std::max(1, int((groupHeight() - 40) / 26)); }
    static int preferredFile(const vector<File>& list, int count, const wstring& path, bool staged) {
        int match = count < int(list.size()) ? count : 0;
        for (int i = 0; i < int(list.size()); ++i) {
            if (list[i].path != path)
                continue;
            match = i;
            if (list[i].staged == staged)
                break;
        }
        return match;
    }
    void fileGroup(Canvas& g, bool staged) {
        float side = sidebar();
        float y = splitY() + (staged ? 0 : groupHeight()), x = mid();
        int start = staged ? 0 : stagedCount;
        int count = staged ? stagedCount : int(files.size()) - stagedCount;
        int& offset = staged ? fileTop : pendingTop;
        offset = std::min(offset, std::max(0, count - groupRows()));
        g.fill(box(side, y, x - side, 38), pal.panel);
        auto title = wstring(staged ? L"已暂存文件" : L"未暂存文件") + L"  (" + to_wstring(count) + L")";
        g.text(title, box(side + 12, y, x - side - 210, 38), pal.ink, 13, true);
        auto control = [&](int id, float pos, const wchar_t* label, bool enabled) {
            auto r = box(pos, y + 4, 94, 30);
            if (enabled)
                button(g, id, r, 0, id == 20, label);
            else
                g.text(label, r, pal.sub, 13, true, true, false, .5f);
        };
        control(staged ? 22 : 21, x - 198, staged ? L"全部取消暂存" : L"全部暂存", count > 0);
        control(20, x - 100, staged ? L"取消所选暂存" : L"暂存所选",
                selected >= 0 && files[selected].staged == staged);
        for (int n = offset; n < std::min(count, offset + groupRows()); ++n) {
            int i = start + n;
            auto& f = files[i];
            float top = y + 40 + (n - offset) * 26.f;
            auto r = box(side + 1, top, x - side - 33, 26);
            buttons.emplace_back(10000 + i, r);
            if (selected == i || hot == 10000 + i)
                g.fill(r, selected == i ? pal.soft : pal.hover, 5);
            g.text(wstring(1, f.code), box(side + 10, top, 20, 26), pal.accent, 13, true);
            float pos = side + 34;
            if (f.code == '?') {
                g.text(f.nested() ? L"子仓库" : L"未跟踪", box(pos, top, 46, 26), pal.sub, 12);
                pos += 46;
            }
            g.text(f.path, box(pos, top, x - pos - 36, 26), pal.ink, 13);
            button(g, -1 - i, box(x - 31, top, 28, 26), 0, false, staged ? L"−" : L"＋");
        }
    }
    void workspace(Canvas& g) {
        float side = sidebar();
        g.fill(box(0, 116, side - 1, v - 152), pal.panel);
        g.text(L"工作区", box(18, 123, side - 25, 32), pal.sub, 13, true);
        button(g, 11, box(9, 158, side - 20, 36), Icon::Document, work(), L"文件状态");
        button(g, 10, box(9, 197, side - 20, 36), Icon::History, !work(), L"提交历史");
        auto drawGroup = [&](const wstring& title, const vector<Branch>& items, int base, int& offset,
                             float top, int capacity) {
            int count = int(items.size());
            offset = std::clamp(offset, 0, std::max(0, count - capacity));
            g.text(title, box(18, top, 88, 30), pal.sub, 13, true);
            g.text(to_wstring(count), box(side - 62, top, 46, 30), pal.sub, 12, true, true);
            if (!count && !busy)
                g.text(base == remoteBase ? L"暂无远程分支" : state.branch, box(16, top + 34, side - 28, 28),
                       pal.sub, 12);
            if (count > capacity) {
                float track = capacity * 29.f;
                float thumb = std::max(12.f, track * capacity / count);
                g.fill(box(side - 6, top + 34 + (track - thumb) * offset / (count - capacity), 3, thumb),
                       pal.sub, 1);
            }
            for (int n = 0; n < capacity && offset + n < count; ++n) {
                auto& b = items[offset + n];
                auto r = box(8, top + 34 + n * 29.f, side - 17, 28);
                buttons.emplace_back(base + n, r);
                if (b.current || hot == base + n)
                    g.fill(r, b.current ? pal.soft : pal.hover, 6);
                if (b.current)
                    g.glyph(Icon::Check, box(10, r.top, 24, 28), pal.accent, 15);
                float left = b.current ? 35.f : 16.f;
                float width = b.progress.empty() ? 0.f : std::min(90.f, 10.f + 9.f * b.progress.size());
                g.text(b.name, box(left, r.top, side - 12 - left - width, 28), b.current ? pal.accent : pal.ink,
                       13, b.current);
                if (width)
                    g.text(b.progress, box(side - 12 - width, r.top, width, 28), pal.accent, 13, true, true);
            }
        };
        drawGroup(L"本地分支", state.branches, localBase, branchTop, 244, localRows());
        bool splitActive = highlighted(Divider::Branches);
        g.line({10, remoteY() - 2}, {side - 10, remoteY() - 2}, splitActive ? pal.accent : pal.line,
               splitActive ? 3.f : 1.f);
        g.fill(box(side / 2 - 15, remoteY() - 4, 30, 4), splitActive ? pal.accent : pal.sub, 2);
        drawGroup(L"远程分支", state.remoteBranches, remoteBase, remoteTop, remoteY(),
                  availableRows() - localRows());
        if (!work()) {
            if (page)
                button(g, 18, box(12, v - 133, 38, 32), Icon::Prev);
            if (state.commits.size() > 100)
                button(g, 19, box(side - 53, v - 133, 38, 32), Icon::Next);
            g.text(L"第 " + to_wstring(page + 1) + L" 页", box(45, v - 133, side - 92, 32), pal.sub, 13, false,
                   true);
            history(g);
        }
        button(g, 9, box(10, v - 84, side - 22, 34), Icon::Close, false, L"移出列表");
        auto y = splitY(), x = mid();
        float left = x - side;
        g.fill(box(side, y, w - side, 40), pal.panel);
        if (work()) {
            fileGroup(g, true);
            fileGroup(g, false);
            inputBox(g, box(side + 16, v - 90, w - side - 260, 40), L"提交说明   ·   Ctrl + Enter 提交");
            button(g, 23, box(w - 232, v - 90, 83, 40), Icon::Check, false, L"提交");
            button(g, 24, box(w - 144, v - 90, 128, 40), 0, false, L"提交并推送", true);
        } else
            g.text(L"变更文件   " + to_wstring(files.size()) + L"    " + hash.substr(0, 12),
                   box(side + 15, y, left - 22, 40), pal.ink, 13, true);
        g.text(selected < 0 ? L"差异预览" : files[selected].path, box(x + 14, y, w - x - 28, 40), pal.ink,
               13, true);
        g.line({x, y}, {x, v - (work() ? 102.f : 40.f)},
               highlighted(Divider::Files) ? pal.accent : pal.line);
        if (!work())
            g.line({side, y}, {w, y}, highlighted(Divider::History) ? pal.accent : pal.line);
        if (!work()) {
            for (int i = infoTop; i < std::min(int(info.size()), infoTop + infoRows()); ++i) {
                g.text(info[i], box(side + 12, y + 41 + (i - infoTop) * 19.f, left - 24, 19),
                       i >= 4 ? pal.ink : pal.sub, 12, i == 4);
            }
            g.line({side, listY() - 2}, {x, listY() - 2}, highlighted(Divider::Info) ? pal.accent : pal.line);
        }
        if (!work() && files.empty() && !busy)
            g.text(L"无文件变更", box(side + 5, listY(), left - 10, 40), pal.sub, 14, false, true);
        if (!work())
            for (int i = fileTop; i < std::min(int(files.size()), fileTop + listRows()); ++i) {
                auto& f = files[i];
                float top = listY() + 25.f * (i - fileTop);
                auto r = box(side + 1, top, left - 2, 25);
                buttons.emplace_back(10000 + i, r);
                if (i == selected || hot == 10000 + i)
                    g.fill(r, i == selected ? pal.soft : pal.hover);
                g.text(wstring(1, f.code), box(side + 9, top, 22, 25), pal.accent, 13, true);
                float pos = side + 34;
                g.text(f.path, box(pos, top, x - pos - 6, 25), pal.ink, 13);
            }
        for (int i = lineTop; i < std::min(int(lines.size()), lineTop + rows(21)); ++i) {
            auto& line = lines[i];
            float top = y + 43 + 21.f * (i - lineTop);
            UINT color = line.starts_with(L"+")    ? (pal.bg == night.bg ? 0x79dfa9 : 0x087744)
                         : line.starts_with(L"-")  ? (pal.bg == night.bg ? 0xff979e : 0xb1283a)
                         : line.starts_with(L"@@") ? pal.accent
                                                   : pal.ink;
            if (color != pal.ink)
                g.fill(box(x + 1, top, w - x - 1, 21), color, 0, .09f);
            auto num = numbers[i];
            if (num.before)
                g.text(to_wstring(num.before), box(x + 2, top, 44, 21), pal.sub, 11, false, true);
            if (num.after)
                g.text(to_wstring(num.after), box(x + 46, top, 44, 21), pal.sub, 11, false, true);
            g.line({x + 91, top}, {x + 91, top + 21}, pal.line);
            if (horizontal < int(line.size()))
                g.text(line.substr(horizontal, 512), box(x + 98, top, w - x - 104, 21), color, 13);
        }
        bool sideActive = highlighted(Divider::Sidebar);
        g.line({side, 116}, {side, v - 36}, sideActive ? pal.accent : pal.line, sideActive ? 3.f : 1.f);
        g.fill(box(side - 2, (v + 80) / 2 - 16, 4, 32), sideActive ? pal.accent : pal.sub, 2);
    }
    void paint(Canvas& g) override {
        g.fill(box(0, 0, w, v), pal.bg);
        g.fill(box(0, 0, w, 54), pal.panel);
        g.glyph(Icon::Folder, box(18, 8, 38, 38), pal.accent);
        g.text(L"Git 仓库", box(62, 0, 80, 54), pal.ink, 18, true);
        tab = std::clamp(tab, 0, maxTabOffset());
        auto arrow = [&](int id, float left, UINT icon, bool enabled) {
            auto r = box(left, 10, 30, 34);
            if (enabled)
                button(g, id, r, icon);
            else
                g.glyph(icon, r, pal.sub);
        };
        arrow(7, 144, Icon::Prev, tab > 0);
        float x = tabStart;
        for (int i = tab; i < std::min(int(roots.size()), tab + tabCapacity()); ++i, x += tabStep) {
            auto r = box(x, 9, 145, 36);
            buttons.emplace_back(1000 + i, r);
            bool active = roots[i] == root && repo();
            g.fill(r, active ? pal.soft : hot == 1000 + i ? pal.hover : pal.bg, 8);
            g.text(roots[i].filename().wstring(), box(x + 10, 9, 125, 36), active ? pal.accent : pal.ink,
                   13, true);
        }
        arrow(8, x, Icon::Next, tab < maxTabOffset());
        button(g, 1, box(x + 32, 10, 38, 34), 0, false, L"＋");
        button(g, 901, box(w - 132, 10, 38, 34), Icon::Minimize);
        button(g, 903, box(w - 90, 10, 38, 34), IsZoomed(h) ? Icon::Restore : Icon::Maximize);
        button(g, 902, box(w - 48, 10, 38, 34), Icon::Close);
        g.fill(box(0, 53, w, 1), pal.line);
        g.fill(box(0, 54, w, 62), pal.panel);
        auto tool = [&](int id, float pos, UINT icon, const wchar_t* label, bool active = false) {
            auto r = box(pos, 56, 72, 58);
            if (id >= 13 && id <= 15 && syncDisabled()) {
                bool running = transfer && transfer->button == id;
                auto color = running ? pal.accent : pal.sub;
                g.glyph(icon, box(pos, 58, 72, 29), color);
                g.text(label, box(pos, 86, 72, 24), color, 13, true, true);
                if (running) {
                    float phase = float((GetTickCount64() / 75) % 10);
                    for (int i = 0; i < 10; ++i) {
                        float angle = (phase - i) * 0.62831853f;
                        float x = pos + 51 + 4.8f * std::cos(angle);
                        float y = 80 + 4.8f * std::sin(angle);
                        g.fill(box(x - 1.3f, y - 1.3f, 2.6f, 2.6f), color, 1.3f, 1.f - i * .09f);
                    }
                }
                return;
            }
            buttons.emplace_back(id, r);
            if (active || hot == id)
                g.fill(r, active ? pal.soft : pal.hover, 8);
            g.glyph(icon, box(pos, 58, 72, 29), pal.accent);
            g.text(label, box(pos, 86, 72, 24), active ? pal.accent : pal.ink, 13, true, true);
        };
        tool(1, 8, Icon::Monitor, L"本地", view == View::Home);
        tool(2, 82, Icon::Folder, L"添加");
        tool(3, 156, Icon::Download, L"克隆", view == View::Clone);
        if (!repo())
            home(g);
        else {
            tool(11, 252, Icon::Check, L"提交", work());
            tool(14, 326, Icon::Download, L"拉取");
            tool(15, 400, Icon::Up, L"推送");
            tool(13, 474, Icon::Refresh, L"获取");
            tool(29, w - 240, Icon::More, L"设置");
            tool(16, w - 162, Icon::Folder, L"文件夹");
            tool(12, w - 84, Icon::Refresh, L"刷新");
            workspace(g);
        }
        g.fill(box(0, v - 36, w, 36), pal.panel);
        auto footer = box(16, v - 36, w - 122, 36);
        if (syncing()) {
            auto& task = *transfer;
            g.glyph(Icon::Refresh, box(10, v - 36, 32, 36), pal.accent, 16);
            g.text(task.client.cancel ? L"正在取消…" : task.label + L"中…  " + task.progress,
                   box(46, v - 36, w - 140, 36), pal.accent, 13, true);
            button(g, 98, box(w - 84, v - 33, 72, 30), 0, false, L"取消");
        } else if (busy) {
            auto end = output.find_last_not_of(L"\n ");
            auto start = end == wstring::npos ? 0 : output.rfind(L'\n', end) + 1;
            g.text(status + L"  " + output.substr(start), footer, pal.accent, 13, true);
            button(g, 99, box(w - 84, v - 33, 72, 30), 0, false, L"取消");
        } else if (repo() && networkErrors.contains(root) && !failed) {
            const auto& issue = networkErrors.at(root);
            if (issue.fetch) {
                footer.right -= 100;
                button(g, 33, box(w - 180, v - 34, 96, 32), 0, false, L"重试获取");
            }
            g.text(issue.summary, footer, 0xe86859, 13);
            button(g, 32, box(w - 80, v - 34, 72, 32), 0, false, L"详情");
        } else {
            g.text(status.empty()
                       ? (detail.empty() ? L"Git for Windows   ·   F5 刷新   ·   Shift + 滚轮横向查看差异"
                                         : detail)
                       : status,
                   footer, failed ? 0xe86859 : pal.sub, 13);
            if (failed)
                button(g, 25, box(w - 80, v - 34, 72, 32), 0, false, L"详情");
            else if (!hash.empty())
                button(g, 26, box(w - 96, v - 34, 90, 32), 0, true, L"提交详情");
        }
    }
} browser;
} // namespace gitbox
namespace {
constexpr auto gitFolderKey = LR"(Software\Classes\Directory\shell\LiteBox.Git)";
constexpr auto gitBackgroundKey = LR"(Software\Classes\Directory\Background\shell\LiteBox.Git)";
}
bool gitMenuInstalled(HKEY root) {
    return RegGetValueW(root, gitFolderKey, nullptr, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS ||
           RegGetValueW(root, gitBackgroundKey, nullptr, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}
void gitMenuService(bool enable, HKEY root) {
    wchar_t path[32768]{};
    need(GetModuleFileNameW(nullptr, path, 32768) > 0);
    wstring exe = L"\"" + wstring(path) + L"\"";
    for (auto key : {gitFolderKey, gitBackgroundKey}) {
        if (!enable) {
            auto rc = RegDeleteTreeW(root, key);
            need(!rc || rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND);
            continue;
        }
        auto set = [&](const wchar_t* sub, const wchar_t* name, const wstring& value) {
            need(RegSetKeyValueW(root, sub, name, REG_SZ, value.c_str(), DWORD((value.size() + 1) * 2)) == ERROR_SUCCESS);
        };
        set(key, nullptr, L"汽水盒子 · 查看 Git 仓库");
        set(key, L"Icon", exe + L",0");
        set(key, L"MultiSelectModel", L"Single");
        set((wstring(key) + L"\\command").c_str(), nullptr,
            exe + (key == gitFolderKey ? LR"( --git "%1\.")" : LR"( --git "%V\.")"));
    }
    if (root == HKEY_CURRENT_USER)
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}
void showGit(fs::path folder) {
    gitbox::browser.show(std::move(folder));
}
void stopGit() {
    auto& b = gitbox::browser;
    ++b.generation;
    b.git.cancel = true;
    if (b.transfer) {
        b.transfer->client.cancel = true;
        KillTimer(b.h, b.syncTimer);
        b.transfer.reset();
    }
    b.settingsClient.cancel = true;
    b.settingsWorker.finish();
    b.worker.finish();
    b.nameField.reset();
    b.dispose();
}
