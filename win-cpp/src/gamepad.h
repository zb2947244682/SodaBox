#pragma once
#include "base.h"
#include <xinput.h>
#include <array>
#include <bit>
#include <fstream>
#pragma comment(lib, "xinput.lib")

namespace gamepad {
constexpr const wchar_t* buttonLabels[] = {
    L"十字上",   L"十字下",   L"十字左",   L"十字右",   L"Start",    L"Back",     L"LS",       L"RS",
    L"LB",       L"RB",       L"LT",       L"RT",       L"A",        L"B",        L"X",        L"Y",
    L"左摇杆上", L"左摇杆下", L"左摇杆左", L"左摇杆右", L"右摇杆上", L"右摇杆下", L"右摇杆左", L"右摇杆右"};
inline unsigned decode(const XINPUT_GAMEPAD& p) {
    unsigned v = p.wButtons & 0xf3ff;
    if (p.bLeftTrigger > 64)
        v |= 1024;
    if (p.bRightTrigger > 64)
        v |= 2048;
    auto stick = [&](int x, int y, int i) {
        if (y > 16000)
            v |= 1u << i;
        if (y < -16000)
            v |= 2u << i;
        if (x < -16000)
            v |= 4u << i;
        if (x > 16000)
            v |= 8u << i;
    };
    stick(p.sThumbLX, p.sThumbLY, 16);
    stick(p.sThumbRX, p.sThumbRY, 20);
    return v;
}
struct Reader {
    DWORD port = XUSER_MAX_COUNT;
    ULONGLONG next{};
    unsigned read() {
        XINPUT_STATE state{};
        if (port < XUSER_MAX_COUNT) {
            if (XInputGetState(port, &state) == ERROR_SUCCESS)
                return decode(state.Gamepad);
            port = XUSER_MAX_COUNT;
        }
        auto now = GetTickCount64();
        if (now >= next) {
            next = now + 600;
            for (DWORD i = 0; i < XUSER_MAX_COUNT; i++)
                if (XInputGetState(i, &state) == ERROR_SUCCESS) {
                    port = i;
                    return decode(state.Gamepad);
                }
        }
        return 0;
    }
};
constexpr BYTE none = 255;
struct Bindings {
    std::array<BYTE, 21> keys;
    int count;
    explicit Bindings(bool gba) : count(gba ? 15 : 21) {
        keys.fill(none);
        constexpr BYTE g[] = {12, 13, 5, 4, 3, 2, 0, 1, 9, 8, 11, 14, 15};
        constexpr BYTE s[] = {12, 14, 5, 4, 0, 1, 2, 3, 13, 15, 8, 9, 10, 11, 6, 7};
        if (gba)
            std::copy_n(g, 13, keys.begin());
        else
            std::copy_n(s, 16, keys.begin());
    }
    void assign(int i, BYTE b) {
        if (b != none)
            for (int j = 0; j < count; j++)
                if (keys[j] == b) {
                    std::swap(keys[i], keys[j]);
                    return;
                }
        keys[i] = b;
    }
    unsigned map(unsigned raw) const {
        unsigned result = 0;
        for (int i = 0; i < count; i++) {
            auto b = keys[i];
            if (b == none)
                continue;
            unsigned mask = 1u << b;
            if (b < 4 && std::find(keys.begin(), keys.end(), 16 + b) == keys.end())
                mask |= 1u << (16 + b);
            if (raw & mask)
                result |= 1u << i;
        }
        return result;
    }
    void load(const fs::path& path) {
        Bindings tmp(count == 15);
        std::ifstream f(path, std::ios::binary);
        if (f.read(reinterpret_cast<char*>(tmp.keys.data()), count)) {
            unsigned seen = 0;
            for (auto b : tmp.keys)
                if (b != none) {
                    if (b >= std::size(buttonLabels) || (seen & (1u << b)))
                        return;
                    seen |= 1u << b;
                }
            *this = tmp;
        }
    }
    bool save(const fs::path& path) const {
        auto tmp = path;
        tmp += L".tmp";
        std::ofstream f(tmp, std::ios::binary);
        f.write(reinterpret_cast<const char*>(keys.data()), count);
        f.close();
        return f && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
};
struct Editor final : Panel {
    Bindings draft;
    fs::path file;
    Reader reader;
    int capture = -1;
    unsigned raw{};
    bool armed = false, failed = false, started = false;
    Editor(Bindings b, fs::path p) : draft(b), file(p) {}
    void action(int id) override {
        if (id == 1) {
            if (draft.save(file))
                end(1);
            else
                failed = true;
        } else if (id == 2)
            end(2);
        else if (id == 3) {
            draft = Bindings(draft.count == 15);
            capture = -1;
        } else if (id >= 10 && id < 10 + draft.count) {
            capture = id - 10;
            armed = false;
            failed = false;
        }
        redraw();
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_KEYDOWN && capture >= 0 && (a == VK_ESCAPE || a == VK_DELETE)) {
            if (a == VK_DELETE)
                draft.assign(capture, none);
            capture = -1;
            redraw();
            return 0;
        }
        if (m == WM_TIMER && a == 83) {
            if (GetForegroundWindow() != h) {
                armed = false;
                return 0;
            }
            auto old = reader.port;
            auto value = reader.read();
            if (!value)
                armed = true;
            if (armed && capture >= 0 && std::has_single_bit(value)) {
                draft.assign(capture, BYTE(std::countr_zero(value)));
                capture = -1;
                redraw();
            }
            if (value != raw || old != reader.port) {
                raw = value;
                redraw();
            }
            return 0;
        }
        return Panel::event(m, a, b);
    }
    void paint(Canvas& g) override {
        if (!started)
            started = SetTimer(h, 83, 16, nullptr) != 0;
        const bool gba = draft.count == 15;
        constexpr const wchar_t* titles[] = {L"A",    L"B",      L"选择",   L"开始", L"右",
                                             L"左",   L"上",     L"下",     L"R",    L"L",
                                             L"倍速", L"A 连发", L"B 连发", L"快存", L"快读"};
        constexpr const wchar_t* retro[] = {L"B",  L"Y",  L"选择", L"开始",   L"上",     L"下",   L"左",
                                            L"右", L"A",  L"X",    L"L",      L"R",      L"L2",   L"R2",
                                            L"L3", L"R3", L"倍速", L"A 连发", L"B 连发", L"快存", L"快读"};
        wstring state = reader.port == XUSER_MAX_COUNT
                            ? L"未连接 · 请连接 XInput 手柄"
                            : L"手柄 " + to_wstring(reader.port + 1) + L" 已连接";
        for (unsigned i = 0; i < std::size(buttonLabels); i++)
            if (raw & (1u << i))
                state += wstring(L"  ") + buttonLabels[i];
        g.text(L"手柄映射", box(24, 12, 140, 38), pal.ink, 19, true);
        g.text(state, box(160, 12, w - 180, 38), pal.sub, 14);
        g.text(failed         ? L"保存失败，请检查目录权限"
               : capture >= 0 ? L"松开后按下一个手柄键 · Delete 清除绑定 · Esc 取消"
                              : L"点击要修改的按键，重复键自动交换。左摇杆默认跟随十字键。",
               box(24, 54, w - 48, 27), pal.sub, 14);
        auto active = draft.map(raw);
        for (int i = 0; i < draft.count; i++) {
            auto k = draft.keys[i];
            button(g, 10 + i, box(22 + i % 3 * 196.f, 90 + i / 3 * 47.f, 186, 39), 0, true,
                   wstring(gba ? titles[i] : retro[i]) + L"  ·  " +
                       (capture == i ? L"请按键…"
                        : k == none  ? L"未设置"
                                     : buttonLabels[k]),
                   capture == i || (active & (1u << i)));
        }
        button(g, 3, box(22, v - 60, 126, 40), 0, false, L"恢复默认");
        button(g, 2, box(w - 240, v - 60, 96, 40), 0, false, L"取消");
        button(g, 1, box(w - 132, v - 60, 110, 40), 0, false, L"保存", true);
    }
};
inline void edit(HWND owner, Bindings& map, const fs::path& file) {
    Editor editor(map, file);
    if (editor.run(owner, L"手柄映射", 624, map.count == 15 ? 404 : 498) == 1)
        map = editor.draft;
}
} // namespace gamepad
