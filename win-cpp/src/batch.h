#pragma once
#include "bili.h"
#include <map>
namespace bili {
struct Episode {
    Choice choice;
    int number{};
};
struct Selection {
    std::map<wstring, Episode> selected;
    void mark(const Listing& list, int i, bool on) {
        const auto& item = list.items.at(i);
        if (on)
            selected[item.url] = {item, (list.page - 1) * 30 + i + 1};
        else
            selected.erase(item.url);
    }
    vector<Episode> ordered() const {
        vector<Episode> result;
        for (auto& [url, episode] : selected)
            result.push_back(episode);
        std::sort(result.begin(), result.end(), [](auto& a, auto& b) { return a.number < b.number; });
        return result;
    }
};
enum class Stage { Waiting, Resolving, Receiving, Converting, Complete, Failed, Cancelled };
struct Update {
    Stage stage = Stage::Waiting;
    wstring detail;
    float fraction{};
    uint64_t bytes{};
};
struct Batch {
    vector<Episode> items;
    fs::path directory, explicitFile;
    bool audioOnly = false, numbered = false;
    int videoQuality{}, audioQuality{};
};
wstring outputName(wstring, bool);
const Stream& chooseTrack(const vector<Stream>&, int);
using Notify = std::function<void(size_t, Update)>;
using TransferJob =
    std::function<uint64_t(const Batch&, const Episode&, const Cancel&, std::function<void(Update)>)>;
uint64_t transferEpisode(const Batch&, const Episode&, const Cancel&, std::function<void(Update)>);
void runBatch(const Batch&, const Cancel&, Notify, const TransferJob& transfer = transferEpisode);
} // namespace bili
