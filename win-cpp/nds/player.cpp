#include "soda.h"
#include "record.h"
#include <thread>
#include "libretro.h"
#include <GL/gl.h>
#include <ctime>
#include <xinput.h>
namespace soda {
void Audio::play(const void* data, size_t size, unsigned rate) {
    if (!size || rate < 8000 || rate > 192000)
        return;
    if (!device) {
        WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, rate, rate * 4, 4, 16, 0};
        if (waveOutOpen(&device, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL))
            return;
    }
    while (!blocks.empty() && (blocks.front().header.dwFlags & WHDR_DONE)) {
        waveOutUnprepareHeader(device, &blocks.front().header, sizeof(WAVEHDR));
        blocks.pop_front();
    }
    if (blocks.size() > 7)
        return;
    auto& b = blocks.emplace_back();
    b.bytes.assign((const BYTE*)data, (const BYTE*)data + size);
    b.header.lpData = (LPSTR)b.bytes.data();
    b.header.dwBufferLength = DWORD(size);
    if (waveOutPrepareHeader(device, &b.header, sizeof(WAVEHDR)) ||
        waveOutWrite(device, &b.header, sizeof(WAVEHDR))) {
        waveOutUnprepareHeader(device, &b.header, sizeof(WAVEHDR));
        blocks.pop_back();
    }
}
Audio::~Audio() {
    if (device) {
        waveOutReset(device);
        for (auto& b : blocks)
            waveOutUnprepareHeader(device, &b.header, sizeof(WAVEHDR));
        waveOutClose(device);
    }
}
namespace {
// Only the selected core and its data are materialized. Never load a previously cached DLL.
struct Module {
    fs::path scratch = dir(data / L"engines" / unique()), path;
    HMODULE dll{};
    ~Module() {
        if (dll)
            FreeLibrary(dll);
        std::error_code ec;
        fs::remove_all(scratch, ec);
    }
    void load(const System& c) {
        auto bundle = resource(202);
        auto a = archive_read_new();
        Finally cleanup{[&] { archive_read_free(a); }};
        archive_read_support_format_zip(a);
        require(archive_read_open_memory(a, bundle.data(), bundle.size()) == ARCHIVE_OK);
        auto name = c.core + L"_libretro.dll";
        path = scratch / name;
        archive_entry* e{};
        while (archive_read_next_header(a, &e) == ARCHIVE_OK) {
            auto raw = archive_entry_pathname_utf8(e);
            if (!raw)
                continue;
            auto rel = wide(raw);
            fs::path target;
            if (rel == L"cores/" + name)
                target = path;
            else
                continue;
            auto n = archive_entry_size(e);
            require(n >= 0 && n < 512LL * 1024 * 1024);
            Bytes b(static_cast<size_t>(n));
            require(archive_read_data(a, b.data(), b.size()) == n);
            write(target, b);
        }
        dll = LoadLibraryExW(path.c_str(), nullptr,
                             LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        require(dll != nullptr, L"核心加载失败 · " + c.title + L" · " + to_wstring(GetLastError()));
    }
    template <class T> T sym(const char* name) {
        auto proc = GetProcAddress(dll, name);
        require(proc != nullptr, L"缺少核心接口 " + wide(name));
        return reinterpret_cast<T>(proc);
    }
};
struct Gl {
    HWND window{};
    HDC dc{};
    HGLRC context{};
    retro_hw_render_callback hw{};
    static retro_proc_address_t proc(const char* name) {
        auto p = wglGetProcAddress(name);
        if (!p)
            p = GetProcAddress(GetModuleHandleW(L"opengl32.dll"), name);
        return reinterpret_cast<retro_proc_address_t>(p);
    }
    bool setup(retro_hw_render_callback& cb) {
        if (cb.context_type != RETRO_HW_CONTEXT_OPENGL && cb.context_type != RETRO_HW_CONTEXT_OPENGL_CORE)
            return false;
        if (!context) {
            WNDCLASSW wc{};
            wc.hInstance = GetModuleHandle(nullptr);
            wc.style = CS_OWNDC;
            wc.lpszClassName = L"Soda.Render";
            wc.lpfnWndProc = DefWindowProcW;
            RegisterClassW(&wc);
            window = CreateWindowW(wc.lpszClassName, L"", WS_POPUP, 0, 0, 2048, 2048, nullptr, nullptr,
                                   wc.hInstance, nullptr);
            if (!window)
                return false;
            dc = GetDC(window);
            PIXELFORMATDESCRIPTOR p{};
            p.nSize = sizeof p;
            p.nVersion = 1;
            p.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
            p.iPixelType = PFD_TYPE_RGBA;
            p.cColorBits = 32;
            p.cDepthBits = 24;
            p.cStencilBits = 8;
            if (!SetPixelFormat(dc, ChoosePixelFormat(dc, &p), &p))
                return false;
            context = wglCreateContext(dc);
            if (!context || !wglMakeCurrent(dc, context))
                return false;
            if (cb.context_type == RETRO_HW_CONTEXT_OPENGL_CORE) {
                using Create = HGLRC(WINAPI*)(HDC, HGLRC, const int*);
                auto create = reinterpret_cast<Create>(wglGetProcAddress("wglCreateContextAttribsARB"));
                if (!create)
                    return false;
                int attrib[]{0x2091, int(cb.version_major), 0x2092, int(cb.version_minor), 0x9126, 1, 0};
                auto modern = create(dc, nullptr, attrib);
                if (!modern)
                    return false;
                wglMakeCurrent(nullptr, nullptr);
                wglDeleteContext(context);
                context = modern;
                if (!wglMakeCurrent(dc, context))
                    return false;
            }
        }
        cb.get_current_framebuffer = []() -> uintptr_t { return 0; };
        cb.get_proc_address = proc;
        hw = cb;
        return true;
    }
    ~Gl() {
        if (context) {
            wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(context);
        }
        if (window) {
            ReleaseDC(window, dc);
            DestroyWindow(window);
        }
    }
};
void coreLog(retro_log_level, const char* fmt, ...) {
    bool trace = GetEnvironmentVariableW(L"SODA_CORE_TRACE", nullptr, 0) != 0;
    if (!trace)
        return;
    va_list values;
    va_start(values, fmt);
    char text[2048];
    vsnprintf(text, sizeof text, fmt, values);
    va_end(values);
    if (trace)
        std::ofstream("soda-core.log", std::ios::app) << text;
}
struct Session {
    Task& t;
    string system, saves, lib;
    Gl gl;
    Audio sound;
    retro_system_av_info av{};
    unsigned fmt{}, rotation{};
    int pads[2]{};
    std::map<string, string> vars;
    vector<int16_t> samples;
    bool quit = false, testing = false;
    explicit Session(Task& task) : t(task) {}
    template <class T> void defaults(const T* defs) {
        for (auto v = defs; v && v->key; v++) {
            auto value = v->default_value ? v->default_value : v->values[0].value;
            if (value)
                vars.emplace(v->key, value);
        }
    }
    bool env(unsigned id, void* d) {

        switch (id) {
        case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
            ((retro_log_callback*)d)->log = coreLog;
            return true;
        case RETRO_ENVIRONMENT_GET_CAN_DUPE:
            *(bool*)d = true;
            return true;
        case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
        case RETRO_ENVIRONMENT_GET_CORE_ASSETS_DIRECTORY:
            *(const char**)d = system.c_str();
            return true;
        case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
            *(const char**)d = saves.c_str();
            return true;
        case RETRO_ENVIRONMENT_GET_LIBRETRO_PATH:
            *(const char**)d = lib.c_str();
            return true;
        case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
            return true;
        case RETRO_ENVIRONMENT_GET_INPUT_MAX_USERS:
            *(unsigned*)d = 2;
            return true;
        case RETRO_ENVIRONMENT_GET_INPUT_DEVICE_CAPABILITIES:
            *(uint64_t*)d = (1ULL << RETRO_DEVICE_JOYPAD) | (1ULL << RETRO_DEVICE_POINTER) |
                            (1ULL << RETRO_DEVICE_ANALOG);
            return true;
        case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
        case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
            return true;
        case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
            *(int*)d = 3;
            return true;
        case RETRO_ENVIRONMENT_GET_LANGUAGE:
            *(unsigned*)d = RETRO_LANGUAGE_CHINESE_SIMPLIFIED;
            return true;
        case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
            fmt = *(unsigned*)d;
            return fmt <= 2;
        case RETRO_ENVIRONMENT_SET_ROTATION:
            rotation = *(unsigned*)d & 3;
            return true;
        case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
            av = *(retro_system_av_info*)d;
            return true;
        case RETRO_ENVIRONMENT_SET_GEOMETRY:
            av.geometry = *(retro_game_geometry*)d;
            return true;
        case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
            *(unsigned*)d = 2;
            return true;
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS:
            defaults((retro_core_option_definition*)d);
            return true;
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL:
            defaults(((retro_core_options_intl*)d)->us);
            return true;
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
            defaults(((retro_core_options_v2*)d)->definitions);
            return true;
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL:
            defaults(((retro_core_options_v2_intl*)d)->us->definitions);
            return true;
        case RETRO_ENVIRONMENT_SET_VARIABLES:
            for (auto v = (retro_variable*)d; v && v->key; v++) {
                if (!v->value)
                    continue;
                string text = v->value;
                auto pos = text.find("; ");
                if (pos != string::npos)
                    vars.emplace(v->key, text.substr(pos + 2, text.find('|') - pos - 2));
            }
            return true;
        case RETRO_ENVIRONMENT_GET_VARIABLE: {
            auto v = (retro_variable*)d;
            auto it = vars.find(v->key);
            v->value = it == vars.end() ? nullptr : it->second.c_str();
            return v->value != nullptr;
        }
        case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
            *(bool*)d = false;
            return true;
        case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
            *(unsigned*)d = RETRO_HW_CONTEXT_OPENGL_CORE;
            return true;
        case RETRO_ENVIRONMENT_SET_HW_RENDER:
            return gl.setup(*(retro_hw_render_callback*)d);
        case RETRO_ENVIRONMENT_SHUTDOWN:
            quit = true;
            return true;
        default:
            return false;
        }
    }
    void frame(const void* src, unsigned w, unsigned h, size_t pitch) {
        if (!src || !w || !h || w > 4096 || h > 4096)
            return;
        auto pic = std::make_shared<Pixels>(w, h);
        if (src == RETRO_HW_FRAME_BUFFER_VALID) {
            if (!gl.context || w > 2048 || h > 2048)
                return;
            auto bind =
                reinterpret_cast<void(APIENTRY*)(GLenum, GLuint)>(wglGetProcAddress("glBindFramebuffer"));
            GLint old = 0;
            if (bind) {
                glGetIntegerv(0x8CA6, &old);
                bind(0x8D40, 0);
            }
            glPixelStorei(GL_PACK_ALIGNMENT, 4);
            glPixelStorei(GL_PACK_ROW_LENGTH, 0);
            glReadPixels(0, 0, w, h, 0x80E1, GL_UNSIGNED_BYTE, pic->data.data());
            if (bind)
                bind(0x8D40, GLuint(old));
            for (size_t i = 3; i < pic->data.size(); i += 4)
                pic->data[i] = 255;
            if (gl.hw.bottom_left_origin)
                for (unsigned y = 0; y < h / 2; y++)
                    std::swap_ranges(pic->data.begin() + y * w * 4, pic->data.begin() + (y + 1) * w * 4,
                                     pic->data.begin() + (h - y - 1) * w * 4);
        } else {
            if (pitch < w * (fmt == 1 ? 4 : 2))
                return;
            for (unsigned y = 0; y < h; y++) {
                auto line = (const BYTE*)src + pitch * y;
                auto out = (DWORD*)pic->data.data() + w * y;
                for (unsigned x = 0; x < w; x++) {
                    if (fmt == RETRO_PIXEL_FORMAT_XRGB8888)
                        out[x] = ((const DWORD*)line)[x] | 0xff000000;
                    else {
                        unsigned p = ((const WORD*)line)[x];
                        unsigned r = (p >> (fmt == 2 ? 11 : 10)) & 31, g = (p >> 5) & (fmt == 2 ? 63 : 31),
                                 b = p & 31;
                        out[x] = 0xff000000 | ((r * 255 / 31) << 16) |
                                 ((g * 255 / (fmt == 2 ? 63 : 31)) << 8) | (b * 255 / 31);
                    }
                }
            }
        }
        t.video(std::move(pic), rotation);
    }
    XINPUT_STATE controllers[2]{};
    void poll() {
        pads[0] = int(t.inputMask());
        pads[1] = int(t.pad2.load());
        for (unsigned i = 0; i < 2; i++) {
            controllers[i] = {};
            unsigned first = t.port.load();
            if (first >= XUSER_MAX_COUNT)
                continue;
            unsigned slot = i ? (first == 1 ? 0 : 1) : first;
            if (XInputGetState(slot, &controllers[i]) != ERROR_SUCCESS || !i)
                continue;
            auto& p = controllers[i].Gamepad;
            constexpr WORD buttons[] = {0x1000, 0x4000, 32,  16,  1, 2, 4,  8,
                                        0x2000, 0x8000, 256, 512, 0, 0, 64, 128};
            for (unsigned j = 0; j < 16; j++)
                if (p.wButtons & buttons[j])
                    pads[i] |= 1 << j;
            if (p.bLeftTrigger > 64)
                pads[i] |= 1 << 12;
            if (p.bRightTrigger > 64)
                pads[i] |= 1 << 13;
        }
    }
    int16_t input(unsigned port, unsigned device, unsigned index, unsigned id) {
        if (port > 1)
            return 0;
        device &= RETRO_DEVICE_MASK;
        if (device == RETRO_DEVICE_JOYPAD)
            return int16_t(id == RETRO_DEVICE_ID_JOYPAD_MASK ? pads[port]
                           : id < 16                         ? ((pads[port] >> id) & 1)
                                                             : 0);
        if (device == RETRO_DEVICE_POINTER && !port && !index) {
            auto v = t.touch.load();
            if (v == UINT_MAX)
                return 0;
            return int16_t(id == 0 ? LOWORD(v) : id == 1 ? HIWORD(v) : id == 2 || id == 3);
        }
        if (device == RETRO_DEVICE_ANALOG) {
            if (port == 1 && index < 2 && id < 2 && t.connected && !t.viewer)
                return t.axes[index * 2 + id].load();
            auto& pad = controllers[port].Gamepad;
            if (index == 0) {
                int digital = id ? ((pads[port] >> 5 & 1) - (pads[port] >> 4 & 1))
                                 : ((pads[port] >> 7 & 1) - (pads[port] >> 6 & 1));
                if (digital)
                    return int16_t(digital * 32767);
                return id ? short(-pad.sThumbLY) : pad.sThumbLX;
            }
            if (index == 1)
                return id ? short(-pad.sThumbRY) : pad.sThumbRX;
        }
        return 0;
    }
};
Session* active{};
} // namespace
void play(Task& t, const System& c, const fs::path& path, int frames) {
    Module mod;
    t.report(L"正在启动 · " + c.title);
    mod.load(c);
#define API(name) auto name = mod.sym<decltype(&retro_##name)>("retro_" #name)
    API(api_version);
    require(api_version() == 1);
    if (frames < 0)
        return;
    API(init);
    API(deinit);
    API(load_game);
    API(unload_game);
    API(run);
    API(reset);
    API(get_system_info);
    API(get_system_av_info);
    API(set_environment);
    API(set_video_refresh);
    API(set_audio_sample);
    API(set_audio_sample_batch);
    API(set_input_poll);
    API(set_input_state);
    API(get_memory_data);
    API(get_memory_size);
    API(serialize);
    API(serialize_size);
    API(unserialize);
#undef API
    auto home = dir(data / c.id);
    auto saves = dir(home / L"saves");
    auto stateFor = [&](int slot) {
        auto suffix = slot == 1 ? wstring() : L".slot-" + to_wstring(slot);
        return dir(home / L"states") / (path.stem().wstring() + suffix + L".state");
    };
    auto battery = saves / (path.stem().wstring() + L".srm");
    Session session(t);
    active = &session;
    Finally clear{[] { active = nullptr; }};
    auto& s = session;
    s.testing = frames > 0;
    s.system = utf8(dir(data / L"system").wstring());
    s.saves = utf8(saves.wstring());
    s.lib = utf8(mod.path.wstring());
    s.vars["melondsds_touch_mode"] = "Pointer";
    set_environment([](unsigned id, void* p) { return active->env(id, p); });
    set_video_refresh(
        [](const void* p, unsigned w, unsigned h, size_t pitch) { active->frame(p, w, h, pitch); });
    set_audio_sample([](short l, short r) {
        active->samples.push_back(l);
        active->samples.push_back(r);
    });
    set_audio_sample_batch([](const short* p, size_t n) {
        if (n && n <= 131072)
            active->samples.insert(active->samples.end(), p, p + n * 2);
        return n;
    });
    set_input_poll([] {});
    set_input_state([](unsigned port, unsigned device, unsigned index, unsigned id) {
        return active->input(port, device, index, id);
    });
    init();
    Finally finish{[&] { deinit(); }};
    retro_system_info info{};
    get_system_info(&info);
    auto file = utf8(path.wstring());
    Bytes rom;
    if (!info.need_fullpath)
        rom = read(path, 1024ULL << 20);
    retro_game_info game{file.c_str(), rom.empty() ? nullptr : rom.data(), rom.size(), nullptr};
    require(load_game(&game), L"核心无法加载游戏，请检查文件格式和系统文件");
    int count = 0;
    Finally unload{[&] {
        if (s.gl.hw.context_destroy)
            s.gl.hw.context_destroy();
        unload_game();
    }};
    if (s.gl.hw.context_reset)
        s.gl.hw.context_reset();
    get_system_av_info(&s.av);
    cheats::Engine engine;
    engine.start(saves / (path.stem().wstring() + L".cheats.txt"), nullptr);
    auto memory = [&]() -> std::span<BYTE> {
        auto ptr = (BYTE*)get_memory_data(RETRO_MEMORY_SAVE_RAM);
        auto length = get_memory_size(RETRO_MEMORY_SAVE_RAM);
        if (!ptr || !length || length > (64 << 20))
            return {};
        return {ptr, length};
    };
    Bytes last;
    if (auto ram = memory(); !ram.empty() && fs::exists(battery)) {
        last = read(battery, 64 << 20);
        if (last.size() == ram.size())
            memcpy(ram.data(), last.data(), ram.size());
    }
    auto flush = [&] {
        auto ram = memory();
        if (!ram.empty() && !std::equal(ram.begin(), ram.end(), last.begin(), last.end())) {
            write(battery, ram);
            last.assign(ram.begin(), ram.end());
        }
    };
    using clock = std::chrono::steady_clock;
    auto next = clock::now();
    bool heard = false;
    std::shared_ptr<recording::GameMovie> movie;
    std::thread encoder;
    double carry = 0;
    auto finishMovie = [&] {
        if (movie)
            movie->stop();
        if (encoder.joinable())
            encoder.join();
        movie.reset();
        t.canvas = 0;
    };
    Finally cleanupMovie{finishMovie};
    auto recordFrame = [&] {
        Pic image;
        {
            std::lock_guard lock(t.mutex);
            image = t.frame;
        }
        if (!image)
            return;
        if (!movie) {
            auto folder = dir(home / L"videos");
            auto job = std::make_shared<recording::GameMovie>();
            job->gameName = path.stem().wstring();
            job->microphone = t.mic.load();
            job->keyStyle = t.showInputs ? 2 : 0;
            auto size = serialize_size();
            if (size && size <= (256ULL << 20)) {
                job->startState.resize(size);
                if (!serialize(job->startState.data(), size))
                    job->startState.clear();
            }
            double scale =
                std::min({4., 1920. / std::max(image->w, image->h), 1080. / std::min(image->w, image->h)});
            auto even = [&](int n) { return std::max(64, int(n * scale) & ~1); };
            job->canvas = {even(image->w), even(image->h)};
            t.canvas = MAKELONG(job->canvas.cx, job->canvas.cy);
            carry = 0;
            encoder = std::thread([&, job, folder] {
                auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                Finally close{[&] {
                    if (SUCCEEDED(hr))
                        CoUninitialize();
                }};
                try {
                    auto result = job->write(folder, folder);
                    t.clip = result.file;
                    t.start.clear();
                    if (!job->startState.empty()) {
                        auto state = result.file;
                        state.replace_extension(L".start.state");
                        try {
                            write(state, job->startState);
                            t.start = state;
                        } catch (...) {
                            t.report(L"录像已保存，写入录像起点失败");
                            t.recording = false;
                            return;
                        }
                    }
                    t.recordingComplete = !result.lowSpace && !result.interrupted;
                    t.report(
                        (result.lowSpace || result.interrupted ? L"录像提前结束 · " : L"录像已保存 · ") +
                        result.file.wstring());
                } catch (const wchar_t* message) {
                    t.report(message);
                } catch (...) {
                    t.report(L"无法录制，请检查系统编码器及剩余空间");
                }
                t.recording = false;
            });
            movie = job;
        }
        // Use the core audio clock, including while the player's speakers are muted.
        auto framesIn = s.samples.size() / 2;
        auto rate = s.av.timing.sample_rate;
        double duration =
            framesIn && rate >= 8000 && rate <= 384000
                ? framesIn / rate
                : 1. / (s.av.timing.fps >= 10 && s.av.timing.fps <= 240 ? s.av.timing.fps : 60.);
        carry += std::min(1., duration) * 48000;
        int n = int(carry);
        carry -= n;
        vector<short> pcm(n * 2);
        for (int i = 0; framesIn && i < n; ++i) {
            double pos = double(i) * framesIn / n;
            auto a = size_t(pos), b = std::min(a + 1, framesIn - 1);
            for (int channel = 0; channel < 2; ++channel)
                pcm[i * 2 + channel] = short(std::lerp(double(s.samples[2 * a + channel]),
                                                       double(s.samples[2 * b + channel]), pos - a));
        }
        t.seconds = movie->elapsed.load();
        movie->overlay.store(t.marks.load());
        movie->submit(image, pcm.data(), n, unsigned(s.pads[0]), t.rapidMask());
    };
    t.report(L"F1 菜单    F2 快存    F3 滤镜    F4 快读    F5 外壳    空格暂停    F11 沉浸");
    if (t.autoLoad) {
        vector<std::pair<fs::file_time_type, int>> available;
        for (int slot = 1; slot <= 9; ++slot) {
            std::error_code error;
            auto time = fs::last_write_time(stateFor(slot), error);
            if (!error)
                available.emplace_back(time, slot);
        }
        std::sort(available.rbegin(), available.rend());
        for (auto [time, slot] : available) {
            try {
                auto b = read(stateFor(slot), 256ULL << 20);
                if (!b.empty() && unserialize(b.data(), b.size())) {
                    t.slot = slot;
                    t.report(L"已自动读取 · 槽位 " + to_wstring(slot));
                    break;
                }
            } catch (...) {
            }
        }
    }
    while (!t.stop && !s.quit) {
        if (t.reset.exchange(false))
            reset();
        if (int slot = t.save.exchange(0)) {
            auto state = stateFor(slot);
            auto n = serialize_size();
            if (n && n <= 256ULL << 20) {
                Bytes b(n);
                if (serialize(b.data(), n)) {
                    write(state, b);
                    t.report(L"即时存档已保存 · 槽位 " + to_wstring(slot));
                } else
                    t.report(L"保存失败");
            } else
                t.report(L"此核心不支持即时存档");
        }
        if (int slot = t.load.exchange(0)) {
            auto state = stateFor(slot);
            if (fs::exists(state)) {
                auto b = read(state, 256ULL << 20);
                t.report(unserialize(b.data(), b.size()) ? L"已读取即时存档" : L"存档不兼容");
            } else
                t.report(L"没有即时存档");
        }
        if (t.shot.exchange(false)) {
            Pic pic;
            {
                std::lock_guard lock(t.mutex);
                pic = t.frame;
            }
            if (pic) {
                auto now = std::time(nullptr);
                tm date{};
                localtime_s(&date, &now);
                wchar_t stamp[40];
                std::wcsftime(stamp, 40, L"-%Y%m%d-%H%M%S", &date);
                write(dir(home / L"pictures") / (path.stem().wstring() + stamp +
                                                 std::format(L"-{:03}.png", GetTickCount64() % 1000)),
                      png(*pic));
                t.report(L"截图已保存");
            }
        }
        if (movie && !t.recording)
            finishMovie();
        if (t.exportZip.exchange(false)) {
            t.recording = false;
            finishMovie();
            try {
                flush();
                bundle(t, c, path);
            } catch (...) {
                t.report(L"导出失败，请检查剩余空间与游戏文件");
            }
            next = clock::now();
        }
        if (t.replay.exchange(false) && !movie) {
            try {
                auto bytes = read(t.start, 256ULL << 20);
                t.report(!bytes.empty() && unserialize(bytes.data(), bytes.size()) ? L"已恢复录像起点"
                                                                                   : L"录像起点不兼容");
            } catch (...) {
                t.report(L"本次游戏没有可用的录像起点");
            }
        }
        auto mainRam = (BYTE*)get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
        engine.ram = mainRam && get_memory_size(RETRO_MEMORY_SYSTEM_RAM) >= 0x400000
                         ? std::span<BYTE>(mainRam, 0x400000)
                         : std::span<BYTE>{};
        if (frames && count == 2) {
            require(!engine.ram.empty(), L"无 NDS 主内存");
            auto saved = engine.ram.back();
            engine.replace({{L"测试", L"223FFFFF 000000A5", true}}, false);
            engine.apply();
            require(engine.ram.back() == 0xa5, L"NDS 锁定失败");
            engine.replace({}, false);
            engine.poke({0x3fffff, 1, saved});
        }
        t.codes.service(engine);
        if (t.paused) {
            Sleep(20);
            next = clock::now();
            continue;
        }
        if (!t.rate && s.av.timing.sample_rate >= 8000 && s.av.timing.sample_rate <= 96000)
            t.rate = unsigned(s.av.timing.sample_rate);
        s.poll();
        if (count % 4 < 2)
            s.pads[0] |= int(t.rapidMask());
        if (frames && count % 120 < 6)
            s.pads[0] |= 1 << RETRO_DEVICE_ID_JOYPAD_START;
        s.samples.clear();
        s.pads[0] = int(t.codes.input(engine, unsigned(s.pads[0])));
        engine.apply();
        run();
        count++;
        if (t.connected) {
            std::lock_guard lock(t.mutex);
            auto countSamples = std::min<size_t>(16384 - t.samples.size(), s.samples.size()) & ~size_t(1);
            t.samples.insert(t.samples.end(), s.samples.begin(), s.samples.begin() + countSamples);
        }
        if (t.recording) {
            try {
                recordFrame();
            } catch (...) {
                t.recording = false;
                finishMovie();
                t.report(L"无法录制，请检查录像目录");
            }
        }
        if (!s.samples.empty()) {
            if (frames)
                heard =
                    heard || std::any_of(s.samples.begin(), s.samples.end(), [](auto n) { return n != 0; });
            else if (!t.mute && t.playbackSpeed() == 1)
                s.sound.play(s.samples.data(), s.samples.size() * 2, unsigned(s.av.timing.sample_rate));
        }
        if (frames) {
            if (count == frames) {
                require(t.frame != nullptr, L"缺少画面");
                write(data / L"test.png", png(*t.frame));
                t.report(std::format(L"{} frames {}x{} audio={}", count, t.frame->w, t.frame->h, heard));
                break;
            }
            if (!t.recording)
                continue;
        }
        if (!frames && count % 300 == 0)
            flush();
        auto fps = s.av.timing.fps;
        if (!(fps >= 10 && fps <= 240))
            fps = 60;
        next += std::chrono::microseconds(int(1000000. / fps / t.playbackSpeed()));
        if (next + 100ms < clock::now())
            next = clock::now();
        std::this_thread::sleep_until(next);
    }
    if (!frames)
        flush();
}
} // namespace soda
