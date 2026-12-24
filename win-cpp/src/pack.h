#pragma once
#include "base.h"
namespace pack {
struct Item {
    fs::path name;
    uint64_t size;
    bool folder;
};
using Progress = std::function<void(uint64_t, uint64_t)>;
fs::path create(const vector<fs::path>&, fs::path, Progress);
vector<Item> read(const fs::path&, fs::path&, Progress, const vector<int>& selected = {},
                  uint64_t expectedBytes = 0, const wstring& password = {});
struct PasswordRequired {};
bool askPassword(HWND owner, wstring& value, bool retry);
vector<Item> lockedRead(const fs::path&, const fs::path&, const Progress&, const vector<int>&,
                        const wstring&, void (*validate)(const fs::path&));
bool installed();
void service(bool enable, HKEY root = HKEY_CURRENT_USER, bool multiSelect = true);
bool supported(const fs::path&);
void show(int mode = 0, fs::path path = {}, const vector<fs::path>& extra = {});
void stop();
vector<fs::path> choose(HWND, bool);
fs::path save(HWND, const fs::path&);
} // namespace pack
