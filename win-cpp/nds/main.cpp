#include "soda.h"
#include "gba.h"
#include <shlobj.h>
extern fs::path dataDir();
extern const wchar_t* panelBrand;
namespace soda {
int launch(int argc, LPWSTR* argv);
static LRESULT CALLBACK dispatch(HWND hwnd, UINT msg, WPARAM a, LPARAM b) {
    if (msg == ready) {
        deliver();
        return 0;
    }
    return DefWindowProc(hwnd, msg, a, b);
}
static fs::path known(REFKNOWNFOLDERID id) {
    PWSTR path{};
    check(SHGetKnownFolderPath(id, 0, nullptr, &path));
    Finally done{[&] { CoTaskMemFree(path); }};
    return path;
}
static void loadSystems() {
    auto b = resource(201);
    std::istringstream in(string((const char*)b.data(), b.size()));
    string row;
    while (std::getline(in, row)) {
        if (!row.empty() && row.back() == '\r')
            row.pop_back();
        if (row.empty())
            continue;
        std::wistringstream fields(wide(row));
        System c;
        std::getline(fields, c.id, L'|');
        std::getline(fields, c.title, L'|');
        std::getline(fields, c.core, L'|');
        std::getline(fields, c.formats);
        require(!c.formats.empty());
        systems.push_back(c);
    }
    require(systems.size() == 1 && systems.front().id == L"nds");
}
#ifdef SODA_CHECKS
void checkControlProfiles();

static int diagnostics(int argc, LPWSTR* argv) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    data = dir(fs::temp_directory_path() / L"SodaTests" / unique());
    library = data / L"library";
    std::ofstream log(L"soda-test.log", std::ios::app);
    log << utf8(argv[1]) << " " << utf8(data.wstring()) << std::endl;
    try {
        Task t;
        auto command = wstring(argv[1]);
        auto get = [](wstring id) {
            for (auto c : systems)
                if (c.id == id)
                    return c;
            throw wstring(L"未知平台");
        };
        if (command == L"--check") {
            checkControlProfiles();
            // Round-trip a synthetic ROM and SRAM through the production ZIP writer and reader.
            auto ctest = get(L"nds");
            auto fixture = data / L"fixture.nds";
            Bytes rom(32768, 0xea), ram(8192, 0x5a);
            for (int offset : {32, 48}) {
                DWORD pos = 512, size = 4096;
                memcpy(rom.data() + offset, &pos, 4);
                memcpy(rom.data() + offset + 12, &size, 4);
            }
            write(fixture, rom);
            auto battery = dir(data / ctest.id / L"saves") / L"fixture.srm";
            write(battery, ram);
            bundle(t, ctest, fixture);
            auto archive = fs::directory_iterator(ctest.zip().folder())->path();
            require(fs::remove(battery));
            install(t, ctest, archive, {}, {});
            require(read(battery, 8192) == ram && read(ctest.folder() / fixture.filename(), 32768) == rom,
                    L"ZIP 往返失败");
            require(!safe(L"..") && !safe(L"CON.txt") && !safe(L"C:\\a") && safe(L"测试.nds"));
            require(get(L"nds").accepts(L"游戏.NDS") && !get(L"nds").accepts(L"游戏.gba"));
            auto p = data / L"测试.nds";
            remember(p, L"https://example.com/sample.zip");
            require(original(p) == L"https://example.com/sample.zip");
            renameGame(p, L"自定义");
            require(alias(p) == L"自定义");
            for (auto& c : systems) {
                log << utf8(c.id) << std::endl;
                play(t, c, {}, -1);
            }
        } else if (command == L"--host-test") {
            t.rate = 44100;
            host(t, get(L"nds"), L"127.0.0.1", 12345678);
            Finally close{[&] { t.closeRoom(); }};
            auto deadline = GetTickCount64() + 30000;
            bool pressed = false, announced = false;
            while (t.hosting && GetTickCount64() < deadline) {
                auto image = std::make_shared<Pixels>(256, 224);
                for (size_t i = 0; i < image->data.size(); i += 4)
                    image->data[i + 1] = image->data[i + 3] = 255;
                {
                    std::lock_guard lock(t.mutex);
                    if (!announced && !t.invitation.empty()) {
                        log << "TEST " << utf8(t.invitation) << std::endl;
                        announced = true;
                    }
                    t.samples.assign(2940, 255);
                    t.raw = image;
                    t.rotation = 1;
                }
                pressed |= t.pad2 == 0x201;
                Sleep(16);
            }
            require(pressed, L"未收到第二手柄输入");
        } else if (command == L"--record" && argc >= 4) {
            t.recording = true;
            t.showInputs = true;
            t.setEffect(int(gba::Filter::Scale2));
            play(t, get(argv[2]), argv[3], argc > 4 ? _wtoi(argv[4]) : 180);
            bundle(t, get(argv[2]), argv[3]);
            require(t.recordingComplete && !fs::is_empty(data / argv[2] / L"videos"), L"录像未完整写入");
        } else if (command == L"--play" && argc >= 4)
            play(t, get(argv[2]), argv[3], argc > 4 ? _wtoi(argv[4]) : 180);
        else if (command == L"--receive" && argc == 4)
            transfer(t, get(argv[2]), {}, utf8(argv[3]));
        else if (command == L"--send" && argc == 5)
            transfer(t, get(argv[2]), argv[3], utf8(argv[4]));
        else if (command == L"--download" && argc == 4)
            install(t, get(argv[2]), {}, argv[3], {});
        else
            return 2;
        log << "PASS " << utf8(t.status) << std::endl;
        return 0;
    } catch (const wstring& error) {
        log << utf8(error) << std::endl;
    } catch (const std::exception& e) {
        log << e.what() << std::endl;
    }
    return 1;
}
#endif
} // namespace soda
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int) {
    using namespace soda;
    try {
        Apartment com;
        WSADATA wsa{};
        need(!WSAStartup(MAKEWORD(2, 2), &wsa));
        Finally cleanup{[] { WSACleanup(); }};
        loadSystems();
        int argc = 0;
        auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        need(argv != nullptr);
        Finally release{[&] { LocalFree(argv); }};
#ifdef SODA_CHECKS
        if (argc > 1 && wstring(argv[1]).starts_with(L"--"))
            return diagnostics(argc, argv);
#endif
        panelBrand = brand;
        registerUI();
        WNDCLASSW wc{};
        wc.hInstance = instance;
        wc.lpfnWndProc = dispatch;
        wc.lpszClassName = L"Soda.Messages";
        need(RegisterClassW(&wc) != 0);
        hub = CreateWindowW(wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, nullptr);
        need(hub != nullptr);
        Finally done{[] {
            closeNotice();
            DestroyWindow(hub);
        }};
        int pref = 0;
        if (std::ifstream(dataDir() / L"theme.txt") >> pref && pref >= 0 && pref <= 2)
            theme = pref;
        data = dir(known(FOLDERID_LocalAppData) / L"SodaPC");
        auto docs = known(FOLDERID_Documents);
        library = dir(docs / brand);
        // Preserve the existing NDS collection on upgrade. Never merge or replace two libraries.
        auto old = docs / L"汽水\u5168\u80fd模拟器" / L"NDS";
        auto target = library / L"NDS";
        std::error_code ec;
        if (!fs::exists(target, ec) && fs::is_directory(old, ec) &&
            !(GetFileAttributesW(old.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT)) {
            fs::rename(old, target, ec);
            if (ec) library = old.parent_path();
        }
        if (argc == 2 && gba::openApk(argv[1]))
            return 0;
        return launch(argc, argv);
    } catch (...) {
        return 1;
    }
}
