#include "tools.h"
#include "core_package.hpp"
#include "retro_video.hpp"
#include "orbit_frame.hpp"
#include "game_input.hpp"
#include <Xinput.h>
#include <chrono>

namespace retro {
using std::string;
static string path8(const fs::path& path) {
    auto u = path.u8string();
    return {reinterpret_cast<const char*>(u.data()), u.size()};
}
struct Player;
static Player* p;
struct Player final : ToolWindow {
    Hardware hw;
    Audio audio;
    Pixels frame;
    ComPtr<ID2D1Bitmap> image;
    retro_pixel_format format = RETRO_PIXEL_FORMAT_0RGB1555;
    std::map<string, string> options;
    string systemDir, saveDir;
    fs::path base;
    wstring title, status;
    R screenBox{};
    bool quit{}, paused{}, immersive{}, dirty{};
    std::atomic_bool mute{}, fast{};
    unsigned mask{}, slot = 1, frames{};
    XINPUT_STATE pad{};
    ULONGLONG until{};
    HMODULE dll{};
#define API(name)                                                                                          \
    decltype(&retro_##name) name =                                                                         \
        reinterpret_cast<decltype(&retro_##name)>(GetProcAddress(dll, "retro_" #name));                    \
    need(name != nullptr)
    static inline bool trace{};
    static void log(retro_log_level, const char* fmt, ...) {
        if (!trace)
            return;
        char text[2048]{};
        va_list args;
        va_start(args, fmt);
        vsnprintf(text, sizeof(text), fmt, args);
        va_end(args);
        std::ofstream(fs::temp_directory_path() / ("SodaTest-" + std::to_string(GetCurrentProcessId())) /
                          "core.log",
                      std::ios::app)
            << text << std::endl;
    }
    static bool environment(unsigned cmd, void* data) {
        switch (cmd) {
        case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
            static_cast<retro_log_callback*>(data)->log = log;
            return true;
        case RETRO_ENVIRONMENT_SHUTDOWN:
            p->quit = true;
            return true;
        case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
        case RETRO_ENVIRONMENT_GET_CORE_ASSETS_DIRECTORY:
            *static_cast<const char**>(data) = p->systemDir.c_str();
            return true;
        case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
            *static_cast<const char**>(data) = p->saveDir.c_str();
            return true;
        case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
            p->format = *static_cast<retro_pixel_format*>(data);
            return p->format <= RETRO_PIXEL_FORMAT_RGB565;
        case RETRO_ENVIRONMENT_GET_CAN_DUPE:
            *static_cast<bool*>(data) = true;
            return true;
        case RETRO_ENVIRONMENT_GET_LANGUAGE:
            *static_cast<unsigned*>(data) = RETRO_LANGUAGE_CHINESE_SIMPLIFIED;
            return true;
        case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
        case RETRO_ENVIRONMENT_SET_GEOMETRY:
        case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
            return true;
        case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
            *static_cast<bool*>(data) = false;
            return true;
        case RETRO_ENVIRONMENT_SET_VARIABLES:
            for (auto var = static_cast<retro_variable*>(data); var && var->key; var++) {
                if (!var->value)
                    continue;
                string value = var->value;
                auto start = value.find("; ");
                if (start == string::npos)
                    continue;
                value.erase(0, start + 2);
                p->options[var->key] = value.substr(0, value.find('|'));
            }
            p->options["melonds_touch_mode"] = "Touch";
            p->options["ppsspp_backend"] = "opengl";
            return true;
        case RETRO_ENVIRONMENT_GET_VARIABLE: {
            auto var = static_cast<retro_variable*>(data);
            auto i = p->options.find(var->key);
            var->value = i == p->options.end() ? nullptr : i->second.c_str();
            return var->value != nullptr;
        }
        case RETRO_ENVIRONMENT_SET_HW_RENDER: {
            auto cb = static_cast<retro_hw_render_callback*>(data);
            if (cb->context_type != RETRO_HW_CONTEXT_OPENGL &&
                cb->context_type != RETRO_HW_CONTEXT_OPENGL_CORE)
                return false;
            cb->get_current_framebuffer = []() -> uintptr_t { return p->hw.fbo; };
            cb->get_proc_address = Hardware::lookup;
            p->hw.hooks = *cb;
            return true;
        }
        default:
            return false;
        }
    }
    static void video(const void* data, unsigned width, unsigned height, size_t pitch) {
        if (!data || !width || !height || width > 8192 || height > 8192)
            return;
        auto& f = p->frame;
        if (f.w != width || f.h != height) {
            f = Pixels(width, height);
            p->drop();
        }
        if (data == RETRO_HW_FRAME_BUFFER_VALID)
            p->hw.read(f);
        else
            for (unsigned y = 0; y < height; y++) {
                auto src = static_cast<const unsigned char*>(data) + pitch * y;
                auto dst = reinterpret_cast<uint32_t*>(f.data.data()) + width * y;
                if (p->format == RETRO_PIXEL_FORMAT_XRGB8888)
                    memcpy(dst, src, width * 4);
                else
                    for (unsigned x = 0; x < width; x++) {
                        auto c = reinterpret_cast<const uint16_t*>(src)[x];
                        bool rgb = p->format == RETRO_PIXEL_FORMAT_RGB565;
                        dst[x] = 0xff000000u | (((c >> (rgb ? 11 : 10)) & 31) << 19) |
                                 (((c >> 5) & (rgb ? 63 : 31)) << (rgb ? 10 : 11)) | ((c & 31) << 3);
                    }
            }
        p->dirty = true;
        p->frames++;
    }
    static void poll() {
        static constexpr int keys[] = {'J', 'U', VK_SPACE, VK_RETURN, 'W', 'S', 'A', 'D',
                                       'K', 'I', 'Q',      'E',       '1', '3', 'Z', 'C'};
        static constexpr WORD buttons[] = {4096, 16384, 32,  16,  1, 2, 4,  8,
                                           8192, 32768, 256, 512, 0, 0, 64, 128};
        p->mask = 0;
        p->pad = {};
        if (!p->h || GetForegroundWindow() != p->h)
            return;
        XInputGetState(0, &p->pad);
        auto& g = p->pad.Gamepad;
        for (int i = 0; i < 16; i++)
            if ((GetAsyncKeyState(keys[i]) & 0x8000) || (g.wButtons & buttons[i]))
                p->mask |= 1u << i;
        if (g.bLeftTrigger > 40)
            p->mask |= 4096;
        if (g.bRightTrigger > 40)
            p->mask |= 8192;
    }
    static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id) {
        if (port)
            return 0;
        if (device == RETRO_DEVICE_JOYPAD)
            return id == RETRO_DEVICE_ID_JOYPAD_MASK ? int16_t(p->mask)
                                                     : int16_t(id < 16 && ((p->mask >> id) & 1));
        if (device == RETRO_DEVICE_ANALOG && index < 2) {
            auto& g = p->pad.Gamepad;
            return id ? int16_t(-std::max(-32767, int(index ? g.sThumbRY : g.sThumbLY)))
                      : (index ? g.sThumbRX : g.sThumbLX);
        }
        auto r = p->screenBox;
        if (device == RETRO_DEVICE_POINTER && hit(r, p->mouse) && r.right > r.left && r.bottom > r.top) {
            if (id == 0)
                return int16_t(65534 * (p->mouse.x - r.left) / (r.right - r.left) - 32767);
            if (id == 1)
                return int16_t(65534 * (p->mouse.y - r.top) / (r.bottom - r.top) - 32767);
            if (id == 2)
                return (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        }
        return 0;
    }
    void drop() override { image.Reset(); }
    void paint(Canvas& g) override {
        orbit::sky(g, box(0, 0, w, v), dpi, isDark());
        float top = immersive ? 0 : 76;
        if (!immersive) {
            header(g, Icon::Grid, title.c_str(), 8);
            const wstring names[] = {paused ? L"继续" : L"暂停",
                                     fast ? L"2 倍" : L"1 倍",
                                     mute ? L"静音" : L"声音",
                                     L"槽 " + to_wstring(slot),
                                     L"快存",
                                     L"快读",
                                     L"沉浸 F11"};
            g.text(arcade::slotHint,box(0,v-76,w,26),pal.accent,14,true,true);
            float width = std::min(104.f, (w - 32) / 7);
            for (int i = 0; i < 7; i++)
                button(g, i + 1, box((w - width * 7) / 2 + i * width, v - 48, width - 5, 39), 0, false,
                       names[i]);
        }
        if (frame.w && frame.h) {
            float scale = std::min(w / frame.w, (v - 2 * top) / frame.h);
            screenBox =
                box((w - frame.w * scale) / 2, (v - frame.h * scale) / 2, frame.w * scale, frame.h * scale);
            if (!image) {
                auto props = D2D1::BitmapProperties(
                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
                if (FAILED(g.t->CreateBitmap({frame.w, frame.h}, props, &image)))
                    return;
                dirty = true;
            }
            if (dirty) {
                image->CopyFromMemory(nullptr, frame.data.data(), frame.w * 4);
                dirty = false;
            }
            g.t->DrawBitmap(image.Get(), screenBox, 1, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
        }
        if (GetTickCount64() < until) {
            auto r = box(15, top + 12, 230, 40);
            g.fill(r, pal.panel);
            g.text(status, r, pal.ink, 16, true);
        }
    }
    WINDOWPLACEMENT placement{sizeof(WINDOWPLACEMENT)};
    void fullscreen() {
        if (!immersive) {
            MONITORINFO monitor{sizeof(monitor)};
            if (!GetMonitorInfo(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &monitor) ||
                !GetWindowPlacement(h, &placement))
                return;
            auto area = monitor.rcMonitor;
            immersive = true;
            ShowWindow(h, SW_RESTORE);
            SetWindowPos(h, HWND_TOP, area.left, area.top, area.right - area.left, area.bottom - area.top,
                         SWP_FRAMECHANGED);
        } else {
            immersive = false;
            SetWindowPlacement(h, &placement);
        }
    }
    int pending{};
    unsigned pendingSlot{};
    void action(int id) override {
        if (id == 1)
            paused = !paused;
        else if (id == 2)
            fast = !fast;
        else if (id == 3)
            mute = !mute;
        else if (id == 4)
            slot = slot % 10 + 1;
        else if (id == 5 || id == 6)
            pending = id, pendingSlot = slot;
        else if (id == 7)
            fullscreen();
        else if (id == 8)
            ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE);
        else
            ToolWindow::action(id);
        redraw();
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_KEYDOWN && !(b & (1 << 30))) {
            if (int cmd = arcade::slotCommand(UINT(a))) {
                if (!pending) {
                    slot = abs(cmd);
                    action(cmd > 0 ? 5 : 6);
                }
                return 0;
            }
            if (a == VK_F11 || (immersive && a == VK_ESCAPE))
                action(7);
            if (a == VK_F6)
                action(GetKeyState(VK_SHIFT) < 0 ? 5 : 6);
            if (a == 'P')
                action(1);
        }
        if (immersive && m == WM_NCHITTEST)
            return HTCLIENT;
        auto result = ToolWindow::event(m, a, b);
        if (m == WM_GETMINMAXINFO) {
            auto limits = reinterpret_cast<MINMAXINFO*>(b);
            limits->ptMinTrackSize = {LONG(680 * dpi), LONG(380 * dpi)};
        }
        return result;
    }
    void write(const fs::path& path, const void* data, size_t length) {
        fs::path tmp = path.wstring() + L".tmp";
        std::ofstream out(tmp, std::ios::binary);
        out.write(static_cast<const char*>(data), length);
        out.close();
        need(out.good() &&
             MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH));
    }
    int play(const wstring& id, const fs::path& rom, bool test) {
        p = this;
        trace = test;
        auto root = dataDir() / L"Arcade";
        if (test)
            root = fs::temp_directory_path() / (L"SodaTest-" + to_wstring(GetCurrentProcessId()));
        fs::path module;
        if (!modules::optionalCore(id))
            module = modules::install(id, modules::embedded(id), root / "Embedded" / id);
        else
            module = test ? modules::install(id, modules::read(modules::bundled(id)), root / "core")
                          : modules::current(id);
        auto sys = id == L"PSP" ? module.parent_path() : root / "System" / id;
        auto saves = root / "Save" / id;
        fs::create_directories(sys);
        fs::create_directories(saves);
        systemDir = path8(sys);
        saveDir = path8(saves);
        base = saves / rom.filename();
        dll = LoadLibraryExW(module.c_str(), nullptr,
                             LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        need(dll != nullptr);
        API(set_environment);
        API(set_video_refresh);
        API(set_audio_sample_batch);
        API(set_audio_sample);
        API(set_input_poll);
        API(set_input_state);
        API(init);
        API(deinit);
        API(get_system_info);
        API(get_system_av_info);
        API(load_game);
        API(unload_game);
        API(run);
        API(get_memory_data);
        API(get_memory_size);
        API(serialize_size);
        API(serialize);
        API(unserialize);
        set_environment(environment);
        set_video_refresh(video);
        set_audio_sample_batch([](const int16_t* data, size_t n) {
            if (!p->mute.load() && !p->fast.load() && data)
                p->audio.push(data, n);
            return n;
        });
        set_audio_sample([](int16_t l, int16_t r) {
            int16_t data[] = {l, r};
            if (!p->mute && !p->fast)
                p->audio.push(data, 1);
        });
        set_input_poll(poll);
        set_input_state(input);
        auto filename = path8(rom);
        Bytes content;
        init();
        Finally finish{[&] { deinit(); }};
        retro_system_info info{};
        get_system_info(&info);
        if (test && rom == L"init")
            return info.library_name ? 0 : 4;
        if (!info.need_fullpath)
            content = modules::read(rom, 512ull << 20);
        retro_game_info game{filename.c_str(), content.empty() ? nullptr : content.data(), content.size(),
                             nullptr};
        log(RETRO_LOG_INFO, "Loading");
        need(load_game(&game));
        log(RETRO_LOG_INFO, "Loaded");
        Finally release{[&] {
            if (hw.context && hw.hooks.context_destroy)
                hw.hooks.context_destroy();
            unload_game();
        }};
        retro_system_av_info av{};
        get_system_av_info(&av);
        if (hw.hooks.context_type != RETRO_HW_CONTEXT_NONE)
            hw.open(av.geometry);
        log(RETRO_LOG_INFO, "Video ready");
        if (!test)
            audio.open(unsigned(av.timing.sample_rate));
        auto ram = [&](bool save) {
            auto n = get_memory_size(RETRO_MEMORY_SAVE_RAM);
            auto ptr = get_memory_data(RETRO_MEMORY_SAVE_RAM);
            if (!ptr || !n || n > 64u << 20)
                return;
            fs::path file = base.wstring() + L".srm";
            if (save)
                write(file, ptr, n);
            else if (fs::exists(file) && fs::file_size(file) == n) {
                auto data = modules::read(file);
                memcpy(ptr, data.data(), n);
            }
        };
        ram(false);
        title = L"汽水游戏厅 · " + id;
        if (!test) {
            open(0, title.c_str(), 1100, 730, SW_MAXIMIZE);
            arcade::useDirectKeys(h);
        }
        using Clock = std::chrono::steady_clock;
        auto due = Clock::now();
        auto nextSave = GetTickCount64() + 60000;
        for (unsigned tick = 0; !quit && (test ? tick < 180 : arcade::playerOpen(h)); tick++) {
            MSG msg{};
            while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) {
                    quit = true;
                    break;
                }
                TranslateMessage(&msg);
                DispatchMessage(&msg);
            }
            if (quit)
                break;
            if (pending) {
                const auto target = pendingSlot;
                try {
                    auto n = serialize_size();
                    need(n && n <= modules::limit);
                    fs::path file = base.wstring() + L".slot" + to_wstring(target);
                    if (pending == 5) {
                        Bytes data(n);
                        need(serialize(data.data(), n));
                        write(file, data.data(), n);
                        status = L"已保存到槽 " + to_wstring(target);
                    } else {
                        auto data = modules::read(file);
                        need(unserialize(data.data(), data.size()));
                        status = L"已读取槽 " + to_wstring(target);
                    }
                } catch (...) {
                    status = L"槽 " + to_wstring(target) + (pending == 5 ? L" 保存失败" : L" 为空或读取失败");
                }
                pending = 0;
                until = GetTickCount64() + 1800;
                redraw();
            }
            if (!test && (paused || IsIconic(h) || arcade::bossHidden(h))) {
                Sleep(20);
                due = Clock::now();
                continue;
            }
            run();
            if (test) {
                if (frames >= 3)
                    break;
                continue;
            }
            if (GetTickCount64() >= nextSave) {
                ram(true);
                nextSave = GetTickCount64() + 60000;
            }
            redraw();
            UpdateWindow(h);
            auto fps = av.timing.fps > 1 && av.timing.fps < 240 ? av.timing.fps : 60.;
            due += std::chrono::microseconds(int((fast ? 500000 : 1000000) / fps));
            if (due < Clock::now())
                due = Clock::now();
            std::this_thread::sleep_until(due);
        }
        log(RETRO_LOG_INFO, "Finished");
        ram(true);
        return test && !frames ? 3 : 0;
    }
};
} // namespace retro
int runCore(const wstring& id, const fs::path& rom, bool test) {
    try {
        retro::Player player;
        return player.play(id, rom, test);
    } catch (...) {
        if (!test)
            confirm(nullptr, id + L" 启动失败，请检查游戏格式、系统文件和显卡驱动。", L"知道了", true);
        return 2;
    }
}
