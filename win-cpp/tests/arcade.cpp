// Exercise the actual desktop shelf with isolated games and signed desktop modules.
#include "../arcade/host.cpp"
#include "gba_fixture.h"
#include "../arcade/orbit_frame.hpp"
#include <iostream>

int wmain(int argc, wchar_t** argv) {
    try {
        for (float sx : {.21f, .8f, 1.f, 1.6f})
            for (float sy : {.3f, .9f, 1.25f}) {
                R body = box(17.5f, 13.25f, 1923 * sx, 818 * sy);
                const float cx = body.left + 291 * sx, cy = body.top + 323 * sy;
                auto nearEqual = [](float a, float b) { return fabsf(a - b) < .001f; };
                for (int i = 4; i <= 7; ++i) {
                    auto r = orbit::directionKey(i, body, sx, sy);
                    auto opposite = orbit::directionKey(i ^ 1, body, sx, sy);
                    need(nearEqual(width(r), height(r)) && nearEqual(width(r), width(orbit::directionKey(4, body, sx, sy))));
                    need(nearEqual(r.left + opposite.right, 2 * cx) && nearEqual(r.top + opposite.bottom, 2 * cy));
                    float dx = (r.left + r.right) / 2 - cx, dy = (r.top + r.bottom) / 2 - cy;
                    need(nearEqual(i < 6 ? dy : dx, 0));
                    need(nearEqual(i == 4 ? dx : i == 5 ? -dx : i == 6 ? -dy : dy, 86 * std::min(sx, sy)));
                    need(r.right < body.left + 515 * sx && r.bottom < body.top + 492 * sy);
                }
            }
        auto dir = fs::temp_directory_path() / (L"ArcadeTests-" + to_wstring(GetCurrentProcessId()));
        need(fs::create_directory(dir));
        Finally cleanup{[&] {
            std::error_code ec;
            fs::remove_all(dir, ec);
        }};
        need(defaultRoot(0x0c) == L"D:\\EGAME" && defaultRoot(0x04) == L"C:\\EGAME");
        for (int n=1; n<=9; ++n) {
            for (UINT key : {UINT('0'+n), UINT(VK_NUMPAD0+n)}) {
                need(arcade::slotCommand(key,true,false,false)==n);
                need(arcade::slotCommand(key,false,true,false)==-n);
                need(!arcade::slotCommand(key,true,true,false));
                need(!arcade::slotCommand(key,false,false,false));
                need(!arcade::slotCommand(key,true,false,true));
            }
        }
        need(!arcade::slotCommand('0',true,false,false));
        Shelf shelf(dir);
        shelf.setRoot(dir / "EGAME");
        auto file = shelf.root / "GBA" / L"测试 ROM.gba";
        auto nds = shelf.root / "NDS" / L"外部 测试.nds";
        auto rom = testCartridge();
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(rom.data()), rom.size());
        {
            gba::Machine machine(file, dir);
            machine.run(0);
            machine.snapshot(1);
            auto preview = gba::slotPicture(machine.statePath(1), machine.romHash());
            need(preview && preview->data == machine.picture()->data);
            need(!gba::slotPicture(machine.statePath(1), Bytes(32)));
            need(!gba::slotPicture(machine.statePath(2), machine.romHash()));
        }
        std::ofstream(nds) << "test";
        std::ofstream(shelf.root / "GBA" / "skip.sav") << "save";
        for (auto& [id, ext] : formats) {
            need(fs::is_directory(shelf.root / id));
            shelf.scan(id, shelf.root / id);
            shelf.scan(id, shelf.root / id);
        }
        need(shelf.games.size() == 2);
        need(accepts(L"NES", L"sample.NES") && accepts(L"SFC", L"sample.smc") &&
             accepts(L"PSP", L"sample.CSO") && accepts(L"PSX", L"disc.cue") &&
             accepts(L"PS2", L"disc.iso") && accepts(L"PS3", L"EBOOT.BIN"));
        need(!accepts(L"PS3", L"assets.bin") && !accepts(L"GBA", L"launcher.exe"));
        need(romPlatforms(nds)==vector<wstring>{L"NDS"} && romPlatforms(file)==vector<wstring>{L"GBA"});
        need(romPlatforms(L"folder/psp/sub/game.ISO")==vector<wstring>{L"PSP"});
        need(romPlatforms(L"disc.iso").size()==4 && romPlatforms(L"game.sav").empty());
        need(romPlatforms(L"game.ZIP")==vector<wstring>{L"GBA"});
        shelf.downloads.insert(nds);
        shelf.downloads.insert(file);
        shelf.save();
        Shelf reload(dir);
        need(reload.games == shelf.games && reload.root == shelf.root &&
             reload.downloads == shelf.downloads);
        bool blocked = false;
        try {
            reload.launch(L"NDS", file);
        } catch (...) {
            blocked = true;
        }
        need(blocked);
        auto save = shelf.root / "GBA" / "skip.sav";
        try { reload.deleteRom(L"NDS", save); } catch (...) {}
        reload.deleteRom(L"NDS", nds);
        reload.save();
        need(fs::exists(save) && !fs::exists(nds) && !reload.downloads.contains(nds) &&
             Shelf(dir).games.size()==1);
        auto exe = fs::absolute(argv[0]).parent_path() / L"RapidGBA.exe";
        {
            auto app=LoadLibraryExW(exe.c_str(),nullptr,LOAD_LIBRARY_AS_DATAFILE);
            need(app!=nullptr);
            Finally release{[&]{FreeLibrary(app);}};
            for(auto& [id,code]:modules::ids){
                if(modules::optionalCore(id) && argc!=2) continue;
                auto bytes=modules::optionalCore(id)?modules::read(fs::path(argv[1])/(code+L".sodacore")):
                    modules::embedded(id,app);
                auto dll=modules::install(id,bytes,dir/id);
                need(fs::is_regular_file(dll));
                bytes[bytes.size()/2]^=1;
                bool rejected=false;
                try{modules::verify(bytes);}catch(...){rejected=true;}
                need(rejected);
                std::wcout<<id<<L" signature, DLL, tamper tests OK"<<std::endl;
            }
        }
        std::cout<<"Library filters and persistence OK"<<std::endl;
        auto cmd = L"\"" + exe.wstring() + L"\" \"" + file.wstring() + L"\"";
        STARTUPINFO startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        need(CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup,
                            &process));
        Finally close{[&] {
            if (WaitForSingleObject(process.hProcess, 2000) == WAIT_TIMEOUT)
                TerminateProcess(process.hProcess, 1);
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
        }};
        HWND player{};
        for (int i = 0; i < 160 && !player; ++i) {
            EnumThreadWindows(
                process.dwThreadId,
                [](HWND h, LPARAM parameter) -> BOOL {
                    if (GetPropW(h, L"RapidGBA.Playing"))
                        *reinterpret_cast<HWND*>(parameter) = h;
                    return TRUE;
                },
                reinterpret_cast<LPARAM>(&player));
            Sleep(50);
        }
        need(player != nullptr);
        PostMessage(player, WM_CLOSE, 0, 0);
        need(WaitForSingleObject(process.hProcess, 5000) == WAIT_OBJECT_0);
        DWORD code{};
        need(GetExitCodeProcess(process.hProcess, &code) && code == 0);
        std::cout << "Built-in mGBA delivered a live frame and closed OK\n";
        return 0;
    } catch (...) {
        std::cerr << "Arcade integration failed\n";
        return 1;
    }
}
