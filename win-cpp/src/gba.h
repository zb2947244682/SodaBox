#pragma once
#include "base.h"
#include <array>
#include <thread>
#include <future>
struct mCore;
struct VFile;
namespace recording {
class GameMovie;
}
namespace gba {
inline bool standalone = false;
inline std::function<void(HWND)> hostAbout;
HWND playerWindow();
struct SaveInUse {};
struct SaveMismatch {};
constexpr int screenW = 240, screenH = 160;
constexpr unsigned sampleRate = 48000;
constexpr int slots = 9;
Pic slotPicture(const fs::path& path, const Bytes& identity);
constexpr int boostButton = 10, turboA = 11, turboB = 12;
struct Turbo {
    unsigned phase[2]{};
    unsigned next(unsigned keys, unsigned active) {
        for (unsigned i = 0; i < 2; ++i) {
            unsigned mask = 1u << i;
            if (!(active & mask)) {
                phase[i] = 0;
                continue;
            }
            if (phase[i] < 2)
                keys |= mask;
            phase[i] = (phase[i] + 1) % 4;
        }
        return keys;
    }
};
constexpr const wchar_t* names[] = {L"A",  L"B", L"Select", L"Start", L"右",     L"左",    L"上",
                                    L"下", L"R", L"L",      L"倍速",  L"A 连发", L"B 连发"};
enum class Filter : BYTE {
    Original,
    Bilinear,
    Scale2,
    Scale3,
    Scale4,
    LCD,
    CRT,
    Color,
    Mmpx,
    Sharp,
    Xbr,
    Blend,
    Calibrated,
    Count
};
constexpr const wchar_t* filters[] = {
    L"原始像素",   L"双线性",    L"Scale2x",    L"Scale3x",  L"Scale4x",    L"LCD 网格",    L"CRT 扫描线",
    L"GBA 柔和色", L"MMPX 精细", L"锐利双线性", L"xBR 风格", L"帧混合防闪", L"GBA 原机校色"};
static_assert(std::size(filters) == size_t(Filter::Count));
Pic filterFrame(const Pic&, Filter, const Pic& previous = {});
struct Settings {
    Filter filter = Filter::Original;
    bool shell = true;
    std::array<UINT, turboB + 1> keys = {'J', 'K', VK_SPACE, VK_RETURN, 'D', 'A', 'W',
                                         'S', 'E', 'Q',      '3',       'U', 'I'};
    int speed = 2; // Fast-forward target. Start each session at normal speed.
    bool mute = false;
    int index(UINT key) const;
    bool assign(int button, UINT key);
    void save(const fs::path&) const;
    static Settings load(const fs::path&);
};
struct ResumeResult {
    int slot{};
    bool skipped{};
};
fs::path pickRomZip(HWND owner);
bool hasDownloadSource(const fs::path& settings, const fs::path& rom);
fs::path downloadRom(HWND owner, Worker& queue, const fs::path& settings, const fs::path& target = {});
void shareApk(HWND owner, const fs::path& root);
bool openApk(const fs::path& file);
fs::path pickApk(HWND owner, const fs::path& previous);
std::jthread serveRoomFiles(const fs::path& file, const Bytes& digest, const wstring& ip,
                            std::string& suffix);
void shareRom(HWND owner, const fs::path& file, const Bytes& digest);
struct Cable;
struct Machine {
    explicit Machine(const fs::path& rom, const fs::path& root, const fs::path& imported = {},
                     const Machine* previous = nullptr, bool second = false, const Bytes* shadow = nullptr,
                     const Machine* seed = nullptr);
    ~Machine();
    Machine(const Machine&) = delete;
    Machine& operator=(const Machine&) = delete;
    void reset();
    void run(unsigned keys);
    void drainAudio();
    bool batteryDue(bool periodic);
    friend struct Cable;
    const Bytes& initialSave() const { return last; }
    Pic picture() const;
    unsigned frameNumber() const;
    void flush(bool background = false);
    void exportSave(const fs::path&);
    void snapshot(int slot);
    Bytes battery() const;
    Bytes portableState() const;
    void loadPortable(const fs::path&);
    Bytes slotState(int slot) const;
    fs::path bundle(const fs::path& rom, const fs::path& target, const fs::path& video,
                    const std::function<void(uint64_t, uint64_t)>& progress);

    void restore(int slot);
    ResumeResult resumeLatest(Bytes* linked = nullptr);
    Bytes portableSlot(int slot) const;
    void restoreLink(const Bytes& state);
    vector<int> recentSlots(bool* skipped = nullptr) const;
    fs::path statePath(int slot) const;
    mCore* cheatCore() const { return core.get(); }
    fs::path savePath;
    const Bytes& romHash() const { return identity; }
    std::array<short, 4096> audio{};
    int samples{};
    double seconds{};

  private:
    struct Release {
        void operator()(mCore*) const;
    };
    std::shared_ptr<void> saveLock;
    VFile* cartridge{}; // Owned by mCore.
    std::unique_ptr<mCore, Release> core;
    vector<UINT> video;
    Bytes identity, last;
    unsigned busyTicks{};
    std::future<Bytes> pendingSave;
    bool compatibleState(const BYTE*) const;
    Bytes checkedSlot(const fs::path&) const;
};
struct Cable {
    Machine* side[2];
    void* link{};
    Cable(Machine& first, Machine& second, int64_t epoch, bool wireless = false);
    ~Cable();
    Cable(const Cable&) = delete;
    void run(unsigned first, unsigned second);
    unsigned transfers() const;
    unsigned reg(int sideIndex, unsigned address, int value = -1);
};
Bytes lobbySaves(const fs::path&, const Bytes&);
struct GameControls {
    std::atomic_uint keys{}, rapid{};
    std::atomic_bool muted{};
    std::atomic<std::shared_ptr<recording::GameMovie>> capture;
};
struct RoomView {
    Pic frame;
    wstring status, code;
    unsigned invitations{};
    bool streaming{}, paired{}, finished{}, failed{};
};
struct RoomSession {
    static constexpr UINT refresh = WM_APP + 471;
    fs::path rom;
    bool online = false, host = false;
    virtual ~RoomSession() = default;
    virtual void start(HWND, std::shared_ptr<GameControls>) = 0;
    virtual RoomView view() = 0;
    virtual void peopleMenu() = 0;
    virtual void waiting(Canvas&, R, float) = 0;
    virtual void cancel() = 0;
};
std::unique_ptr<RoomSession> linkGames(HWND owner, const fs::path& rom,
                                       const std::function<bool(std::promise<Bytes>*)>& prepare,
                                       const fs::path& root, bool lobby = false);
fs::path importBundle(const fs::path& zip, const fs::path& library);
fs::path pick(HWND owner, bool save, bool exporting = false, bool instant = false,
              const wstring& base = L"game", const fs::path& folder = {}, bool allowZip = false);
} // namespace gba
