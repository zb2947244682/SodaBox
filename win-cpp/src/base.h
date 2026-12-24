#pragma once
#include "icons.h"
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <vector>
#include <deque>
#include <string>
#include <memory>
#include <filesystem>
#include <functional>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <cmath>
#include <stdexcept>
#include <atomic>
#include <utility>
using Microsoft::WRL::ComPtr;
using namespace D2D1;
using std::wstring, std::vector, std::to_wstring;
namespace fs = std::filesystem;
using Bytes = vector<BYTE>;
using Job = std::function<void()>;
using R = D2D1_RECT_F;
using P = D2D1_POINT_2F;
inline R box(float x, float y, float w, float h) {
    return {x, y, x + w, y + h};
}
inline float width(R r) {
    return r.right - r.left;
}
inline float height(R r) {
    return r.bottom - r.top;
}
inline bool hit(R r, P p) {
    return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom;
}
inline R bounds(P a, P b) {
    return {std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y)};
}
inline void check(HRESULT hr) {
    if (FAILED(hr))
        throw std::runtime_error("Windows API");
}
inline void need(bool ok) {
    if (!ok)
        throw std::runtime_error("LiteBox");
}
template <class F> struct Finally {
    F fn;
    ~Finally() { fn(); }
};
struct Apartment {
    Apartment(DWORD flags = COINIT_APARTMENTTHREADED) { check(CoInitializeEx(nullptr, flags)); }
    ~Apartment() { CoUninitialize(); }
};
inline HWND hub;
constexpr UINT ready = WM_APP + 8;
void warn(const wchar_t* msg);
void post(Job);
void deliver();
struct Worker {
    std::mutex m;
    std::condition_variable cv;
    std::deque<Job> queue;
    bool stop = false;
    std::thread thread;
    void run(Job);
    void finish();
    ~Worker() { finish(); }
};
struct Pixels {
    UINT w{}, h{};
    Bytes data;
    Pixels() = default;
    Pixels(UINT, UINT);
};
using Pic = std::shared_ptr<Pixels>;
Pic decode(const fs::path&, const Bytes* memory = nullptr, UINT limit = 0);
Bytes png(const Pixels&);
Bytes converted(const Pixels&, UINT, UINT, int rotation, int format);
Pic screen(RECT);
Pic fromDib(const void*, size_t);
Bytes dib(const Pixels&);
bool publish(HWND, UINT, const void*, size_t, const DWORD* expected = nullptr);
bool supported(const fs::path&);
wstring openImage(HWND);
fs::path saveImageAs(HWND, int format = 0);
bool handleFileDialogEvent(WPARAM key);
void saveFile(fs::path, const Bytes&);
struct Palette {
    UINT bg, panel, ink, sub, line, hover, soft, accent;
};
constexpr Palette day{0xf3f5fa, 0xffffff, 0x192036, 0x626d84, 0xdde2ee, 0xe9edf7, 0xe2e7ff, 0x4752cb};
constexpr Palette night{0x151722, 0x212432, 0xf3f5ff, 0xa5afc6, 0x33394d, 0x30364b, 0x353e69, 0xa4b1ff};
inline int theme = 0;
bool isDark();
struct Canvas {
    ID2D1RenderTarget* t;
    ComPtr<ID2D1SolidColorBrush> brush;
    Canvas(ID2D1RenderTarget*);
    ID2D1Brush* color(UINT, float alpha = 1);
    void fill(R, UINT, float radius = 0, float alpha = 1);
    void stroke(R, UINT, float radius = 0, float thick = 1);
    void line(P, P, UINT, float thick = 1);
    void arrow(P a, P b, UINT c, float thickness, bool halo = true);
    void text(const wstring&, R, UINT, float size = 14, bool bold = false, bool center = false,
              bool wrap = false, float opacity = 1);
    void glyph(UINT code, R r, UINT c, float size = 20);
    void bitmap(const Pixels&, ComPtr<ID2D1Bitmap>&, R);
};
struct Window {
    HWND h{}, edit{};
    int shortcutCommand{};
    bool shortcutHidden{};
    static bool toggleShortcut(int command);
    float dpi = 1, w{}, v{};
    Palette pal = day;
    P mouse{-1, -1};
    int hot = 0, down = 0;
    float fade = 1;
    ComPtr<ID2D1HwndRenderTarget> target;
    std::unique_ptr<Window> fieldWindow, tipWindow;
    vector<std::pair<int, R>> buttons;
    virtual ~Window();
    void create(const wchar_t*, DWORD style, DWORD ex = 0);
    void setTheme();
    void reset();
    void field(R, float size = 15);
    void placeField(std::unique_ptr<Window>&, HWND&, R, float);
    wstring input();
    void redraw() { InvalidateRect(h, nullptr, FALSE); }
    void present(int command = SW_SHOW);
    int at(P);
    void button(Canvas&, int, R, UINT, bool selected = false, const wstring& label = L"",
                bool primary = false);
    virtual void paint(Canvas&) = 0;
    virtual void drop() {}
    virtual void action(int) {}
    virtual const wchar_t* hint(int) const { return nullptr; }
    void showTooltip();
    void dismissTooltip();
    void dispose();
    virtual bool key(UINT) { return false; }
    virtual void change() {}
    virtual void hide();
    virtual LRESULT event(UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
};
void maskInput(Window&);
wstring fieldValue(Window&);
void registerUI();
void historyShow();
void changed();
void clearClipboard(bool clearHistory);
void showNotice(const wstring& text, bool failed);
void closeNotice();
void favoritesShow();
void loadSlots();
void pasteSlot(int slot);
void collect(bool);
void viewerShow(wstring path = L"");
void snipShow();
void shutdownModules();
bool startup(int mode = -1);
IDWriteFactory* writing();
float textWidth(const wstring& text, float size, bool bold);
RECT tooltipBounds(RECT anchor, RECT work, float dpi, float labelWidth);
struct Option {
    int id{};
    wstring name;
    UINT icon{};
    wstring shortcut;
    bool chosen = false;
    bool danger = false;
    bool submenu = false;
};
int contextMenu(HWND parent, const vector<Option>& items, const wstring& heading = L"");
int popupMenu(HWND parent, const vector<Option>& items, const wstring& heading = L"");
bool confirm(HWND parent, const wstring& body, const wstring& accept = L"确定", bool only = false);
inline HWND activePanel{};
inline HWND snipOverlay{};
struct Panel : Window {
    static constexpr UINT switchShortcut = WM_APP + 483;
    bool finished = false, transient = false, anchorAtCursor = false;
    int result{};
    HWND owner{};
    void hide() override { finished = true; }
    void end(int choice) {
        result = choice;
        finished = true;
    }
    int run(HWND parent, const wchar_t* title, float cx, float cy, bool isMenu = false);
    LRESULT event(UINT m, WPARAM a, LPARAM b) override;
};
