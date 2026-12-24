#pragma once
#include "session.hpp"
#include <zui/zui.hpp>
#include <future>

namespace fc {
enum Action {
    Recv,
    Send,
    StopRecv,
    Full,
    AutoAccept,
    Pin,
    Fit,
    Snap,
    Mute,
    AutoFull,
    Start,
    Pause,
    Self,
    Rescan,
    Adaptive,
    Sound,
    Low,
    Strict,
    CopyLog,
    SaveLog,
    VolDown,
    VolUp,
    Allow,
    Deny,
    ShowNotices,
    CopyMain
};

// Stable handles keep the editor, scrolling and selection alive between video frames.
struct Views {
    zui::Element root, title, navigation, roles, hint, body, rail, stage, backdrop, media, standby, paused,
        actions, controls, footer, logLine, status, link, endpoint, peers, addresses, address, receiver,
        sender, receiveAction, expand, start, pause, fitRow, fit, scan, sound, mute, strictRx, strictTx,
        localTest, volume, toolFit, toolMute, stats, peer, resolution, fps, rate, codec;
    std::array<zui::Element, 4> selectors;
};

struct App {
    std::unique_ptr<zui::Window> window;
    zui::Theme theme;
    Views ui;
    std::unique_ptr<Session> session;
    vector<std::unique_ptr<Session>> closing;
    Status state;
    Settings settings;
    vector<Interface> lan;
    vector<Display> displays;
    vector<string> peers;
    std::future<std::map<string, Peer>> scanning;
    int monitor = 0;
    std::array<vector<wstring>, 4> choices;
    std::array<int*, 4> selected{&monitor, &settings.preset, &settings.fps, &settings.rate};
    bool sender = false, pinned = false, full = false, wasLive = false;
    bool legacy = false, software = false, gdi = false, diagnostic = false, persist = true,
         visibleControls = true;
    bool asking = false, answered = false;
    POINT position{LONG_MIN, LONG_MIN};
    Tick pointerTime = 0, networkTime = 0, refresh = 0;
    wstring shot, logPath, autoCast, ipText;
    string mainIP;
    Image uploaded;
    void init();
    void updateNetwork();
    void sortPeers();
    void rescan();
    void role(bool send);
    void begin();
    void end();
    void tick();
    void fullscreen(bool on);
    void act(Action action);
    bool key(unsigned code);
    Options options();
    void buildUI();
    void refreshPeers();
    void refreshNetwork();
    void sync();
    void syncMetrics();
    void updateFrame();
    void rename(const string& ip);
    void confirm();
    void choose(size_t field, size_t index);
    void report(const std::exception& error);
    void displayChanged();
    void shutdown();
};
} // namespace fc
