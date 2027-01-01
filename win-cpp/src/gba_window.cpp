#include "gba_audio.hpp"
#include <wincodec.h>
#include "gba.h"
#include "../arcade/orbit_frame.hpp"
#include "../arcade/game_input.hpp"
#include "cheats.h"
#include "gamepad.h"
#include "game_ink.h"
#include "speed_audio.h"
#include "record.h"
#include "tools.h"
#include "support.h"
#include <shlobj.h>
#include <mmsystem.h>
#include <chrono>
#include <format>
#include <fstream>
extern fs::path dataDir();
std::function<void(const fs::path&,bool)> arcadeGameChanged;
namespace gba {
namespace {
wstring keyName(UINT vk) {
    auto sc = MapVirtualKey(vk, MAPVK_VK_TO_VSC_EX);
    wchar_t text[80]{};
    LONG code = LONG((sc & 255) << 16);
    if ((sc & 0xff00) == 0xe000)
        code |= 1 << 24;
    if (sc && GetKeyNameText(code, text, 80))
        return text;
    return L"VK " + to_wstring(vk);
}
wstring boostHint(const Settings& config) {
    auto key = keyName(config.keys[boostButton]);
    return standalone ? L"按住 " + key + L" 临时加速 · 菜单选择持续倍速"
                      : L"按住 " + key + L" 加速 · Shift+" + key + L" 锁定或取消";
}
struct Mapping final : Panel {
    gamepad::Bindings* pad{};
    fs::path padFile;
    Settings draft;
    int capture = -1;
    wstring note = L"点击按键后按新键。重复的键会互换，Esc 取消。";
    void action(int id) override {
        if (id == 1) {
            end(1);
            return;
        }
        if (id == 2) {
            hide();
            return;
        }
        if (id == 3) {
            draft.keys = Settings{}.keys;
            capture = -1;
            note = L"已恢复默认按键，点击保存生效。";
        }
        if (id == 4) {
            capture = -1;
            gamepad::edit(h, *pad, padFile);
            note = L"键盘与手柄分别保存。";
        }
        if (id >= 10 && id <= 10 + turboB) {
            capture = id - 10;
            note = L"正在设置 " + wstring(names[capture]) + L"，请按新键。";
        }
        redraw();
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_KEYDOWN && capture != -1) {
            if (b & (1LL << 30))
                return 0;
            if (a == VK_ESCAPE) {
                capture = -1;
                note = L"已取消本次修改";
            } else if (draft.assign(capture, UINT(a))) {
                capture = -1;
                note = L"设置完成，点击保存生效。";
            } else
                note = L"此键为保留快捷键，请换一个键。";
            redraw();
            return 0;
        }
        return Panel::event(m, a, b);
    }
    void paint(Canvas& g) override {
        button(g, 4, box(w - 194, 10, 124, 36), 0, false, L"手柄映射", true);
        g.text(L"按键映射", box(24, 8, 220, 42), pal.ink, 19, true);
        button(g, 2, box(w - 56, 8, 38, 38), Icon::Close);
        g.text(note, box(24, 52, w - 48, 32), pal.sub, 14);
        constexpr int order[] = {6, 7, 5, 4, 2, turboA, 0, 1, 9, 8, 3, turboB};
        for (int n = 0; n < 12; n++) {
            int i = order[n];
            float x = 22 + (n / 6) * 236.f, y = 88 + (n % 6) * 46.f;
            g.fill(box(x, y, 220, 42), pal.panel, 9);
            g.text(names[i], box(x + 14, y, 64, 44), pal.ink, 14, true);
            button(g, 10 + i, box(x + 80, y + 4, 136, 36), 0, true,
                   capture == i ? L"按下新键…" : keyName(draft.keys[i]), capture == i);
        }
        g.fill(box(22, 366, 456, 44), pal.panel, 9);
        g.text(L"倍速", box(36, 366, 64, 44), pal.ink, 14, true);
        button(g, 10 + boostButton, box(102, 370, 136, 36), 0, true,
               capture == boostButton ? L"按下新键…" : keyName(draft.keys[boostButton]),
               capture == boostButton);
        g.text(standalone ? L"长按倍速键；Shift 切换连发" : L"倍速和连发均可用 Shift 切换",
               box(250, 366, 222, 44), pal.sub, 13);
        button(g, 3, box(20, v - 62, 124, 40), Icon::Undo, false, L"恢复默认");
        button(g, 2, box(w - 212, v - 62, 76, 40), 0, false, L"取消");
        button(g, 1, box(w - 126, v - 62, 104, 40), Icon::Save, false, L"保存", true);
    }
};
struct SlotGallery final : Panel {
    int selected;
    std::array<Pic, slots> images{};
    std::array<bool, slots> occupied{};
    std::array<ComPtr<ID2D1Bitmap>, slots> textures{};
    explicit SlotGallery(int slot) : selected(slot) {}
    void drop() override { for (auto& texture : textures) texture.Reset(); }
    void action(int id) override {
        if (id >= 1 && id <= slots) {
            selected = id;
            redraw();
        } else if (id == slots + 3) end(selected);
        else if (id == slots + 1 || (id == slots + 2 && occupied[selected-1])) end(id);
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_KEYDOWN) {
            if (a >= '1' && a <= '9') action(int(a-'0'));
            else if (a == VK_RIGHT || a == VK_LEFT || a == VK_UP || a == VK_DOWN) {
                int step = a == VK_RIGHT ? 1 : a == VK_LEFT ? -1 : a == VK_UP ? -3 : 3;
                action((selected-1+step+slots)%slots+1);
            } else if (a == VK_RETURN) end(selected);
            else return Panel::event(m,a,b);
            return 0;
        }
        return Panel::event(m,a,b);
    }
    void paint(Canvas& g) override {
        g.fill(box(0,0,w,v),pal.panel);
        g.text(L"存档管理",box(16,4,120,34),pal.ink,17,true);
        g.text(L"Shift + 1–9 存档    Ctrl + 1–9 读档",box(142,4,w-150,34),pal.sub,12,false,true);
        float cw=(w-48)/3, ch=(v-112)/3;
        for(int i=0;i<slots;++i) {
            float x=14+(cw+10)*(i%3), y=42+(ch+8)*(i/3);
            bool active=selected==i+1;
            R card=box(x,y,cw,ch);
            buttons.emplace_back(i+1,card);
            g.fill(card,active || hot==i+1 ? pal.accent : pal.sub,9);
            g.fill(orbit::inset(card,active?2.f:1.f),pal.panel,8);
            float hgt=std::min(ch-32,(cw-12)/1.5f);
            R area=box(x+(cw-hgt*1.5f)/2,y+6,hgt*1.5f,hgt);
            if(images[i]) g.bitmap(*images[i],textures[i],area);
            else g.text(occupied[i]?L"暂无快照":L"空槽位",area,pal.sub,13,false,true);
            g.text((active?L"✓  槽位 ":L"槽位 ")+to_wstring(i+1),box(x,y+ch-26,cw,24),
                   active?pal.accent:pal.ink,13,true,true);
        }
        float bw=(w-48)/3;
        button(g,slots+1,box(14,v-44,bw,34),Icon::Save,false,occupied[selected-1]?L"覆盖存档":L"保存");
        if(occupied[selected-1]) button(g,slots+2,box(24+bw,v-44,bw,34),Icon::History,false,L"读取");
        button(g,slots+3,box(34+2*bw,v-44,bw,34),Icon::Check,false,L"选用槽位");
    }
};
struct CaptureOptions final : Panel {
    bool voice = false, effects = true, network = false;
    int keys = 0, scale = recording::GameMovie::defaultScale;
    void action(int id) override {
        if (id == 1)
            end(1);
        if (id == 2)
            hide();
        if (id == 3)
            voice = !voice;
        if (id == 4)
            effects = !effects;
        if (id == 5)
            keys = (keys + 1) % 3;
        if (id >= 6 && id <= 8)
            scale = 1 << (id - 6);
        redraw();
    }
    void paint(Canvas& g) override {
        g.text(L"录制游戏", box(22, 8, w - 44, 42), pal.ink, 19, true);
        g.text(L"MP4  ·  游戏画面与声音  ·  最长 2 小时", box(22, 48, w - 44, 32), pal.sub, 14);
        button(g, 3, box(22, 91, 160, 40), voice ? Icon::Check : 0, voice, L"麦克风", voice);
        button(g, 4, box(194, 91, 174, 40), effects ? Icon::Check : 0, effects, L"录入滤镜", effects);
        button(g, 5, box(22, 143, 346, 40), Icon::Keyboard, keys != 0,
               keys == 1   ? L"按钮操作 · 左下角红色手柄"
               : keys == 2 ? L"按钮操作 · 底部按键栏"
                           : L"按钮操作 · 关闭");
        constexpr int offset = 90;
        {
            g.text(std::format(L"录制倍率    {} × {} 像素", screenW * scale,
                               screenH * scale + (keys == 2 ? 64 : 0)),
                   box(22, 192, 346, 30), pal.sub, 14);
            for (int i = 0; i < 3; ++i) {
                bool selected = scale == (1 << i);
                button(g, 6 + i, box(22 + 118 * i, 228, 110, 40), 0, selected,
                       i == 0   ? L"原始（1×）"
                       : i == 1 ? L"2×"
                                : L"4×",
                       selected);
            }
        }
        g.text(network ? L"录制本机画面，联机不生成录像起点。" : L"确认后立即录制，自动保存独立起点。",
               box(22, 192 + offset, w - 44, 30), pal.sub, 13);
        button(g, 2, box(150, 235 + offset, 90, 38), 0, false, L"取消");
        button(g, 1, box(248, 235 + offset, 120, 38), Icon::Capture, false, L"开始录制", true);
    }
};
// Match exactly <ROM>-yyyyMMdd-HHmmss-SSS[ (n)].mp4, even when one game
// name is the prefix of another. Only include clips with a matching start.
fs::path latestClip(const fs::path& rom) {
    auto dir = rom.parent_path() / rom.stem();
    if (!fs::is_directory(dir))
        return {};
    auto prefix = rom.stem().wstring() + L"-";
    fs::path result;
    wstring latest;
    fs::file_time_type newest{};
    for (auto& e : fs::directory_iterator(dir)) {
        auto path = e.path();
        if (_wcsicmp(path.extension().c_str(), L".mp4"))
            continue;
        auto stem = path.stem().wstring();
        if (_wcsnicmp(stem.c_str(), prefix.c_str(), prefix.size()) != 0)
            continue;
        auto suffix = stem.substr(prefix.size());
        if (suffix.size() < 19)
            continue;
        auto stamp = suffix.substr(0, 19);
        bool valid = true;
        for (size_t i = 0; i < stamp.size(); ++i)
            if (i == 8 || i == 15 ? stamp[i] != L'-' : stamp[i] < L'0' || stamp[i] > L'9')
                valid = false;
        if (!valid)
            continue;
        auto rest = suffix.substr(19);
        if (!rest.empty() &&
            (rest.size() < 4 || !rest.starts_with(L" (") || rest.back() != L')' ||
             rest.substr(2, rest.size() - 3).find_first_not_of(L"0123456789") != wstring::npos))
            continue;
        auto start = dir / (stem + L".start.state");
        if (!fs::is_regular_file(start) || !e.is_regular_file() || !e.file_size())
            continue;
        if (stamp > latest || (stamp == latest && e.last_write_time() > newest)) {
            latest = stamp;
            newest = e.last_write_time();
            result = path;
        }
    }
    return result;
}
enum class Op { Open, Snapshot, Restore, Reset, Import, Export, ReadState, WriteState, Bundle, StartMovie };
struct Command {
    Op op;
    int slot = 1;
    fs::path path, video;
    std::shared_ptr<recording::GameMovie> movie;
};
struct Update {
    Pic frame;
    wstring message, title;
    fs::path folder;
    bool error{};
    fs::path exported;
    int restoredSlot{};
    Bytes digest;
};
struct Session : GameControls {
    cheats::Channel codes;
    std::optional<std::promise<Bytes>> handoff;
    std::atomic_uint progress{};
    std::atomic_int speed{1};
    std::atomic_bool paused{true}, quit{}, pendingFrame{};
    HANDLE wake = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    std::mutex guard;
    std::deque<Command> commands;
    ~Session() {
        if (wake)
            CloseHandle(wake);
    }
    void send(Command command) {
        std::lock_guard lock(guard);
        commands.push_back(std::move(command));
        SetEvent(wake);
    }
    void run(const fs::path& root, const std::function<void(Update)>& publishUpdate) {
        using Clock = std::chrono::steady_clock;
        using namespace std::chrono_literals;
        std::unique_ptr<Machine> game;
        cheats::Engine engine;
        fs::path rom;
        Audio audio;
        SpeedAudio mix{};
        Turbo turbo;
        bool soundError = false, saveError = false;
        auto deadline = Clock::now(), nextSave = deadline + 2s;
        auto timer = CreateWaitableTimerEx(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                           TIMER_ALL_ACCESS);
        Finally closeTimer{[&] {
            if (timer)
                CloseHandle(timer);
        }};
        auto flush = [&](bool background = false) {
            try {
                if (game)
                    game->flush(background);
                saveError = false;
            } catch (...) {
                if (!saveError || quit)
                    publishUpdate({{}, L"写入 .sav 失败，请检查磁盘空间与权限。", {}, {}, true});
                saveError = true;
            }
        };
        Finally finish{flush};
        for (;;) {
            std::deque<Command> batch;
            {
                std::lock_guard lock(guard);
                batch.swap(commands);
            }
            for (auto& command : batch) {
                Update update;
                auto slot = command.slot;
                auto label = L"槽位 " + to_wstring(slot);
                try {
                    switch (command.op) {
                    case Op::Open:
                    case Op::Import: {
                        audio.silence();
                        if (game)
                            game->flush();
                        bool importing = command.op == Op::Import;
                        auto file = importing ? rom : fs::absolute(command.path).lexically_normal();
                        if (!importing && !_wcsicmp(file.extension().c_str(), L".zip")) {
                            wstring exe(32768, 0);
                            auto size = GetModuleFileNameW(nullptr, exe.data(), DWORD(exe.size()));
                            need(size && size < exe.size());
                            exe.resize(size);
                            file = importBundle(file, fs::path(exe).parent_path() / L"ROM");
                        }
                        auto next = std::make_unique<Machine>(
                            file, root, importing ? command.path : fs::path{}, game.get());
                        rom = file;
                        game = std::move(next);
                        mix.rate = 0;
                        engine.start(fs::path(game->savePath).replace_extension(L".cheats.txt"),
                                     game->cheatCore());
                        auto resumed = importing ? ResumeResult{} : game->resumeLatest();
                        update.restoredSlot = resumed.slot;
                        if (!resumed.slot)
                            game->run(0);
                        update.frame = game->picture();
                        update.title = rom.filename().wstring();
                        update.folder = game->savePath.parent_path();
                        update.digest = game->romHash();
                        update.message = importing ? L"已导入 .sav 并重新启动游戏" : L"游戏已加载";
                        if (resumed.slot) {
                            update.message.clear();
                            if (resumed.skipped)
                                update.message += L"已跳过不可用存档，";
                            update.message += L"已自动读取槽位 " + std::to_wstring(resumed.slot);
                        } else if (resumed.skipped) {
                            update.error = true;
                            update.message = L"即时存档不可用，已正常启动游戏";
                        }
                        break;
                    }
                    case Op::StartMovie: {
                        auto job = command.movie;
                        try {
                            need(bool(game));
                            job->startState = game->portableState();
                            job->submit(game->picture(), nullptr, sampleRate / 60, keys, rapid);
                        } catch (...) {
                            job->stop();
                            throw;
                        }
                        continue;
                    }
                    case Op::WriteState:
                        saveFile(command.path, game->portableState());
                        update.message = L"已导出便携即时存档";
                        break;
                    case Op::ReadState:
                        audio.silence();
                        game->loadPortable(command.path);
                        mix.rate = 0;
                        update.frame = game->picture();
                        update.message = L"已读取便携即时存档";
                        break;
                    case Op::Bundle: {
                        audio.silence();
                        auto video = command.video;
                        if (video.empty())
                            video = latestClip(rom);
                        SYSTEMTIME t{};
                        GetLocalTime(&t);
                        auto labelZip = std::format(L"{}-{:04}{:02}{:02}-{:02}{:02}{:02}-{:03}.zip",
                                                    rom.stem().wstring(), t.wYear, t.wMonth, t.wDay,
                                                    t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
                        update.exported = game->bundle(rom, command.path / labelZip, video,
                                                       [&](uint64_t done, uint64_t total) {
                                                           if (quit)
                                                               throw L"已取消";
                                                           if (total)
                                                               progress = unsigned(100 * done / total);
                                                       });
                        update.message =
                            video.empty() ? L"ZIP 已保存 · 当前进度和截图" : L"ZIP 已保存 · 含录像和起点";
                        break;
                    }
                    case Op::Snapshot:
                        need(bool(game));
                        game->snapshot(slot);
                        update.message = label + L" 已保存";
                        break;
                    case Op::Restore:
                        need(bool(game));
                        audio.silence();
                        game->restore(slot);
                        mix.rate = 0;
                        update.frame = game->picture();
                        update.message = label + L" 已读取";
                        break;
                    case Op::Reset:
                        need(bool(game));
                        audio.silence();
                        game->flush();
                        game->reset();
                        mix.rate = 0;
                        game->run(0);
                        update.frame = game->picture();
                        update.message = L"游戏已复位";
                        break;
                    case Op::Export:
                        need(bool(game));
                        game->exportSave(command.path);
                        update.message = L"已导出 .sav";
                        break;
                    }
                } catch (const SaveMismatch&) {
                    update.error = true;
                    update.message = L"游戏与存档的存储类型或容量不匹配，未改写存档。";
                } catch (const SaveInUse&) {
                    update.error = true;
                    update.message = L"此游戏已在其他窗口运行，请先关闭该游戏以保护存档。";
                } catch (...) {
                    update.error = true;
                    switch (command.op) {
                    case Op::Open:
                        update.message = L"无法打开，请检查游戏、同名存档及 ROM 目录写入权限。";
                        break;
                    case Op::Import:
                        update.message = L"导入失败，请检查 .sav 格式与文件大小。";
                        break;
                    case Op::Export:
                        update.message = L"导出失败，请先在游戏内保存并检查目标目录。";
                        break;
                    case Op::ReadState:
                        update.message = L"即时存档读取失败，请检查文件和游戏版本";
                        break;
                    case Op::Bundle:
                        update.message = L"打包失败，请检查 ROM、存档、录像和可用空间";
                        break;
                    case Op::Restore:
                        update.message = label + L" 为空、损坏或与当前游戏不匹配。";
                        break;
                    default:
                        update.message = L"操作失败，请检查存档目录及磁盘空间。";
                    }
                }
                publishUpdate(std::move(update));
                deadline = Clock::now();
            }
            if (quit) {
                if (handoff && game) {
                    try {
                        game->flush();
                        handoff->set_value(game->portableState());
                    } catch (...) {
                        handoff->set_exception(std::current_exception());
                    }
                }
                break;
            }
            if (game)
                codes.service(engine);
            if (!game || paused) {
                audio.silence();
                flush();
                WaitForSingleObject(wake, INFINITE);
                deadline = Clock::now();
                continue;
            }
            auto now = Clock::now();
            if (now < deadline) {
                auto ticks =
                    std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - now).count() / 100;
                LARGE_INTEGER due{};
                due.QuadPart = -std::max<long long>(1, ticks);
                if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
                    HANDLE wait[] = {wake, timer};
                    WaitForMultipleObjects(2, wait, FALSE, INFINITE);
                } else
                    WaitForSingleObject(wake, DWORD(std::max<long long>(1, ticks / 10000)));
                continue;
            }
            int count = speed;
            int frames = 0;
            if (muted)
                audio.silence();
            unsigned pressed = 0, repeating = 0;
            for (int i = 0; i < count && !quit && !paused; i++) {
                auto active = rapid.load();
                auto input = turbo.next(keys.load(), active);
                input = codes.input(engine, input);
                game->run(input);
                frames = speedAudioPush(&mix, count, frames, game->audio.data(), game->samples);
                // One output frame may cover several emulated frames at higher speeds.
                pressed |= input;
                repeating |= active;
            }
            game->samples = frames;
            std::copy_n(mix.pcm, frames * 2, game->audio.begin());
            if (!paused && !quit && !muted && !audio.submit(*game) && !soundError) {
                publishUpdate({{}, L"音频设备不可用，已继续静音运行。", {}, {}, true});
                soundError = true;
            }
            auto recorder = capture.load();
            bool display = !pendingFrame.exchange(true);
            if (display || recorder) {
                auto image = game->picture();
                if (recorder && !recorder->startState.empty())
                    recorder->submit(image, !muted ? game->audio.data() : nullptr, game->samples, pressed,
                                     repeating);
                if (display)
                    publishUpdate({image});
            }
            if (game->batteryDue(now >= nextSave)) {
                flush(true);
                nextSave = now + 2s;
            }
            deadline +=
                std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(game->seconds));
            if (now - deadline > 50ms)
                deadline = now;
        }
    }
};

