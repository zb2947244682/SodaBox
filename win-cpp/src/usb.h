#pragma once
#include "base.h"
namespace usb {
struct Drive {
    wstring root, id, label;
    DWORD serial{}, disk{};
    uint64_t capacity{}, free{};
};
using Cancel = std::shared_ptr<std::atomic_bool>;
struct Plan {
    fs::path source;
    vector<fs::path> folders;
    vector<std::pair<fs::path, uint64_t>> files;
    uint64_t total{};
};
struct State {
    uint64_t bytes{};
    size_t skipped{};
};
using Report = std::function<void(State)>;
vector<Drive> enumerate();
Plan scan(fs::path, const Cancel&);
State copy(const Plan&, const fs::path&, bool, const Cancel&, Report);
void execute(const Plan&, const Drive&, int, int, const Cancel&, Report);
void shutdown();
} // namespace usb
