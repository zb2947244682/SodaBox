// White-box fixture: compile the private window classes into this test only.
#include "../src/history.cpp"
#include "../src/viewer.cpp"
#include "../src/files.cpp"
// This desktop shares the user's clipboard. Count any attempted completion
// without publishing it. Real clipboard round trips run on a private station.
static int copies{};
static bool countCopy(HWND, UINT, const void*, size_t) {
    ++copies;
    return true;
}
#define publish countCopy
// The isolated desktop has no readable display surface. Check capture ordering
// with a synthetic frame, without reading pixels from the interactive desktop.
static HWND capturedPanel{};
static Pic testScreen(RECT) {
    capturedPanel = !snipOverlay && IsWindowVisible(activePanel) ? activePanel : nullptr;
    return std::make_shared<Pixels>(800, 600);
}
#define screen testScreen
#include "../src/snip.cpp"
#undef screen
#undef publish
#include "../src/main.cpp"
#include "../src/network.cpp"
// Observe the Shell request without launching Explorer on the isolated desktop.
static fs::path openedFolder;
static BOOL WINAPI captureFolder(SHELLEXECUTEINFOW* request) {
    if (!request->lpFile || !request->lpVerb || wcscmp(request->lpVerb, L"open") || request->lpParameters)
        return FALSE;
    openedFolder = request->lpFile;
    return TRUE;
}
#define ShellExecuteExW captureFolder
#include "../src/downloader.cpp"
#undef ShellExecuteExW
#include "../src/usb_window.cpp"
#include "../src/pack_window.cpp"
#include "../src/menu_window.cpp"
#include "../src/launcher.cpp"
#include "../src/tiers.cpp"
#include "../src/record_window.cpp"
#include "../src/git_window.cpp"
#include "../src/bindings.cpp"
#include "../src/programs.cpp"
static wstring openedUrl;
static HINSTANCE WINAPI captureUrl(HWND, LPCWSTR, LPCWSTR url, LPCWSTR, LPCWSTR, int) {
    openedUrl = url;
    return HINSTANCE(33);
}
#define ShellExecuteW captureUrl
static Bytes sharedDib;
static bool captureDib(HWND, UINT format, const void* data, size_t n, const DWORD* = nullptr) {
    if (format != CF_DIB)
        return false;
    auto p = static_cast<const BYTE*>(data);
    sharedDib.assign(p, p + n);
    return true;
}
#define publish captureDib
#include "../src/notes.cpp"
#undef publish
#undef ShellExecuteW
#include "../src/preview.cpp"
#include "../src/otp_window.cpp"
#include "../src/rom_share.cpp"
#include "../src/apk_share.cpp"
#include "../src/rom_download.cpp"
#include "../src/gba_window.cpp"
#include "../src/gba_link.cpp"
#include "../src/cast.cpp"
#include "../src/meeting.cpp"
#include "gba_fixture.h"
#include <shlobj.h>
#include <cstdio>
#include <source_location>
void verify(bool ok, std::source_location loc = std::source_location::current()) {
    if (!ok) {
        printf("failed at line %u\n", loc.line());
        throw std::runtime_error("UI");
    }
}
void pump(int duration) {
    auto end = GetTickCount64() + duration;
    do {
        MSG m{};
        while (PeekMessage(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
        deliver();
        Sleep(5);
    } while (GetTickCount64() < end);
}
void dragTo(Window& win, int x, int y, int xx, int yy) {
    auto h = win.h;
    SendMessage(h, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
    SendMessage(h, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(xx, yy));
    SendMessage(h, WM_LBUTTONUP, 0, MAKELPARAM(xx, yy));
    UpdateWindow(h);
}
void verifyMaximized(HWND window) {
    MONITORINFO monitor{sizeof(monitor)};
    RECT rect{};
    verify(IsZoomed(window) &&
           GetMonitorInfo(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor) &&
           GetWindowRect(window, &rect) && EqualRect(&rect, &monitor.rcWork));
}
void press(Window& win, int id) {
    for (auto [key, r] : win.buttons)
        if (key == id) {
            int x = int((r.left + r.right) * win.dpi / 2), y = int((r.top + r.bottom) * win.dpi / 2);
            dragTo(win, x, y, x, y);
            return;
        }
    verify(false);
}
static void checkTooltip(Window& win, int id, bool expectOverlap = false) {
    UpdateWindow(win.h);
    auto focus = GetFocus();
    auto target =
        std::find_if(win.buttons.begin(), win.buttons.end(), [id](auto& item) { return item.first == id; });
    verify(target != win.buttons.end() && win.hint(id));
    auto r = target->second;
    int x = lround((r.left + r.right) * win.dpi / 2), y = lround((r.top + r.bottom) * win.dpi / 2);
    SendMessage(win.h, WM_MOUSEMOVE, 0, MAKELPARAM(x, y));
    SendMessage(win.h, WM_TIMER, 45, 0);
    if (!win.tipWindow || !win.tipWindow->target)
        printf("tooltip id=%d hot=%d at=%d down=%d pane=%d visible=%d dpi=%f error=%lu\n", id, win.hot,
               win.at(win.mouse), win.down, int(bool(win.tipWindow)), IsWindowVisible(win.h), win.dpi,
               GetLastError());
    verify(win.tipWindow && win.tipWindow->target);
    auto handle = win.tipWindow->h;
    verify(IsWindowVisible(handle) && GetWindow(handle, GW_OWNER) == win.h && GetFocus() == focus);
    verify((GetWindowLong(handle, GWL_EXSTYLE) & WS_EX_NOACTIVATE) != 0);
    verify(SendMessage(handle, WM_NCHITTEST, 0, 0) == HTTRANSPARENT);
    verify(win.tipWindow->w >= textWidth(win.hint(id), 12, false) + 20 && win.tipWindow->v >= 31);
    // Repaint the input, as happens with each caret blink. It must not
    // clip the popup or steal it into the child window hierarchy.
    verify(win.edit && IsWindowVisible(win.edit) && !IsChild(win.h, handle));
    if (expectOverlap) {
        RECT tip{}, field{}, overlap{};
        verify(GetWindowRect(handle, &tip) && GetWindowRect(win.edit, &field));
        verify(IntersectRect(&overlap, &tip, &field) != FALSE);
    }
    RedrawWindow(win.edit, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
    verify(IsWindowVisible(handle) && GetFocus() == focus);
    SendMessage(win.h, WM_MOUSELEAVE, 0, 0);
    verify(!win.tipWindow && !IsWindow(handle));
    SendMessage(win.h, WM_TIMER, 45, 0);
    verify(!win.tipWindow);
}
// Exercise the production overlay on generated pixels, without capturing a desktop.
void checkOverlay() {
    auto wic = imaging();
    ComPtr<IWICBitmap> output;
    check(wic->CreateBitmap(900, 450, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &output));
    ComPtr<ID2D1Factory> f;
    check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, f.GetAddressOf()));
    ComPtr<ID2D1RenderTarget> target;
    check(f->CreateWicBitmapRenderTarget(
        output.Get(),
        RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                               PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96,
                               96),
        &target));
    Snip view;
    view.shot = std::make_shared<Pixels>(900, 450);
    for (UINT j = 0; j < 450; j++)
        for (UINT i = 0; i < 900; i++) {
            auto p = &view.shot->data[(j * 900 + i) * 4];
            p[0] = BYTE(228 - j / 4);
            p[1] = BYTE(185 - j / 3);
            p[2] = BYTE(160 - j / 3);
            p[3] = 255;
        }
    view.w = 900;
    view.v = 450;
    view.choosing = false;
    view.tool = 2;
    view.sizes[2] = 8;
    view.sel = box(86, 66, 728, 264);
    view.marks = {{1, {140, 120}, {345, 268}, 0xff495b, {}, 5},
                  {2, {557, 269}, {387, 174}, 0xff495b, {}, 8},
                  {3, {526, 114}, {}, 0xffffff, L"汽水盒子截图", 34}};
    for (auto pal : {night, day}) {
        view.pal = pal;
        view.buttons.clear();
        target->BeginDraw();
        Canvas g(target.Get());
        view.paint(g);
        check(target->EndDraw());
        for (auto [id, r] : view.buttons) {
            verify(view.at({(r.left + r.right) / 2, (r.top + r.bottom) / 2}) == id);
            verify(r.left >= view.bar.left && r.right <= view.bar.right && height(r) >= 32);
        }
        verify(view.buttons.size() == 17);
    }
    if (GetEnvironmentVariable(L"LITEBOX_RENDER_CHECK", nullptr, 0)) {
        Pixels p(900, 450);
        check(output->CopyPixels(nullptr, p.w * 4, UINT(p.data.size()), p.data.data()));
        saveFile(fs::current_path() / L"overlay-sample.png", png(p));
    }
    puts("light/dark offscreen overlay and button hits OK");
    // The last glyph of "MD 预览" has upper strokes. A trimmed ellipsis does not.
    target->BeginDraw();
    target->Clear(ColorF(night.bg));
    Canvas buttons(target.Get());
    int row = 0;
    for (float scale : {1.f, 1.5f, 1.75f, 2.f}) {
        target->SetTransform(Matrix3x2F::Scale(scale, scale) * Matrix3x2F::Translation(0, row * 80.f));
        view.button(buttons, 8, box(0, 0, 132, 36), Icon::Web, false, L"MD 预览", true);
        ++row;
    }
    target->SetTransform(Matrix3x2F::Identity());
    check(target->EndDraw());
    Pixels sample(270, 320);
    WICRect area{0, 0, 270, 320};
    check(output->CopyPixels(&area, sample.w * 4, UINT(sample.data.size()), sample.data.data()));
    if (GetEnvironmentVariable(L"LITEBOX_RENDER_CHECK", nullptr, 0))
        saveFile(fs::current_path() / L"preview-buttons.png", png(sample));
    row = 0;
    for (float scale : {1.f, 1.5f, 1.75f, 2.f}) {
        int strokes = 0;
        for (int y = int(11 * scale); y < 18 * scale; ++y)
            for (int x = int(94 * scale); x < 106 * scale; ++x)
                if (sample.data[((row * 80 + y) * sample.w + x) * 4 + 2] > 180)
                    ++strokes;
        verify(strokes > 3);
        ++row;
    }
    puts("Markdown preview button at 100/150/175/200 percent OK");
    // Render each path at normal and high DPI, checking coverage, centering and safe area.
    for (float scale : {1.f, 1.5f, 2.f}) {
        target->BeginDraw();
        target->Clear(ColorF(0xffffff));
        Canvas canvas(target.Get());
        for (UINT id = 1; id < Icon::Count; id++) {
            float x = 30.f + (id - 1) % 12 * 64.f, y = 30.f + (id - 1) / 12 * 64.f;
            canvas.glyph(id, box(x - 24, y - 24, 48, 48), 0x161c41, 20 * scale);
        }
        check(target->EndDraw());
        Pixels atlas(900, 450);
        check(output->CopyPixels(nullptr, atlas.w * 4, UINT(atlas.data.size()), atlas.data.data()));
        for (UINT id = 1; id < Icon::Count; id++) {
            int x = 30 + (id - 1) % 12 * 64, y = 30 + (id - 1) / 12 * 64;
            int left = 24, right = -24, top = 24, bottom = -24, ink = 0;
            for (int j = -24; j < 24; j++)
                for (int i = -24; i < 24; i++) {
                    if (atlas.data[((y + j) * atlas.w + x + i) * 4 + 2] >= 245)
                        continue;
                    left = std::min(left, i);
                    right = std::max(right, i);
                    top = std::min(top, j);
                    bottom = std::max(bottom, j);
                    ++ink;
                }
            int span = std::max(right - left + 1, bottom - top + 1);
            verify(ink > 18 * scale * scale && span >= 12 * scale && span <= 21 * scale + 1);
            verify(abs(left + right + 1) <= 3 * scale && abs(top + bottom + 1) <= 3 * scale);
        }
        if (scale == 2 && GetEnvironmentVariable(L"LITEBOX_RENDER_CHECK", nullptr, 0))
            saveFile(fs::current_path() / L"icons-sample.png", png(atlas));
    }
    printf("%u hand-drawn icons, coverage and alignment at 100/150/200 percent OK\n",
           unsigned(Icon::Count) - 1);
}
static wstring dialogPath;
static bool nativeSeen{};
static FILEOPENDIALOGOPTIONS expectedOptions{};
static int dialogTicks{};
static void CALLBACK driveDialog(HWND parent, UINT, UINT_PTR id, DWORD) {
    if (!activeFileDialog)
        return;
    if (++dialogTicks > 30) {
        KillTimer(parent, id);
        activeFileDialog->Close(HRESULT_FROM_WIN32(ERROR_CANCELLED));
        return;
    }
    HWND dialog = GetWindow(parent, GW_ENABLEDPOPUP);
    wchar_t name[32]{};
    GetClassName(dialog, name, 32);
    if (nativeSeen || !dialog || dialog == parent || GetWindow(dialog, GW_OWNER) != parent ||
        wcscmp(name, L"#32770") || !IsWindowVisible(dialog))
        return;
    FILEOPENDIALOGOPTIONS options{};
    auto required =
        expectedOptions | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR | FOS_DONTADDTORECENT;
    if (FAILED(activeFileDialog->GetOptions(&options)) || (options & required) != required)
        return;
    if (dialogPath.empty()) {
        nativeSeen = true;
        PostMessage(dialog, WM_COMMAND, IDCANCEL, 0);
    } else if (expectedOptions & FOS_PICKFOLDERS) {
        ComPtr<IShellItem> folder;
        PWSTR current{};
        if (FAILED(activeFileDialog->GetFolder(&folder)) ||
            FAILED(folder->GetDisplayName(SIGDN_FILESYSPATH, &current)))
            return;
        Finally release{[&] { CoTaskMemFree(current); }};
        if (_wcsicmp(current, dialogPath.c_str()))
            return;
        nativeSeen = true;
        PostMessage(dialog, WM_COMMAND, IDOK, 0);
    } else if (SUCCEEDED(activeFileDialog->SetFileName(dialogPath.c_str()))) {
        nativeSeen = true;
        PostMessage(dialog, WM_COMMAND, IDOK, 0);
    }
}
static void nativeDialogTest(Window& owner, const wstring& path, Job test,
                             FILEOPENDIALOGOPTIONS expected = FOS_OVERWRITEPROMPT | FOS_STRICTFILETYPES) {
    expectedOptions = expected;
    dialogPath = path;
    nativeSeen = false;
    dialogTicks = 0;
    verify(SetTimer(owner.h, 905, 100, driveDialog) != 0);
    Finally stop{[&] { KillTimer(owner.h, 905); }};
    test();
    verify(nativeSeen && !activeFileDialog && IsWindowEnabled(owner.h));
}
static void ctrl(HWND h, UINT key) {
    BYTE previous[256]{}, keys[256]{};
    verify(GetKeyboardState(previous) != 0);
    Finally restore{[&] { SetKeyboardState(previous); }};
    keys[VK_CONTROL] = 0x80;
    verify(SetKeyboardState(keys) != 0);
    SendMessage(h, WM_KEYDOWN, key, 0);
}
static void CALLBACK drivePanel(HWND parent, UINT, UINT_PTR id, DWORD) {
    auto panel = activePanel;
    if (!panel)
        return;
    auto child = GetWindow(panel, GW_CHILD);
    KillTimer(parent, id);
    wchar_t name[64]{};
    GetClassName(child ? child : panel, name, 64);
    if (wcscmp(name, L"LiteBox.UI")) {
        SendMessage(panel, WM_CLOSE, 0, 0);
        return;
    }
    if (id == 901) {
        SendMessage(panel, WM_KEYDOWN, VK_DOWN, 0);
        SendMessage(panel, WM_KEYDOWN, VK_DOWN, 0);
    } else if (id == 902)
        SendMessage(panel, WM_KEYDOWN, VK_TAB, 0);
    SendMessage(panel, WM_KEYDOWN, VK_RETURN, 0);
}
void checkBatchExtract() {
    auto root = fs::temp_directory_path() / (L"SodaBatch-" + to_wstring(GetCurrentProcessId()) +
                                            L"-" + to_wstring(GetTickCount64()));
    verify(fs::create_directory(root));
    Finally clean{[&] {
        pack::stop();
        std::error_code ec;
        fs::remove_all(root, ec);
    }};
    auto folder = root / L"输入" / L"示例 A";
    fs::create_directories(folder);
    saveFile(folder / L"inside.txt", Bytes{42});
    fs::create_directory(root / L"示例 A");
    auto progress = [](auto, auto) {};
    auto zip = pack::create({folder}, root / L"示例 A.zip", progress);
    auto seven = pack::create({folder}, root / L"示例 A.7z", progress);
    auto other = pack::create({folder / L"inside.txt"}, root / L"另一包.zip", progress);
    auto payload = zip.wstring() + L'\0' + seven.wstring() + L'\0' + other.wstring();
    COPYDATASTRUCT data{76, DWORD((payload.size() + 1) * sizeof(wchar_t)), payload.data()};
    verify(SendMessage(hub, WM_COPYDATA, 0, LPARAM(&data)) != 0);
    pump(100);
    for (int j = 0; j < 300 && pack::window.busy; ++j)
        pump(20);
    verify(!pack::window.busy && !IsWindowVisible(pack::window.h));
    verify(fs::is_empty(root / L"示例 A"));
    for (auto name : {L"示例 A (1)", L"示例 A (2)", L"另一包"})
        verify(fs::file_size(root / name / L"inside.txt") == 1);
    puts("Batch extraction forwarding, separate folders and duplicate root handling OK");
}
void exercise(bool loopback, bool batch) {
    Apartment com;
    registerUI();
    if (!loopback && !batch)
        checkOverlay();
    WNDCLASS wc{};
    wc.lpfnWndProc = host;
    wc.lpszClassName = hostClass;
    wc.hInstance = GetModuleHandle(nullptr);
    verify(RegisterClass(&wc) != 0);
    hub = CreateWindow(hostClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, GetModuleHandle(nullptr),
                       nullptr);
    verify(hub != nullptr);
    Finally cleanup{[] {
        shutdownModules();
        DestroyWindow(hub);
    }};
    if (batch)
        return checkBatchExtract();
    if (!loopback) {
        verify(!castTool);
        for (int n = 0; n < 3; n++) {
            bool painted = false;
            post([&] {
                auto panel = reinterpret_cast<Window*>(GetWindowLongPtr(activePanel, GWLP_USERDATA));
                painted = panel && panel->target && panel->fade == 1 && !castTool;
                if (activePanel)
                    SendMessage(activePanel, WM_KEYDOWN, VK_ESCAPE, 0);
            });
            menu();
            verify(painted && !activePanel && !castTool);
        }
        startupReader.finish();
        deliver();
        verify(!castTool);
        puts("Tray menu opens at full opacity without initializing casting OK");
    }
    {
        Cast test;
        Finally close{[&] {
            test.hide();
            test.worker.finish();
            test.discovery.finish();
            test.dispose();
            deliver();
        }};
        test.displays = fc::monitors();
        test.open(19, L"投屏窗口测试", 1000, 640);
        test.field(box(692, 143, 272, 28));
        ShowWindow(test.edit, SW_HIDE);
        verify(test.prefs.unattended && test.prefs.full && !test.prefs.strict);
        if (loopback) {
            WSADATA ws{};
            verify(WSAStartup(MAKEWORD(2, 2), &ws) == 0);
            Finally release{[&] {
                test.end();
                test.worker.finish();
                WSACleanup();
            }};
            test.begin();
            for (int i = 0; i < 100 && !test.state.active; i++)
                pump(20);
            verify(test.state.active);
            auto opt = test.options();
            opt.pattern = true;
            opt.sound = false;
            opt.quality = {640, 360, 30, 1500000};
            for (bool phone : {true, false}) {
                opt.legacy = phone;
                {
                    fc::Session tx(opt, "127.0.0.1", test.prefs);
                    for (int i = 0; i < 200 && !test.full; i++)
                        pump(25);
                    UpdateWindow(test.h);
                    verify(test.full && test.bitmap && test.state.image && !test.state.pending);
                    verify(test.state.link.find(phone ? L"兼容" : L"加密") != wstring::npos);
                    test.key(VK_ESCAPE);
                    verify(!test.full);
                }
                for (int i = 0; i < 160 && test.state.image; i++)
                    pump(25);
                verify(test.state.active && !test.state.image && !test.bitmap);
            }
            puts("FlashCast FC2 mobile and FC3 loopback, automatic fullscreen and disconnect OK");
            return;
        }
        test.state.image = std::make_shared<fc::Picture>(320, 180);
        UpdateWindow(test.h);
        verify(test.bitmap && test.target);
        press(test, 14);
        verify(test.full);
        test.key(VK_ESCAPE);
        verify(!test.full);
        test.end();
        test.sender = true;
        test.local = {"192.0.2.1", "192.0.2.2"};
        test.prefs.last = "127.0.0.1";
        for (auto ip : {"127.0.0.1", "192.0.2.1", "192.0.2.2", "192.0.2.3"})
            test.prefs.devices[ip] = {L"同名电脑", L"备注", true, true, true};
        test.redraw();
        UpdateWindow(test.h);
        verify(IsWindowVisible(test.edit));
        verify(test.rows == vector<std::string>{"192.0.2.3"});
        SetWindowText(test.edit, L"invalid");
        test.begin();
        verify(!test.live && !test.note.empty());
        test.hide();
        verify(!test.target && !test.bitmap && !test.state.image);
        puts("FlashCast UI, defaults, input validation and cleanup OK");
    }
    {
        for (float dpi : {1.f, 1.25f, 1.5f, 1.75f, 2.f})
            for (bool shell : {false, true})
                for (float px : {1100.f, 1366.f, 1920.f, 2560.f, 3840.f}) {
                    auto rect = box(0, 0, px / dpi, roundf(px * 9 / 16) / dpi);
                    auto view = gba::layout(rect, dpi, shell);
                    verify(view.shell == shell && view.zoom >= 1);
                    verify(fabsf(width(view.screen) * dpi - view.zoom * 240) < .01f &&
                           fabsf(height(view.screen) * dpi - view.zoom * 160) < .01f);
                    verify(fabsf(view.screen.left * dpi - roundf(view.screen.left * dpi)) < .01f &&
                           fabsf(view.screen.top * dpi - roundf(view.screen.top * dpi)) < .01f);
                    if (shell) {
                        gba::Scene scene{rect, view.screen, dpi};
                        auto lcd = scene.map({471, 222, 1198, 648});
                        verify(fabsf(lcd.left - view.screen.left) < .01f &&
                               fabsf(lcd.bottom - view.screen.bottom) < .01f);
                        for (int key = 0; key < 10; ++key) {
                            auto hitbox = scene.control(key);
                            verify(width(hitbox) > 0 && height(hitbox) > 0 &&
                                   (hitbox.right <= lcd.left || hitbox.left >= lcd.right));
                        }
                    }
                    if (shell)
                        verify(view.body.left * dpi >= -1 && view.body.top * dpi >= -1 &&
                               view.body.right * dpi <= px + 1 && view.body.bottom <= rect.bottom + 1);
                }
        auto& p = gba::player;
        auto dir = fs::current_path() / (L"gba-ui-" + to_wstring(GetCurrentProcessId()));
        verify(fs::create_directory(dir));
        Finally clean{[&] {
            stopGba();
            deliver();
            std::error_code ec;
            fs::remove_all(dir, ec);
        }};
        verify(gba::romFilename(L"/game.bin", L"") == L"game.gba");
        verify(gba::romFilename(L"/file", L"attachment; filename*=UTF-8''%E6%B5%8B%E8%AF%95%20A.gba") ==
               L"测试 A.gba");
        verify(gba::romFilename(L"/file", L"attachment; filename=../../escape.rom") == L"escape.gba");
        auto linkFile = dir / L"rom-url.bin";
        gba::rememberLink(linkFile, L"https://example.org/test.bin?q=1");
        verify(gba::lastLink(linkFile) == L"https://example.org/test.bin?q=1");
        gba::RomFetch download;
        download.path = dir / L"sample.gba";
        download.data = testCartridge();
        saveFile(download.path, Bytes{1});
        download.save(false);
        verify(download.phase == gba::RomFetch::Confirm && fs::file_size(download.path) == 1);
        download.save(true);
        verify(download.phase == gba::RomFetch::Complete &&
               fs::file_size(download.path) == download.data.size());
        wchar_t sampleUrl[2048]{};
        if (GetEnvironmentVariableW(L"LITEBOX_TEST_ROM_URL", sampleUrl, 2048)) {
            gba::RomFetch sample;
            sample.fetch(sampleUrl, dir / L"ROM", false);
            verify(sample.phase == gba::RomFetch::Complete && sample.path.extension() == L".gba");
            puts("GBA URL download OK");
        }
        p.root = dir;
        p.loadCaptureSettings();
        verify(p.keyStyle == 0 && p.recordEffects);
        saveFile(dir / L"capture.bin", {1, 0});
        p.loadCaptureSettings();
        verify(p.keyStyle == 0 && !p.recordEffects);
        gba::standalone = true;
        p.loadCaptureSettings();
        verify(p.keyStyle == 1 && !p.recordEffects);
        gba::standalone = false;
        saveFile(dir / L"capture.bin", {1, 1});
        showGba();
        UpdateWindow(p.h);
        verify(p.target && !p.session && !p.full);
        {
            auto lcd = gba::layout(box(18, 116, p.w - 36, p.v - 217), p.dpi, p.config.shell).screen;
            auto buttons = gba::startLayout(lcd).actions;
            int ids[] = {1, 30, 26, 29};
            for (int i = 0; i < 4; i++) {
                auto r = buttons[i];
                verify(p.at({(r.left + r.right) / 2, (r.top + r.bottom) / 2}) == ids[i]);
            }
        }
        for (float size : {160.f, 240.f, 320.f, 411.f, 480.f, 540.f, 720.f, 960.f}) {
            auto lcd = box(185, 87, size, size / 1.5f);
            auto start = gba::startLayout(lcd);
            verify(start.top >= lcd.top);
            for (int i = 0; i < 4; i++) {
                auto r = start.actions[i];
                verify(r.left >= lcd.left && r.top >= lcd.top && r.right <= lcd.right &&
                       r.bottom <= lcd.bottom);
                verify(width(r) > 60 && height(r) > 24);
                for (int j = 0; j < i; j++) {
                    auto prev = start.actions[j];
                    verify(prev.right < r.left || prev.bottom < r.top);
                }
            }
        }
        for (int optionCount : {3, 2}) {
            bool captured = false;
            post([&] {
                Finally dismiss{[] { SendMessage(activePanel, WM_KEYDOWN, VK_ESCAPE, 0); }};
                RECT owner{}, menu{}, visible{};
                MONITORINFO mi{sizeof(mi)};
                verify(GetMonitorInfo(MonitorFromWindow(p.h, MONITOR_DEFAULTTONEAREST), &mi));
                verify(GetWindowRect(p.h, &owner) && GetWindowRect(activePanel, &menu));
                verify(IntersectRect(&visible, &owner, &mi.rcWork));
                verify(std::abs(menu.left + menu.right - visible.left - visible.right) <= 2 &&
                       std::abs(menu.top + menu.bottom - visible.top - visible.bottom) <= 2);
                auto original = activePanel;
                SendMessage(hub, WM_HOTKEY, 2, MAKELPARAM(0, VK_F1));
                verify(snip.shot && snipOverlay == snip.h && IsWindowVisible(snip.h));
                SendMessage(original, WM_ACTIVATE, WA_INACTIVE, LPARAM(snip.h));
                auto panel = static_cast<Panel*>(
                    reinterpret_cast<Window*>(GetWindowLongPtr(original, GWLP_USERDATA)));
                verify(panel && !panel->finished);
                SendMessage(snip.h, WM_KEYDOWN, VK_ESCAPE, 0);
                verify(!snipOverlay && activePanel == original && !panel->finished);
                captured = capturedPanel == original;
            });
            vector<Option> choices{{1, L"我要直播"}, {2, L"创建房间"}, {3, L"加入房间"}};
            choices.resize(optionCount);
            verify(!popupMenu(p.h, choices, L"双人联机") && captured);
        }
        nativeDialogTest(p, L"", [&] { verify(gba::pick(p.h, false).empty()); }, FOS_FILEMUSTEXIST);
        nativeDialogTest(p, (dir / L"game").wstring(),
                         [&] { verify(gba::pick(p.h, true, true) == dir / L"game.sav"); });
        post([] {
            auto* panel = static_cast<gba::Mapping*>(
                reinterpret_cast<Window*>(GetWindowLongPtr(activePanel, GWLP_USERDATA)));
            if (!panel)
                return;
            panel->action(10);
            panel->action(10 + gba::boostButton);
            SendMessage(panel->h, WM_KEYDOWN, 'T', 0);
            panel->action(3);
            verify(panel->draft.keys[gba::boostButton] == '3');
            panel->action(10);
            SendMessage(panel->h, WM_KEYDOWN, 'K', 0);
            panel->action(10 + gba::boostButton);
            SendMessage(panel->h, WM_KEYDOWN, 'T', 0);
            panel->action(10 + gba::turboA);
            SendMessage(panel->h, WM_KEYDOWN, 'N', 0);
            panel->action(1);
        });
        press(p, 5);
        verify(p.config.keys[0] == 'K' && p.config.keys[gba::boostButton] == 'T' &&
               wstring(p.hint(3)).find(L"Shift+T") != wstring::npos);
        auto config = p.config;
        config.speed = 8;
        config.mute = true;
        p.preferences(config);
        auto rom = dir / L"test.gba";
        saveFile(rom, testCartridge());
        {
            auto original = p.h;
            gba::NetworkGame host(dir);
            host.rom = dir / L"host.gba";
            saveFile(host.rom, testCartridge());
            host.host = true;
            host.address = L"127.0.0.1";
            auto controls = std::make_shared<gba::GameControls>();
            controls->muted = true;
            host.start(p.h, controls);
            for (int i = 0; i < 120 && host.view().code.empty(); i++)
                pump(20);
            auto guest = std::make_unique<gba::NetworkGame>(dir);
            guest->rom = dir / L"guest.gba";
            fs::copy_file(rom, guest->rom);
            guest->address = host.view().code;
            verify(!guest->address.empty());
            p.enterRoom(std::move(guest));
            for (int i = 0; i < 150 && !p.frame && p.room; i++)
                pump(20);
            verify(p.room && p.roomView.paired && p.frame && p.frame->w == 240 && p.frame->h == 160 &&
                   p.h == original);
            SetForegroundWindow(p.h);
            pump(60);
            p.sync();
            SendMessage(p.h, WM_KEYDOWN, p.config.keys[0], 0);
            SendMessage(p.h, WM_KEYDOWN, p.config.keys[1], 0);
            verify(p.session->keys == 3);
            SendMessage(p.h, WM_KILLFOCUS, 0, 0);
            verify(!p.session->keys);
            auto before = p.frame;
            p.beginCapture();
            ShowWindow(p.h, SW_MINIMIZE);
            pump(400);
            verify(p.frame != before && p.room && IsIconic(original));
            ShowWindow(p.h, SW_RESTORE);
            p.stopCapture();
            for (int i = 0; i < 200 && p.recordingJob; i++)
                pump(20);
            verify(!p.recordingJob && p.room);
            bool clip = false;
            for (auto& entry : fs::directory_iterator(dir / L"guest"))
                if (entry.path().extension() == L".mp4" && entry.file_size() > 1024)
                    clip = true;
            verify(clip);
            p.action(6);
            verify(p.full && p.room);
            p.action(6);
            p.action(7);
            verify(!p.busy);
            SendMessage(p.h, WM_CLOSE, 0, 0);
            verify(p.leaving && p.room);
            SendMessage(p.h, WM_KEYDOWN, VK_ESCAPE, 0);
            verify(!p.leaving && p.room);
            p.action(31);
            p.action(33);
            for (int i = 0; i < 150 && p.room; i++)
                pump(20);
            verify(!p.room && !p.frame && !p.runInBackground && IsWindowVisible(original));
            puts("GBA main window LAN guest, mapped keys, background recording and exit OK");
        }
        openPath(rom.wstring(), 0);
        verify(!p.frame);
        showGba(rom);
        auto wait = [&] {
            for (int i = 0; p.busy && i < 100; i++)
                pump(12);
            UpdateWindow(p.h);
            verify(!p.busy && !p.error);
        };
        wait();
        verify(p.title == rom.filename().wstring());
        auto next = dir / L"中文 游戏.GBA";
        saveFile(next, testCartridge());
        auto payload = next.wstring();
        COPYDATASTRUCT data{71, DWORD((payload.size() + 1) * sizeof(wchar_t)), payload.data()};
        verify(SendMessage(hub, WM_COPYDATA, 0, LPARAM(&data)) != 0);
        deliver();
        verify(p.title == rom.filename().wstring());
        showGba(next);
        wait();
        verify(p.title == next.filename().wstring());
        {
            auto apk = dir / L"测试 安装包.APK";
            saveFile(apk, Bytes(256, 0));
            verify(!gba::openApk(next));
            int opened = 0;
            auto inspect = [&] {
                auto window = reinterpret_cast<Window*>(GetWindowLongPtr(activePanel, GWLP_USERDATA));
                auto panel = dynamic_cast<gba::RomPanel*>(window);
                verify(panel && panel->mode == 4 && panel->file == apk && !activeFileDialog);
                ++opened;
                panel->action(1);
            };
            post(inspect);
            openPath(apk.wstring(), 0);
            post(inspect);
            verify(gba::openApk(apk));
            verify(opened == 2);
            auto name = apk.wstring();
            COPYDATASTRUCT request{71, DWORD((name.size() + 1) * sizeof(wchar_t)), name.data()};
            verify(SendMessage(hub, WM_COPYDATA, 0, LPARAM(&request)) != 0);
            std::jthread dismiss([&] {
                Sleep(250);
                post(inspect);
            });
            deliver();
            dismiss.join();
            verify(opened == 3 && p.title == next.filename().wstring());
            puts("Standalone and toolbox APK forwarding works; toolbox ignores games");
        }
        {
            WSADATA ws{};
            verify(WSAStartup(MAKEWORD(2, 2), &ws) == 0);
            Finally cleanupSockets{[] { WSACleanup(); }};
            gba::RomPanel offer;
            offer.address = "127.0.0.1";
            offer.digest = p.digest;
            offer.file = next;
            if (GetEnvironmentVariableW(L"LITEBOX_TEST_SAVES", nullptr, 0)) {
                offer.mode = GetEnvironmentVariableW(L"LITEBOX_TEST_SAVES_ONLY", nullptr, 0) ? 3 : 2;
                auto seed = dir / L"中文 游戏";
                fs::create_directories(seed);
                auto source = dir / L"transfer.gba";
                saveFile(source, testCartridge());
                gba::Machine machine(source, dir);
                for (int i = 0; i < 10; i++)
                    machine.run(3);
                machine.snapshot(7);
                fs::copy_file(machine.savePath, seed / L"中文 游戏.sav",
                              fs::copy_options::overwrite_existing);
                fs::copy_file(machine.statePath(7), seed / L"中文 游戏.slot-7.state");
            }
            wchar_t apk[MAX_PATH]{};
            auto length = GetEnvironmentVariableW(L"LITEBOX_TEST_APK", apk, MAX_PATH);
            if (length && length < MAX_PATH &&
                GetEnvironmentVariableW(L"LITEBOX_TEST_ROM_QR", nullptr, 0)) {
                offer.file = apk;
                verify(offer.file.extension() == L".apk");
                offer.mode = 4;
            }
            std::jthread sender([&](std::stop_token t) { offer.serve(t); });
            for (int i = 0; i < 200 && offer.phase == gba::RomPanel::Preparing; ++i)
                pump(10);
            verify(offer.phase == gba::RomPanel::Ready);
            // Optional Android emulator integration. Serve only the test fixture or an explicitly selected
            // test APK over loopback.
            if (GetEnvironmentVariableW(L"LITEBOX_TEST_ROM_QR", nullptr, 0)) {
                auto code = offer.code;
                code.replace(code.find("127.0.0.1"), 9, "10.0.2.2");
                auto qr = qrcodegen::QrCode::encodeText(code.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
                int width = (qr.getSize() + 8) * 6;
                Pixels image(width, width);
                for (int y = 0; y < width; ++y)
                    for (int x = 0; x < width; ++x) {
                        auto pixel = image.data.data() + 4 * (y * width + x);
                        pixel[0] = pixel[1] = pixel[2] = qr.getModule(x / 6 - 4, y / 6 - 4) ? 0 : 255;
                        pixel[3] = 255;
                    }
                auto path = fs::temp_directory_path() /
                            (L"LiteBox-qr-" + to_wstring(GetCurrentProcessId()) + L".png");
                saveFile(path, png(image));
                Finally removeQr{[&] {
                    std::error_code ec;
                    fs::remove(path, ec);
                }};
                for (int i = 0; i < 1500 && offer.phase != gba::RomPanel::Sent; ++i)
                    pump(20);
            } else {
                auto slash = offer.code.find('/', 10);
                auto token = offer.code.substr(slash + 1, 32);
                verify(offer.code.ends_with(gba::hexCode(p.digest)));
                sockaddr_in addr{};
                addr.sin_family = AF_INET;
                addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                addr.sin_port = htons(u_short(std::stoi(offer.code.substr(offer.code.rfind(':') + 1))));
                auto client = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
                Finally closeClient{[&] { closesocket(client); }};
                verify(connect(client, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0);
                verify(send(client, token.data(), 32, 0) == 32);
                ULONG header[2]{};
                verify(recv(client, reinterpret_cast<char*>(header), 8, MSG_WAITALL) == 8);
                auto filename = next.filename().u8string();
                auto original = testCartridge();
                verify(ntohl(header[0]) == filename.size() && ntohl(header[1]) == original.size());
                std::u8string received(filename.size(), u8' ');
                Bytes payloadBytes(original.size());
                verify(recv(client, reinterpret_cast<char*>(received.data()), int(received.size()),
                            MSG_WAITALL) == int(filename.size()) &&
                       received == filename);
                verify(recv(client, reinterpret_cast<char*>(payloadBytes.data()), int(payloadBytes.size()),
                            MSG_WAITALL) == int(original.size()) &&
                       payloadBytes == original);
                verify(send(client, "\1", 1, 0) == 1);
                for (int i = 0; i < 100 && offer.phase == gba::RomPanel::Sending; ++i)
                    pump(10);
            }
            verify(offer.phase == gba::RomPanel::Sent);
            offer.event(WM_TIMER, 701, 0);
            verify(offer.finished);
            puts("GBA ROM loopback transfer OK");
        }
        verify(p.frame && p.texture && p.session && p.session->speed == 1);
        verify(p.shellTexture && p.shellImage);
        post([] {
            auto* panel = static_cast<gba::CaptureOptions*>(
                reinterpret_cast<Window*>(GetWindowLongPtr(activePanel, GWLP_USERDATA)));
            verify(panel && panel->keys == 0 && panel->effects && !panel->voice);
            verify(panel->scale == 4);
            for (int i : {0, 2, 1}) {
                panel->action(6 + i);
                verify(panel->scale == (1 << i));
            }
            panel->action(3);
            panel->action(4);
            for (int style : {1, 2, 0, 1}) {
                panel->action(5);
                verify(panel->keys == style);
            }
            verify(!panel->effects && panel->voice);
            panel->action(2);
        });
        press(p, 19);
        verify(!p.recordingJob);
        p.beginCapture();
        verify(p.recordingJob && p.session->capture.load() && p.recordingJob->keyStyle == 0);
        pump(120);
        verify(p.ink.tool == 22);
        for (int tool : {22, 20, 21}) {
            if (tool == 21) {
                p.fullscreen();
                pump(80);
            }
            if (tool != 22)
                press(p, tool);
            verify(p.ink.tool == tool);
            auto r = p.ink.area;
            dragTo(p, int((r.left + width(r) * .25f) * p.dpi), int((r.top + height(r) * .25f) * p.dpi),
                   int((r.left + width(r) * .75f) * p.dpi), int((r.top + height(r) * .75f) * p.dpi));
            auto marks = p.recordingJob->overlay.load();
            verify(marks && marks == p.ink.preview && !p.ink.dragging);
            auto red = [&](int x, int y) {
                auto offset = (y * marks->w + x) * 4;
                return marks->data[offset + 2] == 255 && marks->data[offset + 3] == 255;
            };
            verify(red(360, 240) == (tool != 20));
            verify(red(360, 120) == (tool == 20));
            pump(100);
            press(p, 23);
            verify(!p.ink.preview && !p.recordingJob->overlay.load());
        }
        p.fullscreen();
        pump(80);
        puts("GBA red pen, rectangle, fullscreen arrow and clear OK");
        press(p, 19);
        verify(!p.session->capture.load());
        for (int i = 0; i < 200 && p.recordingJob; ++i)
            pump(20);
        verify(!p.recordingJob && !p.error);
        int videos = 0;
        for (auto& entry : fs::directory_iterator(p.folder))
            if (entry.path().extension() == L".mp4" && entry.file_size() > 1024)
                ++videos;
        verify(videos == 1 && p.folder == dir / L"中文 游戏" && !gba::latestClip(next).empty() &&
               gba::latestClip(rom).empty());
        auto other = p.folder / L"中文 游戏-增强版-20991231-120000-123.mp4";
        saveFile(other, Bytes{1});
        saveFile(p.folder / (other.stem().wstring() + L".start.state"), Bytes{1});
        verify(gba::latestClip(next) != other);
        puts("GBA immediate recording, start state, stop and MP4 export OK");
        SendMessage(p.h, WM_KEYDOWN, VK_F3, 0);
        verify(p.config.filter == gba::Filter::Bilinear);
        SendMessage(p.h, WM_KEYDOWN, VK_F2, 0);
        verify(!p.config.shell && !p.shellTexture);
        p.action(14);
        verify(IsZoomed(p.h));
        p.action(14);
        verify(!IsZoomed(p.h));
        UpdateWindow(p.h);
        press(p, 6);
        UpdateWindow(p.h);
        verify(p.full && !p.sceneTexture && !p.config.shell);
        SendMessage(p.h, WM_KEYDOWN, VK_F2, 0);
        UpdateWindow(p.h);
        verify(p.full && p.sceneTexture && p.config.shell);
        SendMessage(p.h, WM_KEYDOWN, VK_F11, 0);
        verify(!p.full && !p.sceneTexture && p.config.shell);
        p.action(14);
        SendMessage(p.h, WM_KEYDOWN, VK_F11, 0);
        UpdateWindow(p.h);
        verify(p.full && p.sceneTexture);
        SendMessage(p.h, WM_KEYDOWN, VK_F2, 0);
        SendMessage(p.h, WM_KEYDOWN, VK_ESCAPE, 0);
        verify(!p.sceneTexture && !p.full && !p.config.shell && IsZoomed(p.h));
        p.action(14);
        auto channel = p.session;
        auto chord = [&](int key, int modifier = VK_SHIFT) {
            BYTE state[256]{};
            verify(GetKeyboardState(state));
            auto prev = state[modifier];
            state[modifier] = 128;
            verify(SetKeyboardState(state));
            SendMessage(p.h, WM_KEYDOWN, key, 0);
            SendMessage(p.h, WM_KEYDOWN, key, 1LL << 30);
            state[modifier] = prev;
            verify(SetKeyboardState(state));
            SendMessage(p.h, WM_KEYUP, key, 0);
        };
        channel->paused = false;
        SetEvent(channel->wake);
        verify(p.config.keys[gba::turboA] == 'N');
        SendMessage(p.h, WM_KEYDOWN, 'N', 0);
        verify(channel->rapid == 1);
        chord('I');
        verify(channel->rapid == 3 && p.rapidLocked == 2);
        SendMessage(p.h, WM_KEYUP, 'N', 0);
        verify(channel->rapid == 2);
        chord('I');
        verify(channel->rapid == 0);
        UpdateWindow(p.h);
        press(p, 17);
        verify(channel->rapid == 1);
        press(p, 17);
        verify(channel->rapid == 0);
        SendMessage(p.h, WM_KEYDOWN, 'K', 0);
        verify(channel->keys == 1);
        SendMessage(p.h, WM_KEYDOWN, VK_NUMPAD3, 0);
        SendMessage(p.h, WM_KEYDOWN, '3', 0);
        verify(channel->speed == 1);
        SendMessage(p.h, WM_KEYDOWN, 'T', 0);
        verify(channel->speed == 8);
        SendMessage(p.h, WM_KEYUP, 'T', 0);
        verify(channel->speed == 1);
        chord('T');
        verify(channel->speed == 8 && p.locked);
        chord('T');
        verify(channel->speed == 1 && !p.locked);
        // Exercise the actual standalone dispatch with an isolated ROM/save directory.
        gba::standalone = true;
        verify(gba::boostHint(p.config).find(L"Shift+") == wstring::npos);
        chord('T');
        verify(channel->speed == 1 && !p.locked);
        p.config.keys[gba::boostButton] = '3';
        SendMessage(p.h, WM_KEYDOWN, '3', 0);
        verify(channel->speed == 8 && p.boosting && !p.locked);
        SendMessage(p.h, WM_KEYUP, '3', 0);
        verify(channel->speed == 1 && !p.boosting && !p.locked);
        chord('3');
        wait();
        verify(p.slot == 3 && channel->speed == 1 && !p.locked &&
               p.status == L"槽位 3 已保存" &&
               fs::exists(p.folder / L"中文 游戏.slot-3.state"));
        chord('3', VK_CONTROL);
        wait();
        verify(p.slot == 3 && channel->speed == 1 && !p.locked &&
               p.status == L"槽位 3 已读取");
        p.config.keys[gba::boostButton] = 'T';
        p.slot = 1;
        gba::standalone = false;
        verify(p.config.index(VK_F5) < 0 && !p.busy);
        SendMessage(p.h, WM_KEYDOWN, VK_F5, 0);
        verify(!p.busy && channel->keys == 1);
        SendMessage(p.h, WM_KEYUP, VK_F5, 0);
        chord(VK_F6);
        wait();
        verify(channel->keys == 1 && !channel->paused && p.status == L"槽位 1 已保存");
        SendMessage(p.h, WM_KEYDOWN, VK_F6, 0);
        wait();
        verify(channel->keys == 1 && !channel->paused && p.status == L"槽位 1 已读取");
        SendMessage(p.h, WM_KEYDOWN, 'T', 0);
        SendMessage(p.h, WM_KEYDOWN, 'I', 0);
        SendMessage(p.h, WM_KILLFOCUS, 0, 0);
        verify(!p.rapidHeld && !channel->rapid);
        verify(channel->speed == 1 && channel->keys == 0);
        SendMessage(p.h, WM_KEYUP, 'K', 0);
        verify(channel->keys == 0);
        verify(!p.runInBackground && channel->paused);
        UpdateWindow(p.h);
        press(p, 27);
        verify(p.runInBackground);
        channel->keys = 1;
        SendMessage(p.h, WM_KILLFOCUS, 0, 0);
        verify(!channel->paused && !channel->keys);
        ShowWindow(p.h, SW_MINIMIZE);
        pump(80);
        auto backgroundFrame = p.frame;
        pump(160);
        verify(IsIconic(p.h) && !channel->paused && p.frame != backgroundFrame);
        ShowWindow(p.h, SW_RESTORE);
        pump(80);
        SendMessage(p.h, WM_KEYDOWN, VK_F11, 0);
        UpdateWindow(p.h);
        verify(p.full && !p.sceneTexture);
        SendMessage(p.h, WM_KEYDOWN, VK_ESCAPE, 0);
        verify(!p.full && !p.sceneTexture);
        SendMessage(p.h, WM_KEYDOWN, VK_PAUSE, 0);
        SendMessage(p.h, WM_KILLFOCUS, 0, 0);
        verify(p.paused && channel->paused);
        chord(VK_OEM_3);
        wait();
        verify(p.status == L"游戏已复位" && fs::exists(p.folder / L"中文 游戏.slot-1.state"));
        SendMessage(p.h, WM_KEYDOWN, VK_F6, 0);
        wait();
        fs::rename(p.folder / L"中文 游戏.slot-1.state", p.folder / L"中文 游戏.slot-7.state");
        p.request(gba::Op::Open, next);
        wait();
        verify(p.slot == 7 && p.status.find(L"自动读取") != wstring::npos);
        p.hide();
        verify(channel->quit && !p.session && !p.target && !p.frame && !p.texture);
        saveFile(p.captureSettings(), {2, 0});
        showGba();
        verify(p.keyStyle == 2 && !p.recordEffects);
        verify(p.runInBackground);
        p.action(27);
        verify(!p.runInBackground);
        verify(!p.rapidLocked && p.config.keys[gba::turboA] == 'N');
        verify(p.config.keys[gba::boostButton] == 'T' && p.config.speed == 8 && p.config.keys[0] == 'K' &&
               !p.config.shell && p.config.filter == gba::Filter::Bilinear);
        p.hide();
        puts(
            "GBA mapping, A/B turbo, boost, Shift+F6/F6, reset, F11 fullscreen and F2 shell, pause, native "
            "dialogs and "
            "cleanup OK");
    }
    {
        Downloader tool;
        tool.open(15, L"下载测试", 908, 626);
        UpdateWindow(tool.h);
        verify(tool.edit && tool.buttons.size() >= 4);
        tool.folder = fs::current_path();
        tool.lastFolder = tool.folder.parent_path();
        press(tool, 11);
        verify(openedFolder == tool.folder);
        SetWindowText(tool.edit, L"av-invalid");
        tool.change();
        verify(!KillTimer(tool.h, 70));
        SendMessage(tool.h, WM_TIMER, 70, 0);
        verify(tool.mode == Downloader::Idle && !tool.task);
        press(tool, 2);
        verify(tool.mode == Downloader::Reading && tool.task);
        auto pending = tool.task;
        SetWindowText(tool.edit, L"av1");
        tool.change();
        verify(*pending && tool.mode == Downloader::Idle && tool.info.list.items.empty());
        puts("Manual Bilibili parsing and edit cancellation OK");
        for (int i = 0; i < 814; ++i)
            tool.info.list.items.push_back({L"示例 " + to_wstring(i), L"av" + to_wstring(i + 1)});
        tool.filter();
        tool.info.title = L"示例";
        tool.info.video.push_back({{}, L"1080P", 1000, 0});
        tool.info.audio.push_back({{}, L"128 kbps", 200, 0});
        tool.info.cover = std::make_shared<Pixels>(16, 9);
        tool.redraw();
        UpdateWindow(tool.h);
        verify(tool.texture && tool.estimate() == 1200);
        press(tool, 6);
        verify(tool.mp3 && tool.estimate() == 200);
        int x = lround((tool.w - 31) * tool.dpi);
        dragTo(tool, x, lround(229 * tool.dpi), x, lround(449 * tool.dpi));
        verify(tool.first == 808);
        tool.key(VK_PRIOR);
        verify(tool.first == 802);
        tool.scrollBy(-814);
        UpdateWindow(tool.h);
        press(tool, 100);
        verify(tool.picks.selected.size() == 1);
        tool.toggle(4, true);
        verify(tool.picks.selected.size() == 5);
        SetWindowText(tool.search, L"813");
        UpdateWindow(tool.h);
        verify(tool.filtered.size() == 1 && tool.filtered.front() == 813);
        press(tool, 14);
        verify(tool.picks.selected.size() == 6);
        press(tool, 15);
        verify(tool.picks.selected.size() == 5);
        press(tool, 16);
        verify(tool.picks.selected.empty());
        press(tool, 100);
        tool.queue = tool.picks.ordered();
        tool.states.resize(1);
        tool.queueView = true;
        tool.progress(0, {bili::Stage::Complete, L"完成", 1, 1024});
        tool.finishBatch();
        UpdateWindow(tool.h);
        verify(tool.completed == 1 && tool.picks.selected.empty() && !IsWindowVisible(tool.search));
        press(tool, 11);
        verify(openedFolder == tool.lastFolder);
        press(tool, 12);
        press(tool, 11);
        verify(openedFolder == tool.folder);
        openedFolder.clear();
        tool.folder /= L"LiteBox.exe";
        press(tool, 11);
        verify(openedFolder.empty() && tool.status == L"目录不可用，请更改下载位置");
        puts("Explorer open verb, fixed folder, queue destination and invalid target OK");
        verify(!tool.queueView && IsWindowVisible(tool.search));
        tool.hide();
        verify(!tool.texture && !tool.target && !tool.info.cover);
        UsbWindow panel;
        verify(panel.source == LR"(E:\UFile)");
        panel.open(16, L"复制测试", 700, 538);
        panel.drives.resize(2);
        panel.detail.resize(2);
        panel.progress.resize(2);
        panel.drives[0].root = L"X:\\";
        panel.drives[1].root = L"Y:\\";
        UpdateWindow(panel.h);
        verify(!panel.mode && !panel.power);
        panel.key(VK_DOWN);
        panel.key(VK_SPACE);
        panel.key(VK_UP);
        panel.key(VK_SPACE);
        verify(panel.order == vector<int>({1, 0}));
        panel.key('A');
        verify(panel.order.empty());
        press(panel, 7);
        verify(panel.mode == 2);
        panel.seconds = 60;
        panel.key('C');
        verify(!panel.seconds);
        panel.hide();
        verify(!panel.mode && !panel.target);
        puts("download format and cleanup, USB selection order and countdown cancellation OK");
    }
    {
        auto& s = otp::shield;
        auto dir = fs::current_path() / (L"otp-ui-" + to_wstring(GetCurrentProcessId()));
        verify(fs::create_directory(dir));
        Finally done{[&] {
            stopOtp();
            std::error_code ec;
            fs::remove_all(dir, ec);
        }};
        s.path = dir / L"otp.dat";
        auto toggle = [] { SendMessage(hub, WM_HOTKEY, 6, MAKELPARAM(0, VK_F7)); };
        toggle();
        UpdateWindow(s.h);
        verify(IsWindowVisible(s.h) && !s.failed && s.items.empty() && s.edit);
        otp::Account token;
        token.name = L"演示";
        token.secret = L"JBSWY3DPEHPK3PXP";
        token.type = L"HOTP";
        bool maskOK = false;
        post([&] {
            auto* form = static_cast<otp::Form*>(
                reinterpret_cast<Window*>(GetWindowLongPtr(activePanel, GWLP_USERDATA)));
            if (!form)
                return;
            for (auto& f : form->fields)
                SetWindowText(f.handle, L"测试123456");
            maskOK = GetWindowTextLength(form->fields[0].handle) == 0;
            form->action(1);
        });
        wstring pwd;
        verify(otp::password(s.h, pwd, true) && maskOK && pwd == L"测试123456");
        bool checked = false;
        post([&] {
            auto* panel = static_cast<otp::ImportPreview*>(
                reinterpret_cast<Window*>(GetWindowLongPtr(activePanel, GWLP_USERDATA)));
            if (!panel)
                return;
            checked = panel->count == 2 && panel->conflicts == 1 && panel->strategy == 1;
            panel->action(101);
            checked = checked && panel->count == 1 && panel->conflicts == 0;
            panel->action(20);
        });
        s.importList({token, token});
        verify(checked && s.items.size() == 1);
        UpdateWindow(s.h);
        press(s, 1002);
        verify(s.items[0].counter == 1);
        press(s, 1001);
        verify(s.items[0].star);
        SetWindowText(s.edit, L"none");
        verify(s.matches.empty());
        SetWindowText(s.edit, L"演示");
        verify(s.matches.size() == 1);
        nativeDialogTest(s, L"", [&] { verify(otp::dialog(s.h).empty()); }, FOS_FILEMUSTEXIST);
        nativeDialogTest(s, (dir / L"test").wstring(),
                         [&] { verify(otp::dialog(s.h, 0) == dir / L"test.tsbk"); });
        toggle();
        verify(!IsWindowVisible(s.h) && !s.target && s.items.empty());
        toggle();
        UpdateWindow(s.h);
        verify(s.items.size() == 1 && s.items[0].counter == 1 && s.items[0].star);
        token.type = L"TOTP";
        token.digits = 8;
        s.items.assign(11, token);
        s.change();
        UpdateWindow(s.h);
        verify(s.maxOffset() == 0 && s.at({40, 181}) == 1001 && s.at({635, 181}) == 1003);
        verify(s.at({90, 181}) == 1000 && s.at({414, 181}) == 1000 && s.at({550, 551}) == 1100);
        s.items.resize(32, token);
        s.change();
        SendMessage(s.edit, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), 0);
        UpdateWindow(s.h);
        verify(s.offset == 3 && s.at({90, 181}) == 1030);
        int trackX = lround((s.w - 13) * s.dpi);
        dragTo(s, trackX, lround((s.thumb().top + 6) * s.dpi), trackX, lround(568 * s.dpi));
        verify(s.offset == 21 && s.grab < 0 && s.at({90, 551}) == 1310);
        verify(s.key(VK_PRIOR) && s.offset == 10);
        SetWindowText(s.edit, L"none");
        verify(s.offset == 0 && s.matches.empty());
        toggle();
        puts("F7 toggle, search, HOTP, encrypted storage and native backup dialogs OK");
    }
    // Register only on this non-interactive desktop, then release immediately.
    bool occupiedF7 = RegisterHotKey(hub, 87, MOD_NOREPEAT, VK_F7) != 0;
    bool reserved = RegisterHotKey(hub, 88, MOD_NOREPEAT, VK_F1) != 0;
    bool occupiedClear = RegisterHotKey(hub, 89, MOD_CONTROL | MOD_NOREPEAT, VK_F9) != 0;
    bindings::registerKeys();
    auto& f1 = bindings::actions[1].active;
    auto& clearKey = bindings::actions[4].active;
    auto& f7 = bindings::actions[5].active;
    verify(!f1 && !clearKey && !f7);
    if (occupiedF7)
        verify(UnregisterHotKey(hub, 87) != 0);
    if (occupiedClear)
        verify(UnregisterHotKey(hub, 89) != 0);
    if (reserved)
        verify(UnregisterHotKey(hub, 88) != 0);
    bindings::registerKeys();
    verify(!reserved || f1);
    verify(!occupiedF7 || f7);
    verify(!occupiedClear || clearKey);
    bindings::release();
    puts("hotkey conflict and retry OK");
    {
        auto dir = fs::temp_directory_path() / (L"LiteBoxKeyTest-" + to_wstring(GetCurrentProcessId()));
        verify(fs::create_directory(dir));
        Finally toolCleanup{[&] {
            bindings::stop();
            bindings::restoreDefaults();
            notes::stop();
            launcher::stop();
            programs::stop();
            std::error_code ec;
            fs::remove_all(dir, ec);
        }};
        bindings::show();
        auto& keys = bindings::editor;
        UpdateWindow(keys.h);
        verify(keys.target && keys.draft.size() == 26 && bindings::actions.back().command == 43);
        verify(keys.draft[6] == (bindings::Key{0, VK_F6}));
        keys.action(106);
        keys.record({0, VK_F9});
        verify(keys.recording == 6);
        keys.record({MOD_CONTROL | MOD_SHIFT, VK_F19});
        verify(keys.recording == -1);
        auto file = dir / L"bindings.txt";
        vector<bindings::Key> draft(keys.draft.size());
        draft[6] = keys.draft[6];
        verify(bindings::commit(draft, file).empty());
        draft[5] = draft[6];
        verify(!bindings::commit(draft, file).empty());
        draft[5] = {MOD_CONTROL | MOD_SHIFT, VK_F20};
        verify(RegisterHotKey(hub, 87, MOD_CONTROL | MOD_SHIFT, VK_F20) != 0);
        verify(!bindings::commit(draft, file).empty());
        verify(UnregisterHotKey(hub, 87) && bindings::actions[6].active);
        bindings::release();
        bindings::loadFile(file);
        verify(bindings::actions[6].key == draft[6] && !bindings::actions[5].key.code);
        keys.hide();
        bindings::restoreDefaults();
        int dispatched = 0;
        launcher::show([&](int id) { dispatched = id; }, false);
        auto& panel = launcher::panel;
        UpdateWindow(panel.h);
        verify(panel.visible.size() == 20 && panel.tiles.back().id == 32);
        for (int i = 0; i < 3; ++i) {
            verify(panel.tiles[panel.visible[16 + i]].id == 43 - i);
            verify(panel.at({100.f + 190.f * i, 565}) == 116 + i);
        }
        verify(panel.at({690, 565}) == 119 && panel.at({690, 90}) == 0);
        verify(panel.clipboardOptions().size() == 5);
        {
            std::atomic_bool cancel{false};
            verify(!diagnostics::portOf(L"0") && !diagnostics::portOf(L"65536") &&
                   !diagnostics::portOf(L"1-2") && diagnostics::portOf(L"65535") == 65535);
            auto replies = diagnostics::run(1, L"127.0.0.1", cancel);
            verify(replies.back().starts_with(L"收到 4 / 4"));
            WSADATA ws{};
            verify(WSAStartup(MAKEWORD(2, 2), &ws) == 0);
            Finally cleanup{[] { WSACleanup(); }};
            SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            verify(listener != INVALID_SOCKET);
            Finally closeListener{[&] { closesocket(listener); }};
            sockaddr_in address{};
            address.sin_family = AF_INET;
            address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            auto endpoint = reinterpret_cast<sockaddr*>(&address);
            int length = sizeof(address);
            verify(::bind(listener, endpoint, length) == 0 && listen(listener, 1) == 0 &&
                   getsockname(listener, endpoint, &length) == 0);
            auto port = to_wstring(ntohs(address.sin_port));
            auto table = diagnostics::run(3, port, cancel);
            verify(std::any_of(table.begin(), table.end(), [&](const wstring& row) {
                return row.ends_with(L"127.0.0.1") && row.find(to_wstring(GetCurrentProcessId())) != wstring::npos;
            }));
            verify(diagnostics::run(2, L"127.0.0.1:" + port, cancel).back().starts_with(L"连接成功"));
            showNetwork();
            auto& net = diagnostics::panel;
            UpdateWindow(net.h);
            net.action(2);
            UpdateWindow(net.h);
            verify(net.portEdit && fieldValue(*net.portField) == L"443");
            SetWindowTextW(net.edit, L"localhost:8080");
            net.splitEndpoint();
            verify(net.input() == L"localhost" && fieldValue(*net.portField) == L"8080");
            SetWindowTextW(net.portEdit, L"65536");
            net.start();
            verify(!net.busy && !net.rows.empty());
            SetWindowTextW(net.portEdit, port.c_str());
            net.action(1);
            verify(!IsWindowVisible(net.portEdit));
            net.action(2);
            UpdateWindow(net.h);
            verify(net.input() == L"localhost" && fieldValue(*net.portField) == port);
            net.hide();
            puts("Network diagnostics loopback and separate fields OK");
        }
        SetWindowTextW(panel.edit, L"mkv");
        verify(panel.visible.size() == 1 && panel.tiles[panel.visible.front()].id == 43);
        SetWindowTextW(panel.edit, L"HEVC");
        verify(panel.visible.size() == 1 && panel.tiles[panel.visible.front()].id == 43);
        SetWindowTextW(panel.edit, L"Telnet");
        verify(panel.visible.size() == 1 && panel.tiles[panel.visible.front()].id == 42);
        SetWindowTextW(panel.edit, L"APK");
        verify(panel.visible.size() == 1 && panel.tiles[panel.visible.front()].id == 41);
        SetWindowTextW(panel.edit, L"清空历史");
        verify(panel.visible.size() == 1 && panel.tiles[panel.visible.front()].id == 34);
        SetWindowTextW(panel.edit, L"分阶");
        verify(panel.visible.size() == 1 && panel.tiles[panel.visible.front()].id == 33);
        SetWindowTextW(panel.edit, L"");
        verify(Window::toggleShortcut(24) && !IsWindowVisible(panel.h));
        verify(Window::toggleShortcut(24) && IsWindowVisible(panel.h));
        verify(!Window::toggleShortcut(29));
        SetWindowTextW(panel.edit, L"软件卸载");
        verify(panel.visible.size() == 1 && panel.key(VK_RETURN));
        deliver();
        verify(dispatched == 23);
        launcher::show([&](int id) { dispatched = id; }, false);
        SetWindowTextW(panel.edit, L"Git");
        verify(panel.visible.size() == 2 && panel.tiles[panel.visible.back()].id == 44 && panel.key(VK_RETURN));
        deliver();
        verify(dispatched == 27);
        {
            tiers::show();
            auto& plot = tiers::chart;
            verify(plot.rows.size() == 9 && plot.rows.back().value == 1280 && plot.total == 2555);
            SetWindowTextW(plot.fields[1].handle, L"0.5");
            plot.action(2);
            verify(plot.fraction(0) == 1 && plot.fraction(8) == .06f);
            SetWindowTextW(plot.fields[2].handle, L"1.5");
            verify(plot.rows.empty() && !plot.error.empty());
            SetWindowTextW(plot.fields[2].handle, L"30");
            SetWindowTextW(plot.fields[1].handle, L"1");
            plot.key(VK_NEXT);
            verify(plot.rows.size() == 30 && plot.first > 0 && plot.fraction(2) == 1);
            SetWindowTextW(plot.fields[1].handle, L"1e100");
            verify(plot.rows.empty());
            plot.action(3);
            verify(plot.first == 0 && !plot.logMode && plot.total == 2555);
            verify(Window::toggleShortcut(33) && !IsWindowVisible(plot.h));
            tiers::stop();
            puts("Tier chart, validation, scale, paging, shortcut and clipboard search OK");
        }
        auto& rec = recording::recorder;
        verify(rec.opts.fps == 30 && rec.opts.mbps == 2 && rec.opts.dynamicFps && rec.opts.dynamicRate &&
               rec.opts.minutes == 300 && rec.opts.resolution == 720);
        rec.loaded = true;
        rec.opts.folder = dir;
        recording::control(28);
        UpdateWindow(rec.h);
        verify(rec.at({80, 486}) == 1 && rec.at({220, 298}) == 8 && rec.at({335, 298}) == 14 &&
               !rec.opts.microphone && !recording::active());
        verify(rec.at({80, 350}) == 12 && rec.at({330, 350}) == 13);
        recording::control(29);
        verify(rec.phase == recording::Phase::Countdown && IsIconic(rec.h));
        RECT center{};
        auto bounds = rec.display.bounds;
        verify(IsWindowVisible(rec.countdown.h) && GetWindowRect(rec.countdown.h, &center));
        verify(abs(center.left + center.right - bounds.left - bounds.right) <= 1 &&
               abs(center.top + center.bottom - bounds.top - bounds.bottom) <= 1);
        verify(rec.countdown.digit == 3);
        for (int i = 1; i <= 2; i++) {
            rec.started = GetTickCount64() - 1000 * i;
            SendMessage(rec.h, WM_TIMER, 81, 0);
            verify(rec.countdown.digit == 3 - i);
        }
        SendMessage(rec.h, WM_HOTKEY, 82, 0);
        verify(!recording::active() && !IsIconic(rec.h) && !IsWindowVisible(rec.countdown.h));
        recording::control(29);
        recording::control(30);
        verify(!recording::active() && !IsWindowVisible(rec.countdown.h));
        RECT strip{};
        verify(GetWindowRect(rec.edges[0].h, &strip) && strip.left == rec.display.bounds.left &&
               strip.top == rec.display.bounds.top);
        auto b = rec.display.bounds;
        rec.region = {b.left + 20, b.top + 30, b.left + 220, b.top + 170};
        rec.phase = recording::Phase::Recording;
        rec.started = GetTickCount64() - 5000;
        rec.indicators();
        verify(GetWindowRect(rec.edges[0].h, &strip) && strip.left == rec.region.left &&
               strip.right == rec.region.right && strip.top == rec.region.top);
        verify(IsWindowVisible(rec.badge.h) && rec.badge.time != L"00:00:00" &&
               !rec.badge.hintText.empty());
        auto& glow = rec.glow[0][0];
        RECT halo{};
        verify(GetWindowRect(glow.h, &halo) && halo.top < strip.top && halo.bottom > strip.bottom);
        glow.animate(0);
        auto dim = glow.opacity;
        glow.animate(1500);
        verify(glow.opacity > dim);
        glow.animate(3000);
        verify(glow.opacity == dim);
        for (auto layer : {rec.badge.h, rec.edges[0].h, glow.h, rec.glow[1][1].h}) {
            verify((GetWindowLongPtr(layer, GWL_EXSTYLE) & WS_EX_TRANSPARENT) != 0);
            verify(SendMessage(layer, WM_NCHITTEST, 0, 0) == HTTRANSPARENT);
            DWORD affinity{};
            verify(GetWindowDisplayAffinity(layer, &affinity) && affinity == WDA_EXCLUDEFROMCAPTURE);
        }
        rec.end();
        verify(!IsWindowVisible(rec.badge.h) && !IsWindowVisible(rec.edges[0].h) &&
               !IsWindowVisible(glow.h));
        rec.phase = recording::Phase::Idle;
        rec.hide();
        RECT picked{};
        rec.picker.begin({0, 0, 400, 300}, std::make_shared<Pixels>(400, 300),
                         [&](RECT result) { picked = result; });
        dragTo(rec.picker, 300, 210, 50, 20);
        verify(picked.left == 50 && picked.top == 20 && picked.right == 300 && picked.bottom == 210);
        recording::shutdown();
        gitbox::CleanupPanel cleanupPanel;
        cleanupPanel.action(3);
        verify(!cleanupPanel.finished && !cleanupPanel.acknowledged);
        cleanupPanel.action(1);
        verify(cleanupPanel.finished && cleanupPanel.result == 0);
        auto& gitView = gitbox::browser;
        gitView.loaded = true;
        showGit();
        UpdateWindow(gitView.h);
        verify(gitView.view == gitbox::View::Home);
        verifyMaximized(gitView.h);
        POINT caption{int(80 * gitView.dpi), int(24 * gitView.dpi)};
        ClientToScreen(gitView.h, &caption);
        verify(SendMessage(gitView.h, WM_NCHITTEST, 0, MAKELPARAM(caption.x, caption.y)) == HTCAPTION);
        SendMessage(gitView.h, WM_NCLBUTTONDBLCLK, HTCAPTION, 0);
        verify(!IsZoomed(gitView.h));
        SendMessage(gitView.h, WM_NCLBUTTONDBLCLK, HTCAPTION, 0);
        verifyMaximized(gitView.h);
        press(gitView, 903);
        verify(!IsZoomed(gitView.h));
        gitView.roots = {L"first", L"second"};
        gitView.action(8);
        gitView.redraw();
        UpdateWindow(gitView.h);
        verify(gitView.tab == 0 && gitView.at({190, 27}) == 1000 && gitView.at({340, 27}) == 1001 &&
               gitView.at({489, 27}) != 8);
        gitView.roots.resize(gitView.tabCapacity() + 1, L"extra");
        gitView.action(8);
        gitView.action(8);
        verify(gitView.tab == 1);
        gitView.action(7);
        verify(gitView.tab == 0);
        gitView.action(8);
        gitView.roots.resize(2);
        gitView.redraw();
        UpdateWindow(gitView.h);
        verify(gitView.tab == 0 && gitView.at({190, 27}) == 1000);
        gitView.roots.clear();
        press(gitView, 3);
        UpdateWindow(gitView.h);
        SetWindowTextW(gitView.edit, L"git@example.org:team/demo.git");
        verify(gitView.name && fieldValue(*gitView.nameField) == L"demo");
        gitView.switchTo(gitbox::View::Work);
        UpdateWindow(gitView.h);
        verify(!IsWindowVisible(gitView.name) && IsWindowVisible(gitView.edit));
        gitView.files = {
            {L"partial.txt", 'M', true}, {L"partial.txt", 'M', false}, {L"new.txt", '?', false}};
        gitView.stagedCount = 1;
        gitView.selected = 1;
        gitView.redraw();
        UpdateWindow(gitView.h);
        float upper = gitView.splitY() + 52, lower = upper + gitView.groupHeight();
        verify(gitView.at({245, upper}) == 10000 && gitView.at({245, lower}) == 10001);
        verify(gitView.at({gitView.mid() - 16, upper}) == -1 &&
               gitView.at({gitView.mid() - 16, lower}) == -2);
        verify(gitView.preferredFile(gitView.files, gitView.stagedCount, L"partial.txt", true) == 0 &&
               gitView.preferredFile(gitView.files, gitView.stagedCount, L"partial.txt", false) == 1 &&
               gitView.preferredFile(gitView.files, gitView.stagedCount, L"new.txt", true) == 2);
        SetWindowTextW(gitView.edit, L"测试提交");
        gitView.switchTo(gitbox::View::History);
        gitView.state.commits.push_back({L"abcdef123", L"2026-12-14", L"Test", L"main", L"测试提交"});
        gitView.state.branches.push_back({L"main", L"origin/main", true});
        verify(gitView.graphWidth() == 90);
        gitView.pageLanes[gitView.page + 1].resize(15);
        verify(gitView.graphWidth() == 186);
        gitView.pageLanes[gitView.page + 1].resize(19);
        verify(gitView.graphWidth() == 186);
        gitView.graph.push_back({14, true, {0, 1}, {0, 14}});
        gitView.info = {L"提交 abcdef123", L"作者 Test"};
        gitView.files = {{L"sample.cpp", 'M', false}};
        gitView.lines = {L"@@ -1 +1 @@", L"-old", L"+new"};
        gitView.numbers = gitbox::numberDiff(gitView.lines);
        UpdateWindow(gitView.h);
        verify(!IsWindowVisible(gitView.edit) && gitView.at({320, 164}) == 3000);
        verify(gitView.at({55, 290}) == 100 && gitView.at({245, gitView.listY() + 12}) == 10000);
        verify(gitView.at({gitView.w - 210, 82}) == 29);
        gitView.state.remoteBranches.push_back({L"origin/main"});
        gitView.redraw();
        UpdateWindow(gitView.h);
        verify(gitView.at({55, 290}) == 100 && gitView.at({55, gitView.remoteY() + 46}) == 500);
        verify(wstring(gitView.hint(500)) == L"origin/main");
        gitView.state.branches.resize(60);
        gitView.state.remoteBranches.resize(60);
        auto wheelBranch = [&](float y) {
            POINT point{lround(55 * gitView.dpi), lround(y * gitView.dpi)};
            ClientToScreen(gitView.h, &point);
            SendMessage(gitView.h, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA),
                        MAKELPARAM(point.x, point.y));
        };
        wheelBranch(gitView.remoteY() + 46);
        verify(gitView.remoteTop == 3 && gitView.branchTop == 0);
        wheelBranch(290);
        verify(gitView.branchTop == 3 && gitView.remoteTop == 3);
        gitView.state.branches.resize(1);
        gitView.state.remoteBranches.resize(1);
        auto dragPanel = [&](float x, float y, float dx, float dy) {
            float scale = gitView.dpi;
            dragTo(gitView, lround(x * scale), lround(y * scale), lround((x + dx) * scale),
                   lround((y + dy) * scale));
        };
        auto resetDivider = [&](float x, float y) {
            SendMessage(gitView.h, WM_LBUTTONDBLCLK, MK_LBUTTON,
                        MAKELPARAM(lround(x * gitView.dpi), lround(y * gitView.dpi)));
            UpdateWindow(gitView.h);
        };
        auto oldSide = gitView.sidebar();
        dragPanel(oldSide, 300, 70, 0);
        verify(gitView.sidebar() == std::min(oldSide + 70, std::max(170.f, gitView.w - 720)) ||
               std::abs(gitView.sidebar() - (oldSide + 70)) < 1);
        auto expanded = gitView.sidebar();
        dragPanel(expanded, gitView.v - 100, -18, 0);
        verify(gitView.sidebar() < expanded - 15);
        resetDivider(gitView.sidebar(), 300);
        verify(gitView.sidebar() == oldSide);
        if (gitView.availableRows() > 2) {
            float separator = gitView.remoteY() - 2;
            dragPanel(90, separator, 0, 58);
            verify(gitView.remoteY() > separator + 25 && gitView.localRows() < gitView.availableRows());
            resetDivider(90, gitView.remoteY() - 2);
            verify(gitView.remoteY() == separator + 2);
        }
        auto oldY = gitView.splitY(), oldX = gitView.mid();
        dragPanel(300, oldY, 0, -40);
        verify(gitView.splitY() < oldY - 30);
        dragPanel(oldX, gitView.splitY() + 30, 40, 0);
        verify(gitView.mid() > oldX + 30);
        auto oldList = gitView.listY();
        dragPanel(280, oldList - 2, 0, 38);
        verify(gitView.listY() > oldList + 25);
        gitView.switchTo(gitbox::View::Work);
        UpdateWindow(gitView.h);
        verify(gitView.input() == L"测试提交");
        gitView.hide();
        auto projects = dir / L"projects.txt";
        auto firstRepo = dir / L"first", lastRepo = dir / L"last";
        gitView.roots = {firstRepo, lastRepo};
        gitView.projectsFile = projects;
        gitView.saveProjects(projects);
        gitView.roots.clear();
        gitView.loadProjects(projects);
        verify(gitView.root == firstRepo && gitView.autoPullRoots.empty());
        gitView.autoPullRoots.insert(firstRepo);
        gitView.root = lastRepo;
        gitView.saveProjects(projects);
        gitView.autoPullRoots.clear();
        gitView.roots.clear();
        gitView.root.clear();
        gitView.loadProjects(projects);
        verify(gitView.root == lastRepo && gitView.roots.front() == firstRepo);
        verify(gitView.autoPullRoots.contains(firstRepo) && !gitView.autoPullRoots.contains(lastRepo));
        auto reopen = [&] {
            showGit();
            verifyMaximized(gitView.h);
            for (int i = 0; i < 220 && (gitView.busy || gitView.syncing()); ++i)
                pump(20);
            verify(!gitView.busy && !gitView.failed);
        };
        reopen();
        verify(gitView.view == gitbox::View::Home && gitView.roots.size() == 2);
        gitView.hide();
        if (!gitbox::executable().empty()) {
            gitView.git.run(dir, {L"init", firstRepo.wstring()});
            reopen();
            verify(gitView.view == gitbox::View::History && gitView.root == firstRepo);
            auto nested = firstRepo / L"子目录 test";
            fs::create_directories(nested);
            openPath(nested.wstring(), 8);
            for (int j = 0; j < 150 && gitView.busy; ++j)
                pump(20);
            verify(!gitView.busy && gitView.root == firstRepo && gitView.roots.size() == 2);
            auto source = dir / L"source";
            gitbox::Client setup;
            setup.run(dir, {L"init", L"-b", L"main", source.wstring()});
            setup.run(source, {L"-c", L"user.name=Test", L"-c", L"user.email=test@example.invalid",
                               L"commit", L"--allow-empty", L"-m", L"init"});
            setup.run(firstRepo, {L"remote", L"add", L"origin", source.wstring()});
            gitView.action(1);
            verify(gitView.view == gitbox::View::Home);
            gitView.hide();
            reopen();
            verify(gitView.view == gitbox::View::History && gitView.root == firstRepo);
            verify(gitView.networkErrors.empty() && !gitView.syncing() &&
                   gitView.state.remoteBranches.size() == 1);
            auto before = gitView.hash;
            verify(!before.empty());
            bool owned = false;
            auto checkPanel = [&] {
                owned = activePanel && GetWindow(activePanel, GW_OWNER) == gitView.h &&
                        !(GetWindowLongPtr(activePanel, GWL_EXSTYLE) & WS_EX_TOPMOST);
                SendMessage(activePanel, WM_KEYDOWN, VK_ESCAPE, 0);
            };
            post(checkPanel);
            gitView.action(26);
            verify(owned && !gitView.busy);
            owned = false;
            post(checkPanel);
            gitView.action(29);
            verify(owned && !gitView.busy);
            auto cache = gitView.settingsCache.at(firstRepo);
            for (int i = 0; i < 150 && cache->loading; ++i)
                pump(20);
            verify(cache->loaded && cache->items.size() == 2 && cache->viewer.expired());
            auto stamp = cache->loaded;
            post(checkPanel);
            gitView.action(29);
            verify(!cache->loading && cache->loaded == stamp);
            puts("Git title toggle, owned details and async settings cache OK");
            verify(gitView.syncButton(L"push") == 15);
            auto verifySyncLocked = [&](int expected) {
                UpdateWindow(gitView.h);
                auto active = gitView.transfer;
                verify(active && active->button == expected && gitView.at({350, 80}) != 14 && gitView.at({430, 80}) != 15 &&
                       gitView.at({500, 80}) != 13);
                gitView.action(13);
                gitView.action(14);
                gitView.fetchRemote();
                verify(gitView.transfer == active && !gitView.busy);
            };
            gitView.action(13);
            verifySyncLocked(13);
            verify(gitView.syncing() && !gitView.busy && gitView.hash == before &&
                   gitView.at({320, 164}) == 3000);
            verify(gitView.at({gitView.w - 50, gitView.v - 18}) == 98);
            gitView.action(3000);
            for (int i = 0; i < 220 && (gitView.busy || gitView.syncing()); ++i)
                pump(20);
            verify(!gitView.busy && !gitView.syncing() && gitView.hash == before);
            gitView.refresh();
            verify(gitView.hash == before && !gitView.graph.empty() && !gitView.info.empty());
            for (int i = 0; i < 220 && gitView.busy; ++i)
                pump(20);
            verify(!gitView.busy && gitView.hash == before);
            setup.run(firstRepo, {L"switch", L"-c", L"local", L"--track", L"origin/main"});
            setup.run(source, {L"-c", L"user.name=Test", L"-c", L"user.email=test@example.invalid",
                               L"commit", L"--allow-empty", L"-m", L"next"});
            UpdateWindow(gitView.h);
            verify(gitView.at({350, 80}) == 14 && gitView.at({500, 80}) == 13);
            gitView.action(14);
            verifySyncLocked(14);
            verify(gitView.syncing() && !gitView.busy && gitView.hash == before &&
                   gitView.state.commits.size() == 1);
            for (int i = 0; i < 220 && (gitView.busy || gitView.syncing()); ++i)
                pump(20);
            verify(!gitView.busy && !gitView.syncing() && gitView.networkErrors.empty() &&
                   gitView.state.commits.size() == 2 && gitView.hash == before &&
                   gitView.state.commits.front().title == L"next");
            setup.run(dir, {L"init", lastRepo.wstring()});
            setup.run(lastRepo, {L"remote", L"add", L"origin", source.wstring()});
            setup.run(source, {L"branch", L"second"});
            gitView.enter(lastRepo);
            for (int i = 0; i < 220 && (gitView.busy || gitView.syncing()); ++i)
                pump(20);
            verify(!gitView.busy && gitView.networkErrors.empty() && !gitView.syncing() &&
                   gitView.state.remoteBranches.size() == 2);
            auto advanceRemote = [&] {
                setup.run(source, {L"-c", L"user.name=Test", L"-c", L"user.email=test@example.invalid",
                                   L"commit", L"--allow-empty", L"-m", L"auto"});
                return setup.run(source, {L"rev-parse", L"HEAD"});
            };
            auto pushArgs = gitbox::pushBranch(L"local", L"origin", L"main");
            verify(gitbox::pushMatches(setup, firstRepo, pushArgs));
            int attempts = 0;
            std::atomic_bool cancelled = false;
            const wstring failure = L"fatal: Unable to persist credentials with the 'wincredman' credential store.";
            verify(gitbox::runTransfer({L"fetch"}, cancelled, [&](const gitbox::Args& args) {
                if (++attempts == 1)
                    throw failure;
                verify(args == gitbox::Args{L"-c", L"credential.interactive=false", L"fetch"});
            }));
            verify(attempts == 2);
            auto checkFailure = [&](const gitbox::Args& args, const wstring& reason, int expected) {
                attempts = 0;
                try {
                    gitbox::runTransfer(args, cancelled, [&](const auto&) {
                        ++attempts;
                        throw reason;
                    });
                    verify(false);
                } catch (const wstring& error) {
                    verify(error.contains(reason) && attempts == expected);
                }
            };
            checkFailure(pushArgs, failure, 1);
            checkFailure({L"pull"}, failure, 1);
            checkFailure({L"fetch"}, L"unreachable", 1);
            checkFailure({L"fetch"}, failure, 2);
            cancelled = true;
            checkFailure({L"fetch"}, failure, 1);
            auto tip = advanceRemote();
            verify(!gitbox::pushMatches(setup, firstRepo, pushArgs));
            gitView.enter(firstRepo);
            for (int i = 0; i < 220 && (gitView.busy || gitView.syncing()); ++i)
                pump(20);
            verify(!gitView.busy && !gitView.syncing() && gitView.networkErrors.empty() &&
                   setup.run(firstRepo, {L"rev-parse", L"HEAD"}) == tip);
            gitView.hide();
            tip = advanceRemote();
            reopen();
            verify(gitView.networkErrors.empty() && setup.run(firstRepo, {L"rev-parse", L"HEAD"}) == tip);
            gitView.hide();
        }
        stopGit();
        verify(notes::validUrl(L"https://example.org/test?q=1") && !notes::validUrl(L"file:///c:/test") &&
               !notes::validUrl(L"javascript:alert(1)") && !notes::supported(L"x.exe"));
        SYSTEMTIME stamp{2026, 12, 0, 18, 9, 8, 7, 0};
        auto savedMd = notes::writeMarkdown(dir, L"# 中文\r\n\r\n- 测试\n", stamp);
        auto otherMd = notes::writeMarkdown(dir, L"other", stamp);
        verify(savedMd.filename() == L"2026-12-18_09-08-07.md" &&
               otherMd.filename() == L"2026-12-18_09-08-07 (1).md");
        verify(notes::markdownText(savedMd.wstring(), true) == L"# 中文\r\n\r\n- 测试\n");
        verify(notes::Document::read(otherMd) == Bytes({'o', 't', 'h', 'e', 'r'}));
        {
            auto group = dir / L"同类文档";
            fs::create_directories(group / L"子目录");
            for (auto documentName : {L"1.md", L"2.MD", L"10.md", L"3.txt", L"4.markdown"})
                saveFile(group / documentName, Bytes{'#', ' ', 'X'});
            saveFile(group / L"子目录" / L"5.md", Bytes{'Y'});
            openPath((group / L"1.md").wstring(), 0);
            auto& editor = notes::editor;
            for (int i = 0; i < 100 && editor.siblings.empty(); ++i)
                pump(10);
            UpdateWindow(editor.h);
            verify(editor.siblings.size() == 3 && editor.position == 0);
            press(editor, 15);
            verify(editor.doc.path == group / L"2.MD" && editor.reading);
            press(editor, 15);
            verify(editor.doc.path == group / L"10.md" && editor.reading);
            press(editor, 15);
            verify(editor.doc.path == group / L"1.md" && editor.reading);
            press(editor, 14);
            verify(editor.doc.path == group / L"10.md" && editor.reading);
            editor.action(8);
            editor.send(EM_REPLACESEL, TRUE, LPARAM(L"keep"));
            post([] { SendMessage(activePanel, WM_KEYDOWN, VK_ESCAPE, 0); });
            editor.action(14);
            verify(editor.dirty && editor.doc.path == group / L"10.md" &&
                   editor.content().contains(L"keep"));
            editor.dirty = false;
            editor.load(group / L"3.txt");
            verify(editor.siblings.empty() && !editor.reading);
            puts("Document navigation, natural sort, wrap, preview and unsaved cancel OK");
        }
        auto notePath = dir / L"数学.MD";
        for (auto format : {notes::Utf8, notes::Bom, notes::Little, notes::Big, notes::Chinese}) {
            notes::Document d;
            d.encoding = format;
            d.newline = L"\n";
            auto bytes = d.encode(L"# 你好\r\r公式 $x^2$\rhttps://example.org/");
            saveFile(notePath, bytes);
            openPath(notePath.wstring(), 0);
            auto& pad = notes::editor;
            UpdateWindow(pad.h);
            verify(pad.doc.path == notePath && pad.doc.encoding == format && !pad.dirty && pad.reading);
            pad.action(8);
            verify(!pad.reading && !pad.dirty);
            verify(pad.content() == L"# 你好\r\r公式 $x^2$\rhttps://example.org/");
            verify(pad.save(false) && notes::Document::read(notePath) == bytes);
        }
        auto& pad = notes::editor;
        pump(60);
        verify(pad.at({pad.w - 210, 27}) == 13);
        bool batchMenu = false;
        post([&] {
            auto panel = reinterpret_cast<Window*>(GetWindowLongPtr(activePanel, GWLP_USERDATA));
            if (panel) {
                UpdateWindow(activePanel);
                batchMenu = panel->at({panel->w - 96, panel->v - 42}) == 1 &&
                            panel->at({panel->w - 256, panel->v - 42}) == 3;
                panel->action(2);
            }
        });
        pad.action(13);
        verify(batchMenu && !notes::applying && pad.doc.path == notePath);
        auto types = notes::editorTypes();
        verify(types.size() == 97);
        std::atomic_bool stopped{true};
        auto pending = notes::applyDefaults(types, stopped);
        verify(pending.size() <= types.size());
        puts("Default editor dialog, cancel and read-only effective association check OK");
        POINTL point{};
        pad.send(EM_POSFROMCHAR, WPARAM(&point), LPARAM(pad.content().find(L"example")));
        for (int ctrl : {0, int(MK_CONTROL)}) {
            LPARAM pos = MAKELPARAM(point.x + 2, point.y + 4);
            pad.send(WM_LBUTTONDOWN, MK_LBUTTON | ctrl, pos);
            pad.send(WM_LBUTTONUP, ctrl, pos);
            deliver();
            verify(ctrl ? openedUrl == L"https://example.org/" : openedUrl.empty());
        }
        verifyMaximized(pad.h);
        pad.action(11);
        verify(!IsZoomed(pad.h));
        pad.send(WM_MOUSEWHEEL, MAKEWPARAM(0, 120));
        verify(pad.zoom == 100);
        pad.send(WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, 120));
        int num{}, den{};
        pad.send(EM_GETZOOM, WPARAM(&num), LPARAM(&den));
        verify(num > 0 && num * 100 == den * 110);
        pad.send(WM_MOUSEWHEEL, MAKEWPARAM(MK_SHIFT, 120));
        verify(pad.zoom == 110);
        pad.send(WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, -120));
        verify(pad.zoom == 100);
        pad.action(9);
        pad.search(true);
        SetWindowTextW(pad.edit, L"公式");
        pad.next();
        CHARRANGE sel{};
        pad.send(EM_EXGETSEL, 0, LPARAM(&sel));
        verify(sel.cpMax - sel.cpMin == 2);
        verify(pad.excerpt() == L"公式");
        auto card = notes::renderText(pad.excerpt(), 100, day);
        auto imagePath = dir / L"分享.png";
        notes::output(pad.h, imagePath, *card);
        verify(decode(imagePath)->data == card->data);
        notes::output(pad.h, {}, *card);
        verify(sharedDib == dib(*card));
        verify(notes::renderText(wstring(1500, L'长'), 100, night)->h > 1000);
        pad.search(false);
        pad.send(EM_REPLACESEL, TRUE, LPARAM(L"未保存的公式"));
        verify(pad.dirty && pad.content().contains(L"未保存"));
        pad.action(5);
        verify(!pad.content().contains(L"未保存") && pad.save(false));
        wstring lines;
        for (int i = 0; i < 300; ++i)
            lines += L"测试长文滚动\r\n";
        verify(SetWindowTextW(pad.body, lines.c_str()));
        pump(80);
        pad.send(WM_VSCROLL, SB_TOP);
        POINT wheel{40, 40};
        ClientToScreen(pad.body, &wheel);
        pad.send(WM_MOUSEWHEEL, MAKEWPARAM(0, -120), MAKELPARAM(wheel.x, wheel.y));
        pump(150);
        printf("Editor scroll line %lld / %lld at zoom %d\n", pad.send(EM_GETFIRSTVISIBLELINE),
               pad.send(EM_GETLINECOUNT), pad.zoom);
        verify(pad.send(EM_GETFIRSTVISIBLELINE) > 0 && pad.zoom == 100);
        pad.dirty = false;
        pad.hide();
        puts("Editor work area maximize, wheel scrolling and Ctrl+wheel zoom OK");
        puts("Editor encoding roundtrip, wheel zoom, search and undo OK");
        auto msi = programs::parse(L"MsiExec.exe /I{12345678-1234-1234-1234-123456789ABC}");
        verify(msi.args == L"/x {12345678-1234-1234-1234-123456789ABC}");
        auto exe = programs::parse(LR"("C:\Example App\uninstall.exe" /remove)");
        verify(exe.exe == LR"(C:\Example App\uninstall.exe)" && exe.args == L"/remove");
        verify(programs::parse(L"cmd.exe /c test").exe.empty() &&
               programs::parse(L"relative.exe").exe.empty());
        programs::show();
        auto& page = programs::list;
        for (int i = 0; i < 250 && page.busy; i++)
            pump(20);
        verify(!page.busy);
        printf("Read-only desktop inventory: %zu entries\n", page.apps.size());
        page.apps.clear();
        programs::App a{HKEY_CURRENT_USER, 0, L"fixture", L"Alpha", L"测试出版者"};
        a.kb = 45;
        page.apps.push_back(a);
        a.name = L"Beta";
        a.kb = 64;
        page.apps.push_back(a);
        page.change();
        page.action(11);
        verify(page.visible.size() == 2 && page.visible.front() == 1 && page.total == 109);
        SetWindowTextW(page.edit, L"alpha");
        verify(page.visible.size() == 1 && page.total == 45);
        page.action(100);
        verify(page.selected == 0);
        {
            auto key = L"Software\\LiteBoxGitTest-" + to_wstring(GetCurrentProcessId());
            HKEY testRoot{};
            DWORD created{};
            verify(!RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS,
                                    nullptr, &testRoot, &created) && created == REG_CREATED_NEW_KEY);
            Finally cleanupGitMenu{[&] {
                RegCloseKey(testRoot);
                RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str());
            }};
            gitMenuService(true, testRoot);
            verify(gitMenuInstalled(testRoot));
            gitMenuService(false, testRoot);
            verify(!gitMenuInstalled(testRoot));
        }
        auto fixtureKey = L"Software\\LiteBoxUninstallTest-" + to_wstring(GetCurrentProcessId());
        HKEY fixture{};
        DWORD created{};
        verify(RegCreateKeyExW(HKEY_CURRENT_USER, fixtureKey.c_str(), 0, nullptr, REG_OPTION_VOLATILE,
                               KEY_ALL_ACCESS, nullptr, &fixture, &created) == 0 &&
               created == REG_CREATED_NEW_KEY);
        Finally removeFixture{[&] {
            RegCloseKey(fixture);
            RegDeleteKeyW(HKEY_CURRENT_USER, fixtureKey.c_str());
        }};
        auto put = [&](const wchar_t* field, wstring value) {
            verify(RegSetValueExW(fixture, field, 0, REG_SZ, (const BYTE*)value.c_str(),
                                  DWORD((value.size() + 1) * 2)) == 0);
        };
        auto filePath = dir / L"test uninstaller.exe";
        std::ofstream(filePath).close();
        put(L"DisplayName", L"Dummy App");
        put(L"UninstallString", L"\"" + filePath.wstring() + L"\" /remove");
        programs::App fixtureApp{HKEY_CURRENT_USER, 0, fixtureKey};
        verify(programs::read(fixtureApp));
        int requests = 0;
        auto mock = [&](const programs::Launch& request) {
            if (request.exe == filePath.wstring() && request.args == L"/remove")
                requests++;
        };
        auto accept = [] {
            SendMessage(activePanel, WM_KEYDOWN, VK_TAB, 0);
            SendMessage(activePanel, WM_KEYDOWN, VK_RETURN, 0);
        };
        post([] { SendMessage(activePanel, WM_KEYDOWN, VK_ESCAPE, 0); });
        page.uninstall(fixtureApp, mock);
        verify(!requests);
        post(accept);
        page.uninstall(fixtureApp, mock);
        verify(requests == 1);
        page.waiting = false;
        put(L"DisplayVersion", L"2.0");
        post(accept);
        page.uninstall(fixtureApp, mock);
        verify(requests == 1 && page.status.contains(L"变化"));
        page.hide();
        puts("Desktop uninstall cancel, mock request and stale record guard OK");
        puts("Launcher search, hotkey persistence/rollback, uninstall parsing, filters and sorting OK");
    }
    auto img = std::make_shared<Pixels>(900, 560);
    std::fill(img->data.begin(), img->data.end(), BYTE(255));
    store.open(L":memory:");
    store.put(L"第一行");
    store.put(L"第二行");
    store.put({}, img);
    auto toggle = [](int which) {
        SendMessage(hub, WM_HOTKEY, which, MAKELPARAM(0, which == 1 ? VK_F9 : VK_F8));
    };
    toggle(1);
    verify(IsWindowVisible(history.h) && !history.favorites);
    SetWindowText(history.edit, L"待取消的搜索");
    toggle(1);
    verify(!IsWindowVisible(history.h) && history.rows.empty());
    toggle(3);
    verify(IsWindowVisible(history.h) && history.favorites);
    auto original = history.dest;
    toggle(1);
    verify(!history.favorites && history.dest == original);
    toggle(3);
    toggle(3);
    verify(!IsWindowVisible(history.h));
    puts("F9 / F8 repeated toggle, switch and cancel OK");
    toggle(1);
    pump(300);
    verify(history.rows.size() == 3);
    for (int mode : {1, 2}) {
        theme = mode;
        history.setTheme();
        checkTooltip(history, 4);
        checkTooltip(history, 2);
        checkTooltip(history, 1);
    }
    // Reproduce the original clipping: a panel against the top edge forces
    // the hint down into the area repainted by the search field.
    RECT originalRect{};
    MONITORINFO display{sizeof(display)};
    verify(GetWindowRect(history.h, &originalRect) &&
           GetMonitorInfo(MonitorFromWindow(history.h, MONITOR_DEFAULTTONEAREST), &display));
    verify(SetWindowPos(history.h, nullptr, originalRect.left, display.rcWork.top, 0, 0,
                        SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
    checkTooltip(history, 4, true);
    verify(SetWindowPos(history.h, nullptr, originalRect.left, originalRect.top, 0, 0,
                        SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
    puts("history header tooltips survive field redraw, preserve focus and close on leave OK");
    SendMessage(history.edit, WM_KEYDOWN, VK_END, 0);
    verify(history.selected == 2);
    SendMessage(history.edit, WM_KEYDOWN, VK_PRIOR, 0);
    verify(history.selected == 0);
    verify(history.target && history.at({111, 175}) == 100);
    SendMessage(history.edit, WM_KEYDOWN, VK_DOWN, 0);
    verify(history.selected == 1);
    SetWindowText(history.edit, L"框选测试");
    SendMessage(history.edit, EM_SETSEL, 0, 2);
    SendMessage(history.edit, WM_CHAR, L'中', 1);
    verify(history.input() == L"中测试");
    SendMessage(history.edit, WM_KEYDOWN, VK_DELETE, 0);
    verify(history.input() == L"中试");
    SendMessage(history.edit, WM_KEYDOWN, VK_BACK, 0);
    verify(history.input() == L"试");
    SendMessage(history.edit, WM_UNDO, 0, 0);
    verify(history.input() == L"中试");
    SetWindowText(history.edit, L"第一");
    pump(250);
    verify(history.rows.size() == 1 && history.rows[0].title == L"第一行");
    press(history, 5);
    pump(220);
    verify(history.rows.size() == 3 && history.input().empty());
    SetWindowText(history.edit, L"第一");
    pump(240);
    press(history, 200000);
    pump(100);
    verify(history.rows[0].star);
    press(history, 3);
    pump(150);
    verify(history.favorites && history.rows.size() == 1);
    SendMessage(history.edit, WM_KEYDOWN, VK_F2, 0);
    SetWindowText(history.edit, L"收藏标题");
    SendMessage(history.edit, WM_KEYDOWN, VK_RETURN, 0);
    pump(150);
    verify(history.rows[0].label == L"收藏标题");
    press(history, 13);
    pump(120);
    verify(history.rows.empty());
    press(history, 11);
    pump(120);
    press(history, 100000);
    pump(120);
    verify(history.rows.empty());
    SendMessage(history.edit, WM_KEYDOWN, VK_ESCAPE, 0);
    verify(!IsWindowVisible(history.h) && !history.target);
    puts("history search/navigation/delete/escape OK");
    // This desktop shares the user's window station. Exercise only the local
    // half of the clear operation here. clipboard_checks owns a private station.
    toggle(1);
    SetWindowText(history.edit, L"第一");
    pump(230);
    verify(!history.rows.empty());
    clearing.includeHistory = true;
    clearing.system = ClearRequest::Result::Done;
    clearLocalHistory();
    pump(200);
    verify(IsWindowVisible(history.h) && history.rows.empty() && history.input().empty() &&
           !history.status.empty());
    toggle(1);
    puts("open history clears search, list and shows feedback OK");
    theme = 2;
    snip.create(L"test", WS_POPUP | WS_CLIPCHILDREN, WS_EX_TOOLWINDOW);
    snip.begin(img, 0, 0);
    pump(100);
    verify(snip.target && snip.pal.bg == night.bg);
    SendMessage(snip.h, WM_MOUSEMOVE, 0, MAKELPARAM(118, 135));
    verify(snip.choosing && hit(snip.sel, {118, 135}));
    dragTo(snip, 118, 135, 118, 135);
    verify(!snip.choosing);
    snip.action(5);
    UpdateWindow(snip.h);
    dragTo(snip, 780, 385, 45, 38);
    verify(!snip.choosing && snip.region().left == 45);
    dragTo(snip, 45, 38, 31, 29);
    verify(snip.region().left == 31 && snip.region().top == 29);
    dragTo(snip, 160, 29, 167, 37);
    verify(snip.region().left == 38 && snip.region().top == 37);
    verify(width(snip.bar) > 0 && snip.bar.right <= snip.w);
    dragTo(snip, 60, 70, 130, 125);
    verify(snip.marks.size() == 1);
    auto grow = []() { SendMessage(snip.h, WM_MOUSEWHEEL, MAKEWPARAM(0, 120), 0); };
    grow();
    verify(snip.marks.back().size == 4);
    press(snip, 2);
    press(snip, 12);
    dragTo(snip, 200, 100, 300, 190);
    verify(snip.marks.size() == 2 && snip.marks.back().kind == 2 && snip.color == 2);
    grow();
    verify(snip.marks.back().size == 4);
    press(snip, 3);
    dragTo(snip, 322, 92, 322, 92);
    verify(snip.typing);
    grow();
    verify(snip.draft.size == 24);
    SetWindowText(snip.edit, L"输入测试");
    checkTooltip(snip, 3);
    SendMessage(snip.edit, WM_KEYDOWN, VK_RETURN, 0);
    UpdateWindow(snip.h);
    verify(snip.marks.size() == 3 && !snip.typing && snip.textReady);
    dragTo(snip, 152, 235, 152, 235);
    verify(snip.typing && snip.shot && copies == 0);
    SendMessage(snip.edit, WM_KEYDOWN, VK_ESCAPE, 0);
    press(snip, 4);
    verify(snip.marks.size() == 2 && snip.redo.size() == 1);
    press(snip, 17);
    verify(snip.marks.size() == 3 && snip.redo.empty());
    ctrl(snip.h, '1');
    verify(snip.tool == 1 && !snip.textReady);
    ctrl(snip.h, '2');
    verify(snip.tool == 2);
    ctrl(snip.h, '4');
    verify(snip.tool == 3 && snip.textReady);
    dragTo(snip, 162, 195, 162, 195);
    verify(snip.typing);
    SetWindowText(snip.edit, L"可移动");
    dragTo(snip, 121, 158, 121, 158);
    verify(!snip.typing && snip.shot && snip.marks.size() == 4 && snip.marks.back().text == L"可移动" &&
           copies == 0);
    // The earlier text must remain editable below a newer layer.
    auto originalPoint = snip.marks[2].a;
    dragTo(snip, 330, 105, 384, 171);
    verify(snip.selectedText == 2 && snip.marks.size() == 4);
    auto shifted = snip.marks[2].a;
    verify(fabsf(shifted.x - originalPoint.x - 54 / snip.dpi) < .1f &&
           fabsf(shifted.y - originalPoint.y - 66 / snip.dpi) < .1f);
    ctrl(snip.h, 'Z');
    verify(snip.marks[2].a.x == originalPoint.x);
    ctrl(snip.h, 'Y');
    verify(snip.marks[2].a.x == shifted.x);
    dragTo(snip, 384, 171, 384, 171);
    SendMessage(snip.h, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(384, 171));
    SendMessage(snip.h, WM_LBUTTONUP, 0, MAKELPARAM(384, 171));
    verify(snip.typing && snip.input() == L"输入测试");
    SetWindowText(snip.edit, L"改字");
    ctrl(snip.edit, '2');
    verify(snip.tool == 2 && !snip.typing && snip.marks[2].text == L"改字" && snip.marks.size() == 4);
    ctrl(snip.h, 'Z');
    verify(snip.marks[2].text == L"输入测试");
    ctrl(snip.h, 'Y');
    verify(snip.marks[2].text == L"改字");
    dragTo(snip, 384, 171, 384, 171);
    SendMessage(snip.h, WM_KEYDOWN, VK_F2, 0);
    verify(snip.typing);
    SetWindowText(snip.edit, L"放弃修改");
    SendMessage(snip.edit, WM_KEYDOWN, VK_ESCAPE, 0);
    verify(!snip.typing && snip.shot && snip.marks[2].text == L"改字");
    dragTo(snip, 384, 171, 384, 171);
    SendMessage(snip.h, WM_KEYDOWN, VK_DELETE, 0);
    verify(snip.marks.size() == 3 && snip.marks[2].text == L"可移动");
    ctrl(snip.h, 'Z');
    verify(snip.marks[2].text == L"改字");
    ctrl(snip.h, 'Z');
    ctrl(snip.h, 'Z');
    ctrl(snip.h, 'Z');
    verify(snip.marks.size() == 3 && snip.marks[2].a.x == originalPoint.x && copies == 0);
    // A cancelled drag must not change the original or consume the redo stack.
    SendMessage(snip.h, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(330, 105));
    SendMessage(snip.h, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(850, 490));
    verify(snip.draft.a.x + snip.draft.extent <= snip.sel.right + .01f);
    verify(snip.draft.a.y + snip.draft.size * 1.5f <= snip.sel.bottom + .01f);
    SendMessage(snip.h, WM_KEYDOWN, VK_ESCAPE, 0);
    verify(snip.shot && !snip.drag && snip.marks[2].a.x == originalPoint.x && !snip.redo.empty());
    SendMessage(snip.h, WM_KEYDOWN, VK_F2, 0);
    verify(snip.typing);
    SetWindowText(snip.edit, L"文字修改");
    dragTo(snip, 10, 10, 10, 10);
    verify(!snip.typing && snip.marks.size() == 3 && snip.marks[2].text == L"文字修改" &&
           snip.redo.empty());
    ctrl(snip.h, 'Z');
    verify(snip.marks[2].text == L"输入测试");
    nativeDialogTest(snip, L"", [] { snip.action(6); });
    verify(snip.shot && !snip.modal && snip.marks.size() == 3 && copies == 0);
    puts("Ctrl+1/2/3, blur without copying, move, re-edit, undo, redo and native PNG cancellation OK");
    SendMessage(snip.h, WM_RBUTTONDOWN, 0, MAKELPARAM(41, 65));
    UpdateWindow(snip.h);
    verify(snip.marks.size() == 2);
    press(snip, 5);
    verify(snip.choosing && snip.marks.empty());
    dragTo(snip, 100, 80, 720, 360);
    ctrl(snip.h, '4');
    dragTo(snip, 185, 133, 185, 133);
    SetWindowText(snip.edit, L"提交");
    dragTo(snip, 141, 222, 141, 222);
    verify(snip.shot && !snip.typing && snip.marks.size() == 1 && copies == 0);
    ctrl(snip.h, '3');
    verify(snip.tool == 4);
    dragTo(snip, 145, 250, 145, 250);
    verify(snip.shot && copies == 0 && snip.marks.size() == 1);
    SendMessage(snip.h, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(145, 250));
    SendMessage(snip.h, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(180, 300));
    SendMessage(snip.h, WM_LBUTTONUP, 0, MAKELPARAM(220, 250));
    verify(snip.marks.size() == 2 && snip.marks.back().trail.size() == 2);
    ctrl(snip.h, 'Z');
    verify(snip.marks.size() == 1);
    ctrl(snip.h, 'Y');
    verify(snip.marks.size() == 2);
    ctrl(snip.h, '4');
    dragTo(snip, 145, 250, 145, 250);
    verify(snip.typing && copies == 0);
    SendMessage(snip.h, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(145, 250));
    verify(!snip.shot && copies == 1);
    snip.begin(img, 0, 0);
    SendMessage(hub, WM_HOTKEY, 2, MAKELPARAM(0, VK_F1));
    verify(!snip.shot);
    snip.begin(img, 0, 0);
    SendMessage(snip.h, WM_KEYDOWN, VK_ESCAPE, 0);
    verify(!snip.shot && !snip.texture);
    puts("selection/annotations/undo/reselect/cancel OK");
    auto path = fs::current_path() / (L"fixture-" + to_wstring(GetCurrentProcessId()));
    need(fs::create_directory(path));
    Finally cleanFiles{[&] {
        std::error_code ec;
        fs::remove_all(path, ec);
    }};
    auto bytes = png(*img);
    saveFile(path / L"2.png", bytes);
    saveFile(path / L"10.png", bytes);
    viewerShow((path / L"2.png").wstring());
    pump(350);
    verifyMaximized(viewer.h);
    viewer.action(32);
    verify(!IsZoomed(viewer.h));
    UpdateWindow(viewer.h);
    verify(viewer.pic && viewer.texture && viewer.siblings.size() == 2);
    verify(!(GetWindowLong(viewer.h, GWL_STYLE) & WS_CAPTION) && !GetMenu(viewer.h));
    POINT title{90, 20};
    ClientToScreen(viewer.h, &title);
    verify(SendMessage(viewer.h, WM_NCHITTEST, 0, MAKELPARAM(title.x, title.y)) == HTCAPTION);
    verify(SetTimer(hub, 901, 60, drivePanel) != 0);
    verify(popupMenu(viewer.h, {{3, L"上一个", Icon::Prev}, {}, {6, L"下一个", Icon::Next}}, L"菜单") == 6);
    verify(SetTimer(hub, 902, 60, drivePanel) != 0);
    verify(confirm(viewer.h, L"确认测试", L"继续"));
    verify(SetTimer(hub, 904, 60, drivePanel) != 0);
    verify(!confirm(viewer.h, L"默认取消", L"确定"));
    auto imagePath = (path / L"10.png").wstring();
    nativeDialogTest(
        viewer, imagePath, [&] { verify(openImage(viewer.h) == imagePath); }, FOS_FILEMUSTEXIST);
    nativeDialogTest(viewer, L"", [&] { verify(openImage(viewer.h).empty()); }, FOS_FILEMUSTEXIST);
    nativeDialogTest(
        viewer, path.wstring(), [&] { verify(openFolder(viewer.h, path) == path); }, FOS_PICKFOLDERS);
    nativeDialogTest(viewer, L"", [&] { verify(openFolder(viewer.h, path).empty()); }, FOS_PICKFOLDERS);
    for (bool audio : {false, true}) {
        auto base = path / L"媒体";
        auto expected = base;
        expected += audio ? L".mp3" : L".mp4";
        nativeDialogTest(viewer, base.wstring(),
                         [&] { verify(saveMediaAs(viewer.h, audio, L"视频") == expected); });
    }
    for (int fmt = 0; fmt < 3; ++fmt) {
        auto base = path / L"输出";
        auto expected = base;
        expected += fmt == 0 ? L".png" : fmt == 1 ? L".jpg" : L".bmp";
        nativeDialogTest(viewer, base.wstring(), [&] { verify(saveImageAs(viewer.h, fmt) == expected); });
    }
    verify(!activePanel && IsWindowEnabled(viewer.h));
    SendMessage(viewer.h, WM_NCLBUTTONDBLCLK, HTCAPTION, 0);
    verify(IsZoomed(viewer.h));
    SendMessage(viewer.h, WM_NCLBUTTONDBLCLK, HTCAPTION, 0);
    verify(!IsZoomed(viewer.h));
    UpdateWindow(viewer.h);
    puts("native image and folder pickers, cancel, PNG/JPEG/BMP and MP4/MP3 save paths OK");
    press(viewer, 8);
    verify(viewer.rotation == 1);
    RECT rect{};
    GetWindowRect(viewer.h, &rect);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfo(MonitorFromWindow(viewer.h, MONITOR_DEFAULTTONEAREST), &info);
    verify(abs(rect.left + rect.right - info.rcWork.left - info.rcWork.right) <= 2 &&
           abs(rect.top + rect.bottom - info.rcWork.top - info.rcWork.bottom) <= 2);
    press(viewer, 10);
    verify(viewer.exporting && viewer.outW == 560);
    checkTooltip(viewer, 14);
    puts("annotation and resize editor tooltips OK");
    SetWindowText(viewer.edit, L"280");
    verify(viewer.outH == 450);
    press(viewer, 16);
    verify(viewer.format == 1);
    press(viewer, 14);
    press(viewer, 13);
    SetWindowText(viewer.edit, L"200");
    verify(viewer.outW == 280 && viewer.outH == 200);
    nativeDialogTest(viewer, L"", [] { viewer.output(21); });
    verify(viewer.exporting && viewer.outW == 280 && viewer.outH == 200 && viewer.format == 1);
    viewer.saveCopy(path / L"export.jpg");
    pump(350);
    auto exported = decode(path / L"export.jpg");
    verify(exported->w == 280 && exported->h == 200 && !viewer.failed && !viewer.notice.empty());
    press(viewer, 11);
    verify(!viewer.exporting);
    puts("center and conversion panel OK");
    press(viewer, 7);
    verify(viewer.zoom == 1 && !viewer.fit);
    dragTo(viewer, 100, 180, 120, 200);
    verify(viewer.offset.x > 0);
    POINT focal{210, 230};
    ClientToScreen(viewer.h, &focal);
    SendMessage(viewer.h, WM_MOUSEWHEEL, MAKEWPARAM(0, 120), MAKELPARAM(focal.x, focal.y));
    verify(viewer.zoom > 1);
    SendMessage(viewer.h, WM_KEYDOWN, VK_SUBTRACT, 0);
    verify(viewer.zoom < 1);
    dragTo(viewer, 200, 200, 10000, 10000);
    verify(viewer.offset.x < viewer.w + 1000 && viewer.offset.y < viewer.v + 1000);
    SendMessage(viewer.h, WM_KEYDOWN, VK_RIGHT, 0);
    pump(300);
    verify(viewer.file.filename() == L"10.png");
    auto name = (path / L"2.png").wstring();
    auto bytesNeeded = sizeof(DROPFILES) + (name.size() + 2) * sizeof(wchar_t);
    auto mem = GlobalAlloc(GHND, bytesNeeded);
    verify(mem != nullptr);
    auto files = (DROPFILES*)GlobalLock(mem);
    files->pFiles = sizeof(DROPFILES);
    files->fWide = TRUE;
    memcpy(files + 1, name.c_str(), name.size() * 2);
    GlobalUnlock(mem);
    SendMessage(viewer.h, WM_DROPFILES, WPARAM(mem), 0);
    pump(250);
    verify(viewer.file.filename() == L"2.png");
    name = (path / L"10.png").wstring();
    COPYDATASTRUCT request{71, DWORD((name.size() + 1) * 2), name.data()};
    verify(SendMessage(hub, WM_COPYDATA, 0, LPARAM(&request)) != 0);
    pump(250);
    verify(viewer.file.filename() == L"10.png");
    puts("WM_DROPFILES and instance forwarding OK");
    SendMessage(viewer.h, WM_CLOSE, 0, 0);
    verify(!viewer.texture && !viewer.pic && !viewer.target);
    puts("viewer async load/rotate/scale/pan/natural order/close OK");
    Finally closePack{[] { pack::stop(); }};
    auto& ui = pack::window;
    auto sendPack = [&](int code, fs::path input) {
        auto arg = input.wstring();
        COPYDATASTRUCT data{ULONG_PTR(code), DWORD((arg.size() + 1) * 2), arg.data()};
        verify(SendMessage(hub, WM_COPYDATA, 0, LPARAM(&data)) != 0);
        pump(100);
        for (int j = 0; j < 100 && ui.busy; j++)
            pump(20);
        verify(!ui.busy && IsWindowVisible(ui.h) && ui.target);
    };
    openPath((path / L"fake.exe").wstring(), 0);
    openPath((path / L"fake.exe").wstring(), 4);
    verify(!IsWindowVisible(viewer.h) && !IsWindowVisible(ui.h));
    saveFile(path / L"汽水盒子 测试.exe", bytes);
    sendPack(74, path / L"汽水盒子 测试.exe");
    verify(!ui.browse() && ui.items.size() == 1 && ui.items.front().name == path / L"汽水盒子 测试.exe" &&
           ui.output == path / L"汽水盒子 测试.zip");
    auto mixed = (path / L"汽水盒子 测试.exe").wstring() + L'\0' + path.wstring();
    COPYDATASTRUCT multiple{74, DWORD((mixed.size() + 1) * 2), mixed.data()};
    verify(SendMessage(hub, WM_COPYDATA, 0, LPARAM(&multiple)) != 0);
    pump(100);
    verify(ui.items.size() == 2 && !ui.items[0].folder && ui.items[1].folder && ui.items[1].name == path);
    sendPack(74, path / L"2.png");
    ui.action(14);
    verify(ui.output.extension() == L".iso");
    ui.action(6);
    verify(!ui.browse() && ui.items.size() == 1);
    ui.add(path / L"10.png");
    ui.action(10);
    for (int j = 0; j < 100 && ui.busy; j++)
        pump(20);
    verify(!ui.busy && !IsWindowVisible(ui.h) && fs::exists(path / L"2.zip"));
    sendPack(71, path / L"2.zip");
    verify(ui.browse() && ui.items.size() == 2);
    ui.action(1000);
    ui.action(10);
    for (int j = 0; j < 100 && ui.busy; j++)
        pump(20);
    verify(!ui.busy && !IsWindowVisible(ui.h) && fs::exists(path / L"2" / L"2.png") &&
           !fs::exists(path / L"2" / L"10.png"));
    auto tree = path / L"目录 test";
    fs::create_directories(tree / L"子目录");
    saveFile(tree / L"子目录" / L"inside.png", bytes);
    auto zip = pack::create({tree, path / L"2.png"}, path / L"tree.zip", [](auto, auto) {});
    sendPack(75, zip);
    verify(ui.count() == 2 && ui.rows.front().folder);
    ui.navigate(ui.rows.front().name);
    verify(ui.count() == 1 && ui.rows.front().name.filename() == L"子目录");
    ui.start(false, {}, 0);
    for (int j = 0; j < 150 && ui.busy; ++j)
        pump(20);
    verify(ui.prepared && fs::exists(ui.prepared->path() / L"inside.png"));
    {
        check(OleInitialize(nullptr));
        Finally done{[] { OleUninitialize(); }};
        auto data = ui.prepared->shellData();
        FORMATETC fmt{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        STGMEDIUM medium{};
        verify(SUCCEEDED(data->GetData(&fmt, &medium)));
        Finally release{[&] { ReleaseStgMedium(&medium); }};
        wchar_t dropped[32768]{};
        verify(DragQueryFileW(HDROP(medium.hGlobal), 0, dropped, 32768) > 0 &&
               fs::equivalent(dropped, ui.prepared->path()));
    }
    auto temp = ui.prepared->dir;
    ui.action(15);
    verify(ui.folder.empty() && ui.count() == 2);
    ui.action(1000);
    verify(ui.checked.size() == ui.items.size() - 1);
    ui.action(16);
    for (int j = 0; j < 150 && ui.busy; ++j)
        pump(20);
    verify(!fs::exists(temp) && fs::exists(path / L"tree" / L"2.png") &&
           fs::exists(path / L"tree" / tree.filename() / L"子目录" / L"inside.png"));
    ui.source = zip;
    ui.items = {{L"a/b/c", 1, false}, {L"a/d", 2, false}};
    ui.navigate({});
    verify(ui.count() == 1 && ui.rows[0].members.size() == 2);
    ui.navigate(L"a");
    verify(ui.count() == 2 && ui.rows.front().folder);
    sendPack(76, path / L"missing.zip");
    verify(!ui.status.empty());
    ui.hide();
    puts("archive forwarding, list and selective extraction OK");
    Finally stopManager{[] { menus::stop(); }};
    menus::show();
    auto& manager = menus::manager;
    for (int i = 0; i < 200 && manager.loading; i++)
        pump(20);
    verify(!manager.loading);
    manager.catalog = {
        {HKEY_CURRENT_USER, L"", L"快捷方式 (.lnk)", L"安全卸载 · 应用宝", L"",
         L"AndrowsStoreContextMenuAppUninstall", false, false, false, true},
        {HKEY_LOCAL_MACHINE, L"fixture", L"目录空白处", L"Git Bash", L"", L"git.exe", false, false},
        {HKEY_CURRENT_USER,
         L"",
         L"2 种位置",
         L"Send",
         L"",
         L"PCApp",
         false,
         false,
         false,
         true,
         {L".zip", L".png"}},
        {HKEY_CURRENT_USER, L"", L"桌面", L"隐藏测试", L"", L"", false, true}};
    manager.change();
    UpdateWindow(manager.h);
    verify(manager.target && manager.at({52, 210}) == 1000 && manager.at({755, 210}) == 20000);
    manager.action(1000);
    verify(manager.rows.size() == 3 && manager.rows[0].selected);
    manager.action(12);
    auto firstLabel = manager.rows[0].label;
    manager.action(12);
    verify(manager.rows.back().label == firstLabel && manager.descending);
    SetWindowTextW(manager.edit, L"安全卸载 .LNK androws");
    verify(manager.rows.size() == 1 && manager.rows.front().modern && !manager.rows.front().selected);
    manager.action(11);
    manager.place = 2;
    manager.category = 1;
    manager.account = 1;
    manager.change();
    verify(manager.rows.size() == 1 && manager.rows.front().label.contains(L"应用宝"));
    manager.place = 6;
    manager.change();
    verify(manager.rows.size() == 1 && manager.rows.front().label == L"Send");
    manager.account = 2;
    manager.change();
    verify(manager.rows.empty());
    manager.action(11);
    manager.action(7);
    verify(manager.rows.size() == 1 && manager.rows.front().scope == L"目录空白处");
    manager.action(2);
    verify(manager.restore && manager.rows.size() == 1 && manager.rows.front().hidden);
    manager.action(11);
    puts("Menu search, location, type, account, sort, reset and selection safety OK");
    manager.hide();
    puts("context menu selection, details hit testing and restore tab OK");
}
// Opt-in compositor check. Read one pixel inside a generated opaque patch only.
int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--badge-probe") {
        try {
            Apartment com;
            registerUI();
            struct Patch final : Window {
                void paint(Canvas& g) override { g.fill(box(0, 0, w, v), 0x128ac3); }
            } patch;
            patch.create(L"test patch", WS_POPUP, WS_EX_TOOLWINDOW | WS_EX_TOPMOST);
            verify(SetWindowPos(patch.h, HWND_TOPMOST, 60, 60, 128, 96, SWP_NOACTIVATE | SWP_SHOWWINDOW) !=
                   FALSE);
            UpdateWindow(patch.h);
            auto matches = [&]() {
                DwmFlush();
                DwmFlush();
                verify(WindowFromPoint({100, 100}) == patch.h);
                auto pixel = screen({100, 100, 101, 101});
                return pixel->data[0] == 0xc3 && pixel->data[1] == 0x8a && pixel->data[2] == 0x12;
            };
            verify(matches());
            puts("synthetic background OK");
            recording::Indicator badge;
            badge.time = L"00:00:01";
            badge.place({60, 60, 188, 156});
            verify(matches());
            puts("badge excluded OK");
            verify(SetWindowDisplayAffinity(badge.h, WDA_NONE) != FALSE);
            verify(!matches());
            puts("negative control detects badge OK");
            badge.hide();
            recording::Indicator glow;
            glow.live = true;
            glow.halo = 1;
            glow.place({98, 97, 182, 105});
            glow.animate(1500);
            verify(matches());
            verify(SetWindowDisplayAffinity(glow.h, WDA_NONE) != FALSE);
            verify(!matches());
            glow.hide();
            recording::Indicator edge;
            edge.live = true;
            edge.place({98, 99, 182, 102});
            verify(matches());
            verify(SetWindowDisplayAffinity(edge.h, WDA_NONE) != FALSE);
            verify(!matches());
            auto gap = 100 + LONG(std::lround(12 * edge.dpi));
            edge.place({198 - gap, 99, 282 - gap, 102});
            verify(SetWindowDisplayAffinity(edge.h, WDA_NONE) != FALSE);
            verify(matches());
            puts("animated glow and dashes excluded, gaps transparent OK");
            return 0;
        } catch (const std::exception& e) {
            puts(e.what());
            return 1;
        } catch (...) {
            return 1;
        }
    }
    if (argc > 1 && std::string(argv[1]) == "--meeting") {
        try {
            Apartment com;
            registerUI();
            assist::Gesture gesture;
            verify(gesture.parse(L"1 65535 0") && gesture.parse(L"7 13 0") && gesture.parse(L"8 20013 0"));
            for (auto value : {L"-1 0 0", L"1 65536 0", L"7 91 0", L"8 0 0", L"8 55296 0", L"1 2 3 extra"})
                verify(!gesture.parse(value));
            auto folder = fs::temp_directory_path() /
                          (L"SodaMeetingTest-" + to_wstring(GetCurrentProcessId()) + L"-" +
                           to_wstring(GetTickCount64()));
            verify(fs::create_directory(folder));
            Finally clean{[&] {
                std::error_code ec;
                fs::remove_all(folder,ec);
            }};
            verify(SetEnvironmentVariableW(L"WEBVIEW2_USER_DATA_FOLDER",folder.c_str()));
            meeting.create(L"Meeting test",WS_POPUP|WS_CLIPCHILDREN,0);
            Finally dispose{[]{stopMeeting();}};
            SetWindowPos(meeting.h,nullptr,0,0,920,760,SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOZORDER);
            meeting.startBrowser();
            meeting.command(L"input 8 65 0");
            verify(!meeting.armed && !meeting.grant.active());
            for(int i=0;i<120 && !meeting.controller && !meeting.failed;i++)pump(100);
            verify(!meeting.failed && meeting.controller);
            ComPtr<ICoreWebView2> web;
            check(meeting.controller->get_CoreWebView2(&web));
            auto ready=std::make_shared<bool>(false);
            for(int i=0;i<50 && !*ready;i++){
                check(web->ExecuteScript(L"!!(window.isSecureContext && crypto.subtle && window.RTCPeerConnection && navigator.mediaDevices?.getDisplayMedia && document.getElementById('join') && document.getElementById('service') && document.getElementById('copyCode') && document.getElementById('qr') && !document.getElementById('share').hidden && document.querySelectorAll('nav button').length===3 && !document.getElementById('devices') && document.getElementById('hostPass') && document.getElementById('guestPass') && window.chrome.webview)",
                    Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                        [ready](HRESULT result,LPCWSTR json)->HRESULT {
                            if(SUCCEEDED(result)&&json&&!wcscmp(json,L"true"))*ready=true;
                            return S_OK;
                        }).Get()));
                pump(100);
            }
            verify(*ready);
            // Exercise the local WebView bridge without starting a connection or touching the clipboard.
            check(web->ExecuteScript(
                L"active={host:true,ticket:'0123456789abcdef0123456789abcdef'};"
                L"window.chrome.webview.postMessage('qr '+active.ticket)", nullptr));
            auto painted = std::make_shared<bool>(false);
            for (int i = 0; i < 40 && !*painted; ++i) {
                check(web->ExecuteScript(
                    L"!document.getElementById('qr').hidden && document.getElementById('qr').width>120",
                    Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                        [painted](HRESULT result, LPCWSTR json) -> HRESULT {
                            if (SUCCEEDED(result) && json && !wcscmp(json, L"true"))
                                *painted = true;
                            return S_OK;
                        }).Get()));
                pump(100);
            }
            verify(*painted);
            // Use a random test identity, never a user's saved remote.
            const auto device = to_wstring(GetTickCount64()) + to_wstring(GetCurrentProcessId());
            const auto id = wstring(32 - device.size(), L'0') + device;
            const auto path = dataDir() / (L"remote-" + id + L".bin");
            verify(!fs::exists(path));
            Finally forget{[&] { meeting.command(L"forget " + id); }};
            meeting.command(L"store: " + id + L" QA-password");
            verify(fs::is_regular_file(path));
            auto script = L"active=null;document.getElementById('code').value='" + id +
                          L"0123456789abcdef0123456789abcdef';document.getElementById('code').oninput()";
            check(web->ExecuteScript(script.c_str(), nullptr));
            auto recalled = std::make_shared<bool>(false);
            for (int i = 0; i < 40 && !*recalled; ++i) {
                check(web->ExecuteScript(
                    L"document.getElementById('guestPass').value==='QA-password'",
                    Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                        [recalled](HRESULT result, LPCWSTR json) -> HRESULT {
                            if (SUCCEEDED(result) && json && !wcscmp(json, L"true"))
                                *recalled = true;
                            return S_OK;
                        }).Get()));
                pump(100);
            }
            verify(*recalled);
            meeting.command(L"forget " + id);
            verify(!fs::exists(path));
            puts("Meeting: QR, WebRTC, default-deny input and DPAPI auto-fill OK");
            return 0;
        }catch(...){return 1;}
    }
    // The WebView2 browser process needs the normal desktop. Keep its host hidden.
    if (argc > 1 && std::string(argv[1]) == "--preview") {
        try {
            Apartment com;
            registerUI();
            auto& pad = notes::editor;
            pad.create(L"Preview test", WS_POPUP | WS_CLIPCHILDREN, 0);
            SetWindowPos(pad.h, nullptr, 0, 0, 2880, 1500, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOZORDER);
            pad.init();
            wstring article = L"# 未保存 $x^2$\r\r";
            for (int i = 0; i < 36; ++i)
                article += L"段落示例\r\r";
            auto folder =
                fs::temp_directory_path() / (L"LiteBoxPreview-" + to_wstring(GetCurrentProcessId()));
            verify(fs::create_directory(folder));
            Finally removeFiles{[&] {
                std::error_code ec;
                fs::remove_all(folder, ec);
            }};
            Finally cleanup{[] { notes::stop(); }};
            verify(SetEnvironmentVariableW(L"WEBVIEW2_USER_DATA_FOLDER", (folder / L"WebView2").c_str()));
            for (auto name : {L"one.mkd", L"two.MDOWN", L"plain.txt", L"math.markdown"}) {
                auto path = folder / name;
                saveFile(path, notes::Document{}.encode(article));
                pad.load(path);
                verify(pad.doc.path == path && !pad.dirty && pad.reading == (path.extension() != L".txt"));
            }
            using namespace notes::preview;
            auto& controller = editorView.controller;
            auto count = std::make_shared<bool>(false);
            for (int i = 0; i < 100 && pad.reading && !*count; ++i) {
                pump(60);
                if (!controller)
                    continue;
                ComPtr<ICoreWebView2> view;
                check(controller->get_CoreWebView2(&view));
                view->ExecuteScript(L"document.querySelectorAll('math').length===1 && "
                                    L"document.body.innerText.includes('未保存')",
                                    Microsoft::WRL::Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                                        [count](HRESULT hr, LPCWSTR result) -> HRESULT {
                                            if (SUCCEEDED(hr) && result && !wcscmp(result, L"true"))
                                                *count = true;
                                            return S_OK;
                                        })
                                        .Get());
            }
            verify(*count);
            auto exportPreview = [&] {
                auto result = std::make_shared<Bytes>();
                capture([result](Bytes data) { *result = std::move(data); });
                for (int i = 0; i < 80 && result->empty(); ++i)
                    pump(50);
                verify(!result->empty());
                auto snapshot = decode({}, result.get());
                printf("Preview PNG %u x %u\n", snapshot->w, snapshot->h);
                if (GetEnvironmentVariable(L"LITEBOX_RENDER_CHECK", nullptr, 0))
                    saveFile(fs::current_path() / L"preview-share.png", *result);
                verify(snapshot->w > 200 && snapshot->w < 800);
                return snapshot;
            };
            auto wide = exportPreview();
            verify(wide->h > 1200);
            SetWindowPos(pad.h, nullptr, 0, 0, 940, 650, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOZORDER);
            pump(150);
            auto normal = exportPreview();
            verify(normal->w == wide->w && normal->h == wide->h);
            // Heading and final paragraph both need visible ink, even when scrolled offscreen.
            for (auto& pic : {wide, normal}) {
                for (UINT y0 : {0u, pic->h - 180}) {
                    UINT left = pic->w, right = 0;
                    for (UINT y = y0; y < y0 + 180; ++y)
                        for (UINT x = 0; x < pic->w; ++x)
                            if (abs(int(pic->data[(y * pic->w + x) * 4 + 2]) - pic->data[2]) > 80) {
                                left = std::min(left, x);
                                right = std::max(right, x);
                            }
                    verify(left < right && left > 15 && right + 15 < pic->w);
                    if (!y0)
                        verify(abs(int(left + right) - int(pic->w)) < 24);
                }
            }
            auto quick = std::make_shared<Bytes>();
            auto& host = notes::shareHost;
            host.create(L"test", WS_POPUP, WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE);
            convert(host.h, L"0# 剪贴板\r\n\r\n~~~mermaid\r\nflowchart TD\r\nA[开始] --> B[结束]\r\n~~~",
                    [quick](Bytes data) { *quick = std::move(data); });
            for (int i = 0; i < 160 && quick->empty(); ++i)
                pump(50);
            verify(!quick->empty() && decode({}, quick.get())->h < wide->h);
            verify(quickView.diagramsRequested);
            ComPtr<ICoreWebView2> diagramView;
            check(quickView.controller->get_CoreWebView2(&diagramView));
            auto rendered = std::make_shared<bool>(false);
            check(diagramView->ExecuteScript(L"document.querySelector('.diagram img')?.naturalWidth > 0",
                Microsoft::WRL::Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                    [rendered](HRESULT hr, LPCWSTR value) -> HRESULT {
                        *rendered = SUCCEEDED(hr) && value && !wcscmp(value, L"true");
                        return S_OK;
                    }).Get()));
            for (int i=0; i<40 && !*rendered; ++i) pump(50);
            verify(*rendered);
            verify(!IsWindowVisible(host.h) && pad.reading && !pad.dirty && controller);
            cancelConversion();
            verify(exportPreview()->h == wide->h);
            const auto generationBefore = editorView.generation;
            auto originalView = controller;
            saveFile(folder / L"next.md", notes::Document{}.encode(L"# 下一篇"));
            pad.load(folder / L"next.md");
            verify(pad.reading && controller.Get() == originalView.Get() &&
                   editorView.generation == generationBefore &&
                   !(GetWindowLongW(pad.body, GWL_STYLE) & WS_VISIBLE));
            verify(exportPreview()->h < 1200);
            puts("Markdown switch reuses WebView and keeps source hidden OK");
            pad.action(8);
            verify(!pad.reading && !pad.dirty);
            pad.load({}, &article);
            verify(pad.reading && pad.dirty && pad.doc.path.empty() && pad.content() == article);
            pad.action(8);
            pad.send(EM_REPLACESEL, TRUE, LPARAM(L"编辑"));
            pad.toggle(true);
            verify(pad.reading && pad.dirty);
            pad.toggle(false);
            puts("Markdown automatic preview, plain text editing and manual toggle OK");
            puts("WebView2 hidden conversion and independent editor preview OK");
            return 0;
        } catch (...) {
            return 1;
        }
    }
    auto desk = CreateDesktop((L"LiteBoxTest" + to_wstring(GetCurrentProcessId())).c_str(), nullptr,
                              nullptr, 0, GENERIC_ALL, nullptr);
    if (!desk || !SetThreadDesktop(desk)) {
        puts("isolated desktop unavailable");
        return 77;
    }
    try {
        exercise(argc > 1 && std::string(argv[1]) == "--cast-loopback",
                 argc > 1 && std::string(argv[1]) == "--batch-extract");
        return 0;
    } catch (std::exception& e) {
        printf("%s\n", e.what());
        return 1;
    }
}