// Work in physical pixels first. The outer image can scale independently of
// the LCD, whose four edges must stay on pixel boundaries at every DPI.
struct Layout {
    R screen{}, body{};
    int zoom{};
    bool shell{};
    R control(int i) const {
        constexpr R controls[] = {{1654, 214, 1789, 354}, {1499, 287, 1642, 433}, {204, 576, 378, 640},
                                  {204, 492, 378, 562},   {337, 266, 416, 381},   {171, 266, 247, 381},
                                  {241, 195, 338, 289},   {241, 365, 338, 446},   {1556, 19, 1838, 104},
                                  {85, 19, 367, 104}};
        auto r = controls[i];
        auto sx = (width(body) - width(screen)) / 1030, sy = height(body) / 818;
        if (standalone && i >= 4 && i <= 7)
            return orbit::directionKey(i, body, sx, sy);
        float x = r.left < 513 ? body.left + r.left * sx : screen.right + (r.left - 1406) * sx;
        return box(x, body.top + r.top * sy, width(r) * sx, height(r) * sy);
    }
};
struct StartLayout {
    std::array<R, 4> actions;
    float top{};
    bool icon{}, description{}, heading{};
};
StartLayout startLayout(R screen) {
    StartLayout out{};
    float available = width(screen), high = height(screen);
    int columns = available >= 540 ? 4 : 2;
    float gap = available >= 300 ? 10.f : 5.f;
    float cell = std::min(136.f, (available - 16 - gap * float(columns - 1)) / float(columns));
    float row = std::min(36.f, (high - 16 - gap) / 2);
    float buttons = columns == 4 ? row : 2 * row + gap;
    float space = high - buttons;
    out.heading = space >= 52;
    out.description = space >= 98 && available >= 254;
    out.icon = space >= 164 && out.description;
    float block =
        buttons + (out.heading ? 40.f : 0.f) + (out.description ? 34.f : 0.f) + (out.icon ? 62.f : 0.f);
    out.top = screen.top + (high - block) * .5f;
    float left = (screen.left + screen.right - cell * float(columns) - gap * float(columns - 1)) * .5f;
    for (int i = 0; i < 4; i++) {
        out.actions[i] = box(left + float(i % columns) * (cell + gap),
                             out.top + block - buttons + float(i / columns) * (row + gap), cell, row);
    }
    return out;
}
Layout layout(R viewport, float dpi, bool shell) {
    int l = int(ceilf(viewport.left * dpi)), t = int(ceilf(viewport.top * dpi));
    int w = int(floorf(viewport.right * dpi)) - l, h = int(floorf(viewport.bottom * dpi)) - t;
    int zoom = shell ? std::min(w / 460, h / 248) : 0;
    shell = zoom > 0;
    if (!shell)
        zoom = std::max(1, std::min(w / screenW, h / screenH));
    int cx = screenW * zoom, cy = screenH * zoom;
    int x = l + (w - cx) / 2, y = t + (h - cy) / 2;
    R body{};
    if (shell) {
        // The 1923 × 818 source has an aperture at (513,120)–(1406,653).
        // Compress only the grips a little when it lets another whole pixel fit.
        float sx = std::min(cx / 893.f, (w - cx) / 1030.f);
        float sy = cy / 533.f;
        if (standalone) {
            // The handheld shell has equal grips and a centered LCD. Keep the integer pixel origin.
            body = box((x - 515 * sx) / dpi, (y - (818 * sy - cy) / 2) / dpi,
                       (cx + 1030 * sx) / dpi, 818 * sy / dpi);
        } else {
            y = t + (h - lround(818 * sy)) / 2 + lround(120 * sy);
            x = l + int((w - cx - 1030 * sx) / 2 + 513 * sx);
            body = box((x - 513 * sx) / dpi, (y - 120 * sy) / dpi, (cx + 1030 * sx) / dpi, 818 * sy / dpi);
        }
    }
    return {box(x / dpi, y / dpi, cx / dpi, cy / dpi), body, zoom, shell};
}
Pic loadArt(int id, UINT width, UINT height) {
    auto module = GetModuleHandle(nullptr);
    auto resource = FindResource(module, MAKEINTRESOURCE(id), RT_RCDATA);
    need(resource != nullptr);
    auto count = SizeofResource(module, resource);
    auto ptr = static_cast<const BYTE*>(LockResource(LoadResource(module, resource)));
    need(ptr && count && count < 8 * 1024 * 1024);
    Bytes raw(ptr, ptr + count);
    auto image = decode({}, &raw);
    need(image->w == width && image->h == height);
    return image;
}

