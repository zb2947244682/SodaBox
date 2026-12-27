#pragma once
#include "base.h"
namespace gitbox {
using Args = vector<wstring>;
inline constexpr int historyBranchLimit = 15;
struct Commit {
    wstring hash, date, author, refs, title, parents, email, committer, body;
};
struct GraphRow {
    int lane = 0;
    bool incoming = false;
    vector<int> through, outgoing;
};
GraphRow advanceGraph(Args&, const Commit&);
struct LineNumber {
    int before = 0, after = 0;
};
vector<LineNumber> numberDiff(const Args&);
struct File {
    wstring path;
    wchar_t code;
    bool staged;
    // With status -uall, a trailing slash denotes an untracked repository boundary.
    bool nested() const { return code == '?' && path.ends_with(L"/"); }
};
Args stageAll(const vector<File>&);
struct Branch {
    wstring name, upstream;
    bool current = false;
    wstring progress, remote, target, hash;
};
Args pushBranch(const wstring& local, const wstring& remote, const wstring& target);
Args pullBranch(const Branch&);
struct Remote {
    wstring name, url;
    bool push;
};
wstring displayUrl(wstring);
struct State {
    vector<Branch> branches;
    vector<Branch> remoteBranches;
    Args remoteNames;
    wstring branch, head;
    vector<File> files;
    vector<Commit> commits;
};
struct CleanupPlan {
    fs::path root;
    wstring head, staged, modified, removed;
    bool empty() const { return staged.empty() && modified.empty() && removed.empty(); }
    bool operator==(const CleanupPlan&) const = default;
};
struct Client {
    CleanupPlan previewCleanup(const fs::path&);
    void cleanup(const CleanupPlan&);
    std::atomic_bool cancel = false;
    std::function<void(wstring)> progress;
    wstring run(const fs::path&, Args, bool allowDiff = false);
    void deleteRemote(const fs::path&, const Branch&, bool force);
    wstring lfsStatus(const fs::path&);
    vector<Remote> remotes(const fs::path&);
    State read(const fs::path&, int page, bool all, bool remote = true, bool topo = false);
    vector<File> changes(const fs::path&, const wstring&);
    Args diff(const fs::path&, const wstring&, const File&);
};
wstring executable();
wstring defaultName(wstring);
Args split(const wstring&, wchar_t);
} // namespace gitbox
