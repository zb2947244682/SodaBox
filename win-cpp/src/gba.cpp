#include "gba.h"
#include "pack.h"
#include <bcrypt.h>
#include <fstream>
#include <set>
#include <mgba/core/core.h>
#include <mgba/core/log.h>
#include <mgba/core/blip_buf.h>
#include <mgba/gba/core.h>
#include <mgba-util/vfs.h>
extern "C" bool pcCheckMedia(mCore*, VFile*, int);
extern "C" bool pcBatteryDue(mCore*, unsigned*, bool);
extern "C" bool pcCompatibleState(mCore*, const void*);
namespace gba {
namespace {
Bytes read(const fs::path& path, size_t low, size_t high) {
    auto size = fs::file_size(path);
    need(size >= low && size <= high);
    Bytes data(size);
    need(bool(std::ifstream(path, std::ios::binary).read(reinterpret_cast<char*>(data.data()), size)));
    return data;
}
Bytes hash(const Bytes& bytes) {
    Bytes result(32);
    need(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<BYTE*>(bytes.data()),
                    ULONG(bytes.size()), result.data(), 32) >= 0);
    return result;
}
bool validSize(size_t n) {
    if (n % 256 == 16)
        n -= 16; // Optional mGBA real-time clock trailer.
    return n == 512 || n == 8192 || n == 32768 || n == 65536 || n == 131072;
}
// The logical boundary between the diaries is not the Flash bank boundary.
uint32_t word(const BYTE* p) {
    uint32_t result;
    memcpy(&result, p, sizeof result);
    return result;
}
uint32_t modDigest(const BYTE* part) {
    uint32_t h = 2166136261u;
    auto block = [&](int offset, int length) {
        for (int i = 0; i < length; ++i)
            h = (h ^ part[offset + i]) * 16777619u;
        if (offset != 4)
            h |= 0x80000000u;
    };
    block(4, 0x34f4);
    block(0x3500, 236);
    // The garden revision selects the exact extension blocks covered by the game.
    const unsigned revision = part[0x3a73];
    const auto pets = word(part + 0x3a74);
    if (part[0x3a72] != 0x4c || revision > 5)
        throw SaveMismatch{};
    block(0x3820, pets == 0 || pets == 0xffffffffu ? 596 : 600);
    if (revision >= 1)
        block(0x3740, 24);
    if (revision >= 2)
        block(0x3760, 164);
    if (revision >= 3)
        block(0x3810, 8);
    if (revision >= 4)
        block(0x3b00, 256);
    if (revision >= 5)
        block(0x3c00, 104);
    return h;
}
// Format migration only. The running core never needs a game identifier.
bool needsDiaryUpgrade(const Bytes& rom, const Bytes& save) {
    if (save.empty() || rom.size() != 0x1000000 || memcmp(rom.data() + 0xa0, "BOKUMONOGBA\0A4NJ", 16))
        return false;
    auto r = rom.data();
    bool sram = !memcmp(r + 0x77f570, "SRAM_V113", 9);
    if (memcmp(r + 0xfb3000, "FLASH1M_V103", 12)) {
        if (sram && save.size() != 32768)
            throw SaveMismatch{};
        return false;
    }
    if (sram || word(r + 0x6a4) != 0x47004800 || word(r + 0x6a8) != 0x08fb0001 ||
        word(r + 0x6e4) != 0x47004800 || word(r + 0x6e8) != 0x08fb0401)
        throw SaveMismatch{};
    bool header = !memcmp(save.data(), r + 0xe7a5c, 32);
    if (save.size() == 131072) {
        if (header || (save[0xf006] == 0xb4 && save[0xf007] == 0x5a) ||
            std::all_of(save.begin(), save.end(), [](BYTE b) { return b == 0xff; }))
            return false;
        throw SaveMismatch{};
    }
    if (!header || save.size() != 32768)
        throw SaveMismatch{};
    auto mask = word(save.data() + 32);
    if (!mask || mask > 3 || word(save.data() + 36) > 1)
        throw SaveMismatch{};
    for (int i = 0; i < 2; ++i) {
        if (!(mask & (1u << i)))
            continue;
        auto part = save.data() + (i ? 0x4014 : 40);
        uint32_t sum = 0, code = word(part + 0x34f8);
        for (int j = 4; j < 0x34f8; ++j)
            sum += part[j];
        if (word(part) != 0x34f4 || (code != sum && code != modDigest(part)))
            throw SaveMismatch{};
    }
    return true;
}
void backupDiary(const fs::path& path, const Bytes& original) {
    auto digest = hash(original);
    wstring id;
    for (int i = 0; i < 8; ++i) {
        id += L"0123456789abcdef"[digest[i] >> 4];
        id += L"0123456789abcdef"[digest[i] & 15];
    }
    auto target = path.parent_path() / (path.stem().wstring() + L".sram-" + id + L".sav.bak");
    auto file =
        CreateFileW(target.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD count = 0;
        bool ok = WriteFile(file, original.data(), DWORD(original.size()), &count, nullptr) &&
                  count == original.size() && FlushFileBuffers(file);
        CloseHandle(file);
        if (!ok) {
            DeleteFileW(target.c_str());
            need(false);
        }
    } else
        need(GetLastError() == ERROR_FILE_EXISTS);
    need(read(target, 32768, 32768) == original);
}
void quiet(mLogger*, int, mLogLevel, const char*, va_list) {
}
void clearAudio(mCore* core) {
    for (int i = 0; i < 2; i++)
        blip_clear(core->getAudioChannel(core, i));
}
} // namespace
int Settings::index(UINT key) const {
    auto it = std::find(keys.begin(), keys.end(), key);
    return it == keys.end() ? -1 : int(it - keys.begin());
}
bool Settings::assign(int button, UINT key) {
    if (button < 0 || button >= int(keys.size()) || key < VK_BACK || key > 254 || key == VK_ESCAPE ||
        key == VK_MENU || key == VK_CONTROL || key == VK_LWIN || key == VK_RWIN || key == VK_PROCESSKEY ||
        key == VK_PACKET || key == VK_SNAPSHOT || key == VK_PAUSE || key == VK_F1 || key == VK_F2 ||
        key == VK_F3 || key == VK_SHIFT || key == VK_OEM_3 || key == VK_F6 || key == VK_F7 ||
        key == VK_F8 || key == VK_F9 || key == VK_F11)
        return false;
    int other = index(key);
    if (other >= 0)
        std::swap(keys[button], keys[other]);
    else
        keys[button] = key;
    return true;
}
void Settings::save(const fs::path& file) const {
    Bytes data = {4, BYTE(speed), BYTE(mute)};
    for (auto key : keys)
        data.push_back(BYTE(key));
    data.push_back(BYTE(filter));
    data.push_back(BYTE(shell));
    saveFile(file, data);
}
Settings Settings::load(const fs::path& file) {
    Settings settings;
    if (!fs::exists(file))
        return settings;
    auto data = read(file, 15, 18);
    // Migrate only untouched legacy layouts. Version 4 keeps deliberate remaps to the old keys.
    constexpr BYTE oldKeys[] = {'X',     'Z', VK_BACK, VK_RETURN, VK_RIGHT, VK_LEFT, VK_UP,
                                VK_DOWN, 'S', 'A',     '3',       'V',      'C'};
    bool defaults = data[0] >= 1 && data[0] <= 3 && std::equal(data.begin() + 3, data.end() - 2, oldKeys);
    if (data[0] == 1 && data.size() == 15) {
        // Legacy layouts contained ten game keys and no speed binding.
        for (int i = 3; i < 13; ++i) {
            if (data[i] != '3' && data[i] != VK_SHIFT && data[i] != VK_OEM_3)
                continue;
            for (int j = 0; j < boostButton; ++j) {
                auto key = settings.keys[j];
                if (std::find(data.begin() + 3, data.begin() + 13, key) == data.begin() + 13) {
                    data[i] = BYTE(key);
                    break;
                }
            }
        }
        data.insert(data.begin() + 13, BYTE(settings.keys[boostButton]));
        data[0] = 2;
    }
    if (data[0] == 2 && data.size() == 16) {
        // Preserve custom bindings, even if both new defaults are already taken.
        for (int i : {turboA, turboB}) {
            auto end = data.end() - 2;
            UINT key = settings.keys[i];
            if (std::find(data.begin() + 3, end, key) != end) {
                for (UINT candidate = 'D'; candidate <= 'Z'; ++candidate)
                    if (candidate != settings.keys[turboB] &&
                        std::find(data.begin() + 3, end, candidate) == end) {
                        key = candidate;
                        break;
                    }
            }
            data.insert(end, BYTE(key));
        }
        data[0] = 3;
    }
    need((data[0] == 3 || data[0] == 4) && data.size() == 18);
    need(data[16] < BYTE(Filter::Count) && data[17] <= 1);
    settings.filter = Filter(data[16]);
    settings.shell = data[17] != 0;
    need(data[1] >= 1 && data[1] <= 8 && data[2] <= 1);
    settings.speed = data[1] == 1 ? 2 : data[1];
    settings.mute = data[2] != 0;
    if (defaults)
        return settings;
    for (int i = 0; i <= turboB; i++)
        need(settings.assign(i, data[3 + i]));
    need(std::equal(settings.keys.begin(), settings.keys.end(), data.begin() + 3));
    return settings;
}
void Machine::Release::operator()(mCore* c) const {
    c->unloadROM(c);
    mCoreConfigDeinit(&c->config);
    c->deinit(c);
}
Machine::~Machine() = default;
Machine::Machine(const fs::path& rom, const fs::path&, const fs::path& imported, const Machine* previous,
                 bool second, const Bytes* shadow, const Machine* seed)
    : video(screenW * screenH) {
    need(!_wcsicmp(rom.extension().c_str(), L".gba"));
    auto bytes = read(rom, 192, 32ull << 20);
    identity = hash(bytes);
    auto base = rom.stem();
    need(!base.empty() && base != L"." && base != L".." && base.native().back() != L'.' &&
         base.native().back() != L' ');
    auto folder = fs::absolute(rom).lexically_normal().parent_path() / base;
    if (!shadow)
        fs::create_directories(folder);
    savePath = folder / (base.wstring() + (second ? L".p2.sav" : L".sav"));
    // Serialize writers of the same sibling file, not all copies of a ROM.
    if (shadow) {
        need(shadow->empty() || validSize(shadow->size()));
        last = *shadow;
        savePath.clear();
    } else if (previous && !_wcsicmp(previous->savePath.c_str(), savePath.c_str())) {
        saveLock = previous->saveLock;
    } else {
        auto lock = CreateFileW(
            (savePath.wstring() + L".lock").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
            FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (lock == INVALID_HANDLE_VALUE) {
            auto reason = GetLastError();
            if (reason == ERROR_FILE_EXISTS || reason == ERROR_ALREADY_EXISTS ||
                reason == ERROR_SHARING_VIOLATION)
                throw SaveInUse{};
            throw std::runtime_error("GBA save lock");
        }
        saveLock = std::shared_ptr<void>(lock, CloseHandle);
    }
    if (seed) {
        need(second && !shadow && imported.empty() && seed->savePath != savePath);
        // Both writers are locked. Never replace even a zero-length or corrupt P2 file.
        auto missingOnly = [](const fs::path& src, const fs::path& dst) {
            if (fs::is_regular_file(src))
                fs::copy_file(src, dst, fs::copy_options::skip_existing);
        };
        missingOnly(seed->savePath, savePath);
        for (int i = 1; i <= slots; ++i)
            missingOnly(seed->statePath(i), statePath(i));
    }
    auto from = savePath;
    auto prior = from;
    if (!imported.empty())
        from = imported;
    if (!shadow && (!imported.empty() || fs::exists(from))) {
        last = read(from, 512, 131072 + 16);
        need(validSize(last.size()));
    }
    Bytes original;
    if (needsDiaryUpgrade(bytes, last)) {
        original.swap(last);
        last.assign(131072, 0xff);
        std::copy_n(original.begin(), 0x4014, last.begin());
        std::copy(original.begin() + 0x4014, original.end(), last.begin() + 0x10028);
        upgradedDiary = true;
    }
    static mLogger logger{quiet, nullptr};
    static const bool configured = (mLogSetDefaultLogger(&logger), true);
    (void)configured;
    auto c = GBACoreCreate();
    need(c != nullptr);
    mCoreInitConfig(c, nullptr);
    if (!c->init(c)) {
        mCoreConfigDeinit(&c->config);
        free(c);
        need(false);
    }
    core.reset(c);
    mCoreOptions options{};
    options.volume = 0x100;
    options.skipBios = true;
    mCoreConfigLoadDefaults(&c->config, &options);
    mCoreLoadConfig(c);
    c->setVideoBuffer(c, video.data(), screenW);
    c->setAudioBufferSize(c, 2048);
    for (int i = 0; i < 2; i++)
        blip_set_rates(c->getAudioChannel(c, i), c->frequency(c), sampleRate);
    seconds = double(c->frameCycles(c)) / c->frequency(c);
    auto source = VFileMemChunk(bytes.data(), bytes.size());
    need(source != nullptr);
    if (!c->isROM(source) || !c->loadROM(c, source)) {
        source->close(source);
        need(false);
    }
    auto sav = VFileMemChunk(last.data(), last.size());
    need(sav != nullptr);
    if (!c->loadSave(c, sav)) {
        sav->close(sav);
        need(false);
    }
    cartridge = sav;
    reset();
    if (!pcCheckMedia(c, sav, int(last.size())))
        throw SaveMismatch{};
    if (upgradedDiary) {
        need(battery() == last);
        if (!shadow)
            backupDiary(savePath, original);
    }
    if (!shadow && (!imported.empty() || upgradedDiary)) {
        if (!imported.empty() && fs::exists(prior))
            saveFile(savePath.parent_path() / (savePath.stem().wstring() + L".before-import.sav"),
                     read(prior, 1, 131072 + 16));
        saveFile(savePath, last);
    }
}
void Machine::reset() {
    core->reset(core.get());
    busyTicks = 0;
    clearAudio(core.get());
}
bool Machine::batteryDue(bool periodic) {
    return pcBatteryDue(core.get(), &busyTicks, periodic);
}
void Machine::run(unsigned keys) {
    auto c = core.get();
    c->setKeys(c, keys & 1023);
    c->runFrame(c);
    drainAudio();
}
void Machine::drainAudio() {
    auto c = core.get();
    samples = blip_read_samples(c->getAudioChannel(c, 0), audio.data(), 2048, 1);
    need(blip_read_samples(c->getAudioChannel(c, 1), audio.data() + 1, 2048, 1) == samples);
}
extern "C" {
void* gbaConnect(mCore*, mCore*, int64_t);
void gbaWireless(void*);
void gbaDisconnect(void*);
unsigned gbaTransfers(void*);
bool gbaLinkFrame(void*, unsigned, unsigned);
}
Cable::Cable(Machine& a, Machine& b, int64_t epoch, bool wireless) : side{&a, &b} {
    link = gbaConnect(a.core.get(), b.core.get(), epoch);
    if (link && wireless)
        gbaWireless(link);
    need(link != nullptr);
}
Cable::~Cable() {
    gbaDisconnect(link);
}
unsigned Cable::transfers() const {
    return gbaTransfers(link);
}
void Cable::run(unsigned first, unsigned second) {
    need(gbaLinkFrame(link, first, second));
    for (auto* machine : side)
        machine->drainAudio();
}
unsigned Cable::reg(int i, unsigned address, int value) {
    auto c = side[i]->core.get();
    if (value >= 0)
        c->busWrite16(c, 0x04000000 + address, uint16_t(value));
    return c->busRead16(c, 0x04000000 + address);
}
Pic Machine::picture() const {
    auto image = std::make_shared<Pixels>(screenW, screenH);
    for (size_t i = 0; i < video.size(); i++) {
        auto pixel = video[i];
        auto dst = image->data.data() + 4 * i;
        dst[0] = BYTE(pixel >> 16);
        dst[1] = BYTE(pixel >> 8);
        dst[2] = BYTE(pixel);
        dst[3] = 255;
    }
    return image;
}
Bytes Machine::battery() const {
    // Keep the complete memory file: an unaccessed Flash bank and the RTC trailer
    // can both extend beyond the size currently reported by savedataClone.
    auto n = cartridge->size(cartridge);
    if (!n)
        return last;
    need(n > 0 && validSize(size_t(n)));
    auto data = static_cast<BYTE*>(cartridge->map(cartridge, n, MAP_READ));
    need(data != nullptr);
    Finally release{[&] { cartridge->unmap(cartridge, data, n); }};
    return Bytes(data, data + n);
}
unsigned Machine::frameNumber() const {
    return core->frameCounter(core.get());
}
void Machine::flush(bool background) {
    if (savePath.empty())
        return;
    // Only the emulation thread reads mGBA. One immutable snapshot at a time
    // prevents stale writes racing an import or the final synchronous flush.
    if (pendingSave.valid()) {
        if (background && pendingSave.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        try {
            last = pendingSave.get();
        } catch (...) {
            if (background)
                throw;
            // Atomic replacement failed. Retry the newest snapshot synchronously.
        }
    }
    auto data = battery();
    if (!data.empty() && data != last) {
        if (!last.empty() && last.size() / 256 != data.size() / 256)
            throw SaveMismatch{};
        if (background) {
            pendingSave =
                std::async(std::launch::async, [path = savePath, snapshot = std::move(data)]() mutable {
                    saveFile(path, snapshot);
                    return std::move(snapshot);
                });
            return;
        }
        saveFile(savePath, data);
        last = std::move(data);
    }
}
void Machine::exportSave(const fs::path& path) {
    flush();
    need(!last.empty());
    saveFile(path, last);
}
fs::path Machine::statePath(int slot) const {
    need(slot > 0 && slot <= slots);
    return savePath.parent_path() / (savePath.stem().wstring() + L".slot-" + to_wstring(slot) + L".state");
}
Bytes Machine::portableState() const {
    Bytes state(core->stateSize(core.get()));
    need(!state.empty() && core->saveState(core.get(), state.data()));
    return state;
}
bool Machine::compatibleState(const BYTE* data) const {
    return pcCompatibleState(core.get(), data);
}
void Machine::loadPortable(const fs::path& path) {
    auto n = core->stateSize(core.get());
    auto data = read(path, n, n);
    flush();
    auto backup = portableState();
    if (!compatibleState(data.data()) || !core->loadState(core.get(), data.data())) {
        core->loadState(core.get(), backup.data());
        throw L"即时存档不兼容";
    }
    busyTicks = 0;
    clearAudio(core.get());
    run(0);
}
void Machine::snapshot(int slot) {
    flush();
    Bytes data = identity;
    data.resize(32 + core->stateSize(core.get()));
    need(core->saveState(core.get(), data.data() + 32));
    auto pixels = reinterpret_cast<const BYTE*>(video.data());
    data.insert(data.end(), pixels, pixels + video.size() * sizeof(UINT));
    auto checksum = hash(data);
    data.insert(data.end(), checksum.begin(), checksum.end());
    saveFile(statePath(slot), data);
}
Bytes Machine::slotState(int slot) const {
    return checkedSlot(statePath(slot));
}
Bytes Machine::checkedSlot(const fs::path& path) const {
    size_t n = 64 + core->stateSize(core.get()) + video.size() * sizeof(UINT);
    // Also accept portable snapshots produced by Android or extracted from a ZIP.
    if (fs::file_size(path) == core->stateSize(core.get()))
        return read(path, core->stateSize(core.get()), core->stateSize(core.get()));
    auto data = read(path, n, n);
    need(std::equal(identity.begin(), identity.end(), data.begin()));
    Bytes checksum(data.end() - 32, data.end());
    data.resize(n - 32);
    need(hash(data) == checksum);
    return data;
}
Bytes Machine::portableSlot(int slot) const {
    auto data = slotState(slot);
    size_t size = core->stateSize(core.get());
    if (data.size() == size)
        return data;
    return Bytes(data.begin() + 32, data.begin() + 32 + size);
}
void Machine::restoreLink(const Bytes& state) {
    if (state.empty())
        return;
    need(state.size() == core->stateSize(core.get()));
    auto backup = portableState();
    if (!compatibleState(state.data()) || !core->loadState(core.get(), state.data())) {
        core->loadState(core.get(), backup.data());
        throw L"联机即时存档不兼容";
    }
    busyTicks = 0;
    clearAudio(core.get());
}
vector<int> Machine::recentSlots(bool* skipped) const {
    vector<std::pair<fs::file_time_type, int>> candidates;
    for (int i = 1; i <= slots; ++i) {
        std::error_code ec;
        auto time = fs::last_write_time(statePath(i), ec);
        if (!ec)
            candidates.emplace_back(time, i);
        else if (skipped && ec != std::errc::no_such_file_or_directory)
            *skipped = true;
    }
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const auto& a, const auto& b) { return a.first > b.first; });
    vector<int> order;
    for (const auto& entry : candidates)
        order.push_back(entry.second);
    return order;
}
ResumeResult Machine::resumeLatest(Bytes* linked) {
    ResumeResult result;
    if (linked)
        linked->clear();
    if (upgradedDiary) return result;
    for (int number : recentSlots(&result.skipped)) {
        try {
            if (linked) {
                auto data = portableSlot(number);
                restoreLink(data);
                *linked = std::move(data);
            } else
                restore(number);
            result.slot = number;
            break;
        } catch (...) {
            result.skipped = true;
        }
    }
    return result;
}
void Machine::restore(int slot) {
    auto data = slotState(slot);
    if (data.size() == core->stateSize(core.get())) {
        loadPortable(statePath(slot));
        return;
    }
    auto backup = portableState();
    if (!compatibleState(data.data() + 32) || !core->loadState(core.get(), data.data() + 32)) {
        core->loadState(core.get(), backup.data());
        throw L"即时存档不兼容";
    }
    memcpy(video.data(), data.data() + 32 + core->stateSize(core.get()), video.size() * sizeof(UINT));
    busyTicks = 0;
    clearAudio(core.get());
}
// Validate staged files with an isolated core before publishing into the ROM library.
fs::path importBundle(const fs::path& zip, const fs::path& library) {
    auto progress = [](uint64_t, uint64_t) {};
    fs::path none;
    auto items = pack::read(zip, none, progress);
    need(items.size() <= 128);
    fs::path rom;
    for (auto& item : items)
        if (!item.folder && !_wcsicmp(item.name.extension().c_str(), L".gba")) {
            need(rom.empty() && !item.name.has_parent_path() && item.size >= 192 && item.size <= (32u << 20));
            rom = item.name;
        }
    need(!rom.empty());
    auto base = rom.stem().wstring();
    need(!base.empty() && base.back() != L'.' && base.back() != L' ');
    std::set<wstring> allowed{base + L".sav", base + L".png", base + L".current.state"};
    for (int i = 1; i <= slots; ++i)
        allowed.insert(base + L".slot-" + to_wstring(i) + L".state");
    vector<int> selected;
    std::set<wstring> payloadNames;
    uint64_t total = 0;
    bool hasSlot = false;
    for (int i = 0; i < int(items.size()); ++i) {
        auto& item = items[i];
        if (item.folder) {
            need(item.name == base);
            continue;
        }
        if (item.name != rom) {
            need(!item.name.has_parent_path() || item.name.parent_path() == base);
            if (!_wcsicmp(item.name.extension().c_str(), L".mp4"))
                continue;
            auto name = item.name.filename().wstring();
            bool start = name.starts_with(base + L"-") && name.ends_with(L".start.state");
            need((allowed.contains(name) || start) && payloadNames.insert(name).second);
            need(item.size && item.size <= (4u << 20));
            hasSlot |= name.starts_with(base + L".slot-");
        }
        selected.push_back(i);
        total += item.size;
    }
    need(total <= (64u << 20));
    auto directory = [](const fs::path& path) {
        fs::create_directories(path);
        need(fs::is_directory(path) && !(GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT));
    };
    directory(library);
    GUID id{};
    check(CoCreateGuid(&id));
    wchar_t token[40]{};
    StringFromGUID2(id, token, 40);
    auto stage = library / token;
    need(fs::create_directory(stage));
    bool keep = false;
    Finally clean{[&] {
        std::error_code ec;
        if (!keep)
            fs::remove_all(stage, ec);
    }};
    auto unpacked = stage / L"files";
    pack::read(zip, unpacked, progress, selected, total);
    auto data = unpacked / base;
    fs::create_directories(data);
    for (auto& name : payloadNames)
        if (fs::is_regular_file(unpacked / name))
            fs::rename(unpacked / name, data / name);
    if (!hasSlot && payloadNames.contains(base + L".current.state")) {
        auto slot = base + L".slot-1.state";
        fs::copy_file(data / (base + L".current.state"), data / slot);
        payloadNames.insert(slot);
    }
    Bytes battery;
    if (payloadNames.contains(base + L".sav"))
        battery = read(data / (base + L".sav"), 512, 131088);
    Machine probe(unpacked / rom, stage, {}, nullptr, false, &battery);
    for (auto& name : payloadNames)
        if (name.ends_with(L".state"))
            probe.loadPortable(data / name);

    // Keep imported progress ahead of unrelated local slots without deleting those slots.
    fs::path newest;
    for (int n = 1; n <= slots; ++n) {
        auto slot = data / (base + L".slot-" + to_wstring(n) + L".state");
        if (fs::exists(slot) && (newest.empty() || fs::last_write_time(slot) > fs::last_write_time(newest)))
            newest = slot;
    }
    if (!newest.empty())
        fs::last_write_time(newest, fs::file_time_type::clock::now());

    directory(library / base);
    auto lock = CreateFileW((library / base / (base + L".sav.lock")).c_str(), GENERIC_WRITE, 0, nullptr,
                            CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (lock == INVALID_HANDLE_VALUE)
        throw SaveInUse{};
    Finally unlock{[&] { CloseHandle(lock); }};
    // Rename on one volume. Retain the backup directory if rollback is interrupted.
    struct Change {
        fs::path source, target, backup;
        bool saved{}, installed{};
    };
    vector<Change> changes;
    auto plan = [&](const fs::path& relative) {
        auto dest = library / relative;
        auto flags = GetFileAttributesW(dest.c_str());
        need(flags == INVALID_FILE_ATTRIBUTES || !(flags & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)));
        changes.push_back({unpacked / relative, dest, stage / to_wstring(changes.size())});
    };
    for (auto& name : payloadNames)
        plan(fs::path(base) / name);
    plan(rom);
    try {
        for (auto& file : changes) {
            if (fs::exists(file.target)) {
                need(MoveFileW(file.target.c_str(), file.backup.c_str()));
                file.saved = true;
            }
            need(MoveFileW(file.source.c_str(), file.target.c_str()));
            file.installed = true;
        }
    } catch (...) {
        for (auto it = changes.rbegin(); it != changes.rend(); ++it) {
            if (it->installed && !MoveFileW(it->target.c_str(), it->source.c_str()))
                keep = true;
            if (it->saved && !MoveFileW(it->backup.c_str(), it->target.c_str()))
                keep = true;
        }
        throw;
    }
    return library / rom;
}