// The display opening is the only part of the full-bleed photo replaced by the emulator.
// Use the same piecewise mapping for the artwork and physical button hit boxes.
struct Scene {
    R bounds, screen;
    float dpi;
    static constexpr float x[] = {0, 471, 1198, 1672};
    static constexpr float y[] = {0, 222, 286, 482, 648, 941};
    static float project(float p, const float* source, float start, float end, float limit) {
        if (p <= source[1])
            return p * start / source[1];
        if (p <= source[2])
            return start + (p - source[1]) * (end - start) / (source[2] - source[1]);
        return end + (p - source[2]) * (limit - end) / (source[3] - source[2]);
    }
    R map(R r) const {
        auto px = [&](float p) { return project(p, x, screen.left, screen.right, bounds.right); };
        // Keep the D-pad and round buttons proportional as the LCD snaps to whole multiples.
        float scale = std::min((width(bounds) - width(screen)) / 885.f, height(screen) / 310.f);
        float middle = screen.top + height(screen) * .39f;
        const float dest[] = {0,
                              screen.top,
                              roundf((middle - 98 * scale) * dpi) / dpi,
                              roundf((middle + 98 * scale) * dpi) / dpi,
                              screen.bottom,
                              bounds.bottom};
        auto py = [&](float p) {
            for (int i = 1; i < 6; ++i)
                if (p <= y[i])
                    return dest[i - 1] + (p - y[i - 1]) * (dest[i] - dest[i - 1]) / (y[i] - y[i - 1]);
            return bounds.bottom;
        };
        return {px(r.left), py(r.top), px(r.right), py(r.bottom)};
    }
    R control(int i) const {
        constexpr R controls[] = {{1398, 300, 1503, 405}, {1275, 360, 1381, 466}, {230, 591, 359, 633},
                                  {230, 524, 359, 565},   {326, 348, 392, 421},   {198, 348, 264, 421},
                                  {259, 290, 331, 353},   {259, 418, 331, 480},   {1310, 143, 1547, 218},
                                  {124, 143, 362, 218}};
        return map(controls[i]);
    }
};
// Rasterize once in movie coordinates so window resizing never moves annotations.
struct Player final : ToolWindow {
    Worker worker;
    Worker encoder;
    Worker downloads;
    bool packaging{}, recordEffects = true, offerShare{}, shareOnStop{};
    int keyStyle = 0;
    std::shared_ptr<recording::GameMovie> recordingJob;
    bool savingMovie{};
    GameInk ink;
    void clearInk() {
        bool release = ink.dragging;
        ink.committed.reset();
        ink.preview.reset();
        ink.bitmap.Reset();
        ink.dragging = false;
        if (recordingJob)
            recordingJob->overlay.store(nullptr);
        if (release && GetCapture() == h)
            ReleaseCapture();
        redraw();
    }
    std::shared_ptr<Session> session;
    std::unique_ptr<RoomSession> room;
    RoomView roomView;
    bool leaving = false, closing = false, ending = false;
    void enterRoom(std::unique_ptr<RoomSession> next) {
        if (!next)
            return;
        auto channel = std::make_shared<Session>();
        channel->muted = config.mute;
        channel->paused = false;
        title = next->rom.filename().wstring();
        folder = next->rom.parent_path() / next->rom.stem();
        digest.clear();
        frame.reset();
        previousFrame.reset();
        texture.Reset();
        padReady = false;
        padState = held = pointerKey = rapidHeld = rapidLocked = 0;
        paused = boosting = locked = busy = leaving = closing = ending = false;
        status.clear();
        roomView = {};
        next->start(h, channel);
        session = std::move(channel);
        room = std::move(next);
        sync();
    }
    void leaveRoom(bool closeWindow) {
        if (!room || ending)
            return;
        closing = closeWindow;
        leaving = true;
        sync();
    }
    void receiveRoom() {
        if (!room)
            return;
        roomView = room->view();
        if (roomView.finished && !modal) {
            stopCapture();
            bool close = closing && ending;
            bool failed = roomView.failed || !ending;
            auto message = failed ? roomView.status : L"已退出房间";
            room.reset();
            roomView = {};
            session.reset();
            frame.reset();
            previousFrame.reset();
            texture.Reset();
            title.clear();
            folder.clear();
            RemovePropW(h, L"RapidGBA.Playing");
            leaving = closing = ending = false;
            padReady = false;
            padState = held = pointerKey = rapidHeld = rapidLocked = 0;
            if (full)
                fullscreen();
            if (close && !failed)
                hide();
            else
                notice(message, failed);
            return;
        }
        if (roomView.frame && roomView.frame != frame)
            update({roomView.frame});
        else
            redraw();
    }
    Settings config;
    wstring speedHint;
    int slot = 1;
    bool runInBackground = false;
    bool paused = false, modal = false, full = false, error = false, busy = false;
    fs::path root, folder;
    Bytes digest;
    wstring title, status;
    RECT normal{};
    Pic frame, previousFrame;
    ComPtr<ID2D1Bitmap> texture;
    Pic shellImage;
    ComPtr<ID2D1Bitmap> shellTexture;
    ComPtr<ID2D1Bitmap> sceneTexture;
    gamepad::Bindings pad{true};
    gamepad::Reader controller;
    unsigned padState{};
    bool padReady{};
    void pollPad() {
        if (!session || !frame || modal || session->paused || GetForegroundWindow() != h) {
            padReady = false;
            return;
        }
        auto raw = controller.read();
        auto next = pad.map(raw);
        auto down = padReady ? next & ~padState : 0u;
        if (!raw)
            padReady = true;
        if (padState == next)
            return;
        padState = next;
        session->keys = held | pointerKey | (next & 1023);
        applyRapid();
        applySpeed();
        if (!room && !busy && (down & (3u << 13)))
            action((down & (1u << 13)) ? 7 : 9);
    }
    bool boosting{}, locked{};
    int speed() const { return boosting || locked || (!room && (padState & 1024)) ? config.speed : 1; }
    void applySpeed() {
        if (session)
            session->speed = speed();
        redraw();
    }
    bool dirty = true, wasMaximized = false;
    unsigned held{}, pointerKey{}, rapidHeld{}, rapidLocked{};
    void applyRapid() {
        if (session)
            session->rapid = rapidHeld | rapidLocked | ((padState >> 11) & 3);
        redraw();
    }
    void toggleRapid(int binding) {
        auto mask = 1u << (binding - turboA);
        rapidLocked ^= mask;
        applyRapid();
        notice(wstring(names[binding]) + ((rapidLocked & mask) ? L"已锁定" : L"已取消锁定"));
    }
    void drop() override {
        ink.bitmap.Reset();
        texture.Reset();
        sceneTexture.Reset();
        shellTexture.Reset();
    }
    void sync(bool losingFocus = false) {
        if (!session)
            return;
        const bool away = losingFocus || IsIconic(h) || GetForegroundWindow() != h;
        const bool stop = room ? (leaving || modal) : paused || modal || arcade::bossHidden(h) || (away && !runInBackground);
        // Release physical inputs even if emulation continues behind another window.
        if (stop || away) {
            padReady = false;
            padState = 0;
            boosting = false;
            rapidHeld = 0;
            held = pointerKey = 0;
            session->keys = 0;
        }
        session->rapid = stop ? 0u : rapidHeld | rapidLocked | ((padState >> 11) & 3);
        session->paused = stop;
        session->muted = config.mute;
        session->speed = speed();
        SetEvent(session->wake);
        redraw();
    }
    void notice(wstring text, bool failed = false) {
        status = std::move(text);
        error = failed;
        SetTimer(h, 71, failed ? 3000 : 1350, nullptr);
        redraw();
    }
    void stopCapture() {
        if (recordingJob && !savingMovie) {
            savingMovie = true;
            if (session)
                session->capture.store(nullptr);
            recordingJob->stop();
            clearInk();
        }
        redraw();
    }
    void reveal(const fs::path& file) {
        auto item = ILCreateFromPathW(file.c_str());
        if (!item)
            return;
        Finally release{[&] { ILFree(item); }};
        SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
    }
    void shareZip(const fs::path& movie = {}) {
        if (!session || !frame || busy)
            return;
        if (recordingJob) {
            shareOnStop = true;
            stopCapture();
            return;
        }
        const auto output = folder;
        session->progress = 0;
        busy = packaging = true;
        SetTimer(h, 72, 150, nullptr);
        session->send({Op::Bundle, slot, output, movie});
        redraw();
    }
    void beginCapture(bool microphone = false, bool ask = false,
                      int scale = recording::GameMovie::defaultScale, bool dual = false) {
        if (!frame || !session || recordingJob)
            return;
        offerShare = ask;
        shareOnStop = false;
        auto job = std::make_shared<recording::GameMovie>();
        job->gameName = fs::path(title).stem().wstring();
        bool network = bool(room);
        job->paired = dual;
        if (network)
            job->gameName += dual ? L"-联机双屏" : L"-联机";
        job->microphone = microphone;
        job->keyStyle = dual ? 0 : keyStyle;
        job->scale = scale;
        job->filter = recordEffects ? BYTE(config.filter) : 0;
        encoder.run([this, channel = session, job, folderOut = folder, gameTitle = title, network] {
            wstring message;
            bool failed = true;
            fs::path clip;
            try {
                auto result = job->write(folderOut, folderOut);
                clip = result.file;
                if (!network)
                    try {
                        need(!job->startState.empty());
                        saveFile(folderOut / (clip.stem().wstring() + L".start.state"), job->startState);
                    } catch (...) {
                        throw L"视频已保存，但起点存档写入失败";
                    }
                failed = result.recovered || result.lowSpace || result.interrupted;
                if (result.recovered)
                    message = L"录像已保留在游戏目录";
                else {
                    message = result.lowSpace      ? L"空间不足，已提前保存到游戏目录"
                              : result.interrupted ? L"编码过慢，已提前保存到游戏目录"
                                                   : L"录像已保存到游戏目录";
                    message += L" · " + result.file.filename().wstring();
                }
            } catch (const wchar_t* errorText) {
                message = errorText;
            } catch (...) {
                message = L"游戏录制失败，请检查磁盘空间和 MP4 编码器";
            }
            post([this, channel, job, message, failed, clip, folderOut, gameTitle] {
                if (recordingJob != job)
                    return;
                channel->capture.store(nullptr);
                clearInk();
                recordingJob.reset();
                savingMovie = false;
                if (session == channel) {
                    notice(message, failed);
                    if (!failed && offerShare && folderOut == folder && gameTitle == title && !modal &&
                        !busy && GetForegroundWindow() == h) {
                        modal = true;
                        sync();
                        Finally done{[&] {
                            modal = false;
                            sync();
                        }};
                        try {
                            if (shareOnStop) {
                                shareZip(clip);
                                return;
                            }
                            vector<Option> menu = {{1, L"定位 MP4 文件", Icon::Folder}};
                            if (!job->startState.empty() && job->writtenSamples <= 120ull * sampleRate)
                                menu.push_back({2, L"分享 ZIP（含游戏和起点）", Icon::Save});
                            menu.push_back({3, L"完成", Icon::Check});
                            auto choice = popupMenu(h, menu, L"录像已保存");
                            if (choice == 1)
                                reveal(clip);
                            if (choice == 2)
                                shareZip(clip);
                        } catch (...) {
                            notice(L"无法打开分享选项", true);
                        }
                    }
                } else if (failed)
                    warn(message.c_str());
                if (h)
                    redraw();
            });
        });
        ink.tool = 22;
        recordingJob = job;
        session->capture.store(job);
        if (!room)
            session->send({Op::StartMovie, slot, {}, {}, job});
        redraw();
    }
    fs::path captureSettings() const {
        return root / (standalone ? L"capture.bin" : L"capture-litebox.bin");
    }
    void loadCaptureSettings() {
        keyStyle = standalone ? 1 : 0;
        recordEffects = true;
        auto readFlags = [&](const fs::path& file, bool useKeys) {
            char flags[2]{};
            if (!std::ifstream(file, std::ios::binary).read(flags, 2) || BYTE(flags[0]) > 2 ||
                BYTE(flags[1]) > 1)
                return false;
            if (useKeys)
                keyStyle = flags[0];
            recordEffects = flags[1] != 0;
            return true;
        };
        // The old shared file also saved the previous default overlay on every recording.
        if (!readFlags(captureSettings(), true) && !standalone)
            readFlags(root / L"capture.bin", false);
    }
    void show() {
        if (h && arcade::playerOpen(h)) {
            if (IsIconic(h))
                ShowWindow(h, SW_RESTORE);
            SetForegroundWindow(h);
            sync();
            return;
        }
        if (root.empty())
            root = dataDir() / L"GBA";
        fs::create_directories(root);
        try {
            config = Settings::load(root / L"controls.bin");
        } catch (...) {
            config = {};
        }
        loadCaptureSettings();
        runInBackground =
            !standalone && std::ifstream(root / L"background-litebox.bin", std::ios::binary).get() == 1;
        speedHint = boostHint(config);
        pad = gamepad::Bindings(true);
        pad.load(root / L"gamepad.bin");
        open(18,
             hostAbout    ? L"汽水GBA模拟器"
             : standalone ? L"汽水游戏厅"
                          : L"汽水盒子 · GBA 模拟器",
             1100, 730);
        if (standalone) arcade::useDirectKeys(h);
        SetTimer(h, 83, 16, nullptr);
        SetWindowLongPtr(h, GWL_STYLE, GetWindowLongPtr(h, GWL_STYLE) | WS_MAXIMIZEBOX);
        MONITORINFO monitor{sizeof monitor};
        GetMonitorInfo(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &monitor);
        auto area = monitor.rcWork;
        LONG cx = std::min(area.right - area.left, lround(1100 * dpi)),
             cy = std::min(area.bottom - area.top, lround(730 * dpi));
        SetWindowPos(h, nullptr, (area.left + area.right - cx) / 2, (area.top + area.bottom - cy) / 2, cx,
                     cy, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        paused = busy = false;
        status.clear();
        slot = 1;
    }
    void update(Update next) {
        if (next.frame) {
            previousFrame = next.message.empty() ? frame : Pic{};
            frame = std::move(next.frame);
            if (standalone && !GetPropW(h, L"RapidGBA.Playing"))
                SetPropW(h, L"RapidGBA.Playing", HANDLE(1));
            dirty = true;
            redraw();
            // Continuous painting can starve WM_TIMER. Sample on each gameplay
            // frame too, keeping the timer for gaps between frames (e.g. link play).
            if (next.message.empty())
                pollPad();
        }
        if (next.message.empty())
            return;
        if (!next.title.empty()) {
            folder = std::move(next.folder);
            digest = std::move(next.digest);
            title = std::move(next.title);
            if (arcadeGameChanged)
                arcadeGameChanged(folder.parent_path() / title, true);
            if (next.restoredSlot)
                slot = next.restoredSlot;
            paused = false;
            sync();
        }
        if (packaging) {
            packaging = false;
            KillTimer(h, 72);
            if (!next.exported.empty())
                reveal(next.exported);
        }
        busy = false;
        notice(std::move(next.message), next.error);
    }
    void request(Op op, const fs::path& path = {}) {
        if (room) {
            notice(L"请先退出房间", true);
            return;
        }
        if (op == Op::Open || op == Op::Import)
            stopCapture();
        if (!session) {
            session = std::make_shared<Session>();
            need(session->wake != nullptr);
            auto channel = session;
            worker.run([this, channel, dir = root] {
                auto emit = [this, channel](Update message) {
                    post([this, channel, message = std::move(message)]() mutable {
                        if (message.frame && message.message.empty())
                            channel->pendingFrame = false;
                        if (session == channel)
                            update(std::move(message));
                        else if (message.error)
                            warn(message.message.c_str());
                    });
                };
                try {
                    channel->run(dir, emit);
                } catch (...) {
                    post([this, channel] {
                        if (session == channel) {
                            stopCapture();
                            session.reset();
                            busy = false;
                            frame.reset();
                            if (standalone)
                                RemovePropW(h, L"RapidGBA.Playing");
                            drop();
                            title.clear();
                            folder.clear();
                            notice(L"模拟器已停止，请重新打开游戏。", true);
                        }
                    });
                }
            });
        }
        busy = true;
        if (op == Op::Reset || op == Op::Open || op == Op::Import) {
            rapidHeld = rapidLocked = 0;
            applyRapid();
        }
        session->send({op, slot, path});
        if (op == Op::Open || op == Op::Import)
            sync();
    }
    void fullscreen() {
        if (full) {
            full = false;
            sceneTexture.Reset();
            SetWindowPos(h, HWND_NOTOPMOST, normal.left, normal.top, normal.right - normal.left,
                         normal.bottom - normal.top, SWP_FRAMECHANGED);
            if (wasMaximized)
                ShowWindow(h, SW_MAXIMIZE);
        } else {
            wasMaximized = IsZoomed(h) != 0;
            if (wasMaximized)
                ShowWindow(h, SW_RESTORE);
            GetWindowRect(h, &normal);
            MONITORINFO info{sizeof info};
            GetMonitorInfo(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &info);
            auto r = info.rcMonitor;
            full = true;
            SetWindowPos(h, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED);
        }
        redraw();
    }
    void hide() override {
        if (room) {
            leaveRoom(true);
            return;
        }
        stopCapture();
        if (full)
            fullscreen();
        if (IsZoomed(h))
            ShowWindow(h, SW_RESTORE);
        held = pointerKey = 0;
        boosting = locked = false;
        rapidHeld = rapidLocked = 0;
        shellImage.reset();
        KillTimer(h, 72);
        packaging = false;
        KillTimer(h, 71);
        if (auto previous = std::exchange(session, {})) {
            previous->quit = true;
            SetEvent(previous->wake);
        }
        frame.reset();
        previousFrame.reset();
        folder.clear();
        title.clear();
        status.clear();
        busy = false;
        Window::hide();
    }
    void preferences(Settings value) {
        value.save(root / L"controls.bin");
        config = value;
        if (recordingJob && recordEffects)
            recordingJob->filter = BYTE(config.filter);
        speedHint = boostHint(config);
        dirty = true;
        redraw();
        sync();
    }
    void cleanShots(bool all) {
        if (!frame || busy || folder.empty())
            return;
        try {
            vector<fs::path> files;
            auto collect = [&](const fs::path& dir) {
                auto attr = GetFileAttributesW(dir.c_str());
                if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY) ||
                    attr & FILE_ATTRIBUTE_REPARSE_POINT)
                    return;
                auto prefix = dir.filename().wstring() + L"-";
                for (const auto& item : fs::directory_iterator(dir)) {
                    auto name = item.path().filename().wstring();
                    if (!name.starts_with(prefix) || !name.ends_with(L".png") ||
                        name.size() != prefix.size() + 23)
                        continue;
                    auto stamp = name.substr(prefix.size(), 19);
                    bool valid = true;
                    for (size_t i = 0; i < stamp.size(); ++i)
                        if (i == 8 || i == 15 ? stamp[i] != L'-' : stamp[i] < L'0' || stamp[i] > L'9')
                            valid = false;
                    auto flags = GetFileAttributesW(item.path().c_str());
                    if (valid && !(flags & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
                        files.push_back(item.path());
                }
            };
            if (all) {
                for (const auto& rom : fs::directory_iterator(folder.parent_path())) {
                    if (!_wcsicmp(rom.path().extension().c_str(), L".gba") && rom.is_regular_file())
                        collect(rom.path().parent_path() / rom.path().stem());
                }
            } else
                collect(folder);
            if (files.empty())
                return notice(L"没有可清除的截图");
            auto scope = all ? L"当前目录中所有 GBA 游戏" : L"当前游戏";
            if (!confirm(h,
                         std::format(L"删除{}的 {} 张带时间戳的截图？保留存档、录像和 ZIP。", scope,
                                     files.size()),
                         L"确认清除"))
                return;
            size_t deleted{};
            for (const auto& file : files)
                if (DeleteFileW(file.c_str()))
                    ++deleted;
            notice(std::format(L"已清除 {} / {} 张截图", deleted, files.size()));
        } catch (...) {
            notice(L"无法读取截图目录");
        }
    }
    void fromLink(const fs::path& target = {}) {
        auto file = downloadRom(h, downloads, root, target);
        if (file.empty())
            return;
        if (arcadeGameChanged)
            arcadeGameChanged(file, false);
        if (!frame || confirm(h, L"已保存到 ROM 文件夹。打开新游戏将结束当前游戏。", L"打开下载的游戏"))
            request(Op::Open, file);
    }
    void action(int id) override {
        if (id == 89)
            return showSupport(h);
        if (id == 88)
            return hostAbout ? hostAbout(h) : showAbout(h, standalone);
        if (room) {
            if (id == 32) {
                leaving = closing = false;
                sync();
                return;
            }
            if (id == 33 && leaving && !ending) {
                ending = true;
                stopCapture();
                room->cancel();
                redraw();
                return;
            }
            if (leaving || ending)
                return;
            if (id == 31) {
                leaveRoom(false);
                return;
            }
            if (id == 28 && room->online && !modal) {
                modal = true;
                sync();
                Finally resume{[&] {
                    modal = false;
                    sync();
                    receiveRoom();
                }};
                room->peopleMenu();
                return;
            }
            if (id == 1 || id == 2 || id == 3 || (id >= 7 && id <= 11) || (id >= 24 && id <= 30)) {
                notice(L"房间内保持原速运行，请使用游戏内存档");
                return;
            }
        }
        if (id >= 20 && id <= 23 && recordingJob && !savingMovie) {
            if (id == 23)
                clearInk();
            else
                ink.tool = ink.tool == id ? 0 : id;
            redraw();
            return;
        }
        if (id == 19) {
            if (recordingJob) {
                stopCapture();
                return;
            }
            if (!session || !frame || modal || busy)
                return;
            modal = true;
            sync();
            Finally done{[&] {
                modal = false;
                sync();
                if (room && roomView.finished)
                    receiveRoom();
            }};
            try {
                if (room && roomView.paired) {
                    int pick = popupMenu(h,
                                         {{1, L"录制我的画面", Icon::Capture, L"可选滤镜和按键"},
                                          {2, L"录制双屏", Icon::Monitor, L"双方画面 · 本机声音"}},
                                         L"联机录制");
                    if (!pick)
                        return;
                    if (pick == 2) {
                        beginCapture(false, true, recording::GameMovie::defaultScale, true);
                        return;
                    }
                }
                CaptureOptions options;
                options.network = bool(room);
                options.keys = keyStyle;
                options.effects = recordEffects;
                if (options.run(h, L"录制游戏", 390, 384) == 1) {
                    keyStyle = options.keys;
                    recordEffects = options.effects;
                    saveFile(captureSettings(), {BYTE(keyStyle), BYTE(recordEffects)});
                    beginCapture(options.voice, true, options.scale);
                }
            } catch (...) {
                notice(L"无法开始录制，请检查游戏目录的写入权限", true);
            }
            return;
        }
        if (id == 901 || id == 902) {
            ToolWindow::action(id);
            return;
        }
        if (id == 6) {
            fullscreen();
            return;
        }
        if (id == 14) {
            ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE);
            return;
        }
        if (id >= 100)
            return;
        if (busy || modal)
            return;
        if (id == 43) {
            int selected = popupMenu(h, {{1, L"打开 GBA / ZIP", Icon::Open},
                                         {26, L"从链接下载", Icon::Download},
                                         {25, L"发送游戏", Icon::Document},
                                         {29, L"发送 APK", Icon::Monitor},
                                         {88, L"关于汽水游戏厅", Icon::Info}}, L"游戏与传输");
            if (selected)
                action(selected);
            return;
        }
        if (id == 42) {
            int selected = popupMenu(
                h,
                {{12, L"显示滤镜 · " + wstring(filters[int(config.filter)]), Icon::Palette, L"F3"},
                 {13, standalone ? L"星轨掌机" : L"像素掌机", Icon::Monitor, L"F2", config.shell}},
                L"画面设置");
            if (selected)
                action(selected);
            return;
        }
        if ((id == 40 || id == 41) && !frame) {
            notice(L"请先打开游戏");
            return;
        }
        if (!frame && id >= 7 && id <= 11)
            return;
        if (id == 17 || id == 18) {
            if (frame)
                toggleRapid(turboA + id - 17);
            return;
        }
        // Quick actions must not interrupt held gameplay keys or silence playback.
        if (id == 7 || id == 9 || id == 11) {
            request(id == 7 ? Op::Snapshot : id == 9 ? Op::Restore : Op::Reset);
            return;
        }
        modal = true;
        sync();
        Finally resume{[&] {
            modal = false;
            sync();
            if (room && roomView.finished)
                receiveRoom();
        }};
        try {
            switch (id) {
            case 1: {
                auto path = pick(h, false, false, false, {}, {}, true);
                if (!path.empty())
                    request(Op::Open, path);
                break;
            }
            case 2:
                if (frame)
                    paused = !paused;
                break;
            case 3: {
                vector<Option> options;
                for (int n = 1; n <= 8; n++)
                    options.push_back({n, to_wstring(n) + L" 倍速", 0,
                                       n == 1              ? L"取消加速"
                                       : n == config.speed ? L"快捷键倍速"
                                                           : L"",
                                       n == speed()});
                int choice = popupMenu(h, options, speedHint);
                if (choice) {
                    if (choice > 1) {
                        auto next = config;
                        next.speed = choice;
                        preferences(next);
                    }
                    locked = choice > 1;
                    applySpeed();
                }
                break;
            }
            case 4: {
                auto next = config;
                next.mute = !config.mute;
                preferences(next);
                break;
            }
            case 5: {
                Mapping mapping;
                mapping.pad = &pad;
                mapping.padFile = root / L"gamepad.bin";
                mapping.draft = config;
                if (mapping.run(h,
                                standalone ? L"汽水游戏厅 · 按键映射"
                                             : L"汽水盒子 · GBA 按键映射",
                                500, 480)) {
                    preferences(mapping.draft);
                    notice(L"按键映射已保存");
                }
                break;
            }
            case 12:
            case 15: {
                int selected = (int(config.filter) + 1) % int(Filter::Count);
                if (id == 12) {
                    vector<Option> options;
                    for (int i = 0; i < int(Filter::Count); i++)
                        options.push_back({i + 1, filters[i], Icon::Palette, L"", int(config.filter) == i});
                    selected = popupMenu(h, options, L"显示滤镜 · F3 轮换") - 1;
                    if (selected < 0)
                        break;
                }
                auto next = config;
                next.filter = Filter(selected);
                preferences(next);
                notice(L"滤镜  ·  " + wstring(filters[selected]));
                break;
            }
            case 13: {
                auto next = config;
                next.shell = !next.shell;
                preferences(next);
                if (!config.shell) {
                    sceneTexture.Reset();
                    shellImage.reset();
                    shellTexture.Reset();
                }
                notice(config.shell ? (standalone ? L"星轨掌机  ·  F2 切换" : L"像素掌机  ·  F2 切换") : L"纯画面  ·  F2 切换");
                break;
            }
            case 8: {
                constexpr int saveNow = slots + 1, loadNow = slots + 2;
                SlotGallery gallery(slot);
                for (int n = 1; n <= slots; ++n) {
                    auto path = folder / (fs::path(title).stem().wstring() + L".slot-" + to_wstring(n) + L".state");
                    std::error_code ec;
                    if ((gallery.occupied[n-1] = fs::exists(path,ec)))
                        gallery.images[n-1] = slotPicture(path,digest);
                }
                int choice = gallery.run(h,L"存档管理",490,470,true);
                if (choice) slot = gallery.selected;
                if (choice == saveNow || choice == loadNow)
                    request(choice == saveNow ? Op::Snapshot : Op::Restore);
                else if (choice > 0 && choice <= slots)
                    slot = choice;
                break;
            }
            case 30:
            case 28: {
                if (recordingJob || packaging) {
                    notice(L"请先结束录像或分享", true);
                    break;
                }
                auto path = frame ? folder.parent_path() / title : fs::path{};
                enterRoom(linkGames(
                    h, path,
                    [&](std::promise<Bytes>* transfer) {
                        if (!session) {
                            if (transfer)
                                transfer->set_value(Bytes{});
                            return true;
                        }
                        if (!transfer &&
                            !confirm(
                                h,
                                L"联机将结束当前单机游戏。请先保存，未保存的进度会丢失。默认读取最新即时存"
                                L"档，无可用槽位时从 .sav 启动。",
                                L"进入联机"))
                            return false;
                        if (transfer)
                            session->handoff.emplace(std::move(*transfer));
                        session->quit = true;
                        SetEvent(session->wake);
                        session.reset();
                        frame.reset();
                        previousFrame.reset();
                        title.clear();
                        folder.clear();
                        padReady = false;
                        padState = held = pointerKey = rapidHeld = rapidLocked = 0;
                        boosting = locked = paused = false;
                        RemovePropW(h, L"RapidGBA.Playing");
                        drop();
                        redraw();
                        return true;
                    },
                    root, id == 30));
                break;
            }
            case 27:
                if (!standalone) {
                    saveFile(root / L"background-litebox.bin", {BYTE(!runInBackground)});
                    runInBackground = !runInBackground;
                    notice(runInBackground ? L"已开启后台运行" : L"已关闭后台运行");
                }
                break;
            case 29:
                shareApk(h, root);
                break;
            case 26:
                fromLink();
                break;
            case 25:
                if (frame)
                    shareRom(h, folder.parent_path() / title, digest);
                else if (auto file = pick(h, false); !file.empty())
                    shareRom(h, file, {});
                break;
            case 24:
                shareZip();
                break;
            case 40:
            case 41:
                if (frame && !room && session)
                    session->codes.show(h, session->wake, id == 41);
                break;
            case 10: {
                vector<Option> options{{7, L"发送当前游戏", Icon::Monitor},
                                       {6, L"分享 ZIP（含 ROM）", Icon::Document},
                                       {9, L"发送 APK", Icon::Document},
                                       {8, L"从链接下载", Icon::Download},
                                       {0, L""},
                                       {1, L"导出 .sav", Icon::Save},
                                       {2, L"导入 .sav 并重启游戏", Icon::Open},
                                       {3, L"导出当前进度 .state", Icon::Save},
                                       {4, L"读取 .state（含录像起点）", Icon::History},
                                       {5, L"打开存档文件夹", Icon::Folder}};
                auto romFile = folder.parent_path() / title;
                if (frame && hasDownloadSource(root, romFile))
                    options.push_back({10, L"从原始URL更新", Icon::Download});
                if (frame) {
                    options.push_back({0, L""});
                    options.push_back({11, L"清除截图", Icon::Trash});
                    options.push_back({12, L"清空全部截图（本目录）", Icon::Folder});
                }
                int cmd = popupMenu(h, options, L"存档与分享");
                if (cmd == 11 || cmd == 12) {
                    cleanShots(cmd == 12);
                    break;
                }
                if (cmd == 10) {
                    fromLink(romFile);
                    break;
                }
                if (!cmd)
                    break;
                if (cmd == 9) {
                    shareApk(h, root);
                    break;
                }
                if (cmd == 8) {
                    fromLink();
                    break;
                }
                if (cmd == 7) {
                    shareRom(h, folder.parent_path() / title, digest);
                    break;
                }
                if (cmd == 5) {
                    ShellExecuteW(h, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    break;
                }
                if (cmd == 6) {
                    shareZip();
                    break;
                }
                auto base = fs::path(title).stem().wstring();
                auto path = pick(h, true, cmd == 1 || cmd == 3, cmd >= 3,
                                 cmd == 3 ? base + L".current" : base, folder);
                if (path.empty())
                    break;
                if (cmd == 3)
                    request(Op::WriteState, path);
                else if (cmd == 4) {
                    if (confirm(h, L"将替换当前运行进度。请确认存档来自相同版本的游戏。", L"读取进度"))
                        request(Op::ReadState, path);
                } else if (cmd == 1)
                    request(Op::Export, path);
                else if (confirm(h,
                                 L"导入将替换当前游戏的 .sav 并重新启动。原存档会在游戏同名文件夹内备份为 "
                                 L"游戏名.before-import.sav。",
                                 L"导入并重启"))
                    request(Op::Import, path);
                break;
            }
            }
        } catch (...) {
            notice(L"操作失败，请检查文件和目录权限。", true);
        }
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == RoomSession::refresh) {
            receiveRoom();
            return 0;
        }
        if (room && leaving && m == WM_KEYDOWN) {
            if (a == VK_ESCAPE && !ending)
                action(32);
            return 0;
        }
        if (m == WM_GETMINMAXINFO && !full) {
            MONITORINFO info{sizeof info};
            GetMonitorInfo(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &info);
            auto& size = *reinterpret_cast<MINMAXINFO*>(b);
            size.ptMaxPosition = {info.rcWork.left - info.rcMonitor.left,
                                  info.rcWork.top - info.rcMonitor.top};
            size.ptMaxSize = {info.rcWork.right - info.rcWork.left, info.rcWork.bottom - info.rcWork.top};
            return 0;
        }
        if (!full && m == WM_NCLBUTTONDBLCLK && a == HTCAPTION) {
            action(14);
            return 0;
        }
        if (ink.dragging && m == WM_CAPTURECHANGED) {
            ink.dragging = false;
            ink.committed = ink.preview;
        }
        if (recordingJob && !savingMovie && ink.tool &&
            (m == WM_MOUSEMOVE || m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK || m == WM_LBUTTONUP)) {
            P pt{GET_X_LPARAM(b) / dpi, GET_Y_LPARAM(b) / dpi};
            if ((m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK) && !at(pt) && hit(ink.area, pt)) {
                ink.start = ink.mapPoint(pt);
                ink.dragging = true;
                SetCapture(h);
            }
            if (ink.dragging) {
                ink.draw(ink.mapPoint(pt));
                recordingJob->overlay.store(ink.preview);
                if (m == WM_LBUTTONUP) {
                    ink.committed = ink.preview;
                    ink.dragging = false;
                    ReleaseCapture();
                }
                redraw();
                return 0;
            }
            if (m == WM_MOUSEMOVE && hit(ink.area, pt) && !at(pt))
                SetCursor(LoadCursor(nullptr, IDC_CROSS));
        }
        if (session && (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK)) {
            int id = at({GET_X_LPARAM(b) / dpi, GET_Y_LPARAM(b) / dpi});
            if (id >= 100 && id < 110 && !session->paused) {
                SetCapture(h);
                pointerKey = 1u << (id - 100);
                session->keys = held | pointerKey | (padState & 1023);
                redraw();
                return 0;
            }
        }
        if (pointerKey && (m == WM_CAPTURECHANGED || m == WM_LBUTTONUP)) {
            pointerKey = 0;
            if (session)
                session->keys = held | (padState & 1023);
            if (GetCapture() == h)
                ReleaseCapture();
            redraw();
            return 0;
        }
        if (m == WM_TIMER && a == 83) {
            pollPad();
            return 0;
        }
        if (m == WM_TIMER && a == 72) {
            redraw();
            return 0;
        }
        if (m == WM_TIMER && a == 71) {
            KillTimer(h, 71);
            status.clear();
            redraw();
            return 0;
        }
        if (m == WM_SHOWWINDOW || m == WM_ACTIVATE || m == WM_SIZE || m == WM_KILLFOCUS || m == WM_SETFOCUS) {
            auto value = ToolWindow::event(m, a, b);
            sync(m == WM_KILLFOCUS || (m == WM_ACTIVATE && LOWORD(a) == WA_INACTIVE));
            return value;
        }
        if (standalone && m == WM_KEYDOWN && !room && frame && session) {
            if (int cmd = arcade::slotCommand(UINT(a))) {
                if (!(b & (1LL << 30)) && !modal && !busy) {
                    slot = abs(cmd);
                    action(cmd > 0 ? 7 : 9);
                }
                return 0;
            }
        }
        if (m == WM_KEYDOWN || m == WM_KEYUP || m == WM_SYSKEYUP) {
            int binding = config.index(UINT(a));
            if (binding == turboA || binding == turboB) {
                auto mask = 1u << (binding - turboA);
                if (m != WM_KEYDOWN) {
                    rapidHeld &= ~mask;
                    applyRapid();
                } else if (!(b & (1LL << 30)) && frame && session && !session->paused &&
                           !(GetKeyState(VK_CONTROL) & 0x8000)) {
                    if (GetKeyState(VK_SHIFT) & 0x8000)
                        toggleRapid(binding);
                    else {
                        rapidHeld |= mask;
                        applyRapid();
                    }
                }
                return 0;
            }
        }
        if ((m == WM_KEYUP || m == WM_SYSKEYUP) && a == config.keys[boostButton]) {
            boosting = false;
            applySpeed();
            return 0;
        }
        if (m == WM_KEYDOWN || m == WM_KEYUP) {
            bool press = m == WM_KEYDOWN;
            if (press && !(b & (1LL << 30))) {
                if (!room && frame && session && !modal && !busy && (GetKeyState(VK_CONTROL) & 0x8000)) {
                    if (a == 'G' || a == 'M') {
                        action(a == 'G' ? 40 : 41);
                        return 0;
                    }
                    if (session->codes.shortcut(UINT(a), session->wake))
                        return 0;
                }
                bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                if (a == config.keys[boostButton]) {
                    if (room)
                        return 0;
                    if (frame && session && !session->paused && !(GetKeyState(VK_CONTROL) & 0x8000)) {
                        // In the standalone arcade, Shift+number belongs to save slots.
                        // Keep boost momentary on the keyboard; the speed menu still locks it.
                        if (shift && !standalone) {
                            locked = !locked;
                            notice(locked ? L"已锁定 " + to_wstring(config.speed) + L" 倍速"
                                          : L"已恢复原速");
                        } else if (!shift)
                            boosting = true;
                        applySpeed();
                    }
                    return 0;
                }
                if (a == VK_ESCAPE) {
                    if (full)
                        fullscreen();
                    else if (room)
                        leaveRoom(false);
                    else if (frame)
                        action(2);
                    else
                        hide();
                    return 0;
                }
                if (a == VK_F2 || a == VK_F3) {
                    action(a == VK_F2 ? 13 : 15);
                    return 0;
                }
                if (a == VK_F11) {
                    action(6);
                    return 0;
                }
                if (a == VK_F6) {
                    action(shift ? 7 : 9);
                    return 0;
                }
                if (shift && a == VK_OEM_3) {
                    action(11);
                    return 0;
                }
                if (a == VK_PAUSE) {
                    action(2);
                    return 0;
                }
            }
            int key = config.index(UINT(a));
            if (key >= 0 && key < boostButton && session) {
                unsigned mask = 1u << key;
                if (press && !session->paused)
                    held |= mask;
                if (!press)
                    held &= ~mask;
                session->keys = held | pointerKey | (padState & 1023);
                redraw();
                return 0;
            }
        }
        if (full && m == WM_LBUTTONDBLCLK) {
            fullscreen();
            return 0;
        }
        if (full && (m == WM_LBUTTONDOWN || m == WM_NCHITTEST || m == WM_GETMINMAXINFO))
            return Window::event(m, a, b);
        return ToolWindow::event(m, a, b);
    }
    void drawScene(Canvas& g, const Scene& scene) {
        if (!sceneTexture) {
            auto art = loadArt(103, 1672, 941);
            check(g.t->CreateBitmap(
                SizeU(art->w, art->h), art->data.data(), art->w * 4,
                BitmapProperties(PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE)),
                &sceneTexture));
        }
        for (int row = 0; row < 5; ++row)
            for (int col = 0; col < 3; ++col) {
                if (row > 0 && row < 4 && col == 1)
                    continue;
                R source{scene.x[col], scene.y[row], scene.x[col + 1], scene.y[row + 1]};
                g.t->DrawBitmap(sceneTexture.Get(), scene.map(source), 1,
                                D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, source);
            }
    }
    const wchar_t* hint(int id) const override {
        switch (id) {
        case 28:
            return L"联机与直播 · 开播、找队友或观看";
        case 27:
            return L"开启后，切换窗口或最小化时游戏、声音和录像继续，手动暂停仍有效";
        case 19:
            return recordingJob ? L"停止录制并保存到游戏目录" : L"选择麦克风、按键和滤镜后立即录制";
        case 2:
            return L"暂停或继续 · Pause";
        case 3:
            return speedHint.c_str();
        case 4:
            return L"切换原速声音";
        case 5:
            return L"自定义游戏按键、连发键和倍速键";
        case 17:
        case 18:
            return L"点击锁定或取消连发 · 按住对应键临时连发，Shift 组合键切换锁定";
        case 6:
            return L"F11 切换沉浸全屏 · F2 切换外壳 · Esc 退出全屏";
        case 7:
            return L"保存并覆盖当前槽位 · Shift+F6";
        case 8:
            return standalone ? arcade::slotHint : L"存档 Shift+F6 · 读档 F6 · 选择槽位";
        case 9:
            return L"读取当前槽位 · F6";
        case 10:
            return L"存档管理、发送游戏、分享 ZIP 和下载";
        case 40:
            return L"金手指与数值搜索 · Ctrl+G";
        case 41:
            return L"录制与播放按键宏 · Ctrl+M";
        case 11:
            return L"复位 · Shift+~，未保存的进度会丢失";
        case 12:
            return L"滤镜 · F3 轮换";
        case 13:
            return L"F2 切换掌机外壳或纯画面";
        case 14:
            return L"最大化或还原";
        }
        return nullptr;
    }
    void inkTools(Canvas& g, float x, float y) {
        constexpr const wchar_t* labels[] = {L"选框", L"箭头", L"画笔", L"清除画布"};
        g.fill(box(x - 5, y - 4, 288, 44), pal.soft, 9);
        for (int i = 0; i < 4; ++i) {
            auto r = box(x + 62 * i, y, i == 3 ? 92.f : 58.f, 36);
            buttons.emplace_back(20 + i, r);
            bool selected = ink.tool == 20 + i;
            if (selected || hot == 20 + i)
                g.fill(r, selected ? 0xcb3048 : pal.hover, 7);
            g.text(labels[i], r, selected ? 0xffffff : pal.ink, 13, true, true);
        }
    }
    void captureButton(Canvas& g, R r) {
        wstring label = L"游戏录制";
        if (recordingJob)
            label = savingMovie ? L"保存中…" : L"停止录制";
        if (!savingMovie)
            buttons.emplace_back(19, r);
        bool active = recordingJob && !savingMovie;
        g.fill(r, active ? (hot == 19 ? 0xb32239 : 0xcb3048) : (hot == 19 ? pal.hover : pal.soft), standalone ? 0 : 8);
        g.fill(box(r.left + 13, r.top + 13, 10, 10), active ? 0xffffff : 0xe24a56, active ? 2.f : 5.f);
        g.text(label, box(r.left + 26, r.top, width(r) - 32, 36), active ? 0xffffff : pal.ink, 13, true,
               true);
    }
    void paint(Canvas& g) override {
        if (!full) {
            header(g, Icon::Grid,
                   recordingJob && !savingMovie && w < 1020 ? L""
                   : hostAbout                              ? L"汽水GBA模拟器"
                   : standalone                             ? L"汽水游戏厅"
                                                            : L"GBA 模拟器", 14);
            if (frame)
                captureButton(g, box(w - 400, 11, 124, 36));
            if (recordingJob && !savingMovie)
                inkTools(g, w - 691, 11);
            else {
                if (standalone)
                    button(g, 43, box(173, 10, 97, 38), Icon::More, false, L"传输");
                else
                    button(g, 88, box(184, 10, 86, 38), Icon::Info, false, L"关于");
                if (w >= (frame ? 902 : 770))
                    supportButton(*this, g, 89, box(276, 10, 84, 38));
                if (w > (frame ? 850 : 720))
                    g.text(title.empty() ? L"mGBA  0.10.5" : title,
                           box(366, 0, w - (frame ? 773 : 641), 58), pal.sub, 13, false, true);
            }
            button(g, 42, box(w - 268, 11, 121, 36), Icon::Palette, false, L"画面设置");
            if (room)
                button(g, 31, box(18, 68, 128, 38), 0, false, L"退出房间");
            else
                button(g, 1, box(18, 68, 128, 38), Icon::Open, false, frame ? L"切换游戏" : L"打开游戏", true);
            if (room) {
                button(g, 5, box(156, 68, 116, 38), Icon::Keyboard, false, L"按键映射");
                g.text(L"1× 原速", box(279, 68, 86, 38), pal.sub, 14, true, true);
                button(g, 4, box(370, 68, 94, 38), 0, config.mute, config.mute ? L"已静音" : L"声音开");
                if (room->online)
                    button(g, 28, box(470, 68, std::min(195.f, w - 615), 38), Icon::Grid,
                           roomView.invitations > 0,
                           roomView.invitations > 0 ? std::format(L"邀请 {} · 成员", roomView.invitations)
                           : roomView.streaming     ? L"直播中 · 成员"
                                                    : L"房间成员");
            } else {
                const float unit = std::min(108.f, (w - 178) / 7);
                auto control = [&](int n) { return box(152 + n * unit, 68, unit - 3, 38); };
                if (frame)
                    button(g, 2, control(0), 0, paused, paused ? L"继续游戏" : L"暂停游戏");
                else
                    button(g, 25, control(0), Icon::Document, false, L"发送 ROM");
                button(g, 3, control(1), 0, speed() > 1, to_wstring(speed()) + L" 倍速");
                button(g, 4, control(2), 0, config.mute, config.mute ? L"已静音" : L"声音开");
                float x = w - 18 - unit * 4;
                g.line({x - 8, 76}, {x - 8, 98}, pal.line);
                button(g, 40, box(x, 68, unit - 3, 38), Icon::Star, false, L"金手指");
                button(g, 41, box(x + unit, 68, unit - 3, 38), Icon::Keyboard, false, L"按键宏");
                button(g, 5, box(x + 2 * unit, 68, unit - 3, 38), 0, false, L"按键映射");
            }
            float fit = room ? 123.f : std::min(108.f, (w - 178) / 7);
            button(g, 6, box(w - fit - 18, 68, fit, 38), Icon::Fit, false, L"沉浸 F11");
        }
        auto viewport = full ? box(0, 0, w, v) : box(18, 116, w - 36, v - 217);

        auto display = layout(viewport, dpi, config.shell);
        auto dest = display.screen;
        ink.area = dest;
        const Scene scene{viewport, dest, dpi};
        if (standalone && display.shell) {
            orbit::sky(g, viewport, dpi, isDark());
            std::array<R,10> keys;
            for(int i=0;i<10;++i) keys[i]=display.control(i);
            orbit::handheld(g, display.body, dest, keys, shellTexture,
                session ? session->keys.load() | session->rapid.load() : 0, hot);
        } else if (full && display.shell)
            drawScene(g, scene);
        else
            g.fill(viewport, 0x101422, full || standalone ? 0.f : 10.f);
        if (display.shell && !full && !standalone) {
            if (!shellImage)
                shellImage = loadArt(102, 1923, 818);
            if (!shellTexture)
                check(g.t->CreateBitmap(SizeU(shellImage->w, shellImage->h), shellImage->data.data(),
                                        shellImage->w * 4,
                                        BitmapProperties(PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                                                     D2D1_ALPHA_MODE_PREMULTIPLIED)),
                                        &shellTexture));
            auto body = display.body;
            auto slice = [&](float begin, float end, float left, float right) {
                R source{begin, 0, end, 818}, targetRect{left, body.top, right, body.bottom};
                g.t->DrawBitmap(shellTexture.Get(), targetRect, 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                                source);
            };
            slice(0, 513, body.left, dest.left);
            slice(513, 1406, dest.left, dest.right);
            slice(1406, 1923, dest.right, body.right);
        }
        if (display.shell) {
            if (frame && !paused)
                for (int i = 0; i < 10; i++) {
                    R keyBox = full && !standalone ? scene.control(i) : display.control(i);
                    buttons.emplace_back(100 + i, keyBox);
                    bool pressed = session && ((session->keys.load() | session->rapid.load()) & (1u << i));
                    if (!standalone && (pressed || hot == 100 + i))
                        g.fill(keyBox, pressed ? 0x19153b : 0xffffff, height(keyBox) * .4f,
                               pressed ? .38f : .16f);
                }
        }
        if (room && !frame)
            room->waiting(g, dest, dpi);
        else if (!frame) {
            g.fill(dest, 0x101422);
            auto start = startLayout(dest);
            auto top = start.top;
            if (busy) {
                g.text(L"正在加载游戏…", dest, 0xffffff, 17, true, true);
            } else {
                if (start.icon) {
                    g.glyph(Icon::Grid, box((dest.left + dest.right) * .5f - 26, top, 52, 52), 0x9ba9ff,
                            42);
                    top += 62;
                }
                if (start.heading) {
                    g.text(L"选择 GBA 游戏", box(dest.left, top, width(dest), 32), 0xffffff, 17, true,
                           true);
                    top += start.description ? 32.f : 40.f;
                }
                if (start.description)
                    g.text(L"本地 .gba 文件  ·  自动保存游戏进度", box(dest.left, top, width(dest), 24),
                           0xb3bed6, 13, false, true);
                auto action = [&](int id, int index, UINT glyph, const wchar_t* label,
                                  const wchar_t* shortLabel) {
                    auto rect = start.actions[index];
                    if (id != 1)
                        g.fill(rect, pal.panel, 8);
                    button(g, id, rect, width(rect) >= 105 ? glyph : 0, false,
                           width(rect) < 84 ? shortLabel : label, id == 1);
                };
                action(1, 0, Icon::Open, L"打开 GBA / ZIP", L"打开");
                action(30, 1, Icon::Monitor, L"联机大厅", L"大厅");
                action(26, 2, Icon::Download, L"从链接下载", L"下载");
                action(29, 3, Icon::Document, L"发送 APK", L"传 APK");
            }
        } else {
            if (!texture || dirty) {
                auto image = filterFrame(frame, config.filter, previousFrame);
                if (texture && (texture->GetPixelSize().width != image->w ||
                                FAILED(texture->CopyFromMemory(nullptr, image->data.data(), image->w * 4))))
                    texture.Reset();
                if (!texture)
                    check(g.t->CreateBitmap(
                        SizeU(image->w, image->h), image->data.data(), image->w * 4,
                        BitmapProperties(PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE)),
                        &texture));
                dirty = false;
            }
            bool linear = config.filter == Filter::Sharp || config.filter == Filter::Bilinear ||
                          config.filter == Filter::LCD || config.filter == Filter::CRT;
            g.t->DrawBitmap(texture.Get(), dest, 1,
                            linear ? D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
                                   : D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
            if (ink.preview)
                g.bitmap(*ink.preview, ink.bitmap, dest);
            if (recordingJob && !savingMovie) {
                unsigned t = recordingJob->elapsed.load();
                auto timer = box((dest.left + dest.right) * .5f - 53, dest.top + 10, 106, 28);
                g.fill(timer, 0x101422, 14, .64f);
                g.fill(box(timer.left + 10, timer.top + 10, 8, 8), 0xff405b, 4, t % 2 ? .65f : 1.f);
                g.text(std::format(L"{:02}:{:02}:{:02}", t / 3600, t / 60 % 60, t % 60),
                       box(timer.left + 19, timer.top, 80, 28), 0xffffff, 14, true, true);
            }
            if (packaging && session) {
                g.fill(dest, 0x101422, 0, .72f);
                g.text(L"正在打包 ZIP  ·  " + to_wstring(session->progress.load()) + L"%", dest, 0xffffff,
                       18, true, true);
            } else if (paused) {
                g.fill(dest, 0, 0, .48f);
                button(g, 2,
                       box((dest.left + dest.right) / 2 - 62, (dest.top + dest.bottom) / 2 - 19, 124, 38),
                       0, false, L"继续游戏", true);
            }
        }
        if (room && leaving) {
            g.fill(viewport, 0, 0, .64f);
            float x = (viewport.left + viewport.right) * .5f, y = (viewport.top + viewport.bottom) * .5f;
            g.fill(box(x - 214, y - 68, 428, 136), pal.panel, 14);
            g.text(ending                       ? L"正在保存并断开连接…"
                   : room->online && room->host ? L"退出将关闭房间，请确认已在游戏内保存。"
                                                : L"确认退出房间？请先在游戏内保存。",
                   box(x - 201, y - 52, 402, 42), pal.ink, 16, true, true);
            if (!ending) {
                button(g, 32, box(x - 168, y + 5, 150, 40), 0, false, L"继续游戏");
                button(g, 33, box(x + 18, y + 5, 150, 40), 0, true, closing ? L"断开并关闭" : L"确认退出");
            }
            return;
        }
        if (full) {
            if (room && room->online && !recordingJob)
                button(g, 28, box(12, 12, 142, 34), Icon::Grid, roomView.invitations > 0,
                       roomView.invitations ? L"有联机邀请" : L"房间成员");
            if (recordingJob && !savingMovie)
                inkTools(g, 16, 12);
            if (recordingJob)
                captureButton(g, box(w - 140, 12, 124, 36));
            auto macroStatus = session && !room ? session->codes.status() : wstring{};
            if (!status.empty() || !macroStatus.empty() || (!frame && !room) || paused) {
                auto text =
                    status.empty() ? (standalone && !room ? arcade::slotHint : L"Esc 退出     Shift+F6 存档     F6 读档     Shift+~ 复位") : status;
                if (status.empty() && !macroStatus.empty())
                    text = macroStatus;
                float span = std::min(w - 20, 48.f + float(text.size()) * 15.f);
                auto badge = box((w - span) / 2, v - 37, span, 32);
                g.fill(badge, 0x102d38);
                if(standalone)g.stroke(badge,pal.accent,0,2);
                g.text(text, badge, error && !status.empty() ? 0xff9999 : 0xffffff, 14, true, true);
            }
            return;
        }
        if (room) {
            auto info =
                roomView.code.empty() ? roomView.status : roomView.code + L"     " + roomView.status;
            g.text(info, box(20, v - 90, w - 40, 38), pal.sub, 14, false, true);
        } else if (frame) {
            button(g, 8, box(18, v - 90, 170, 39), Icon::Save, true,
                   L"存档管理 · 槽位 " + to_wstring(slot));
            button(g, 10, box(196, v - 90, 132, 39), Icon::More, false, L"存档与分享");
            button(g, 28, box(w - 270, v - 90, 132, 39), Icon::Monitor, false, L"联机与直播");
            button(g, 11, box(w - 130, v - 90, 112, 39), Icon::Refresh, false, L"复位");
        } else {
            g.text(speedHint + (standalone ? L"     Shift+1–9 存档     Ctrl+1–9 读档     F11 全屏" : L"     Shift+F6 存档     F6 读档     F11 全屏     Pause 暂停"),
                   box(20, v - 90, w - 40, 38), pal.sub, 14, false, true);
        }
        wstring line = to_wstring(display.zoom) + L"× 像素     ";
        if (!status.empty())
            line = status;
        else
            for (int n : {0, 1, 3, 2, 9, 8})
                line += wstring(names[n]) + L"  " + keyName(config.keys[n]) + L"      ";
        if (frame) {
            for (int i = 0; i < 2; ++i) {
                auto label = wstring(names[turboA + i]) + L"  " + keyName(config.keys[turboA + i]);
                button(g, 17 + i, box(18 + i * 121.f, v - 45, 116, 34), 0,
                       ((rapidHeld | rapidLocked | ((padState >> 11) & 3)) & (1u << i)) != 0, label);
            }
        }
        if (session && !room && frame) {
            auto info = session->codes.status();
            if (!info.empty() && status.empty())
                line = info;
        }
        float left = frame ? 264.f : 22.f;
        float linkX = w - (standalone ? 144.f : 284.f);
        if (room) {
            linkX = w - 172;
            g.text(L"后台运行 · 已开启", box(linkX, v - 45, 154, 34), pal.accent, 13, true, true);
        } else if (!frame)
            button(g, 28, box(linkX, v - 45, 126, 34), Icon::Monitor, false, L"联机与直播");
        else
            linkX = w - (standalone ? 18.f : 154.f);
        if (!room && !standalone)
            button(g, 27, box(w - 150, v - 45, 132, 34), runInBackground ? Icon::Check : 0, runInBackground,
                   runInBackground ? L"后台运行 · 开" : L"后台运行 · 关");
        if (standalone && frame && !room) {
            const float span = linkX-left-8;
            g.text(arcade::slotHint, box(left,v-48,span,20),pal.accent,13,true,true);
            g.text(line,box(left,v-28,span,20),error && !status.empty() ? 0xe05454 : pal.sub,12,false,true);
            return;
        }
        g.text(line, box(left, v - 47, linkX - left - 8, 36), error && !status.empty() ? 0xe05454 : pal.sub,
               13, false, true);
    }
} player;
} // namespace
} // namespace gba
void previewHandheld(const fs::path& folder) {
    ComPtr<IWICImagingFactory> wic;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)));
    ComPtr<ID2D1Factory> factory;
    check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()));
    for (float scale : {1.f, 1.25f, 1.5f, 1.75f, 2.f}) {
        for (auto area : {box(0, 0, 1120, 720), box(18, 116, 1084, 503), box(0, 0, 460, 248)}) {
            auto view = gba::layout(area, scale, true);
            auto lcd = view.screen;
            need(fabsf(lcd.left + lcd.right - area.left - area.right) * scale <= 2.01f);
            need(fabsf(lcd.top + lcd.bottom - area.top - area.bottom) * scale <= 2.01f);
            need(fabsf(lcd.top + lcd.bottom - view.body.top - view.body.bottom) < .01f);
        }
    }
    for (bool full : {false, true}) {
        gba::Player preview;
        preview.full = full;
        preview.config.shell = true;
        preview.w = 1120;
        preview.v = 720;
        preview.setTheme();
        Pixels pixels(1120, 720);
        ComPtr<IWICBitmap> bmp;
        check(wic->CreateBitmap(pixels.w, pixels.h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bmp));
        ComPtr<ID2D1RenderTarget> target;
        check(factory->CreateWicBitmapRenderTarget(bmp.Get(), RenderTargetProperties(), &target));
        Canvas canvas(target.Get());
        target->BeginDraw();
        target->Clear(ColorF(preview.pal.bg));
        preview.paint(canvas);
        if (!full) {
            need(preview.at({preview.w - 115, 29}) == 901);
            need(preview.at({preview.w - 73, 29}) == 14);
            need(preview.at({preview.w - 31, 29}) == 902);
        }
        check(target->EndDraw());
        check(bmp->CopyPixels(nullptr, pixels.w * 4, UINT(pixels.data.size()), pixels.data.data()));
        saveFile(folder / (full ? L"immersive.png" : L"handheld.png"), png(pixels));
    }
}
HWND gba::playerWindow() {
    return player.h;
}
void showGba(const fs::path& rom) {
    auto& player = gba::player;
    player.show();
    if (rom.empty())
        return;
    if (player.room || player.busy || player.modal) {
        showNotice(L"模拟器正在处理其他操作，请稍后再打开游戏。", true);
        return;
    }
    player.request(gba::Op::Open, rom);
}
void openArcadeTool(int command) {
    showGba({});
    gba::player.action(command);
}
bool gbaLoadShortcut() {
    auto foreground = GetForegroundWindow();
    if (foreground && GetPropW(foreground, L"RapidGBA.Playing"))
        return PostMessage(foreground, WM_KEYDOWN, VK_F6, 0) != 0;
    auto& game = gba::player;
    if (!game.h || !game.frame || GetForegroundWindow() != game.h)
        return false;
    SendMessage(game.h, WM_KEYDOWN, VK_F6, 0);
    return true;
}
void stopGba() {
    auto& p = gba::player;
    p.stopCapture();
    p.room.reset();
    if (p.h)
        p.hide();
    p.worker.finish();
    p.encoder.finish();
    p.dispose();
}
