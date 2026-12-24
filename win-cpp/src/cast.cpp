#include <winsock2.h>
#include "session.hpp"
#include "soda_file.h"
#include <iphlpapi.h>
#include "tools.h"
#include "qrcodegen.hpp"
namespace {
using std::to_wstring;
struct AliasPanel : Panel {
    wstring alias;
    void paint(Canvas& g) override {
        g.text(L"设备备注", box(20, 12, w - 40, 38), pal.ink, 18, true);
        g.fill(box(20, 60, w - 40, 44), pal.panel, 8);
        if (!edit) {
            field(box(30, 68, w - 60, 28));
            SetWindowText(edit, alias.c_str());
            SetFocus(edit);
        }
        button(g, 1, box(w - 212, 124, 90, 38), 0, false, L"取消");
        button(g, 2, box(w - 114, 124, 94, 38), 0, false, L"保存", true);
    }
    void action(int id) override {
        if (id == 2)
            alias = input().substr(0, 48);
        end(id);
    }
};
struct FilePanel final : Panel {
    sodaFile::Offer& offer;
    qrcodegen::QrCode qr;
    explicit FilePanel(sodaFile::Offer& job)
        : offer(job), qr(qrcodegen::QrCode::encodeText(job.code.c_str(), qrcodegen::QrCode::Ecc::MEDIUM)) {}
    void action(int id) override { end(id); }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_TIMER && a == 708) {
            redraw();
            return 0;
        }
        return Panel::event(m, a, b);
    }
    void paint(Canvas& g) override {
        int status = offer.status;
        SetTimer(h, 708, 250, nullptr);
        if (status < 0 || status == 2)
            KillTimer(h, 708);
        g.text(offer.sending ? L"发送到手机" : L"从手机接收", box(20, 12, w - 40, 36), pal.ink, 20, true,
               true);
        g.text(offer.path.filename().wstring(), box(24, 52, w - 48, 30), pal.sub, 14, false, true);
        if (status == 0) {
            int n = qr.getSize();
            float step = floorf(284.f * dpi / (n + 8)) / dpi;
            float l = roundf((w - n * step) * dpi / 2) / dpi, t = roundf((224 - n * step / 2) * dpi) / dpi;
            g.fill(box(l - 4 * step, t - 4 * step, (n + 8) * step, (n + 8) * step), 0xffffff);
            for (int y = 0; y < n; ++y)
                for (int x = 0; x < n; ++x)
                    if (qr.getModule(x, y))
                        g.fill(box(l + x * step, t + y * step, step, step), 0x101626);
            g.text(L"手机打开远程查看扫码 · 两分钟内有效", box(8, 370, w - 16, 28), pal.ink, 15, false,
                   true);
            g.text(L"仅供本人扫码，请勿分享二维码", box(8, 400, w - 16, 24), pal.sub, 13, false, true);
        } else {
            auto text = status == 2    ? L"文件传输完成"
                        : status == 1  ? L"正在加密传输"
                        : status == -2 ? L"二维码已过期"
                                       : L"连接中断或校验失败，请重新发起";
            g.text(text, box(10, 183, w - 20, 38), pal.ink, 18, true, true);
            g.text(to_wstring(offer.bytes.load()) + L" 字节", box(10, 229, w - 20, 28), pal.sub, 15, false,
                   true);
        }
        button(g, 1, box(94, 442, w - 188, 42), 0, false,
               status == 0 || status == 1 ? L"取消传输" : L"关闭", true);
    }
};
void transferFile(HWND owner, bool sending) {
    WSADATA data{};
    need(WSAStartup(MAKEWORD(2, 2), &data) == 0);
    Finally cleanup{[] { WSACleanup(); }};
    auto lan = fc::interfaces();
    std::erase_if(lan, [](const auto& nic) {
        auto ip = ntohl(fc::address(nic.ip, 0).sin_addr.s_addr);
        return ip >> 24 != 10 && ip >> 20 != 0xac1 && ip >> 16 != 0xc0a8;
    });
    if (lan.empty()) {
        confirm(owner, L"请连接局域网后重试", L"知道了", true);
        return;
    }
    vector<Option> choices;
    for (const auto& n : lan)
        choices.push_back({int(choices.size() + 1), n.name + L" · " + fc::wide(n.ip)});
    int choice = lan.size() == 1 ? 1 : popupMenu(owner, choices, L"选择与手机相同的网络");
    if (!choice)
        return;
    auto path = chooseRemoteFile(owner, sending);
    if (path.empty())
        return;
    if (sending ? fs::file_size(path) > sodaFile::limit : fs::exists(path)) {
        confirm(owner, sending ? L"单文件上限为 16 GiB" : L"文件已存在，请选择新文件名", L"知道了", true);
        return;
    }
    sodaFile::Offer offer(lan.at(choice - 1).ip, sending, path);
    FilePanel panel(offer);
    std::jthread thread([&] { offer.serve(); });
    Finally stop{[&] { offer.stop(); }};
    panel.run(owner, L"汽水盒子 · 文件传输", 430, 506);
}
struct Cast final : ToolWindow {
    Worker worker, discovery;
    std::shared_ptr<fc::Session> live;
    fc::Status state;
    fc::Settings prefs;
    vector<fc::Display> displays;
    vector<fc::Interface> lan;
    int screenIndex{}, network{}, offset{};
    HANDLE addressChange{};
    static constexpr UINT refreshAddress = WM_APP + 81;
    static void CALLBACK networkChanged(void* context, PMIB_UNICASTIPADDRESS_ROW, MIB_NOTIFICATION_TYPE) {
        PostMessage(static_cast<HWND>(context), refreshAddress, 0, 0);
    }
    vector<std::string> local;
    bool self(const std::string& ip) const {
        return ip.starts_with("127.") || std::find(local.begin(), local.end(), ip) != local.end();
    }
    bool visiblePeer(const std::string& ip, const fc::Peer& p) const {
        return !self(ip) && (p.online || p.star || !p.alias.empty() || ip == prefs.last);
    }
    void refreshNetwork() {
        auto ip = lan.empty() ? std::string{} : lan[network].ip;
        lan = fc::interfaces();
        local.clear();
        for (auto& nic : lan)
            local.push_back(nic.ip);
        // Discovery lists physical interfaces only. Include VPN and virtual adapters too.
        PMIB_UNICASTIPADDRESS_TABLE table{};
        if (GetUnicastIpAddressTable(AF_INET, &table) == NO_ERROR) {
            Finally release{[&] { FreeMibTable(table); }};
            for (ULONG i = 0; i < table->NumEntries; ++i) {
                char address[INET_ADDRSTRLEN]{};
                if (InetNtopA(AF_INET, &table->Table[i].Address.Ipv4.sin_addr, address, sizeof address))
                    local.emplace_back(address);
            }
        }
        network = 0;
        for (int i = 0; i < int(lan.size()); ++i)
            if (lan[i].ip == ip)
                network = i;
    }
    bool sender{}, full{}, starting{}, scanning{}, initialized{}, bar{};
    unsigned generation{}, search{};
    RECT normal{};
    ComPtr<ID2D1Bitmap> bitmap;
    fc::Image drawn;
    wstring note;
    vector<wstring> presets{L"流畅 · 720p 30", L"高清 · 1080p 30", L"超清 · 1080p 60", L"原画 · 2K 60",
                            L"原生分辨率"};
    vector<wstring> rates{L"自动码率", L"1.5 Mbps", L"2.5 Mbps", L"6 Mbps",
                          L"10 Mbps",  L"20 Mbps",  L"30 Mbps",  L"45 Mbps"};
    vector<wstring> speeds{L"自动帧率", L"20 fps", L"30 fps", L"45 fps", L"60 fps"};
    void drop() override {
        bitmap.Reset();
        drawn.reset();
    }
    fc::Options options() {
        auto d = displays.at(screenIndex);
        return {d, fc::quality(prefs, d), prefs.strict, prefs.sound, prefs.adaptive};
    }
    void show() {
        if (h && IsWindowVisible(h)) {
            if (IsIconic(h))
                ShowWindow(h, SW_RESTORE);
            SetForegroundWindow(h);
            return;
        }
        if (!initialized) {
            WSADATA data{};
            need(WSAStartup(MAKEWORD(2, 2), &data) == 0);
            initialized = true;
        }
        prefs = fc::Settings{};
        prefs.load();
        displays = fc::monitors();
        need(!displays.empty());
        screenIndex = network = 0;
        refreshNetwork();
        open(19, L"汽水盒子 · 投屏器", 1000, 640);
        NotifyUnicastIpAddressChange(AF_INET, networkChanged, h, FALSE, &addressChange);
        field(box(w - 308, 143, 272, 28));
        SetWindowText(edit, fc::wide(prefs.last).c_str());
        sender = false;
        ShowWindow(edit, SW_HIDE);
        begin();
    }
    void expand(bool on) {
        if (full == on)
            return;
        full = on;
        RECT r = normal;
        if (on) {
            maximized = IsZoomed(h) != 0;
            if (maximized)
                ShowWindow(h, SW_RESTORE);
            GetWindowRect(h, &normal);
            MONITORINFO mi{sizeof mi};
            GetMonitorInfo(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
            r = mi.rcMonitor;
            bar = true;
            SetTimer(h, 85, 2600, nullptr);
        } else
            KillTimer(h, 85);
        SetWindowPos(h, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED);
        if (!on && maximized)
            ShowWindow(h, SW_MAXIMIZE);
        redraw();
    }
    void end() {
        ++generation;
        starting = false;
        KillTimer(h, 84);
        expand(false);
        if (live) {
            live->stop = true;
            worker.run([old = std::move(live)]() mutable { old.reset(); });
        }
        state = {};
        state.label = L"待机";
        drop();
        note.clear();
        redraw();
    }
    void hide() override {
        if (addressChange)
            CancelMibChangeNotify2(std::exchange(addressChange, nullptr));
        ++search;
        scanning = false;
        end();
        Window::hide();
    }
    void begin() {
        std::string host;
        if (sender) {
            host = fc::utf8(input());
            if (auto first = host.find_first_not_of(" \t\r\n"); first != std::string::npos)
                host = host.substr(first, host.find_last_not_of(" \t\r\n") - first + 1);
            if (host.starts_with("flashcast://"))
                host.erase(0, 12);
            if (!lan.empty() && !host.empty() && host.size() <= 3 &&
                host.find_first_not_of("0123456789") == std::string::npos) {
                auto ip = lan[network].ip;
                host = ip.substr(0, ip.rfind('.') + 1) + std::to_string(std::stoi(host));
            }
            if (!fc::validIP(host)) {
                note = L"请输入有效的 IPv4 地址";
                redraw();
                return;
            }
            SetWindowText(edit, fc::wide(host).c_str());
            prefs.last = host;
            prefs.save();
        }
        SetFocus(h);
        end();
        starting = true;
        state.label = sender ? L"正在连接" : L"正在启动接收服务";
        ShowWindow(edit, SW_HIDE);
        worker.run([this, id = generation, host, opt = options(), settings = prefs] {
            post([this, id, host, opt, settings] {
                if (id != generation)
                    return;
                starting = false;
                try {
                    live = std::make_shared<fc::Session>(opt, host, settings);
                    SetTimer(h, 84, 150, nullptr);
                } catch (...) {
                    state.label = L"无法启动投屏服务";
                    redraw();
                }
            });
        });
    }
    void scan() {
        if (scanning)
            return;
        scanning = true;
        offset = 0;
        note = L"正在查找局域网设备…";
        redraw();
        discovery.run([this, id = ++search] {
            std::map<std::string, fc::Peer> found;
            try {
                found = fc::scan();
            } catch (...) {
            }
            post([this, id, found = std::move(found)]() mutable {
                if (id != search)
                    return;
                scanning = false;
                refreshNetwork();
                std::erase_if(found, [&](const auto& item) { return self(item.first); });
                for (auto& [ip, d] : prefs.devices)
                    d.online = false;
                for (auto& [ip, d] : found) {
                    auto& target = prefs.devices[ip];
                    target.name = d.name;
                    target.modern = d.modern;
                    target.online = true;
                }
                note = found.empty() ? L"未发现设备，可直接输入 IP"
                                     : L"已发现 " + to_wstring(found.size()) + L" 台设备";
                redraw();
            });
        });
    }
    void tick() {
        if (!live)
            return;
        auto next = live->read();
        if (live->finished) {
            auto label = live->read().label;
            end();
            state.label = label;
            return;
        }
        if (next.image == state.image && next.label == state.label && next.peer == state.peer &&
            next.pending == state.pending && next.rate == state.rate && next.paused == state.paused)
            return;
        bool first = !state.image && next.image;
        if (next.label != state.label)
            note.clear();
        state = std::move(next);
        if (first || !state.image) {
            SetTimer(h, 84, state.image ? (sender ? 80 : 16) : 150, nullptr);
            if (!state.image) {
                drop();
                expand(false);
            } else if (!sender && prefs.full)
                expand(true);
        }
        redraw();
    }
    void choose(int& selected, const vector<wstring>& labels, const wchar_t* title) {
        vector<Option> menu;
        for (auto& name : labels) {
            int i = int(menu.size());
            menu.push_back({i + 1, name, 0, L"", i == selected});
        }
        if (int n = popupMenu(h, menu, title))
            selected = n - 1;
    }
    void action(int id) override {
        if (id >= 100 && id < 100 + int(rows.size()) && sender && !live && !starting) {
            SetWindowText(edit, fc::wide(rows[id - 100]).c_str());
            redraw();
            return;
        }
        if (id >= 901) {
            ToolWindow::action(id);
            return;
        }
        if (id == 1 || id == 2) {
            if (sender == (id == 2))
                return;
            end();
            sender = id == 2;
            ++search;
            scanning = false;
            ShowWindow(edit, sender ? SW_SHOW : SW_HIDE);
            if (sender) {
                SetFocus(edit);
                scan();
            } else
                begin();
            return;
        }
        switch (id) {
        case 3:
            if (live && !sender && !state.peer.empty()) {
                live->decision = -1;
                expand(false);
            } else if (live || starting)
                end();
            else
                begin();
            return;
        case 4:
            scan();
            return;
        case 5:
            if (live && live->read().pending)
                live->decision = 1;
            return;
        case 6:
            if (live && live->read().pending)
                live->decision = -1;
            return;
        case 7:
            prefs.unattended = !prefs.unattended;
            if (live)
                live->unattended = prefs.unattended;
            break;
        case 8:
            prefs.full = !prefs.full;
            break;
        case 9:
            if (starting || (live && (sender || !state.peer.empty()))) {
                note = L"请先断开连接";
                redraw();
                return;
            }
            prefs.strict = !prefs.strict;
            if (live)
                begin();
            break;
        case 10:
            prefs.mute = !prefs.mute;
            if (live)
                live->mute = prefs.mute;
            break;
        case 11:
        case 12:
            prefs.volume = std::clamp(prefs.volume + (id == 12 ? 5 : -5), 0, 100);
            if (live)
                live->volume = prefs.volume;
            break;
        case 13:
            prefs.crop = !prefs.crop;
            break;
        case 14:
            if (!sender && state.image)
                expand(!full);
            return;
        case 15:
            if (live)
                live->togglePause();
            return;
        case 16: {
            auto image = state.image;
            if (image) {
                auto path = saveImageAs(h);
                if (!path.empty())
                    worker.run([image, path] {
                        try {
                            fc::png(path.wstring(), *image);
                            fc::log(L"截图已保存");
                        } catch (...) {
                            post([] { warn(L"投屏截图保存失败"); });
                        }
                    });
            }
            return;
        }
        case 17:
            prefs.sound = !prefs.sound;
            break;
        case 18:
            prefs.adaptive = !prefs.adaptive;
            break;
        case 19:
            prefs.low = !prefs.low;
            break;
        case 20:
            choose(prefs.preset, presets, L"画质预设");
            break;
        case 21:
            choose(prefs.rate, rates, L"视频码率");
            break;
        case 22:
            choose(prefs.fps, speeds, L"视频帧率");
            break;
        case 23: {
            vector<wstring> labels;
            for (auto& d : displays)
                labels.push_back(d.name);
            choose(screenIndex, labels, L"选择投屏显示器");
            break;
        }
        case 24: {
            refreshNetwork();
            vector<wstring> labels;
            for (auto& d : lan)
                labels.push_back(fc::wide(d.ip) + L" · " + d.name);
            if (!labels.empty())
                choose(network, labels, L"本机网络");
            if (network >= int(lan.size()))
                network = 0;
            break;
        }
        case 25:
            SetWindowText(edit, L"127.0.0.1");
            begin();
            return;
        case 26: {
            vector<Option> menu;
            vector<std::string> ips;
            for (bool star : {true, false})
                for (auto& [ip, p] : prefs.devices)
                    if (p.star == star && visiblePeer(ip, p)) {
                        ips.push_back(ip);
                        menu.push_back({int(ips.size()), p.title(), 0, fc::wide(ip), star});
                    }
            if (!ips.empty()) {
                if (int n = popupMenu(h, menu, L"选择接收设备"))
                    SetWindowText(edit, fc::wide(ips[n - 1]).c_str());
            } else
                scan();
            return;
        }
        case 28:
            pinned = !pinned;
            SetWindowPos(h, pinned ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            redraw();
            return;
        case 29:
        case 30: {
            auto choice =
                id == 29 ? 1
                         : popupMenu(h, {{2, L"复制日志"}, {3, L"导出日志"}, {4, L"复制第三方版权声明"}},
                                     L"投屏器");
            if (!choice)
                return;
            wstring text = fc::logs();
            if (choice == 1) {
                if (lan.empty())
                    return;
                text = fc::wide(lan[network].ip);
            }
            if (choice == 4) {
                auto module = GetModuleHandle(nullptr);
                auto res = FindResource(module, MAKEINTRESOURCE(104), RT_RCDATA);
                need(res != nullptr);
                auto data = LockResource(LoadResource(module, res));
                need(data != nullptr);
                text = fc::wide(std::string(static_cast<const char*>(data), SizeofResource(module, res)));
            }
            if (choice == 3) {
                auto path = saveCastLog(h);
                if (path.empty())
                    return;
                auto bytes = fc::utf8(text);
                saveFile(path, Bytes(bytes.begin(), bytes.end()));
                note = L"已导出日志";
            } else
                note = publish(h, CF_UNICODETEXT, text.c_str(), (text.size() + 1) * 2) ? L"已复制"
                                                                                       : L"复制失败";
            redraw();
            return;
        }
        case 31: {
            auto ip = fc::utf8(input());
            if (!fc::validIP(ip)) {
                note = L"请先选择设备";
                redraw();
                return;
            }
            AliasPanel panel;
            panel.alias = prefs.devices[ip].alias;
            if (panel.run(h, L"汽水盒子 · 设备备注", 400, 182) == 2) {
                prefs.devices[ip].alias = panel.alias;
                note = L"备注已保存";
            }
            break;
        }
        case 27: {
            auto ip = fc::utf8(input());
            if (fc::validIP(ip)) {
                auto& peer = prefs.devices[ip];
                if (peer.name.empty())
                    peer.name = fc::wide(ip);
                peer.star = !peer.star;
                note = peer.star ? L"已收藏设备" : L"已取消收藏";
            } else
                note = L"请先填写完整 IP";
            break;
        }
        }
        if (sender && live)
            live->configure(options());
        prefs.save();
        redraw();
    }
    bool key(UINT k) override {
        if (k == VK_ESCAPE) {
            if (state.pending)
                action(6);
            else if (full)
                expand(false);
            else if (sender && (live || starting))
                end();
            else
                hide();
        } else if (k == VK_F11)
            action(14);
        else if (k == VK_RETURN && sender && !live && !starting)
            begin();
        else if (k == VK_TAB && !full)
            action(sender ? 1 : 2);
        else if (k == VK_SPACE && sender && live)
            action(15);
        else if (k == 'F' && !full && GetFocus() != edit)
            ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE);
        else
            return false;
        return true;
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_GETMINMAXINFO && !full) {
            MONITORINFO mi{sizeof mi};
            GetMonitorInfo(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
            auto& size = *reinterpret_cast<MINMAXINFO*>(b);
            size.ptMaxPosition = {mi.rcWork.left - mi.rcMonitor.left, mi.rcWork.top - mi.rcMonitor.top};
            size.ptMaxSize = {mi.rcWork.right - mi.rcWork.left, mi.rcWork.bottom - mi.rcWork.top};
            return 0;
        }
        if (m == refreshAddress && IsWindowVisible(h)) {
            refreshNetwork();
            redraw();
            return 0;
        }
        if (m == WM_MOUSEWHEEL && sender && !live && !starting) {
            offset = std::max(0, offset + (GET_WHEEL_DELTA_WPARAM(a) > 0 ? -1 : 1));
            redraw();
            return 0;
        }
        if (m == WM_TIMER && a == 84) {
            tick();
            return 0;
        }
        if (m == WM_TIMER && a == 85) {
            KillTimer(h, 85);
            bar = false;
            redraw();
            return 0;
        }
        if (m == WM_MOUSEMOVE && full) {
            bar = true;
            SetTimer(h, 85, 2600, nullptr);
            redraw();
        }
        if (m == WM_DISPLAYCHANGE && IsWindowVisible(h)) {
            if (sender && (live || starting)) {
                end();
                note = L"显示器已变化，请重新选择投屏源";
            }
            displays = fc::monitors();
            screenIndex = 0;
            redraw();
        }
        if (m == WM_LBUTTONDBLCLK && sender && !live && !starting) {
            int id = at({GET_X_LPARAM(b) / dpi, GET_Y_LPARAM(b) / dpi});
            if (id >= 100 && id < 100 + int(rows.size())) {
                action(id);
                begin();
                return 0;
            }
        }
        if (m == WM_LBUTTONDBLCLK && !sender && state.image &&
            (full || GET_X_LPARAM(b) < (w - 340) * dpi)) {
            expand(!full);
            return 0;
        }
        if (full && (m == WM_LBUTTONDOWN || m == WM_NCHITTEST || m == WM_GETMINMAXINFO))
            return Window::event(m, a, b);
        return ToolWindow::event(m, a, b);
    }
    void preview(Canvas& g, R r) {
        g.fill(r, 0x101626, full ? 0.f : 12.f);
        float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
        if (auto img = state.image) {
            need(img->w > 0 && img->h > 0 && img->pixels.size() == size_t(img->w) * img->h * 4);
            if (drawn != img) {
                if (bitmap && (bitmap->GetPixelSize().width != UINT(img->w) ||
                               bitmap->GetPixelSize().height != UINT(img->h)))
                    drop();
                if (!bitmap)
                    check(g.t->CreateBitmap(
                        SizeU(img->w, img->h), img->pixels.data(), img->w * 4,
                        BitmapProperties(PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE)),
                        &bitmap));
                else
                    check(bitmap->CopyFromMemory(nullptr, img->pixels.data(), img->w * 4));
                drawn = img;
            }
            float sx = width(r) / img->w, sy = height(r) / img->h;
            float scale = prefs.crop ? std::max(sx, sy) : std::min(sx, sy);
            float x = img->w * scale, y = img->h * scale;
            g.t->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_ALIASED);
            g.t->DrawBitmap(bitmap.Get(), box(cx - x / 2, cy - y / 2, x, y));
            g.t->PopAxisAlignedClip();
        } else if (state.pending) {
            g.text(L"允许此设备投屏吗？", box(r.left, cy - 94, width(r), 40), 0xffffff, 21, true, true);
            g.text(state.peer + L" · " + state.link, box(r.left, cy - 46, width(r), 36), 0xcad6ff, 15,
                   false, true);
            button(g, 6, box(cx - 128, cy + 12, 120, 40), 0, true, L"拒绝");
            button(g, 5, box(cx + 8, cy + 12, 120, 40), 0, false, L"允许", true);
        } else if (!sender && state.active && !lan.empty() && prefs.strict) {
            g.text(L"仅接收加密投屏", box(r.left, cy - 68, width(r), 38), pal.ink, 21, true, true);
            g.text(L"手机投屏需要明文兼容模式，请在可信局域网关闭「仅限加密连接」",
                   box(r.left + 16, cy - 20, width(r) - 32, 78), pal.sub, 15, false, true, true);
        } else if (!sender && state.active && !lan.empty()) {
            auto ip = lan[network].ip;
            auto qr = qrcodegen::QrCode::encodeText(("flashcast://" + ip).c_str(),
                                                    qrcodegen::QrCode::Ecc::MEDIUM);
            int n = qr.getSize();
            float step = floorf(std::min({232.f, width(r) - 32, height(r) - 130}) * dpi / (n + 8)) / dpi;
            float l = roundf((cx - n * step / 2) * dpi) / dpi,
                  t = roundf((cy - n * step / 2 - 25) * dpi) / dpi;
            g.fill(box(l - 4 * step, t - 4 * step, (n + 8) * step, (n + 8) * step), 0xffffff);
            for (int j = 0; j < n; j++)
                for (int i = 0; i < n; i++)
                    if (qr.getModule(i, j))
                        g.fill(box(l + i * step, t + j * step, step, step), 0x101626);
            float bottom = t + (n + 4) * step;
            g.text(fc::wide(ip), box(r.left, bottom + 10, width(r), 34), 0xffffff, 22, true, true);
            g.text(L"手机打开「投屏器 → 投屏端」扫码 · 仅限可信局域网", box(r.left, bottom + 48, width(r), 28),
                   0xbcc9ef, 14, false, true);
        } else {
            if (sender && !live && !starting) {
                rows.clear();
                for (auto& [ip, p] : prefs.devices)
                    if (visiblePeer(ip, p))
                        rows.push_back(ip);
                auto rank = [&](const auto& ip) {
                    auto& d = prefs.devices.at(ip);
                    return std::tuple(!d.online, !d.star, ip != prefs.last);
                };
                std::stable_sort(rows.begin(), rows.end(),
                                 [&](auto& a, auto& b) { return rank(a) < rank(b); });
                if (!rows.empty()) {
                    g.fill(r, pal.panel, 12);
                    g.text(L"接收设备  ·  双击开始投屏", box(r.left + 16, r.top + 10, width(r) - 32, 38),
                           pal.ink, 16, true);
                    auto selected = fc::utf8(input());
                    int visible = std::max(1, int((height(r) - 54) / 66));
                    offset = std::clamp(offset, 0, std::max(0, int(rows.size()) - visible));
                    for (int i = offset; i < std::min(offset + visible, int(rows.size())); ++i) {
                        auto& ip = rows[i];
                        auto& p = prefs.devices.at(ip);
                        auto rect = box(r.left + 14, r.top + 54 + (i - offset) * 66.f, width(r) - 28, 60);
                        buttons.emplace_back(100 + i, rect);
                        g.fill(rect, ip == selected ? pal.soft : hot == 100 + i ? pal.hover : pal.bg, 8);
                        g.text((p.star ? L"收藏 · " : L"") + (p.title().empty() ? fc::wide(ip) : p.title()),
                               box(rect.left + 14, rect.top + 4, width(rect) - 28, 26), pal.ink, 15, true);
                        g.text(fc::wide(ip) + (p.online ? (p.modern ? L"   ·   加密可用" : L"   ·   在线")
                                                        : L"   ·   离线"),
                               box(rect.left + 14, rect.top + 30, width(rect) - 28, 24), pal.sub, 13);
                    }
                    return;
                }
            }
            g.glyph(Icon::Monitor, box(cx - 36, cy - 82, 72, 72), 0x98acff, 54);
            g.text(sender && !live && !starting ? L"选择接收设备，开始共享屏幕" : state.label,
                   box(r.left + 10, cy + 6, width(r) - 20, 44), 0xffffff, 19, true, true);
            if (sender && !live && !starting)
                g.text(L"支持完整 IPv4 地址或同网段末段", box(r.left, cy + 48, width(r), 30), 0xbcc9ef, 14,
                       false, true);
        }
    }
    void controls(Canvas& g, float x, float y) {
        button(g, 10, box(x, y, 72, 36), 0, prefs.mute, prefs.mute ? L"已静音" : L"声音");
        button(g, 11, box(x + 76, y, 38, 36), 0, false, L"−");
        g.text(to_wstring(prefs.volume) + L"%", box(x + 115, y, 58, 36), pal.ink, 14, true, true);
        button(g, 12, box(x + 174, y, 38, 36), 0, false, L"+");
        button(g, 13, box(x + 216, y, 76, 36), 0, prefs.crop, prefs.crop ? L"填满" : L"适应");
    }
    void paint(Canvas& g) override {
        if (full) {
            preview(g, box(0, 0, w, v));
            if (bar) {
                auto x = w / 2 - 298, y = v - 70;
                g.fill(box(x - 10, y - 10, 616, 56), pal.panel, 12);
                controls(g, x, y);
                button(g, 16, box(x + 298, y, 86, 36), Icon::Save, false, L"截图");
                button(g, 14, box(x + 390, y, 100, 36), 0, false, L"退出全屏");
                button(g, 3, box(x + 496, y, 100, 36), 0, false, L"断开", true);
            }
            return;
        }
        header(g, Icon::Monitor, L"投屏器");
        button(g, 1, box(w / 2 - 112, 10, 108, 38), 0, !sender, L"接收端");
        button(g, 2, box(w / 2 + 4, 10, 108, 38), 0, sender, L"投屏端");
        button(g, 28, box(w - 186, 10, 90, 38), 0, pinned, L"置顶");
        float x = w - 320;
        preview(g, box(18, 76, w - 370, v - 198));
        g.fill(box(x - 14, 76, 316, v - 148), pal.panel, 12);
        auto btn = [&](int id, float y, wstring label, bool selected = false) {
            button(g, id, box(x, y, 288, 36), 0, selected, label);
        };
        auto pair = [&](int id, float y, wstring label, bool selected = false, bool right = false) {
            button(g, id, box(x + (right ? 146 : 0), y, 142, 36), 0, selected, label);
        };
        if (sender) {
            g.text(L"接收设备", box(x, 86, 130, 34), pal.ink, 16, true);
            button(g, 4, box(x + 174, 86, 114, 34), Icon::Refresh, false, scanning ? L"搜索中" : L"搜索");
            if (!live && !starting) {
                g.fill(box(x, 135, 288, 42), pal.bg, 8);
                field(box(x + 10, 142, 268, 28));
                pair(26, 184, L"设备列表");
                pair(27, 184, L"收藏 / 取消", false, true);
            } else {
                g.text(fc::wide(prefs.last), box(x, 133, 288, 40), pal.ink, 17, true, true);
                btn(15, 184, live && live->pause ? L"继续投屏 · 空格" : L"暂停投屏 · 空格", true);
            }
            if (!displays.empty())
                btn(23, 231, displays[screenIndex].name);
            btn(20, 274, presets[prefs.preset], true);
            pair(22, 317, speeds[prefs.fps]);
            pair(21, 317, rates[prefs.rate], false, true);
            pair(17, 360, L"系统声音", prefs.sound);
            pair(18, 360, L"自适应码率", prefs.adaptive, true);
            pair(19, 403, L"优先低延迟", prefs.low);
            pair(9, 403, L"仅限加密", prefs.strict, true);
            if (!live && !starting) {
                pair(25, 446, L"本机测试");
                pair(31, 446, L"设备备注", false, true);
            }
        } else {
            g.text(L"本机地址", box(x, 86, 160, 34), pal.ink, 16, true);
            button(g, 29, box(x + 180, 86, 108, 34), 0, false, L"复制 IP");
            btn(24, 130, lan.empty() ? L"刷新网络" : fc::wide(lan[network].ip) + L" · " + lan[network].name,
                true);
            btn(7, 179,
                prefs.unattended ? L"自动接受投屏 · 开"
                                   : L"自动接受投屏 · 关",
                prefs.unattended);
            btn(8, 222, L"连接后自动全屏", prefs.full);
            btn(9, 265, L"仅限加密连接", prefs.strict);
            controls(g, x, 318);
            pair(16, 367, L"保存截图");
            pair(14, 367, L"全屏 F11", false, true);
            g.text(prefs.unattended ? L"本机将自动接受连接，请仅在可信局域网开启。"
                                    : L"收到连接请求后，请核对设备并确认。",
                   box(x + 4, 415, 280, 68), pal.sub, 14, false, false, true);
        }
        button(g, 3, box(x, v - 132, 288, 44), 0, false,
               sender ? (live || starting ? L"停止投屏" : L"开始投屏")
                      : (live || starting ? (state.peer.empty() ? L"停止接收" : L"断开连接") : L"启动接收"),
               true);
        g.text(state.label + L"   " + state.link + L"   " + state.peer, box(24, v - 119, w - 380, 32),
               pal.ink, 15, true);
        g.text(state.codec + L"    " + state.resolution + L"    " + state.fps + L"    " + state.rate,
               box(24, v - 87, w - 380, 25), pal.sub, 13);
        g.text(note.empty() ? fc::lastLog() : note, box(24, v - 55, w - 174, 40), pal.sub, 13);
        button(g, 30, box(w - 142, v - 54, 124, 38), 0, false, L"日志与声明");
    }
    bool pinned{}, maximized{};
    vector<std::string> rows;
};
std::unique_ptr<Cast> castTool;
} // namespace
void showCast() {
    if (!castTool)
        castTool = std::make_unique<Cast>();
    castTool->show();
}
void showRemoteTransfer(HWND owner, bool sending) {
    transferFile(owner, sending);
}
void stopCast() {
    if (!castTool)
        return;
    auto& tool = *castTool;
    if (tool.h)
        tool.hide();
    tool.worker.finish();
    tool.discovery.finish();
    // Keep the object alive through shutdown for callbacks already posted to the UI queue.
    tool.dispose();
    if (tool.initialized) {
        WSACleanup();
        tool.initialized = false;
    }
}
