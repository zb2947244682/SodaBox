#include "../src/history.cpp"
#include "../src/snip.cpp"
#include "../src/main.cpp"
#include "otp.h"
#include <cstdio>
#include <source_location>
namespace notes {
wstring readMarkdownClipboard(bool&, DWORD&);
Pic renderText(wstring, int, const Palette&);
void output(HWND, const fs::path&, const Pixels&);
} // namespace notes
static void verify(bool ok, std::source_location line = std::source_location::current()) {
    if (!ok) {
        printf("clipboard assertion failed at %u, last error %lu\n", line.line(), GetLastError());
        need(false);
    }
}
// The clipboard belongs to the window station. Never use the interactive station in this test.
static void flushWorker() {
    HANDLE done = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    verify(done != nullptr);
    storage.run([done] { SetEvent(done); });
    verify(WaitForSingleObject(done, 4000) == WAIT_OBJECT_0);
    CloseHandle(done);
    deliver();
}
static void run() {
    Apartment com;
    hub = CreateWindow(L"STATIC", L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, GetModuleHandle(nullptr),
                       nullptr);
    verify(hub != nullptr);
    Finally stop{[] {
        stopHistory();
        DestroyWindow(hub);
    }};
    store.open(L":memory:");
    const wchar_t otpUri[] = L"otpauth://totp/example?secret=JBSWY3DPEHPK3PXP";
    verify(publish(hub, CF_UNICODETEXT, otpUri, sizeof otpUri));
    changed();
    flushWorker();
    verify(store.find(L"").empty());
    verify(otp::copyCode(hub, L"123456"));
    changed();
    flushWorker();
    verify(store.find(L"").empty());
    otp::clearCopy(hub);
    verify(!IsClipboardFormatAvailable(CF_UNICODETEXT));
    verify(otp::copyCode(hub, L"123456"));
    const wchar_t sample[] = L"中文 123";
    verify(publish(hub, CF_UNICODETEXT, sample, sizeof(sample)));
    otp::clearCopy(hub);
    changed();
    flushWorker();
    auto rows = store.find(L"");
    verify(rows.size() == 1 && rows[0].title == sample);
    Pixels p(120, 50);
    std::fill(p.data.begin(), p.data.end(), BYTE(255));
    auto data = dib(p);
    bool file{};
    DWORD ticket{};
    verify(notes::readMarkdownClipboard(file, ticket) == sample && !file);
    {
        auto folder = fs::temp_directory_path() / (L"LiteBox MD " + to_wstring(GetCurrentProcessId()));
        verify(fs::create_directory(folder));
        Finally cleanup{[&] {
            std::error_code ec;
            fs::remove_all(folder, ec);
        }};
        auto destination = folder.wstring();
        COPYDATASTRUCT request{80, DWORD((destination.size() + 1) * sizeof(wchar_t)), destination.data()};
        verify(host(hub, WM_COPYDATA, 0, LPARAM(&request)) == TRUE);
        deliver();
        auto entries = fs::directory_iterator(folder);
        verify(entries != fs::directory_iterator{} && entries->path().extension() == L".md");
        std::ifstream stream(entries->path(), std::ios::binary);
        std::string line;
        verify(std::getline(stream, line) && line == "中文 123");
        verify(GetClipboardSequenceNumber() == ticket);
    }
    DWORD stale = ticket - 1;
    verify(!publish(hub, CF_DIB, data.data(), data.size(), &stale));
    verify(GetClipboardSequenceNumber() == ticket);
    verify(publish(hub, CF_DIB, data.data(), data.size(), &ticket));
    changed();
    flushWorker();
    rows = store.find(L"");
    verify(rows.size() == 2 && rows.front().thumb && store.read(rows.front().id).second->data == p.data);
    auto fmt = RegisterClipboardFormat(L"ExcludeClipboardContentFromMonitorProcessing");
    verify(publish(hub, CF_UNICODETEXT, L"private", 16));
    verify(OpenClipboard(hub) != 0);
    auto mem = GlobalAlloc(GHND, 4);
    bool ok = SetClipboardData(fmt, mem) != nullptr;
    CloseClipboard();
    verify(ok);
    changed();
    flushWorker();
    verify(store.find(L"private").empty());
    registerUI();
    history.create(L"test", WS_POPUP);
    history.rows = store.find(L"");
    history.selected = 1;
    history.take(true);
    flushWorker();
    verify(OpenClipboard(hub) != 0);
    auto text = GetClipboardData(CF_UNICODETEXT);
    verify(text != nullptr);
    auto ptr = (wchar_t*)GlobalLock(text);
    verify(ptr && wstring(ptr) == sample);
    GlobalUnlock(text);
    CloseClipboard();
    history.rows = store.find(L"");
    history.selected = 0;
    history.take(true);
    flushWorker();
    verify(IsClipboardFormatAvailable(CF_DIB) != 0);
    Store::Content web{L"HTML", {}, 2, {'a', 'b', 'c', 0}};
    verify(restore(hub, web, {}));
    collect(true);
    flushWorker();
    verify(store.find(L"HTML", 2, true).size() == 1);
    DROPFILES df{};
    df.pFiles = sizeof(df);
    df.fWide = TRUE;
    const wchar_t md[] = L"C:\\示例.MD\0";
    Bytes one(sizeof(df) + sizeof(md));
    memcpy(one.data(), &df, sizeof(df));
    memcpy(one.data() + sizeof(df), md, sizeof(md));
    verify(publish(hub, CF_HDROP, one.data(), one.size()));
    verify(notes::readMarkdownClipboard(file, ticket) == md && file);
    const wchar_t files[] = L"C:\\demo.png\0D:\\第二个.txt\0";
    Bytes drop(sizeof(df) + sizeof(files));
    memcpy(drop.data(), &df, sizeof(df));
    memcpy(drop.data() + sizeof(df), files, sizeof(files));
    verify(publish(hub, CF_HDROP, drop.data(), drop.size()));
    changed();
    flushWorker();
    auto fileRows = store.find(L"第二个", 4);
    verify(fileRows.size() == 1);
    verify(restore(hub, store.read(fileRows[0].id), {}));
    verify(OpenClipboard(hub) != 0);
    verify(DragQueryFile((HDROP)GetClipboardData(CF_HDROP), UINT_MAX, nullptr, 0) == 2);
    CloseClipboard();
    snip.h = hub;
    snip.shot = std::make_shared<Pixels>(200, 160);
    snip.cursor = {0, 0};
    snip.shot->data[2] = 123;
    // Synthetic C must not inherit a held Ctrl key from the launching session.
    BYTE previous[256]{}, neutral[256]{};
    verify(GetKeyboardState(previous) && SetKeyboardState(neutral));
    snip.key('C');
    verify(SetKeyboardState(previous) != 0);
    verify(OpenClipboard(hub) != 0);
    auto cl = GetClipboardData(CF_UNICODETEXT);
    verify(cl != nullptr);
    auto value = (wchar_t*)GlobalLock(cl);
    verify(value && wstring(value) == L"#7B0000");
    GlobalUnlock(cl);
    CloseClipboard();
    snip.shot = std::make_shared<Pixels>(200, 160);
    snip.choosing = false;
    snip.sel = box(10, 10, 100, 50);
    snip.w = 200;
    snip.v = 160;
    snip.event(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(30, 25));
    snip.event(WM_LBUTTONUP, 0, MAKELPARAM(30, 25));
    verify(snip.shot != nullptr);
    snip.event(WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(30, 25));
    verify(!snip.shot && IsClipboardFormatAvailable(CF_DIB));
    snip.h = nullptr;
    history.field(box(0, 0, 250, 26));
    SetWindowText(history.edit, L"前缀中文");
    SendMessage(history.edit, EM_SETSEL, 2, -1);
    SendMessage(history.edit, WM_CUT, 0, 0);
    verify(history.input() == L"前缀");
    SendMessage(history.edit, WM_PASTE, 0, 0);
    verify(history.input() == L"前缀中文");
    puts("custom editor cut / paste OK");
    auto clear = []() { host(hub, WM_HOTKEY, 5, MAKELPARAM(MOD_CONTROL, VK_F9)); };
    auto saved = store.find(L"", 0, true);
    verify(saved.size() == 1);
    store.bind(saved[0].id, 4);
    history.retrieve(saved[0].id, nullptr, true);
    clear();
    flushWorker();
    verify(CountClipboardFormats() == 0 && store.find(L"").empty());
    verify(clearing.system == ClearRequest::Result::Done &&
           clearing.database == ClearRequest::Result::Done);
    verify(store.find(L"", 0, true).size() == 1 && store.bindings().size() == 1);
    verify(publish(hub, CF_UNICODETEXT, sample, sizeof(sample)));

    changed();
    HWND lock = CreateWindow(L"STATIC", L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                             GetModuleHandle(nullptr), nullptr);
    verify(lock && OpenClipboard(lock));
    clear();
    verify(clearing.remaining > 0);
    CloseClipboard();
    auto deadline = GetTickCount64() + 1000;
    while (clearing.remaining && GetTickCount64() < deadline) {
        MSG msg{};
        while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
            DispatchMessage(&msg);
        Sleep(5);
    }
    flushWorker();
    verify(!clearing.remaining && CountClipboardFormats() == 0 && store.find(L"").empty());
    verify(OpenClipboard(lock) != 0);
    clear();
    CloseClipboard();
    verify(publish(hub, CF_UNICODETEXT, sample, sizeof(sample)));

    clearing.attempt();
    flushWorker();
    verify(IsClipboardFormatAvailable(CF_UNICODETEXT) != 0 &&
           clearing.system == ClearRequest::Result::Newer);
    DestroyWindow(lock);
    auto card = notes::renderText(L"分享中文与公式\rE = mc²", 120, night);
    auto expected = dib(*card);
    notes::output(hub, {}, *card);
    verify(OpenClipboard(hub) != 0);
    auto image = GetClipboardData(CF_DIB);
    verify(image && GlobalSize(image) >= expected.size());
    auto bytes = GlobalLock(image);
    verify(bytes && memcmp(bytes, expected.data(), expected.size()) == 0);
    GlobalUnlock(image);
    CloseClipboard();
    puts("Editor image round trip on private clipboard OK");
    puts("Ctrl+F9 clear, preserve favorites and bindings, busy retry and stale paste cancellation OK");
    puts("rich formats, color copy, single-click completion OK");
    puts("isolated clipboard text, DIB, exclusion and restore OK");
}
int main() {
    auto original = GetProcessWindowStation();
    auto station = CreateWindowStation(nullptr, 0, WINSTA_ALL_ACCESS, nullptr);
    if (!station || station == original || !SetProcessWindowStation(station)) {
        puts("private station unavailable");
        return 77;
    }
    USEROBJECTFLAGS flags{};
    DWORD len{};
    if (!GetUserObjectInformation(GetProcessWindowStation(), UOI_FLAGS, &flags, sizeof(flags), &len) ||
        (flags.dwFlags & WSF_VISIBLE))
        return 77;
    auto desk = CreateDesktop(L"LiteBoxClipboard", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desk || !SetThreadDesktop(desk))
        return 77;
    // A private station can be created even when its clipboard is inaccessible.
    if (OpenClipboard(nullptr)) {
        CloseClipboard();
    } else if (GetLastError() == ERROR_ACCESS_DENIED) {
        puts("private station clipboard unavailable: access denied");
        return 77;
    }
    try {
        run();
        return 0;
    } catch (...) {
        puts("clipboard failed");
        return 1;
    }
}
