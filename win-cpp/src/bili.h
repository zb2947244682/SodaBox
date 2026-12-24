#pragma once
#include "base.h"
namespace bili {
using Cancel = std::shared_ptr<std::atomic_bool>;
struct Stream {
    vector<wstring> urls;
    wstring label;
    uint64_t bytes{};
    int rate{}, quality{};
};
struct Choice {
    wstring title, url;
};
struct Listing {
    wstring label;
    vector<Choice> items;
    int selected = -1, page = 1, pages = 1;
};
struct Video {
    Listing list;
    wstring restriction;
    wstring title, author;
    Pic cover;
    int seconds{};
    vector<Stream> video, audio;
};
struct Link {
    wstring query;
    int page;
};
wstring shareTarget(const wstring&);
Link parse(wstring);
using SessionUpdate = std::function<void(wstring)>;
Video resolve(wstring, const Cancel&, const SessionUpdate& = {}, int page = 1);
bool saved();
wstring accountResponse(const Bytes&);
wstring account(const Cancel&);
void logout();
void login(const Cancel&, std::function<void(Pic, wstring)>);
using Progress = std::function<void(uint64_t, double, bool)>;
fs::path download(Stream, Stream, fs::path, const Cancel&, Progress, bool overwrite = false);
fs::path placeDownload(const fs::path&, const fs::path&, bool);
void storeDirectory(const fs::path& setting, const fs::path& folder);
fs::path readDirectory(const fs::path& setting);
void convert(const fs::path&, const fs::path&, const fs::path&, const Cancel&);
} // namespace bili
