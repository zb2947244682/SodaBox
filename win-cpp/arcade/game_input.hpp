#pragma once
#include <imm.h>

namespace arcade {
// Only the game surface should bypass composition. Child edit controls and
// WebView text fields keep their own IME contexts, including after Alt+Tab.
inline void useDirectKeys(HWND window) {
    ImmAssociateContext(window, nullptr);
}
} // namespace arcade
