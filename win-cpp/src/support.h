#pragma once
#include "base.h"

void showSupport(HWND parent);

inline void supportButton(Window& window, Canvas& g, int id, R rect) {
    window.buttons.emplace_back(id, rect);
    g.fill(rect, window.down == id ? 0xa51e3f : window.hot == id ? 0xe0335c : 0xc12b50, 10);
    g.text(L"♥  打赏", rect, 0xffffff, 14, true, true);
}
