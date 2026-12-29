#include "pack.h"
#include <fstream>
#include <iostream>
#include <archive.h>
#include <archive_entry.h>
#include "menus.h"
#include "md_share.h"
namespace notes {
bool supported(const fs::path&);
void registerEditor(HKEY, const fs::path&);
} // namespace notes
static void checkEditor(HKEY key) {
    auto read = [key](const wstring& subkey, const wchar_t* name) {
        wchar_t value[512]{};
        DWORD n = sizeof(value);
        return RegGetValueW(key, subkey.c_str(), name, RRF_RT_REG_SZ, nullptr, value, &n) == ERROR_SUCCESS
                   ? wstring(value)
                   : L"(missing)";
    };
    constexpr auto userChoice =
        LR"(Software\Microsoft\Windows\CurrentVersion\Explorer\FileExts\.js\UserChoice)";
    need(!RegSetKeyValueW(key, userChoice, L"ProgId", REG_SZ, L"Existing", sizeof(L"Existing")));
    notes::registerEditor(key, LR"(C:\Old\汽水盒子.exe)");
    notes::registerEditor(key, LR"(D:\My Tools\汽水盒子.exe)");
    notes::shareService(true, key);
    need(notes::shareInstalled(key));
    constexpr auto view = LR"(Software\Classes\Directory\Background\shell\LiteBox.MarkdownView\command)";
    constexpr auto viewFile =
        LR"(Software\Classes\SystemFileAssociations\.md\shell\LiteBox.MarkdownView\command)";
    need(read(view, nullptr).ends_with(L" --md-view"));
    need(read(viewFile, nullptr).ends_with(LR"( "%1")"));
    auto command = read(
        LR"(Software\Classes\SystemFileAssociations\.md\shell\LiteBox.MarkdownImage\command)", nullptr);
    need(command.ends_with(LR"( --md-image "%1")"));
    constexpr auto desktop = LR"(Software\Classes\DesktopBackground\shell\LiteBox.MarkdownClipboard)";
    auto desktopCommand = wstring(desktop) + LR"(\command)";
    need(read(desktopCommand, nullptr).ends_with(L" --md-clipboard"));
    constexpr auto save = LR"(Software\Classes\DesktopBackground\shell\LiteBox.MarkdownSave\command)";
    constexpr auto folder = LR"(Software\Classes\Directory\Background\shell\LiteBox.MarkdownSave\command)";
    need(read(save, nullptr) == L"(missing)");
    need(read(folder, nullptr).ends_with(LR"( --md-save "%V\.")"));
    need(RegSetKeyValueW(key, save, nullptr, REG_SZ, L"legacy", sizeof(L"legacy")) == ERROR_SUCCESS);
    need(notes::upgradeShareService(key) && !notes::upgradeShareService(key));
    need(read(save, nullptr) == L"(missing)");
    need(RegDeleteKeyValueW(key, LR"(Software\Classes\Directory\Background\shell\LiteBox.MarkdownSave)",
                            L"LiteBoxSplitMenus") == ERROR_SUCCESS);
    need(notes::upgradeShareService(key) && !notes::upgradeShareService(key));
    need(RegDeleteTreeW(key, desktop) == ERROR_SUCCESS);
    notes::upgradeShareService(key);
    need(read(desktopCommand, nullptr).ends_with(L" --md-clipboard"));
    notes::shareService(false, key);
    need(read(desktopCommand, nullptr) == L"(missing)");
    need(!notes::shareInstalled(key));
    need(read(view, nullptr) == L"(missing)" && read(viewFile, nullptr) == L"(missing)");
    need(read(save, nullptr) == L"(missing)" && read(folder, nullptr) == L"(missing)");
    auto caps = read(LR"(Software\RegisteredApplications)", L"汽水盒子文本编辑器");
    need(read(caps, L"ApplicationName") == L"汽水盒子文本编辑器");
    need(read(userChoice, L"ProgId") == L"Existing");
    need(read(LR"(Software\Classes\LiteBox.Text\shell\open\command)", nullptr) ==
         LR"("D:\My Tools\汽水盒子.exe" "%1")");
    for (auto ext : {L".ts", L".cs", L".js", L".yaml", L".env", L".txt", L".md", L".json", L".gitignore",
                     L".bat", L".cmd", L".ps1", L".vbs", L".sh", L".exe", L".reg", L".zip", L".local"}) {
        bool included = notes::supported(wstring(L"test") + ext);
        need((read(caps + L"\\FileAssociations", ext) == L"LiteBox.Text") == included);
        need((read(wstring(L"Software\\Classes\\") + ext + L"\\OpenWithProgids", L"LiteBox.Text") == L"") ==
             included);
        need((read(LR"(Software\Classes\Applications\汽水盒子.exe\SupportedTypes)", ext) == L"") == included);
    }
    for (auto file :
         {L".env", L".env.local", L"app.TS", L"main.cs", L"code.js", L"case.yaml", L".gitignore"})
        need(notes::supported(file));
    for (auto file : {L"x.bat", L"x.cmd", L"x.PS1", L".env.bat", L"x.sh", L"x.vbs", L"app.exe", L"a.zip"})
        need(!notes::supported(file));
    puts("Text editor association allowlist, relocation and existing defaults OK");
}
int main(int argc, char**) {
    if (argc > 1) {
        Apartment apartment(COINIT_MULTITHREADED);
        for (auto& e : menus::modern()) {
            auto line = e.label + L" | " + e.scope + L" | " + e.value + L"\n";
            char text[4096]{};
            auto n = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), int(line.size()), text, sizeof(text),
                                         nullptr, nullptr);
            std::cout.write(text, n);
        }
        return 0;
    }
    try {
        auto path = fs::temp_directory_path() / (L"LiteBox-test-" + to_wstring(GetCurrentProcessId()));
        need(fs::create_directory(path));
        Finally clean{[&] {
            std::error_code ec;
            fs::remove_all(path, ec);
        }};
        // Decode uuencoded test fixtures from the pinned libarchive source.
        auto decode = [](const char* sample, const fs::path& file) {
            std::ifstream fixture(sample);
            std::ofstream bytes(file, std::ios::binary);
            std::string line;
            std::getline(fixture, line);
            need(line.starts_with("begin "));
            while (std::getline(fixture, line) && !line.empty() && line != "end") {
                unsigned count = (line[0] - 32) & 63, bits = 0, acc = 0;
                for (size_t i = 1; count && i < line.size(); ++i) {
                    acc = (acc << 6) | ((line[i] - 32) & 63);
                    bits += 6;
                    if (bits >= 8) {
                        bits -= 8;
                        bytes.put(static_cast<char>(acc >> bits));
                        --count;
                    }
                }
                need(!count);
            }
            bytes.close();
        };
        for (auto ext : {L".zip", L".7z", L"4.rar", L"5.rar"}) {
            auto file = path / (wstring(L"encrypted") + ext);
            if (*ext == L'.')
                fs::copy_file(file.filename(), file);
            else
                decode(*ext == L'4' ? "rar4_encrypted_filenames.uu" : "rar5_encrypted_filenames.uu", file);
            auto progress = [](uint64_t, uint64_t) {};
            auto out = path / (file.filename().wstring() + L"-out");
            for (auto pwd : {L"", L"wrong"}) {
                bool prompt = false;
                try {
                    pack::read(file, out, progress, {}, 0, pwd);
                } catch (pack::PasswordRequired&) {
                    prompt = true;
                }
                need(prompt && !fs::exists(out));
            }
            pack::read(file, out, progress, {}, 0, L"password");
            need(fs::file_size(out / L"a.txt") > 0);
        }
        for (bool newer : {false, true}) {
            auto file = path / (newer ? L"新版.RAR" : L"普通.rar");
            decode(newer ? "rar5_compressed.uu" : "rar_subblock.uu", file);
            fs::path none, out = path / file.stem();
            auto progress = [](uint64_t, uint64_t) {};
            auto items = pack::read(file, none, progress);
            need(items.size() == 1 && items.front().size == (newer ? 1200 : 20));
            pack::read(file, out, progress);
            need(fs::file_size(out / (newer ? L"test.bin" : L"test.txt")) == items.front().size);
        }
        const auto dirName = path / L"素材.v2";
        const pack::Item fileItem{dirName / L"图片.png", 0, false};
        const pack::Item folderItem{dirName / L"子目录.1", 0, true};
        need(pack::defaultArchivePath({}, L".zip").empty());
        need(pack::defaultArchivePath({fileItem}, L".zip") == dirName / L"图片.zip");
        need(pack::defaultArchivePath({folderItem}, L".7z") == dirName / L"子目录.1.7z");
        for (wstring ext : {L".zip", L".7z", L".iso"}) {
            auto expected = dirName / (L"素材.v2" + ext);
            need(pack::defaultArchivePath({fileItem, folderItem}, ext) == expected);
            need(pack::defaultArchivePath({folderItem, fileItem}, ext) == expected);
        }
        auto source = path / L"中文 空格";
        fs::create_directories(source / L"空目录");
        std::ofstream(source / L"数据.txt") << std::string(524288, 'X');
        std::ofstream(path / L"zero");
        uint64_t last = 0;
        auto tick = [&](uint64_t done, uint64_t total) {
            if (total) {
                need(total == 524288 && done >= last && done <= total);
                last = done;
            }
        };
        for (auto ext : {L".zip", L".7z", L".iso"}) {
            std::cout << "packing " << std::endl;
            last = 0;
            auto file = pack::create({source, path / L"zero"}, path / (wstring(L"测试") + ext), tick);
            need(last == 524288);
            if (file.extension() == L".iso") {
                std::ifstream iso(file, std::ios::binary);
                iso.seekg(32769);
                char sig[6]{};
                iso.read(sig, 5);
                need(std::string(sig) == "CD001");
            } else
                need(fs::file_size(file) < 65536);
            fs::path none;
            auto list = pack::read(file, none, tick);
            need(list.size() == 4);
            auto out = source;
            last = 0;
            pack::read(file, out, tick, {}, 524288);
            need(last == 524288);
            need(out != source && fs::is_directory(out / source.filename() / L"空目录"));
            need(fs::file_size(out / source.filename() / L"数据.txt") == 524288);
            need(fs::file_size(out / L"zero") == 0);
            auto single = path / (wstring(L"single") + ext);
            for (int i = 0; i < int(list.size()); ++i)
                if (list[i].name == L"zero")
                    pack::read(file, single, tick, {i});
            need(fs::exists(single / L"zero") && !fs::exists(single / source.filename()));
            bool stopped = false;
            try {
                pack::create({source}, file, [](auto n, auto) {
                    if (n)
                        throw 1;
                });
            } catch (int) {
                stopped = true;
            }
            need(stopped);
        }
        // Reproduce both a legacy wrapper and a newly packed folder with a matching name.
        constexpr auto smart = pack::Layout::AvoidDuplicateRoot;
        auto progress = [](uint64_t, uint64_t) {};
        for (auto ext : {L".zip", L".7z", L".iso"}) {
            auto area = path / (wstring(L"布局") + ext);
            auto folder = area / L"素材.Test";
            fs::create_directories(folder / L"empty");
            std::ofstream(folder / L"01.png") << "abc";
            auto archive = area / (wstring(L"素材.test") + ext);
            auto legacy = pack::create({folder}, archive, progress);
            fs::path none, dest = area / L"素材.test";
            auto list = pack::read(legacy, dest, progress, {}, 0, {}, smart);
            need(dest.filename() == L"素材.test (1)" && !fs::exists(dest / folder.filename()));
            need(fs::file_size(dest / L"01.png") == 3 && fs::is_directory(dest / L"empty"));
            need(fs::file_size(folder / L"01.png") == 3);
            int index = -1;
            for (int i = 0; i < int(list.size()); ++i)
                if (list[i].name.filename() == L"01.png")
                    index = i;
            need(index >= 0);
            auto partial = folder;
            pack::read(legacy, partial, progress, {index}, 0, {}, smart);
            need(fs::exists(partial / L"01.png") && !fs::exists(partial / L"empty"));
            auto exact = folder;
            pack::read(legacy, exact, progress);
            need(fs::exists(exact / folder.filename() / L"01.png"));
            auto flat = pack::create({folder}, archive, progress, smart);
            auto entries = pack::read(flat, none, progress);
            need(entries.size() == 2);
            for (auto& entry : entries)
                need(entry.name.parent_path().empty());
            auto renamed = pack::create({folder}, area / (wstring(L"other") + ext), progress, smart);
            auto other = area / L"other";
            pack::read(renamed, other, progress, {}, 0, {}, smart);
            need(fs::exists(other / folder.filename() / L"01.png"));
            auto mixed = pack::create({folder, path / L"zero"}, archive, progress, smart);
            auto multi = folder;
            pack::read(mixed, multi, progress, {}, 0, {}, smart);
            need(fs::exists(multi / folder.filename() / L"01.png") && fs::exists(multi / L"zero"));
            auto empty = pack::create({folder / L"empty"}, area / (wstring(L"empty") + ext), progress, smart);
            auto emptyOut = area / L"empty";
            pack::read(empty, emptyOut, progress, {}, 0, {}, smart);
            need(fs::is_directory(emptyOut) && fs::is_empty(emptyOut));
        }
        puts("Matched root, collision, partial, exact, mixed, renamed and empty layouts OK");
        auto bad = path / L"bad.zip";
        auto a = archive_write_new();
        auto e = archive_entry_new();
        archive_write_set_format_zip(a);
        need(archive_write_open_filename_w(a, bad.c_str()) == ARCHIVE_OK);
        archive_entry_set_pathname(e, "../escaped");
        archive_entry_set_filetype(e, AE_IFREG);
        archive_entry_set_size(e, 0);
        need(archive_write_header(a, e) == ARCHIVE_OK);
        archive_entry_free(e);
        archive_write_free(a);
        bool rejected = false;
        auto dest = path / L"bad";
        try {
            pack::read(bad, dest, tick);
        } catch (const wchar_t*) {
            rejected = true;
        }
        need(rejected && !fs::exists(dest) && !fs::exists(path / L"escaped"));
        HKEY key{};
        auto name = L"Software\\LiteBoxPackTest-" + to_wstring(GetCurrentProcessId());
        DWORD disposition{};
        need(RegCreateKeyExW(HKEY_CURRENT_USER, name.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key,
                             &disposition) == 0 &&
             disposition == REG_CREATED_NEW_KEY);
        Finally cleanup{[&] {
            RegCloseKey(key);
            RegDeleteTreeW(HKEY_CURRENT_USER, name.c_str());
        }};
        menus::Entry modern{key, L"",   L"桌面", L"清理测试", L"{6187EBA5-CCCE-4503-A7B9-E62CF887D292}",
                            L"", false, false,   false,       true};
        need(menus::change(modern) && !menus::change(modern));
        modern.hidden = true;
        need(menus::change(modern) && !menus::change(modern));
        auto block = LR"(Software\Microsoft\Windows\CurrentVersion\Shell Extensions\Blocked)";
        need(RegSetKeyValueW(key, block, modern.value.c_str(), REG_SZ, L"", sizeof(wchar_t)) ==
             ERROR_SUCCESS);
        need(!menus::change(modern));
        modern.hidden = false;
        need(!menus::change(modern));
        checkEditor(key);
        for (bool enable : {true, false}) {
            pack::service(enable, key);
            wchar_t model[32]{};
            DWORD bytes = sizeof(model);
            auto rc = RegGetValueW(key, LR"(Software\Classes\AllFilesystemObjects\shell\LiteBox.MultiPack)",
                                   L"MultiSelectModel", RRF_RT_REG_SZ, nullptr, model, &bytes);
            need(enable ? !rc && wstring(model) == L"Player" : rc != 0);
            DWORD textSize{};
            need(!RegGetValueW(key, LR"(Software\LiteBox\TextEditor\Capabilities\FileAssociations)",
                               L".env", RRF_RT_REG_SZ, nullptr, nullptr, &textSize));
            need(!pack::supported(L"app.exe") && pack::supported(L"IMAGE.ISO"));
            DWORD size{};
            need(RegGetValueW(key, LR"(Software\Classes\Applications\pack_checks.exe\SupportedTypes)",
                              L".exe", RRF_RT_ANY, nullptr, nullptr, &size) != 0);
            need((RegGetValueW(key, LR"(Software\Classes\Applications\pack_checks.exe\SupportedTypes)",
                               L".iso", RRF_RT_ANY, nullptr, nullptr, &size) == 0) == enable);
            auto rows = menus::scan(key);
            if (enable) {
                need(rows.size() >= 6);
                auto entry = rows.front();
                auto stale = entry;
                stale.command += L"other";
                need(!menus::change(stale));
                need(!entry.hidden && menus::change(entry));
                need(!menus::change(entry));
                auto after = menus::scan(key);
                auto hidden =
                    std::find_if(after.begin(), after.end(), [](auto& row) { return row.hidden; });
                need(hidden != after.end() && hidden->path == entry.path);
                need(menus::change(*hidden) && !menus::change(*hidden));
                auto restored = menus::scan(key);
                need(restored.size() == rows.size() && !restored.front().hidden);
            } else
                need(rows.empty());
            for (auto sub :
                 {LR"(Software\Classes\*\shell\LiteBox.zip\command)",
                  LR"(Software\Classes\Directory\shell\LiteBox.7z\command)",
                  LR"(Software\Classes\LiteBox.Archive\shell\open\command)",
                  LR"(Software\Classes\SystemFileAssociations\.zip\shell\LiteBox.extract\command)"}) {
                DWORD cb{};
                need((RegGetValueW(key, sub, nullptr, RRF_RT_REG_SZ, nullptr, nullptr, &cb) == 0) ==
                     enable);
            }
        }
        const wchar_t handler[] = LR"(Software\Classes\*\shellex\ContextMenuHandlers\Demo)";
        const wchar_t guid[] = L"{19D3C4BE-6C10-4F99-89CC-BBCC79F38408}";
        need(!RegSetKeyValueW(key, handler, nullptr, REG_SZ, guid, sizeof(guid)));
        menus::Entry extension{key, handler, L"", L"", guid, L"", true, false};
        need(menus::change(extension) && !menus::change(extension));
        auto hidden = menus::scan(key);
        need(hidden.size() == 1 && hidden.front().hidden && hidden.front().handler);
        need(menus::change(hidden.front()));
        wchar_t restored[64]{};
        DWORD bytes = sizeof(restored);
        need(!RegGetValueW(key, handler, nullptr, RRF_RT_REG_SZ, nullptr, restored, &bytes) &&
             wstring(restored) == guid);
        return 0;
    } catch (const wchar_t* s) {
        std::wcerr << s;
        return 1;
    } catch (const std::exception& ex) {
        std::cerr << ex.what();
        return 2;
    } catch (...) {
        return 2;
    }
}
