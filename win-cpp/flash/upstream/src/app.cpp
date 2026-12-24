#include "app.hpp"
#include <shellapi.h>
#include <fstream>
#include <tuple>
namespace fc {
namespace {
constexpr wchar_t title[] = L"嘻哈投屏 · ZUI · C++23 · Win32 · Direct2D";
bool exportLog(const wstring& path) {
    std::ofstream f(path, std::ios::binary);
    f << "\xef\xbb\xbf" << utf8(logs());
    f.close();
    return bool(f);
}

} // namespace
void App::report(const std::exception& error) {
    log(L"操作未完成 · " + wide(error.what()));
    ui.logLine.text(lastLog());
}
void App::init() {
    if (!diagnostic)
        settings.load();
    else if (shot.empty())
        settings.full = false;
    if (!autoCast.empty()) sender = true;
    ipText = autoCast.empty() ? wide(settings.last) : autoCast;
    displays = monitors();
    for (auto& d : displays)
        choices[0].push_back(d.name);
    choices[1] = {L"流畅  ·  720p  30 帧", L"高清  ·  1080p  30 帧", L"超清  ·  1080p  60 帧",
                  L"原画  ·  2K  60 帧", L"原生  ·  屏幕分辨率"};
    choices[2] = {L"帧率  ·  跟随预设", L"20 fps", L"30 fps", L"45 fps", L"60 fps"};
    choices[3] = {L"码率  ·  跟随预设", L"1.5 Mbps", L"2.5 Mbps", L"6 Mbps",
                  L"10 Mbps",           L"20 Mbps",  L"30 Mbps",  L"45 Mbps"};
    updateNetwork();
    sortPeers();

    if (displays.empty()) throw std::runtime_error("No display");
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    auto dpi = GetDpiForSystem();
    int aw = work.right - work.left, ah = work.bottom - work.top;
    int width = std::min(aw, std::max(MulDiv(1240, dpi, 96), int(aw * .72f)));
    int height = std::min(ah, std::max(MulDiv(800, dpi, 96), int(ah * .78f)));
    window = std::make_unique<zui::Window>(zui::WindowOptions{title, 1240, 800, 920, 620, 48, 1060, 690});
    window->setIconResource(1);
    auto hwnd = static_cast<HWND>(window->nativeHandle());
    if (position.x == LONG_MIN) position = {work.left + (aw - width) / 2, work.top + (ah - height) / 2};
    SetWindowPos(hwnd, nullptr, position.x, position.y, width, height, SWP_NOACTIVATE | SWP_NOZORDER);
    log(L"嘻哈投屏 v1.2.0 · Windows x64 · " + displays.front().name);
    buildUI();
    role(sender);
    if (!shot.empty()) return;
    window->setContent(ui.root);
    window->onDisplayChange([this] {
        try {
            displayChanged();
        } catch (const std::exception& error) {
            report(error);
        }
    });
    window->onKey([this](unsigned k) { return key(k); });
    window->onWheel([this](float delta) {
        if (!full) return false;
        act(delta > 0 ? VolUp : VolDown);
        return true;
    });
    window->onPointerMove([this] {
        if (!full) return;
        pointerTime = now();
        if (!visibleControls) {
            visibleControls = true;
            ui.controls.visible(true);
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        }
    });
    window->onTick(16, [this] {
        try {
            tick();
        } catch (const std::exception& error) {
            report(error);
        }
    });
    if (diagnostic) {
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        UpdateWindow(hwnd);
    } else
        window->show();
    if (!autoCast.empty()) {
        act(Start);
        autoCast.clear();
    }
}
void App::displayChanged() {
    auto next = monitors();
    if (next.empty()) return;
    displays = std::move(next);
    monitor = 0;
    choices[0].clear();
    for (auto& d : displays)
        choices[0].push_back(d.name);
    if (window->hasDialog() && !asking) window->closeDialog();
    ui.selectors[0].options(choices[0]);
    if (sender && session) {
        end();
        refreshNetwork();
        log(L"显示器配置已变化，请重新选择投屏源");
    }
    sync();
}
void App::updateNetwork() {
    networkTime = now();
    lan = interfaces();
    mainIP = lan.empty() ? "" : lan.front().ip;
}
void App::sortPeers() {
    peers.clear();
    auto& dev = settings.devices;
    for (auto& [ip, p] : dev)
        if (p.online || p.star || !p.alias.empty() || ip == settings.last) peers.push_back(ip);
    auto rank = [&](const string& ip) {
        return std::tuple(!dev[ip].online, !dev[ip].star, ip != settings.last);
    };
    std::stable_sort(peers.begin(), peers.end(), [&](auto& a, auto& b) { return rank(a) < rank(b); });
}
void App::rescan() {
    if (!scanning.valid() && shot.empty()) scanning = std::async(std::launch::async, scan);
}
Options App::options() {
    auto& d = displays[monitor];
    return {d,  quality(settings, d), settings.strict, settings.sound, settings.adaptive, legacy, software,
            gdi};
}

void App::role(bool send) {
    end();
    sender = send;
    ui.rail.scrollTo(0);
    ui.roles.selected(send ? 1 : 0);
    if (sender) {
        state.label = L"待机";
        if (autoCast.empty()) rescan();
    } else if (!shot.empty()) {
        state.active = true;
        state.label = L"等待投屏";
    } else
        begin();
    refreshPeers();
    refreshNetwork();
    sync();
}
void App::begin() {
    if (sender) {
        auto addr = utf8(ipText);
        auto first = addr.find_first_not_of(" \t\r\n");
        if (first != string::npos) addr = addr.substr(first, addr.find_last_not_of(" \t\r\n") - first + 1);
        if (addr.starts_with("flashcast://")) addr.erase(0, 12);
        if (!mainIP.empty() && !addr.empty() && addr.size() <= 3 &&
            addr.find_first_not_of("0123456789") == string::npos)
            addr = mainIP.substr(0, mainIP.rfind('.') + 1) + std::to_string(std::stoi(addr));
        if (!validIP(addr)) {
            ui.endpoint.invalid(true);
            log(L"请输入有效的接收端 IPv4 地址");
            return;
        }
        ipText = wide(addr);
        ui.endpoint.text(ipText).invalid(false);
        settings.last = addr;
        if (persist) settings.save();
    }
    end();
    if (!sender) closing.clear();
    session = std::make_unique<Session>(options(), sender ? utf8(ipText) : "", settings);
    state = session->read();
}
void App::end() {
    if (full) fullscreen(false);
    if (asking && window->hasDialog()) window->closeDialog();
    if (session) {
        if (!session->finished) log(sender ? L"停止投屏" : L"停止接收服务");
        session->stop = true;
        closing.push_back(std::move(session));
    }
    wasLive = false;
    state = {};
    state.label = sender ? L"待机" : L"接收已停止";
    asking = answered = false;
    updateFrame();
}

void App::tick() {
    std::erase_if(closing, [](auto& s) { return s->finished.load(); });
    auto t = now();
    bool dirty = false;
    if (scanning.valid() && scanning.wait_for(0ms) == std::future_status::ready) {
        auto found = scanning.get();
        auto& dev = settings.devices;
        for (auto& [ip, p] : dev)
            p.online = false;
        for (auto& [ip, p] : found) {
            auto& d = dev[ip];
            d.name = p.name;
            d.online = true;
            d.modern = p.modern;
        }
        sortPeers();
        refreshPeers();
        dirty = true;
        if (sender) log(std::format(L"扫描完成 · 发现 {} 台接收设备", found.size()));
    }

    if (t - networkTime >= 15000 && !full) {
        updateNetwork();
        refreshNetwork();
        dirty = true;
    }
    if (session) {
        auto status = session->read();
        bool changedService = state.active != status.active;
        dirty |= state.label != status.label || state.pending != status.pending ||
                 state.connected != status.connected || state.paused != status.paused ||
                 state.active != status.active || state.peer.empty() != status.peer.empty() ||
                 bool(state.image) != bool(status.image);
        state = std::move(status);
        if (!sender && changedService) refreshNetwork();
        if (!sender && state.connected && !wasLive && settings.full) fullscreen(true);
        if (full && !state.connected) fullscreen(false);
        wasLive = state.connected;
        if (!state.pending) {
            if (asking) window->closeDialog();
            asking = answered = false;
        } else if (!asking && !answered)
            confirm();
        if (session->finished) {
            auto saved = session->read().label;
            end();
            state.label = saved;
            refreshNetwork();
            dirty = true;
        }
    }
    if (full && visibleControls && t - pointerTime > 2600) {
        visibleControls = false;
        ui.controls.visible(false);
        SetCursor(nullptr);
    }
    if (dirty || !IsIconic(static_cast<HWND>(window->nativeHandle()))) {
        updateFrame();
        if (dirty)
            sync();
        else if (t - refresh > 500) {
            refresh = t;
            syncMetrics();
        }
    }
}
void App::fullscreen(bool on) {
    if (full == on || sender || (on && !state.image)) return;
    if (window->hasDialog()) window->closeDialog();
    full = on;
    visibleControls = on;
    pointerTime = now();
    ui.title.visible(!on);
    ui.navigation.visible(!on);
    ui.rail.visible(!on);
    ui.actions.visible(!on);
    ui.footer.visible(!on);
    ui.body.padding(on ? 0.f : 16.f);
    ui.controls.visible(on);
    window->setTopmost(on || pinned);
    window->setFullscreen(on);
    SetWindowTextW(static_cast<HWND>(window->nativeHandle()), on ? L"嘻哈投屏 · 全屏接收" : title);
    if (!on) SetCursor(LoadCursorW(nullptr, IDC_ARROW));
}
void App::choose(size_t field, size_t index) {
    if (field >= choices.size() || index >= choices[field].size()) return;
    *selected[field] = int(index);
    if (session && sender) session->configure(options());
    if (persist) settings.save();
}
void App::act(Action id) {
    try {
        bool save = false, change = false;
        switch (id) {
        case Recv:
        case Send:
            if (sender != (id == Send)) role(id == Send);
            break;

        case Full:
            fullscreen(!full);
            break;
        case StopRecv:
            if (!state.peer.empty() && session)
                session->decision = -1;
            else if (session)
                end();
            else
                begin();
            break;
        case Allow:
        case Deny:
            if (asking) window->closeDialog();
            asking = false;
            answered = true;
            if (session && session->read().pending) session->decision = id == Allow ? 1 : -1;
            break;
        case AutoAccept:
            settings.unattended = !settings.unattended;
            if (session) session->unattended = settings.unattended;
            save = true;
            break;
        case AutoFull:
            settings.full = !settings.full;
            save = true;
            break;
        case Fit:
            settings.crop = !settings.crop;
            ui.media.fit(settings.crop ? zui::Fit::Cover : zui::Fit::Contain);
            save = true;
            break;
        case Mute:
            settings.mute = !settings.mute;
            if (session) session->mute = settings.mute;
            save = true;
            break;
        case VolDown:
        case VolUp:
            settings.volume = std::clamp(settings.volume + (id == VolUp ? 5 : -5), 0, 100);
            if (session) session->volume = settings.volume;
            save = true;
            break;

        case Pin:
            pinned = !pinned;
            window->setTopmost(pinned);
            break;
        case Snap:
            if (uploaded) {
                auto image = uploaded;
                if (auto path = window->saveFile(L"FlashCast-" + timestamp() + L".png", L"png")) {
                    png(*path, *image);
                    log(L"截图已保存到 " + *path);
                }
            }
            break;
        case Start:
            if (session)
                end();
            else
                begin();
            break;
        case Pause:
            if (session && (state.image || session->pause)) {
                session->togglePause();
                state.paused = session->pause.load();
            }
            break;

        case Self:
            ipText = L"127.0.0.1";
            ui.endpoint.text(ipText);
            begin();
            break;
        case Rescan:
            rescan();
            refreshPeers();
            break;
        case Adaptive:
            settings.adaptive = !settings.adaptive;
            change = save = true;
            break;
        case Sound:
            settings.sound = !settings.sound;
            save = true;
            break;
        case Low:
            settings.low = !settings.low;
            save = change = true;
            break;
        case Strict:
            if (session && (sender || !state.peer.empty())) {
                log(L"请先结束当前投屏，再更改连接限制");
                break;
            }
            settings.strict = !settings.strict;
            save = true;
            if (session) {
                end();
                if (!closing.empty()) closing.pop_back();
                begin();
            }
            break;

        case CopyLog:
            log(window->copyText(logs()) ? L"日志已复制" : L"剪贴板不可用");
            break;
        case SaveLog:
            if (auto file = window->saveFile(L"嘻哈投屏日志-" + timestamp() + L".txt", L"txt"))
                log(exportLog(*file) ? L"日志已保存到 " + *file : L"无法保存日志");
            break;
        case ShowNotices: {
            auto module = GetModuleHandleW(nullptr);
            auto r = FindResourceW(module, MAKEINTRESOURCEW(101), RT_RCDATA);
            if (r &&
                window->copyText(wide(string(static_cast<const char*>(LockResource(LoadResource(module, r))),
                                             SizeofResource(module, r)))))
                log(L"第三方版权声明已复制");
            break;
        }
        case CopyMain:
            if (!mainIP.empty()) log(window->copyText(wide(mainIP)) ? L"本机 IP 已复制" : L"复制失败");
            break;
        }
        if (change && session && sender) session->configure(options());
        if (id == StopRecv || id == Strict || id == Start || id == Self) refreshNetwork();
        if (save && persist) settings.save();
        sync();
    } catch (const std::exception& error) {
        report(error);
    }
}
bool App::key(unsigned code) {
    switch (code) {
    case VK_ESCAPE:
        if (full)
            act(Full);
        else if (session && sender)
            act(Start);
        else
            return false;
        break;
    case VK_SPACE:
        if (!sender) return false;
        act(Pause);
        break;
    case 'F':
        if (!full) window->toggleMaximized();
        break;
    case VK_F11:
        if (!sender) act(Full);
        break;
    case VK_RETURN:
        if (!sender || session) return false;
        act(Start);
        break;
    case VK_TAB:
        if (full) return false;
        act(sender ? Recv : Send);
        break;
    default:
        return false;
    }
    return true;
}
void App::shutdown() {
    log(L"关闭窗口");
    full = false;
    end();
    closing.clear();
    if (!logPath.empty()) exportLog(logPath);
}
int run() {
    zui::Application runtime;
    App app;
    int count = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    for (int i = 1; i < count; i++) {
        wstring opt = args[i];
        if (opt == L"--tab" && i + 1 < count)
            app.sender = wstring(args[++i]) == L"1";
        else if (opt == L"--cast-to" && i + 1 < count)
            app.autoCast = args[++i];
        else if (opt == L"--window-pos" && i + 1 < count)
            swscanf_s(args[++i], L"%ld,%ld", &app.position.x, &app.position.y);
        else if (opt == L"--shot" && i + 1 < count)
            app.shot = args[++i];
        else if (opt == L"--log-to" && i + 1 < count)
            app.logPath = args[++i];
        else if (opt == L"--legacy")
            app.legacy = true;
        else if (opt == L"--software")
            app.software = true;
        else if (opt == L"--gdi")
            app.gdi = true;
        else if (opt == L"--diagnostic")
            app.diagnostic = true;
    }
    LocalFree(args);
    app.persist = !app.diagnostic && app.shot.empty() && app.autoCast.empty();
    app.init();

    int result = 0;
    if (!app.shot.empty()) {
        try {
            zui::renderBitmap(app.ui.root, 1240, 800, app.theme).savePng(app.shot);
        } catch (...) {
            result = 3;
        }
        app.window->close();
    } else
        result = runtime.run();
    app.shutdown();
    return result;
}
} // namespace fc
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) return 2;
    int result = 1;
    try {
        result = fc::run();
    } catch (const std::exception& e) {
        MessageBoxW(nullptr, fc::wide(e.what()).c_str(), L"嘻哈投屏 · 无法初始化窗口", MB_ICONERROR);
    }
    WSACleanup();
    return result;
}
