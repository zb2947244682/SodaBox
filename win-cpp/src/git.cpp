#include "git.h"
#include <climits>
namespace gitbox {
Args split(const wstring& s, wchar_t sep) {
    Args a;
    for (size_t i = 0, j; i < s.size(); i = j + 1) {
        j = s.find(sep, i);
        a.push_back(s.substr(i, j - i));
        if (j == wstring::npos)
            break;
    }
    return a;
}
wstring defaultName(wstring s) {
    while (!s.empty() && (s.back() == '/' || s.back() == '\\'))
        s.pop_back();
    s = s.substr(s.find_last_of(L"/\\:") + 1);
    if (s.ends_with(L".git"))
        s.resize(s.size() - 4);
    if (s == L"." || s == L".." || s.find_first_of(L"<>\"|?*") != wstring::npos)
        return {};
    return s;
}
wstring executable() {
    wchar_t dir[32768]{};
    DWORD bytes = sizeof(dir);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\GitForWindows", L"InstallPath", RRF_RT_REG_SZ, nullptr,
                     dir, &bytes) == ERROR_SUCCESS) {
        auto p = fs::path(dir) / L"cmd/git.exe";
        if (fs::is_regular_file(p))
            return p.wstring();
    }
    for (auto var : {L"ProgramFiles", L"LOCALAPPDATA"}) {
        DWORD n = GetEnvironmentVariable(var, dir, 32768);
        if (!n || n >= 32768)
            continue;
        auto p = fs::path(dir) / (var[0] == 'P' ? L"Git/cmd/git.exe" : L"Programs/Git/cmd/git.exe");
        if (fs::is_regular_file(p))
            return p.wstring();
    }
    return {};
}
namespace {
wstring quote(const wstring& arg) {
    wstring s = L"\"";
    size_t slash = 0;
    for (auto c : arg) {
        if (c == '\\') {
            ++slash;
            continue;
        }
        s.append(c == '"' ? slash * 2 + 1 : slash, L'\\');
        slash = 0;
        s += c;
    }
    return s.append(slash * 2, L'\\') + L'"';
}
wstring decode(const std::string& s) {
    wstring t(s.size(), 0);
    t.resize(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), t.data(), int(t.size())));
    return t;
}
struct Handle {
    HANDLE h{};
    ~Handle() {
        if (h && h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
    }
};
struct Pipe {
    Handle read, write;
    std::string bytes;
    void open(SECURITY_ATTRIBUTES& sa) {
        need(CreatePipe(&read.h, &write.h, &sa, 0) != 0);
        need(SetHandleInformation(read.h, HANDLE_FLAG_INHERIT, 0) != 0);
    }
    bool drain(size_t limit) {
        DWORD n = 0;
        if (!PeekNamedPipe(read.h, nullptr, 0, nullptr, &n, nullptr) || !n)
            return false;
        char buf[32768];
        need(ReadFile(read.h, buf, std::min<DWORD>(n, sizeof(buf)), &n, nullptr) != 0);
        if (bytes.size() < limit)
            bytes.append(buf, n);
        return true;
    }
};
} // namespace
wstring Client::run(const fs::path& cwd, Args args, bool allowDiff) {
    if (cancel)
        throw wstring(L"已取消");
    auto exe = executable();
    if (exe.empty())
        throw wstring(L"请先安装 Git for Windows");
    wstring cmd = quote(exe) + L" --no-pager --literal-pathspecs -c color.ui=false -c core.quotepath=false "
                               L"-c i18n.logOutputEncoding=UTF-8 -c protocol.ext.allow=never";
    if (!cwd.empty())
        cmd += L" -C " + quote(cwd.wstring());
    for (auto& a : args)
        cmd += L" " + quote(a);
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    Pipe out, err;
    out.open(sa);
    err.open(sa);
    Handle in{CreateFile(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0,
                         nullptr)};
    Handle job{CreateJobObject(nullptr, nullptr)};
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    need(SetInformationJobObject(job.h, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) != 0);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = in.h;
    si.StartupInfo.hStdOutput = out.write.h;
    si.StartupInfo.hStdError = err.write.h;
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    Bytes storage(size);
    si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    need(InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size) != 0);
    Finally cleanup{[&] { DeleteProcThreadAttributeList(si.lpAttributeList); }};
    HANDLE handles[] = {in.h, out.write.h, err.write.h};
    need(UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles,
                                   sizeof(handles), nullptr, nullptr) != 0);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                        nullptr, &si.StartupInfo, &pi))
        throw wstring(L"无法启动 Git，请检查安装和参数长度");
    Handle process{pi.hProcess}, thread{pi.hThread};
    if (!AssignProcessToJobObject(job.h, process.h)) {
        TerminateProcess(process.h, 1);
        throw wstring(L"无法管理 Git 子进程");
    }
    need(ResumeThread(thread.h) != DWORD(-1));
    constexpr size_t cap = 16 * 1024 * 1024;
    auto last = GetTickCount64();
    size_t reported = 0;
    bool done = false;
    for (;;) {
        if (cancel)
            throw wstring(L"已停止，操作可能已部分完成，请刷新检查");
        bool work = out.drain(cap);
        work = err.drain(1024 * 1024) || work;
        if (progress && err.bytes.size() != reported && GetTickCount64() - last > 150) {
            reported = err.bytes.size();
            last = GetTickCount64();
            progress(decode(err.bytes.substr(reported > 512 ? reported - 512 : 0)));
        }
        if (!work && done)
            break;
        done = WaitForSingleObject(process.h, work ? 0 : 25) == WAIT_OBJECT_0;
    }
    DWORD code = 0;
    need(GetExitCodeProcess(process.h, &code) != 0);
    if (code && !(allowDiff && code == 1)) {
        auto msg = decode(err.bytes.empty() ? out.bytes : err.bytes);
        if (msg.size() > 8192)
            msg = msg.substr(0, 2048) + L"\n… 中间日志已省略 …\n" + msg.substr(msg.size() - 6144);
        throw msg.empty() ? L"Git 退出码 " + to_wstring(code) : msg;
    }
    if (out.bytes.size() >= cap)
        throw wstring(L"输出超过 16 MiB，请用外部工具查看");
    return decode(out.bytes);
}
CleanupPlan Client::previewCleanup(const fs::path& root) {
    if (!root.is_absolute() || !fs::exists(root / L".git"))
        throw wstring(L"请选择有效的仓库根目录");
    auto line = [&](Args args) {
        auto value = run(root, std::move(args));
        while (!value.empty() && (value.back() == L'\n' || value.back() == L'\r'))
            value.pop_back();
        return value;
    };
    auto top = fs::canonical(line({L"rev-parse", L"--show-toplevel"}));
    if (top == top.root_path() || !fs::equivalent(top, root))
        throw wstring(L"仓库根目录不匹配，已停止清理");
    auto gitDir = fs::path(line({L"rev-parse", L"--absolute-git-dir"}));
    for (auto marker : {L"MERGE_HEAD", L"CHERRY_PICK_HEAD", L"REVERT_HEAD", L"rebase-merge",
                        L"rebase-apply", L"sequencer", L"index.lock"})
        if (fs::exists(gitDir / marker))
            throw wstring(L"请先完成或中止正在进行的 Git 操作");
    CleanupPlan plan;
    plan.root = top;
    plan.head = line({L"rev-parse", L"--verify", L"HEAD^{commit}"});
    plan.staged = run(root, {L"diff", L"--cached", L"--no-renames", L"--name-status", plan.head, L"--"});
    plan.modified =
        run(root, {L"diff", L"--no-renames", L"--name-status", L"--ignore-submodules=dirty", L"--"});
    plan.removed = run(root, {L"clean", L"-nffdx"});
    return plan;
}
void Client::cleanup(const CleanupPlan& plan) {
    if (plan.empty())
        return;
    if (previewCleanup(plan.root) != plan)
        throw wstring(L"仓库内容已变化，请重新预览后再清理");
    // Restore the index and tracked files without moving any branch or resetting submodules.
    auto metadata = L"--git-dir=" + (plan.root / L".git").wstring();
    auto tree = L"--work-tree=" + plan.root.wstring();
    run(plan.root, {metadata, tree, L"restore", L"--source=" + plan.head, L"--staged", L"--worktree",
                    L"--no-recurse-submodules", L"--", L"."});
    run(plan.root, {metadata, tree, L"clean", L"-ffdx"});
    if (!previewCleanup(plan.root).empty())
        throw wstring(L"仍有未清理的内容，请检查文件占用、权限或子模块状态");
}
// Keep a lane reserved until the parent commit itself is visited.
GraphRow advanceGraph(Args& lanes, const Commit& c) {
    auto locate = [&](const wstring& id) {
        return int(std::find(lanes.begin(), lanes.end(), id) - lanes.begin());
    };
    auto allocate = [&] {
        int slot = locate(L"");
        if (slot == int(lanes.size()))
            lanes.emplace_back();
        return slot;
    };
    GraphRow row;
    row.lane = locate(c.hash);
    row.incoming = row.lane < int(lanes.size());
    if (!row.incoming)
        row.lane = allocate();
    for (int i = 0; i < int(lanes.size()); ++i)
        if (i != row.lane && !lanes[i].empty())
            row.through.push_back(i);
    lanes[row.lane].clear();
    for (auto& parent : split(c.parents, L' ')) {
        int to = locate(parent);
        if (to == int(lanes.size()))
            to = row.outgoing.empty() ? row.lane : allocate();
        lanes[to] = parent;
        row.outgoing.push_back(to);
    }
    return row;
}
vector<LineNumber> numberDiff(const Args& lines) {
    vector<LineNumber> result(lines.size());
    int before = 0, after = 0;
    for (size_t i = 0; i < lines.size(); ++i) {
        auto& s = lines[i];
        if (s.starts_with(L"@@ -")) {
            auto plus = s.find(L" +");
            if (plus == wstring::npos)
                continue;
            before = int(wcstol(s.c_str() + 4, nullptr, 10));
            after = int(wcstol(s.c_str() + plus + 2, nullptr, 10));
        } else if (before || after) {
            if (s.starts_with(L" ") || s.starts_with(L"-"))
                result[i].before = before++;
            if (s.starts_with(L" ") || s.starts_with(L"+"))
                result[i].after = after++;
        }
    }
    return result;
}
wstring displayUrl(wstring url) {
    auto scheme = url.find(L"://");
    if (scheme == wstring::npos)
        return url;
    auto begin = scheme + 3;
    auto end = url.find_first_of(L"?#", begin);
    if (end != wstring::npos)
        url.resize(end);
    auto at = url.rfind(L'@', url.find(L'/', begin));
    if (at != wstring::npos && at >= begin) {
        auto name = url.substr(begin, at - begin);
        if (!(url.starts_with(L"ssh://") && name.find(L':') == wstring::npos))
            url.erase(begin, at - begin + 1);
    }
    return url;
}
wstring Client::lfsStatus(const fs::path& root) {
    wstring version = L"未检测到客户端";
    try {
        auto s = run(root, {L"lfs", L"version"});
        if (s.starts_with(L"git-lfs/"))
            version = s.substr(0, s.find_first_of(L" \r\n"));
    } catch (const wstring&) {
        if (cancel)
            throw;
    }
    wstring config = L"未知", rules = L"未知";
    try {
        auto filters =
            run(root, {L"config", L"--get-regexp", LR"(^filter[.]lfs[.](clean|process|smudge)$)"}, true);
        config = filters.find(L"git-lfs") != wstring::npos ? L"已配置" : L"未检测到";
    } catch (const wstring&) {
        if (cancel)
            throw;
    }
    try {
        auto found = run(root,
                         {L"--no-literal-pathspecs", L"grep", L"--untracked", L"-l", L"-E",
                          L"^[[:space:]]*[^#[:space:]].*[[:space:]]filter=lfs([[:space:]]|$)", L"--",
                          L":(glob)**/.gitattributes"},
                         true);
        rules = found.empty() ? L"未检测到" : L"存在";
    } catch (const wstring&) {
        if (cancel)
            throw;
    }
    return L"LFS    " + version + L"     过滤器 " + config + L"     .gitattributes 规则 " + rules;
}
vector<Remote> Client::remotes(const fs::path& p) {
    vector<Remote> result;
    for (auto& name : split(run(p, {L"remote"}), L'\n')) {
        for (bool push : {false, true}) {
            Args args = {L"remote", L"get-url", L"--all"};
            if (push)
                args.push_back(L"--push");
            args.insert(args.end(), {L"--", name});
            for (auto& url : split(run(p, args), L'\n'))
                result.push_back({name, displayUrl(url), push});
        }
    }
    return result;
}
Args pushBranch(const wstring& local, const wstring& remote, const wstring& target) {
    return {L"push", L"--progress", L"--set-upstream",
            L"--",   remote,        L"refs/heads/" + local + L":refs/heads/" + target};
}
Args pullBranch(const Branch& b) {
    return {L"pull", L"--ff-only", L"--progress", L"--", b.remote, L"refs/heads/" + b.target};
}
void Client::deleteRemote(const fs::path& root, const Branch& b, bool force) {
    if (b.remote.empty() || b.target.empty() || b.hash.empty())
        throw wstring(L"无法确定远程分支，请刷新");
    if (!force && run(root, {L"rev-list", L"--count", b.hash, L"--not", L"HEAD", L"--"}) != L"0\n")
        throw wstring(L"远程分支仍有未合入当前分支的提交，已取消删除");
    auto ref = L"refs/heads/" + b.target;
    run(root, {L"push", L"--force-with-lease=" + ref + L":" + b.hash, L"--", b.remote, L":" + ref});
}
State Client::read(const fs::path& root, int page, bool all, bool remote, bool topo) {
    if (!fs::exists(root / L".git"))
        throw wstring(L"请选择含 .git 的仓库根目录");
    State state;
    auto rows =
        split(run(root, {L"status", L"--porcelain=v1", L"-z", L"-b", L"--no-renames", L"-uall"}), 0);
    if (rows.empty())
        throw wstring(L"读取仓库状态失败");
    state.branch = rows.front().substr(3);
    if (rows.front().starts_with(L"## No commits yet on "))
        state.head = state.branch.substr(std::wstring_view(L"No commits yet on ").size());
    state.remoteNames = split(run(root, {L"remote"}), L'\n');
    struct Tip {
        long long date;
        wstring ref, hash;
    };
    vector<Tip> tips;
    auto refs = run(root, {L"for-each-ref", L"--sort=-HEAD",
                           L"--format=%(HEAD)%09%(refname)%09%(upstream:short)%09%(upstream:remotename)%09%"
                           L"(upstream:remoteref)%09%(objectname)%09%(committerdate:unix)%09%(symref)",
                           L"refs/heads/", L"refs/remotes/"});
    for (auto& row : split(refs, L'\n')) {
        auto fields = split(row, L'\t');
        if (fields.size() != 7)
            continue; // Skip symbolic aliases such as origin/HEAD.
        bool tracking = fields[1].starts_with(L"refs/remotes/");
        if (all && (remote || !tracking))
            tips.push_back({fields[0] == L"*" ? LLONG_MAX : _wtoi64(fields[6].c_str()), fields[1], fields[5]});
        if (tracking) {
            Branch b;
            b.name = fields[1].substr(13);
            b.hash = fields[5];
            for (auto& candidate : state.remoteNames) {
                if (!b.name.starts_with(candidate + L"/"))
                    continue;
                if (!b.remote.empty()) {
                    b.remote.clear();
                    break;
                }
                b.remote = candidate;
                b.target = b.name.substr(candidate.size() + 1);
            }
            state.remoteBranches.push_back(std::move(b));
            continue;
        }
        state.branches.push_back({fields[1].substr(11),
                                  fields[2],
                                  fields[0] == L"*",
                                  {},
                                  fields[3],
                                  fields[4].starts_with(L"refs/heads/") ? fields[4].substr(11) : L"",
                                  fields[5]});
    }
    if (!state.branches.empty() && state.branches.front().current &&
        !state.branches.front().upstream.empty()) {
        auto& branch = state.branches.front();
        try {
            auto counts =
                run(root, {L"rev-list", L"--left-right", L"--count", L"HEAD...@{upstream}", L"--"});
            auto values = split(split(counts, L'\n').at(0), L'\t');
            if (values.size() == 2) {
                if (values[1] != L"0")
                    branch.progress = values[1] + L"↓";
                if (values[0] != L"0")
                    branch.progress += (branch.progress.empty() ? L"" : L" ") + values[0] + L"↑";
            }
        } catch (const wstring&) {
            if (cancel)
                throw;
            branch.progress = L"?";
        }
    }
    for (size_t i = 1; i < rows.size(); ++i) {
        auto& s = rows[i];
        if (s.size() < 4)
            continue;
        if (s[0] != ' ' && s[0] != '?')
            state.files.push_back({s.substr(3), s[0], true});
        if (s[1] != ' ')
            state.files.push_back({s.substr(3), s[1], false});
    }
    std::stable_partition(state.files.begin(), state.files.end(), [](auto& f) { return f.staged; });
    Args args = {L"log",
                 L"-z",
                 L"--date=iso",
                 L"--format=%H%x00%ad%x00%an%x00%D%x00%s%x00%P%x00%ae%x00%cn%x00%b",
                 topo ? L"--topo-order" : L"--date-order",
                 L"--skip=" + to_wstring(page * 100),
                 L"-101"};
    if (all) {
        // Keep the sidebar complete and in its original order. Only limit the log roots.
        if (state.head.empty() && (state.branches.empty() || !state.branches.front().current))
            tips.push_back({LLONG_MAX, L"HEAD", L"HEAD"});
        if (tips.empty())
            return state;
        std::stable_sort(tips.begin(), tips.end(), [](const Tip& a, const Tip& b) { return a.date > b.date; });
        if (tips.size() > historyBranchLimit)
            tips.resize(historyBranchLimit);
        args.insert(args.end(), {L"--decorate-refs=HEAD", L"--decorate-refs=refs/tags/*"});
        for (const auto& tip : tips)
            args.push_back(L"--decorate-refs=" + tip.ref);
        for (const auto& tip : tips)
            args.push_back(tip.hash);
        args.push_back(L"--");
    } else
        try {
            run(root, {L"rev-parse", L"--verify", L"HEAD"});
        } catch (const wstring&) {
            if (cancel)
                throw;
            return state;
        }
    auto fields = split(run(root, args), 0);
    for (size_t i = 0; i + 8 < fields.size(); i += 9)
        state.commits.push_back({fields[i], fields[i + 1], fields[i + 2], fields[i + 3],
                                 fields[i + 4], fields[i + 5], fields[i + 6], fields[i + 7],
                                 fields[i + 8]});
    return state;
}
vector<File> Client::changes(const fs::path& root, const wstring& hash) {
    auto names = split(run(root, {L"diff-tree", L"--root", L"--diff-merges=first-parent", L"--no-commit-id",
                                  L"-r", L"--name-status", L"--no-renames", L"-z", hash}),
                       0);
    vector<File> files;
    for (size_t i = 0; i + 1 < names.size(); i += 2)
        if (!names[i].empty())
            files.push_back({names[i + 1], names[i][0], false});
    return files;
}
Args stageAll(const vector<File>& files) {
    Args args = {L"--no-literal-pathspecs", L"add", L"-A", L"--", L"."};
    for (const auto& f : files)
        if (f.nested())
            args.push_back(L":(top,exclude,literal)" + f.path.substr(0, f.path.size() - 1));
    if (args.size() == 5)
        return {L"add", L"-A"};
    return args;
}
Args Client::diff(const fs::path& root, const wstring& hash, const File& file) {
    if (file.nested())
        return {L"此目录是独立的 Git 仓库，全部暂存会跳过它。", L"点击＋可将它作为独立仓库打开。"};
    Args a = {hash.empty() ? L"diff" : L"show", L"--no-ext-diff", L"--no-textconv", L"--no-renames"};
    if (!hash.empty())
        a.insert(a.end(), {L"--format=", L"--diff-merges=first-parent", hash});
    else if (file.staged)
        a.push_back(L"--cached");
    else if (file.code == '?')
        a.push_back(L"--no-index");
    a.push_back(L"--");
    if (file.code == '?')
        a.push_back(L"/dev/null");
    a.push_back(file.path);
    return split(run(root, a, file.code == '?'), L'\n');
}
} // namespace gitbox
