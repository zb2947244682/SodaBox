#include "batch.h"
#include <format>
namespace bili {
wstring outputName(wstring name, bool mp3) {
    if (name.size() > 120)
        name.resize(120);
    if (!name.empty() && IS_HIGH_SURROGATE(name.back()))
        name.pop_back();
    for (auto& ch : name)
        if (ch < 32 || wcschr(L"<>:\"/\\|?*", ch))
            ch = L'_';
    while (!name.empty() && (name.back() == L'.' || name.back() == L' '))
        name.pop_back();
    if (name.empty())
        name = L"哔哩哔哩";
    auto stem = name.substr(0, name.find(L'.'));
    CharUpperBuffW(stem.data(), DWORD(stem.size()));
    if (stem == L"CON" || stem == L"AUX" || stem == L"PRN" || stem == L"NUL" ||
        (stem.size() == 4 && (stem.starts_with(L"COM") || stem.starts_with(L"LPT")) &&
         iswdigit(stem.back())))
        name = L"_" + name;
    return name + (mp3 ? L".mp3" : L".mp4");
}
const Stream& chooseTrack(const vector<Stream>& tracks, int preferred) {
    if (tracks.empty())
        throw L"无兼容音视频流";
    if (!preferred)
        return tracks.front();
    const Stream* best = nullptr;
    for (auto& stream : tracks) {
        if (stream.quality == preferred)
            return stream;
        if (stream.quality < preferred && (!best || best->quality < stream.quality))
            best = &stream;
    }
    return best ? *best : tracks.back();
}
uint64_t transferEpisode(const Batch& batch, const Episode& item, const Cancel& cancel,
                         std::function<void(Update)> report) {
    // Resolve at the head of the queue so expiring CDN addresses are never queued.
    if (!fs::is_directory(batch.directory))
        throw L"下载目录不可用";
    auto video = resolve(item.choice.url, cancel);
    if (!video.restriction.empty())
        throw video.restriction;
    if (batch.audioOnly && video.audio.empty())
        throw L"该视频没有音轨，无法导出 MP3";
    auto audio = video.audio.empty() ? Stream{} : chooseTrack(video.audio, batch.audioQuality);
    auto picture = batch.audioOnly ? Stream{} : chooseTrack(video.video, batch.videoQuality);
    auto expected = std::max<uint64_t>(1, picture.bytes + audio.bytes);
    auto path = batch.explicitFile;
    if (path.empty()) {
        auto name = video.title;
        if (batch.numbered || batch.items.size() > 1)
            name = std::format(L"{:03} - {}", item.number, name);
        path = batch.directory / outputName(name, batch.audioOnly);
    }
    const auto quality = batch.audioOnly ? L"MP3" : picture.label;
    report({Stage::Receiving, quality});
    auto actual = download(
        picture, audio, path, cancel,
        [&](uint64_t done, double speed, bool processing) {
            auto fraction = std::min(.99f, float(done) / float(expected));
            if (processing)
                report({Stage::Converting, batch.audioOnly ? L"转码中" : L"合并中", .99f, done});
            else
                report({Stage::Receiving, std::format(L"{:.1f} MB/s", speed / 1048576), fraction, done});
        },
        !batch.explicitFile.empty());
    return fs::file_size(actual);
}
void runBatch(const Batch& batch, const Cancel& cancel, Notify notify, const TransferJob& transfer) {
    for (size_t i = 0; i < batch.items.size() && !*cancel; ++i) {
        auto update = [&, i](Update state) { notify(i, std::move(state)); };
        update({Stage::Resolving, L"解析中"});
        try {
            auto bytes = transfer(batch, batch.items[i], cancel, update);
            update({Stage::Complete, L"已完成", 1, bytes});
        } catch (const wchar_t* error) {
            if (!*cancel)
                update({Stage::Failed, error});
        } catch (const wstring& error) {
            if (!*cancel)
                update({Stage::Failed, error});
        } catch (...) {
            if (!*cancel)
                update({Stage::Failed, L"解析或写入失败"});
        }
    }
}
} // namespace bili
