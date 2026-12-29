#pragma once
#include "base.h"
namespace pack {
struct Item {
    fs::path name;
    uint64_t size;
    bool folder;
};
inline fs::path defaultArchivePath(const vector<Item>& items, const wstring& ext) {
    if (items.empty())
        return {};
    const auto& first = items.front();
    auto dir = first.name.parent_path();
    auto name = items.size() > 1 ? dir.filename() : fs::path{};
    if (name.empty() || name == L"." || name == L"..")
        name = first.folder ? first.name.filename() : first.name.stem();
    return dir / (name.wstring() + ext);
}
using Progress = std::function<void(uint64_t, uint64_t)>;
// Drag-and-drop and game imports address entries by their exact archive path.
enum class Layout { Preserve, AvoidDuplicateRoot };
fs::path create(const vector<fs::path>&, fs::path, Progress, Layout = Layout::Preserve);
vector<Item> read(const fs::path&, fs::path&, Progress, const vector<int>& selected = {},
                  uint64_t expectedBytes = 0, const wstring& password = {},
                  Layout layout = Layout::Preserve);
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
