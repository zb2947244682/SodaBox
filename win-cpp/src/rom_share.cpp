#include "file_offer.hpp"
namespace gba {
namespace {
// Records contain only a slot number, a big-endian size and the core data.
// Slot 0 is the battery save. Oldest snapshots go first to preserve recency.
Bytes transferSaves(const fs::path& file, const Bytes& digest, bool skipInvalid = false) {
    Bytes empty, payload;
    Machine reader(file, file.parent_path(), {}, nullptr, false, &empty);
    need(reader.romHash() == digest);
    reader.savePath = file.parent_path() / file.stem() / (file.stem().wstring() + L".sav");
    auto append = [&](int slot, const Bytes& data) {
        payload.push_back(BYTE(slot));
        for (int shift : {24, 16, 8, 0})
            payload.push_back(BYTE(data.size() >> shift));
        payload.insert(payload.end(), data.begin(), data.end());
    };
    if (fs::is_regular_file(reader.savePath)) {
        auto size = fs::file_size(reader.savePath);
        need(size == 512 || size == 8192 || size == 32768 || size == 65536 || size == 131072 ||
             size == 131088);
        Bytes battery(size);
        need(bool(std::ifstream(reader.savePath, std::ios::binary)
                      .read(reinterpret_cast<char*>(battery.data()), size)));
        append(0, battery);
    }
    auto order = reader.recentSlots();
    for (auto i = order.rbegin(); i != order.rend(); ++i) {
        Bytes state;
        try {
            state = reader.portableSlot(*i);
        } catch (...) {
            if (!skipInvalid)
                throw;
            continue;
        }
        append(*i, state);
    }
    return payload;
}
}
Bytes lobbySaves(const fs::path& file, const Bytes& digest) {
    return transferSaves(file, digest, true);
}
std::jthread serveRoomFiles(const fs::path& file, const Bytes& digest, const wstring& ip,
                            std::string& suffix) {
    auto offer = std::make_shared<FileOffer>();
    offer->room = true;
    offer->transferSaves = transferSaves;
    offer->mode = 2;
    offer->file = file;
    offer->digest = digest;
    for (auto ch : ip)
        offer->address.push_back(static_cast<char>(ch));
    std::jthread worker([offer](std::stop_token stop) {
        offer->serve(stop);
        offer->phase.notify_all();
    });
    offer->phase.wait(FileOffer::Preparing);
    if (offer->phase == FileOffer::Ready)
        suffix = offer->code;
    return worker;
}
void shareRom(HWND owner, const fs::path& file, const Bytes& digest) {
    shareFile(owner, file, digest, false, false, transferSaves);
}
} // namespace gba
