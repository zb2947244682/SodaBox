#pragma once
#include "base.h"
#include <span>
struct mCore;
namespace cheats {
struct Engine;
struct Macro {
    wstring name;
    vector<WORD> frames;
    bool loop{};
};
struct Macros {
    fs::path file;
    vector<Macro> slots;
    vector<WORD> draft;
    int playing = -1;
    size_t cursor{};
    bool recording{}, damaged{};
    void load(fs::path path);
    void save(vector<Macro> next);
    void toggle(int slot);
    unsigned step(unsigned input);
    void finish();
};
struct Search {
    Bytes last;
    vector<unsigned> offsets;
    unsigned width = 1;
    void filter(Bytes now, int mode, unsigned target);
};
class Channel {
    std::mutex lock;
    std::condition_variable done;
    std::atomic_bool pending{};
    std::function<void(Engine&)> job;
    Search search;
    fs::path searchFile;
    std::atomic_int state{};
    HANDLE wake{};

  public:
    void request(std::function<void(Engine&)> fn);
    void show(HWND owner, HANDLE signal = nullptr, bool macros = false);
    bool shortcut(UINT key, HANDLE signal = nullptr);
    unsigned input(Engine&, unsigned buttons);
    wstring status() const;
    // Called only on the emulation thread, including while paused.
    void service(Engine&);
};
struct Group {
    wstring name, code;
    bool on{};
};
struct Write {
    unsigned offset, width, value;
};
struct Engine {
    Macros macros;
    mCore* gba{};
    fs::path file;
    vector<Group> groups;
    vector<Write> writes;
    std::span<BYTE> ram;
    bool damaged{};
    void start(fs::path path, mCore* core);
    void replace(vector<Group> next, bool persist);
    void apply();
    Bytes snapshot();
    void poke(Write w);
};
} // namespace cheats
