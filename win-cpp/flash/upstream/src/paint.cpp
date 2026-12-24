#include "app.hpp"
#include "qrcodegen.hpp"

namespace fc {
using namespace zui;
namespace {
Element row() {
    return HStack().align(Align::Center).gap(10);
}
Element panel() {
    return Card().padding(16).gap(10);
}
Element note(wstring s) {
    return Text(std::move(s), 13, 400, true);
}
Element heading(wstring s) {
    return Text(std::move(s), 16, 600);
}
Element mark(float size) {
    return Element().width(size).height(size).paint(
        [](Canvas& c, Rect r, const Theme& t, const State&, auto) {
            auto u = r.w / 32;
            c.box({r.x, r.y + 2 * u, 32 * u, 24 * u}, t.primary, 5 * u);
            c.box({r.x + 3 * u, r.y + 5 * u, 26 * u, 18 * u}, t.background, 3 * u);
            c.box({r.x + 8 * u, r.y + 29 * u, 16 * u, 2 * u}, t.primary, u);
            for (int i = 0; i < 3; i++)
                c.box({r.x + (10 + 5 * i) * u, r.y + (16 - 3 * i) * u, 3 * u, (4 + 3 * i) * u}, t.primary, u);
        });
}
void label(Element e, const wstring& s) {
    if (e.text() != s) e.text(s);
}
} // namespace

void App::buildUI() {
    theme = Theme::Dark();
    theme.primary = theme.ring = {.28f, .88f, .76f};
    theme.primaryForeground = {.02f, .13f, .12f};
    theme.background = {.06f, .07f, .085f};
    theme.card = {.098f, .11f, .13f};
    theme.border = {.18f, .20f, .23f};
    theme.radius = 10;
    window->setTheme(theme);
    auto button = [this](wstring s, Action id, Variant v = Variant::Outline) {
        return Button(std::move(s), v).onClick([this, id] { act(id); });
    };
    auto toggle = [this](wstring s, Action id, bool value) {
        return Switch(std::move(s), value).onToggle([this, id](bool) { act(id); });
    };
    ui.title = row().height(48).children({Element().width(6), mark(23), heading(L"嘻哈投屏"),
                                          note(L"FlashCast   /   1.2.0   ·   ZUI"), Spacer(),
                                          window->windowControls(), Element().width(2)});
    ui.roles = Segmented({L"接收端", L"投屏端"}).width(236).height(38).onSelect([this](size_t i) {
        act(i ? Send : Recv);
    });
    ui.hint = note(L"");
    ui.navigation =
        row().height(56).children({Element().width(6), ui.roles, Spacer(), ui.hint, Element().width(6)});
    ui.addresses = VStack().gap(6);
    ui.fit = button(L"", Action::Fit).grow();
    ui.fitRow = row().children({ui.fit, button(L"保存截图", Snap).grow()});
    ui.mute = toggle(L"播放声音", Mute, !settings.mute);
    ui.strictRx = toggle(L"仅限加密连接", Strict, settings.strict);
    ui.receiver = VStack().gap(12).children(
        {panel().children(
             {heading(L"接收设置"), Separator(), toggle(L"自动接受投屏", AutoAccept, settings.unattended),
              toggle(L"连接后自动全屏", AutoFull, settings.full), toggle(L"窗口置顶", Pin, pinned), ui.mute,
              ui.fitRow, Separator(), ui.strictRx, note(L"开启后仅允许支持加密的 Windows 端")}),
         ui.addresses});
    ui.endpoint = Input(L"输入 IP 地址或最后一段")
                      .maxLength(48)
                      .text(ipText)
                      .onChange([this](const wstring& value) {
                          ipText = value;
                          ui.endpoint.invalid(false);
                      })
                      .onClick([this] {
                          if (!session) act(Start);
                      });
    ui.scan = button(L"刷新", Rescan, Variant::Ghost);
    ui.peers = VStack().gap(6);
    for (size_t i = 0; i < choices.size(); ++i) {
        ui.selectors[i] = Select(choices[i], *selected[i]).onSelect([this, i](size_t n) { choose(i, n); });
    }
    ui.sound = toggle(L"发送系统声音", Sound, settings.sound);
    ui.strictTx = toggle(L"仅限加密连接", Strict, settings.strict);
    ui.localTest = button(L"本机测试", Self).grow();
    ui.sender = VStack().gap(12).children(
        {panel().children({heading(L"接收端 IP"), ui.endpoint, row().children({ui.localTest, ui.scan}),
                           Separator(), ui.peers}),
         panel().children({heading(L"画面与声音"), ui.selectors[0], ui.selectors[1],
                           row().children({ui.selectors[2].grow(), ui.selectors[3].grow()}),
                           toggle(L"自适应码率", Adaptive, settings.adaptive),
                           toggle(L"低延迟模式", Low, settings.low), ui.sound, Separator(), ui.strictTx,
                           note(L"连接期间无法更改声音发送和加密设置")})});
    ui.peer = heading(L"");
    ui.resolution = note(L"");
    ui.fps = note(L"");
    ui.rate = note(L"");
    ui.codec = note(L"");
    ui.stats = panel().children({ui.peer, ui.codec, row().children({ui.resolution, ui.fps, ui.rate})});
    ui.rail = ScrollArea().width(354).padding(4).gap(12).children({ui.stats, ui.receiver, ui.sender});
    ui.backdrop = Element().paint([this](Canvas& c, Rect r, const Theme& t, const State&, auto) {
        c.box(r, {.024f, .032f, .043f}, full ? 0 : t.radius);
        if (!full) c.box(r, t.border, t.radius, 1);
    });
    ui.media = zui::Image({}, settings.crop ? zui::Fit::Cover : zui::Fit::Contain).onDoubleClick([this] {
        act(Full);
    });
    ui.address = VStack().align(Align::Center).gap(14);
    ui.standby = VStack().align(Align::Center).justify(Justify::Center).children({ui.address});
    ui.paused = Badge(L"已暂停").width(94).anchor(Align::Center, Align::Center);
    ui.toolMute = button(L"", Mute);
    ui.toolFit = button(L"", Action::Fit);
    ui.volume = Text(L"").width(46);
    ui.controls = Card()
                      .horizontal()
                      .padding(10)
                      .gap(10)
                      .height(60)
                      .width(710)
                      .align(Align::Center)
                      .justify(Justify::Center)
                      .anchor(Align::Center, Align::End)
                      .visible(false)
                      .children({ui.toolMute, button(L"−", VolDown), ui.volume, button(L"+", VolUp),
                                 ui.toolFit, button(L"截图", Snap),
                                 button(L"断开", StopRecv, Variant::Destructive), button(L"退出全屏", Full)});
    ui.stage = Layers().grow().children({ui.backdrop, ui.media, ui.standby, ui.paused, ui.controls});
    ui.status = Badge(L"");
    ui.link = note(L"").grow();
    ui.receiveAction = button(L"", StopRecv);
    ui.expand = button(L"全屏显示   F11", Full, Variant::Primary);
    ui.start = button(L"", Start, Variant::Primary).width(130);
    ui.pause = button(L"", Pause);
    ui.actions =
        row().height(46).children({ui.status, ui.link, ui.receiveAction, ui.expand, ui.pause, ui.start});
    ui.body = HStack().grow().padding(16).gap(12).children(
        {VStack().grow().gap(12).children({ui.stage, ui.actions}), ui.rail});
    ui.logLine = note(L"").grow();
    ui.footer = row().height(48).children(
        {Element().width(6), ui.logLine, button(L"复制日志", CopyLog, Variant::Ghost),
         button(L"导出日志", SaveLog, Variant::Ghost), button(L"版权声明", ShowNotices, Variant::Ghost),
         Element().width(6)});
    ui.root = VStack().children({ui.title, ui.navigation, ui.body, ui.footer});
}

void App::refreshNetwork() {
    ui.addresses.clear();
    ui.address.clear();
    ui.hint.text(sender ? L"选择接收设备，或直接输入接收端 IP" : L"请将两台设备连接到同一局域网");
    if (sender) {
        ui.address.children({mark(56), Text(session ? L"正在连接" : L"准备投屏", 26, 600),
                             note(session ? ipText : L"连接后将在这里预览共享画面")});
        return;
    }
    if (!state.active) {
        ui.address.children({mark(56), heading(state.label), note(L"点击下方按钮重新启动接收服务")});
        return;
    }
    if (mainIP.empty()) {
        ui.address.children({mark(56), heading(L"未检测到局域网地址"), note(L"请检查网络连接")});
        return;
    }
    if (!settings.strict) {
        auto qr =
            qrcodegen::QrCode::encodeText(("flashcast://" + mainIP).c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
        ui.address.add(
            MatrixCode(qr.getSize(), [&qr](unsigned x, unsigned y) { return qr.getModule(int(x), int(y)); })
                .width(198)
                .height(198));
    } else
        ui.address.add(mark(56));
    ui.address.add(Text(machine(), 22, 600))
        .add(note(settings.strict ? L"请从支持加密的 Windows 端连接" : L"手机扫码投屏，电脑端可输入下方 IP"))
        .add(Button(wide(mainIP) + L"   ·   复制", Variant::Secondary, Size::Large).onClick([this] {
            act(CopyMain);
        }));
    if (lan.size() > 1) {
        auto list = panel().add(heading(L"本机地址"));
        for (auto& net : lan)
            list.add(row().children(
                {note(net.name).grow(),
                 Button(wide(net.ip), Variant::Outline, Size::Small).onClick([this, ip = net.ip] {
                     log(window->copyText(wide(ip)) ? L"地址已复制" : L"复制失败");
                 })}));
        ui.addresses.add(list);
    }
}
void App::refreshPeers() {
    ui.peers.clear();
    ui.scan.disabled(scanning.valid()).text(scanning.valid() ? L"搜索中…" : L"刷新设备");
    if (peers.empty())
        ui.peers.add(note(scanning.valid() ? L"正在搜索局域网设备…" : L"暂无设备，可直接输入 IP 地址"));
    for (auto ip : peers) {
        auto& p = settings.devices.at(ip);
        auto pick = [this, ip] {
            ipText = wide(ip);
            ui.endpoint.text(ipText).invalid(false);
        };
        auto entry = VStack()
                         .grow()
                         .gap(3)
                         .children({Text(p.title().empty() ? wide(ip) : p.title(), 14, 600),
                                    note(wide(ip) +
                                         (p.online ? (p.modern ? L" · 加密可用" : L" · 在线") : L" · 离线"))})
                         .onClick(pick)
                         .onDoubleClick([this, pick] {
                             pick();
                             if (!session) act(Start);
                         });
        ui.peers.add(row().children(
            {entry, Button(p.star ? L"★" : L"☆", Variant::Ghost, Size::Small).width(34).onClick([this, ip] {
                 auto& flag = settings.devices.at(ip).star;
                 flag = !flag;
                 if (persist) settings.save();
                 sortPeers();
                 refreshPeers();
             }),
             Button(L"备注", Variant::Outline, Size::Small).onClick([this, ip] { rename(ip); })}));
    }
}
void App::rename(const string& ip) {
    auto field = Input(L"输入设备备注").maxLength(48).text(settings.devices.at(ip).alias);
    auto cancel = [this] { window->closeDialog(); };
    auto save = [this, ip, get = field.weak()] {
        settings.devices[ip].alias = get().text();
        window->closeDialog();
        if (persist) settings.save();
        sortPeers();
        refreshPeers();
    };
    window->showDialog(Card().width(420).children(
        {heading(L"设备备注"), note(wide(ip)), field.onClick(save).onCancel(cancel),
         row().children(
             {Spacer(), Button(L"取消", Variant::Outline).onClick(cancel), Button(L"保存").onClick(save)})}));
}
void App::confirm() {
    if (window->hasDialog()) window->closeDialog();
    asking = true;
    window->showDialog(
        Card().width(420).children(
            {heading(L"允许此设备投屏吗？"), Text(state.peer), note(state.link + L" · 请核对设备身份"),
             row().children({Button(L"拒绝", Variant::Outline).grow().onClick([this] { act(Deny); }),
                             Button(L"允许").grow().onClick([this] { act(Allow); })})}),
        [this] {
            asking = false;
            act(Deny);
        });
}
void App::updateFrame() {
    if (uploaded == state.image) return;
    uploaded = state.image;
    if (!uploaded)
        ui.media.frame({});
    else
        ui.media.frame({unsigned(uploaded->w), unsigned(uploaded->h),
                        std::shared_ptr<const Bytes>(uploaded, &uploaded->pixels)});
}
void App::sync() {
    bool live = bool(state.image), running = bool(session);
    ui.receiver.visible(!sender);
    ui.sender.visible(sender);
    ui.media.visible(live);
    ui.standby.visible(!live);
    ui.paused.visible(live && state.paused);
    ui.receiveAction.visible(!sender).text(!state.peer.empty() ? L"断开"
                                           : state.active      ? L"停止接收"
                                                               : L"启动接收");
    ui.expand.visible(!sender).disabled(!live);
    ui.fitRow.visible(live && !sender);
    ui.start.visible(sender).text(running ? L"停止投屏" : L"开始投屏");
    ui.pause.visible(sender && running)
        .disabled(!live && !state.paused)
        .text(state.paused ? L"继续" : L"暂停");
    ui.localTest.disabled(sender && running);
    ui.endpoint.disabled(sender && running);
    ui.peers.disabled(sender && running);
    ui.sound.disabled(sender && running);
    ui.strictRx.checked(settings.strict).disabled(!state.peer.empty());
    ui.strictTx.checked(settings.strict).disabled(sender && running);
    ui.mute.checked(!settings.mute);
    ui.media.fit(!sender && settings.crop ? zui::Fit::Cover : zui::Fit::Contain);
    label(ui.toolMute, settings.mute ? L"恢复声音" : L"静音");
    label(ui.volume, std::to_wstring(settings.volume) + L"%");
    label(ui.fit, settings.crop ? L"适应窗口" : L"填满窗口");
    label(ui.toolFit, ui.fit.text());
    label(ui.status, state.label);
    label(ui.link, state.link);
    ui.stats.visible(live || state.connected);
    syncMetrics();
}
void App::syncMetrics() {
    label(ui.peer, state.peer.empty() ? ipText : state.peer);
    label(ui.logLine, lastLog());
    label(ui.resolution, state.resolution);
    label(ui.fps, state.fps);
    label(ui.rate, state.rate);
    label(ui.codec, state.codec);
}
} // namespace fc
