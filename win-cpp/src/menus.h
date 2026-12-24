#pragma once
#include "base.h"
namespace menus {
struct Entry {
    HKEY root;
    wstring path, scope, label, value, command;
    bool handler, hidden, selected = false, modern = false;
    vector<wstring> locations;
};
vector<Entry> scan(HKEY root);
vector<Entry> modern();
bool changeModern(const Entry&);
bool change(const Entry&);
void show();
void stop();
} // namespace menus