fs::path Machine::bundle(const fs::path& rom, const fs::path& target, const fs::path& clip,
                         const std::function<void(uint64_t, uint64_t)>& progress) {
    auto bytes = read(rom, 192, 32ull << 20);
    need(hash(bytes) == identity);
    flush();
    auto base = rom.stem().wstring();
    GUID id{};
    check(CoCreateGuid(&id));
    wchar_t token[40]{};
    StringFromGUID2(id, token, 40);
    auto temp = savePath.parent_path() / token;
    need(fs::create_directory(temp));
    Finally cleanup{[&] {
        std::error_code ec;
        fs::remove_all(temp, ec);
    }};
    auto game = temp / rom.filename();
    auto data = temp / base;
    need(fs::create_directory(data));
    saveFile(game, bytes);
    auto add = [&](const wstring& name, const Bytes& content) {
        saveFile(data / name, content);
    };
    auto image = png(*picture());
    add(base + L".png", image);
    auto shot = target;
    shot.replace_extension(L".png");
    if (!fs::exists(shot))
        saveFile(shot, image);
    if (!last.empty())
        add(base + L".sav", last);
    bool skipped = false;
    auto order = recentSlots(&skipped);
    need(!skipped);
    // Keep resume order even when an extractor rounds ZIP timestamps to two seconds.
    auto limit = fs::file_time_type::clock::now();
    for (int n : order) {
        auto file = data / statePath(n).filename();
        saveFile(file, portableSlot(n));
        auto modified = std::min(limit, fs::last_write_time(statePath(n)));
        fs::last_write_time(file, modified);
        limit = modified - std::chrono::seconds(2);
    }
    Bytes snapshot;
    if (order.empty() || clip.empty())
        snapshot = portableState();
    if (order.empty())
        add(base + L".slot-1.state", snapshot);
    if (!clip.empty()) {
        need(fs::is_regular_file(clip) && clip.extension() == L".mp4" && fs::file_size(clip) > 0);
        auto name = clip.stem().wstring() + L".start.state";
        auto n = core->stateSize(core.get());
        add(name, read(savePath.parent_path() / name, n, n));
        // Avoid copying a potentially large recording on filesystems supporting hard links.
        std::error_code ec;
        fs::create_hard_link(clip, data / clip.filename(), ec);
        if (ec)
            need(fs::copy_file(clip, data / clip.filename()));
    } else
        add(base + L".current.state", snapshot);
    return pack::create({game, data}, target, progress);
}
} // namespace gba
