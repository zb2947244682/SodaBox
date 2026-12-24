#pragma once
#include "base.h"
namespace bindings {
struct Key {
    UINT modifiers = 0, code = 0;
    bool operator==(const Key&) const = default;
};
struct Binding {
    int command;
    const wchar_t* name;
    Key original, key;
    bool active = false;
};
extern vector<Binding> actions;
wstring label(int command);
bool missing();
void load();
void registerKeys();
void release();
void show();
void stop();
bool capture(WPARAM, LPARAM);
} // namespace bindings
