#pragma once
#include <imm.h>

namespace arcade {
// SW_HIDE normally ends the player loop. Boss mode keeps the session alive.
inline constexpr wchar_t bossMarker[] = L"SodaArcade.BossHidden";
inline bool bossHidden(HWND h) { return h && GetPropW(h, bossMarker); }
inline bool playerOpen(HWND h) { return IsWindowVisible(h) || bossHidden(h); }

// Positive slots save, negative slots load. Ctrl+Shift remains available to macros.
constexpr int slotCommand(UINT key, bool shift, bool ctrl, bool alt) {
    if (alt || shift == ctrl) return 0;
    int n = key >= '1' && key <= '9' ? int(key - '0')
          : key >= VK_NUMPAD1 && key <= VK_NUMPAD9 ? int(key - VK_NUMPAD0) : 0;
    return shift ? n : -n;
}
inline int slotCommand(UINT key) {
    return slotCommand(key, GetKeyState(VK_SHIFT)<0, GetKeyState(VK_CONTROL)<0, GetKeyState(VK_MENU)<0);
}
inline constexpr wchar_t slotHint[] = L"Shift + 1–9 存档     Ctrl + 1–9 读档";
// Only the game surface should bypass composition. Child edit controls and
// WebView text fields keep their own IME contexts, including after Alt+Tab.
inline void useDirectKeys(HWND window) {
    ImmAssociateContext(window, nullptr);
}
} // namespace arcade
