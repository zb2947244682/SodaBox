#include "git.h"
#include <fstream>
#include <iostream>
using namespace gitbox;
int main() {
    if (executable().empty())
        return 77;
    auto tmp = fs::temp_directory_path() / (L"LiteBox Git 测试 " + to_wstring(GetCurrentProcessId()));
    need(fs::create_directory(tmp));
    Finally cleanup{[&] {
        std::error_code ec;
        fs::remove_all(tmp, ec);
    }};
    Client c;
    try {
        auto a = tmp / L"工作 副本", b = tmp / L"clone", remote = tmp / L"remote.git";
        c.run(tmp, {L"init", L"--bare", L"-b", L"main", remote.wstring()});
        c.run(tmp, {L"init", L"-b", L"main", a.wstring()});
        c.run(a, {L"config", L"user.name", L"Test"});
        c.run(a, {L"config", L"user.email", L"test@example.invalid"});
        c.run(a, {L"config", L"commit.gpgsign", L"false"});
        c.run(a, {L"config", L"core.hooksPath", (tmp / L"no-hooks").wstring()});
        wstring p = L"-中文 [1].txt";
        std::ofstream(a / p) << "one\n";
        auto s = c.read(a, 0, false);
        need(s.files.size() == 1 && s.files[0].path == p);
        need(!c.diff(a, L"", s.files[0]).empty());
        c.run(a, {L"add", L"--", p});
        c.run(a, {L"reset", L"--", p});
        c.run(a, {L"add", L"--", p});
        c.run(a, {L"commit", L"-m", L"初始 \"内容\" & test"});
        s = c.read(a, 0, true);
        need(s.commits.size() == 1 && s.commits[0].title == L"初始 \"内容\" & test");
        auto hash = s.commits[0].hash;
        auto files = c.changes(a, hash);
        need(files.size() == 1 && files[0].path == p && !c.diff(a, hash, files[0]).empty());
        c.run(a, {L"remote", L"add", L"origin", remote.wstring()});
        c.run(a, {L"push", L"-u", L"origin", L"HEAD"});
        c.run(tmp, {L"clone", L"--", remote.wstring(), b.wstring()});
        std::ofstream(a / p) << "two\n";
        c.run(a, {L"add", L"--", p});
        std::ofstream(a / p) << "three\n";
        s = c.read(a, 0, false);
        need(s.files.size() == 2 && s.files[0].staged && !s.files[1].staged);
        need(c.diff(a, L"", s.files[0]) != c.diff(a, L"", s.files[1]));
        c.run(a, {L"reset", L"--", p});
        need(c.read(a, 0, false).files.size() == 1);
        c.run(a, {L"add", L"-A"});
        c.run(a, {L"commit", L"-m", L"next"});
        need(c.read(a, 0, false).branches.front().progress == L"1↑");
        c.run(a, {L"push"});
        c.run(b, {L"fetch"});
        auto behind = c.read(b, 0, false);
        need(behind.commits.size() == 1 && behind.branches.front().progress == L"1↓");
        need(behind.remoteBranches.size() == 1 && behind.remoteBranches.front().name == L"origin/main");
        c.run(b, pullBranch(behind.remoteBranches.front()));
        need(c.read(b, 0, false).branches.front().progress.empty());
        need(c.read(b, 0, false).commits.size() == 2);
        auto current = c.read(a, 0, true, false, true);
        need(current.commits.size() == 2 && current.commits[0].parents == hash);
        need(current.branches.size() == 1 && current.branches[0].current &&
             current.branches[0].upstream == L"origin/main");
        c.run(a, {L"branch", L"topic"});
        c.run(a, pushBranch(L"topic", L"origin", L"feature/demo"));
        c.run(b, {L"fetch"});
        auto feature = c.read(b, 0, false).remoteBranches.front();
        need(feature.target == L"feature/demo");
        c.run(b, {L"switch", L"-c", L"local", L"--track", L"--", L"refs/remotes/origin/feature/demo"});
        need(c.read(b, 0, false).branches.front().upstream == L"origin/feature/demo");
        c.run(b, {L"switch", L"main"});
        c.run(a, {L"switch", L"topic"});
        c.run(a, {L"commit", L"--allow-empty", L"-m", L"topic update"});
        c.run(a, pushBranch(L"topic", L"origin", L"feature/demo"));
        bool protectedTip = false;
        try {
            c.deleteRemote(b, feature, true);
        } catch (const wstring&) {
            protectedTip = true;
        }
        need(protectedTip);
        c.run(b, {L"fetch"});
        feature = c.read(b, 0, false).remoteBranches.front();
        bool unmerged = false;
        try {
            c.deleteRemote(b, feature, false);
        } catch (const wstring&) {
            unmerged = true;
        }
        need(unmerged);
        c.deleteRemote(b, feature, true);
        c.run(a, {L"switch", L"main"});
        c.run(a, {L"branch", L"-D", L"topic"});
        c.run(a, {L"fetch", L"--prune"});
        c.run(a, pushBranch(L"main", L"origin", L"merged"));
        c.run(a, {L"branch", L"--set-upstream-to=origin/main", L"main"});
        auto merged = c.read(a, 0, false).remoteBranches.back();
        need(merged.target == L"merged");
        c.deleteRemote(a, merged, false);
        need(c.read(a, 0, false).remoteBranches.size() == 1);
        auto urls = c.remotes(a);
        need(urls.size() == 2 && !urls.front().push && urls.back().push && urls.front().name == L"origin");
        need(displayUrl(L"https://user:pass@example.com/a.git?token=secret") ==
             L"https://example.com/a.git");
        need(displayUrl(L"git@example.com:team/demo.git") == L"git@example.com:team/demo.git");
        c.run(a, {L"branch", L"--", L"test", L"refs/heads/main"});
        c.run(a, {L"branch", L"-m", L"--", L"test", L"other"});
        c.run(a, {L"switch", L"--", L"other"});
        c.run(a, {L"branch", L"--set-upstream-to=origin/main", L"--", L"other"});
        c.run(a, {L"switch", L"--", L"main"});
        c.run(a, {L"branch", L"-d", L"--", L"other"});
        std::ofstream(a / L".gitattributes") << "*.dat filter=lfs diff=lfs merge=lfs -text\n";
        need(c.lfsStatus(a).ends_with(L"规则 存在"));
        c.run(a, {L"init", L"--", L"nested [1]"});
        std::ofstream(a / L"nested [1]" / L"inside.txt") << "independent";
        std::ofstream(a / L"outside.txt") << "parent";
        auto pending = c.read(a, 0, true);
        auto nested = std::find_if(pending.files.begin(), pending.files.end(),
                                   [](const File& f) { return f.nested(); });
        need(nested != pending.files.end() && !c.diff(a, L"", *nested).empty());
        c.run(a, stageAll(pending.files));
        need(c.run(a, {L"ls-files", L"--", L"nested [1]"}).empty());
        need(c.run(a, {L"ls-files", L"--", L"outside.txt"}) == L"outside.txt\n");
        auto beforeClean = c.run(a, {L"rev-parse", L"HEAD"});
        std::ofstream(a / L".gitignore") << ".env\ncache/\n";
        std::ofstream(a / L".env") << "private";
        fs::create_directories(a / L"cache" / L"sub");
        std::ofstream(a / L"cache" / L"sub" / L"log.txt") << "ignored";
        std::ofstream(a / p) << "changed";
        c.run(a, {L"add", L"--", p});
        fs::remove(a / p);
        auto plan = c.previewCleanup(a);
        need(!plan.empty() && plan.removed.contains(L".env") && plan.removed.contains(L"nested [1]") &&
             !plan.modified.empty() && plan.staged.contains(L"outside.txt"));
        need(fs::exists(a / L".env") && fs::exists(a / L"outside.txt"));
        std::ofstream(a / L"late.txt") << "late";
        bool refused = false;
        try {
            c.cleanup(plan);
        } catch (const wstring&) {
            refused = true;
        }
        need(refused && fs::exists(a / L"late.txt") && fs::exists(a / L".env"));
        c.cleanup(c.previewCleanup(a));
        need(c.previewCleanup(a).empty() && c.run(a, {L"rev-parse", L"HEAD"}) == beforeClean &&
             fs::exists(a / p) && !fs::exists(a / L"outside.txt") && !fs::exists(a / L"cache") &&
             !fs::exists(a / L".env") && !fs::exists(a / L"nested [1]") && fs::exists(b / L".git"));
        // Independent tips make it possible to count selected histories without shared ancestors.
        auto many = tmp / L"history";
        c.run(tmp, {L"init", L"-b", L"main", many.wstring()});
        c.run(many, {L"config", L"user.name", L"Test"});
        c.run(many, {L"config", L"user.email", L"test@example.invalid"});
        c.run(many, {L"config", L"commit.gpgsign", L"false"});
        need(c.read(many, 0, true).commits.empty());
        c.run(many, {L"commit", L"--allow-empty", L"-m", L"pinned"});
        for (int i = 0; i < 17; ++i) {
            auto name = L"tip-" + to_wstring(i);
            auto tip = c.run(many, {L"commit-tree", L"HEAD^{tree}", L"-m", name});
            tip.resize(tip.find_first_of(L"\r\n"));
            c.run(many, {L"update-ref", L"refs/remotes/origin/" + name, tip});
        }
        auto limited = c.read(many, 0, true);
        need(limited.branches.size() == 1 && limited.remoteBranches.size() == 17);
        need(limited.commits.size() == 15);
        need(std::any_of(limited.commits.begin(), limited.commits.end(),
                         [](const Commit& item) { return item.title == L"pinned" && item.refs.contains(L"main"); }));
        need(c.read(many, 0, true, false).commits.size() == 1);
        need(c.read(many, 0, false).commits.size() == 1);
        need(c.read(many, 0, true, true, true).commits.size() == 15);
        need(c.read(many, 1, true).commits.empty());
        Args lanes;
        Commit merge;
        merge.hash = L"m";
        merge.parents = L"a b";
        auto graph = advanceGraph(lanes, merge);
        need(graph.outgoing.size() == 2 && lanes.size() == 2);
        merge.hash = L"a";
        merge.parents = L"b";
        graph = advanceGraph(lanes, merge);
        need(graph.incoming && graph.outgoing.front() == 1 && lanes[0].empty());
        auto nums = numberDiff({L"@@ -12,2 +14,2 @@", L"-a", L"+b", L" c"});
        need(nums[1].before == 12 && !nums[1].after && nums[2].after == 14 && nums[3].before == 13 &&
             nums[3].after == 15);
        need(defaultName(L"git@github.com:microsoft/PowerToys.git") == L"PowerToys");
    } catch (const wstring& msg) {
        std::wcerr << msg;
        return 1;
    }
}
