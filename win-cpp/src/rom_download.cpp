#include "download_http.h"
#include "gba.h"
#include <shlobj.h>
#include <winhttp.h>
#include <wincrypt.h>
#include <shlwapi.h>
#include <fstream>
#include <format>
#include <archive.h>
#include <archive_entry.h>
fs::path arcadeDownloadFolder;
namespace gba {
namespace {
constexpr auto defaultRomUrl = L"http://8.141.5.105/roms/牧场物语 - 矿石镇的伙伴们【汽水版】.gba";
constexpr auto previousDefaultRomUrl = L"http://8.141.5.105/roms/牧场物语 - 矿石镇的伙伴们【改版】.gba";
using namespace sodaHttp;
constexpr size_t maxRomSize = 32u << 20;
wstring romFilename(wstring path, const wstring& disposition) {
    auto name = path.substr(path.find_last_of(L'/') + 1);
    auto field = StrStrIW(disposition.c_str(), L"filename*=UTF-8''");
    if (field) {
        name = field + 17;
        name = name.substr(0, name.find(L';'));
    } else if (auto plain = StrStrIW(disposition.c_str(), L"filename=")) {
        name = plain + 9;
        if (name.starts_with(L"\""))
            name = name.substr(1, name.find(L'"', 1) - 1);
        else
            name = name.substr(0, name.find(L';'));
    }
    if (!name.empty() && name.find(L'%') != wstring::npos) {
        wstring decoded(name.size() + 1, L'\0');
        DWORD length = DWORD(decoded.size());
        if (SUCCEEDED(UrlUnescapeW(name.data(), decoded.data(), &length, URL_UNESCAPE_AS_UTF8)))
            name = decoded.c_str();
    }
    name = name.substr(name.find_last_of(L"\\/") + 1);
    name = name.substr(0, name.find_last_of(L'.'));
    for (auto& ch : name)
        if (ch < 32 || wcschr(L"<>:\"|?*", ch))
            ch = L'_';
    name.erase(0, name.find_first_not_of(L" ."));
    if (name.size() > 96)
        name.resize(96);
    if (!name.empty() && IS_HIGH_SURROGATE(name.back()))
        name.pop_back();
    name.erase(name.find_last_not_of(L" .") + 1);
    if (name.empty())
        name = L"game";
    auto first = name.substr(0, name.find(L'.'));
    for (auto reserved : {L"CON", L"PRN", L"AUX", L"NUL", L"COM", L"LPT"})
        if (!_wcsicmp(first.c_str(), reserved) ||
            (first.size() == 4 && !_wcsnicmp(first.c_str(), reserved, 3))) {
            name = L"_" + name;
            break;
        }
    return name + L".gba";
}
void rememberLink(const fs::path& file, const wstring& url) {
    DATA_BLOB src{DWORD(url.size() * sizeof(wchar_t)), (BYTE*)url.data()}, out{};
    need(CryptProtectData(&src, L"GBA URL", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out) !=
         FALSE);
    Finally freeData{[&] { LocalFree(out.pbData); }};
    saveFile(file, Bytes(out.pbData, out.pbData + out.cbData));
}
wstring lastLink(const fs::path& file) {
    std::error_code ec;
    auto size = fs::file_size(file, ec);
    if (ec || !size || size > 65536)
        return {};
    Bytes data(size);
    if (!std::ifstream(file, std::ios::binary).read(reinterpret_cast<char*>(data.data()), size))
        return {};
    DATA_BLOB src{DWORD(size), data.data()}, out{};
    if (!CryptUnprotectData(&src, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return {};
    Finally freeData{[&] { LocalFree(out.pbData); }};
    return wstring(reinterpret_cast<wchar_t*>(out.pbData), out.cbData / sizeof(wchar_t));
}
fs::path sourcePath(const fs::path& root, const fs::path& game) {
    return root /
           std::format(L"origin-{:016x}.bin", std::hash<wstring>{}(game.lexically_normal().wstring()));
}

wstring extractGame(Bytes& bytes) {
    auto a = archive_read_new();
    need(a != nullptr);
    Finally cleanup{[&] { archive_read_free(a); }};
    archive_read_support_format_zip(a);
    need(archive_read_open_memory(a, bytes.data(), bytes.size()) == ARCHIVE_OK);
    archive_entry* entry{};
    Bytes out;
    wstring name;
    int count{};
    while (true) {
        int status = archive_read_next_header(a, &entry);
        if (status == ARCHIVE_EOF)
            break;
        need(status == ARCHIVE_OK && ++count <= 4096);
        auto ptr = archive_entry_pathname_w(entry);
        need(ptr != nullptr);
        fs::path path(ptr);
        if (archive_entry_filetype(entry) != AE_IFREG || _wcsicmp(path.extension().c_str(), L".gba") ||
            path.filename().wstring().starts_with(L".") || path.wstring().starts_with(L"__MACOSX/"))
            continue;
        if (!name.empty())
            throw L"ZIP 中包含多个 GBA 文件，请每次只导入一个游戏。";
        need(!path.has_root_path() && path.wstring().find(L':') == wstring::npos);
        for (const auto& part : path)
            need(part != L"..");
        auto n = archive_entry_size(entry);
        need(n >= 192 && n <= maxRomSize);
        name = romFilename(path.filename().wstring(), L"");
        out.resize(size_t(n));
        need(archive_read_data(a, out.data(), out.size()) == n);
        BYTE tail{};
        need(archive_read_data(a, &tail, 1) == 0);
    }
    if (name.empty())
        throw L"ZIP 中没有找到 GBA 文件。";
    bytes.swap(out);
    return name;
}
struct RomFetch {
    enum Phase { Downloading, Confirm, Saving, Complete, Error };
    std::atomic<Phase> phase{Downloading};
    std::atomic_bool cancel{};
    std::atomic_size_t count{}, total{}, speed{}, retry{};
    std::atomic<ULONGLONG> resumeAt{};
    fs::path local, target;
    void validate(const fs::path& folder) {
        if (!local.empty() ||
            (data.size() >= 4 && data[0] == 80 && data[1] == 75 && data[2] == 3 && data[3] == 4)) {
            try {
                path = folder / extractGame(data);
            } catch (const wchar_t*) {
                throw;
            } catch (...) {
                throw L"ZIP 无效、已加密或游戏超过 32 MiB。";
            }
        }
        if (data.size() < 192 || data.size() > maxRomSize || data[0xb2] != 0x96)
            throw L"未识别出 GBA 游戏，请提供 GBA 或 ZIP 直链。";
        if (!target.empty())
            path = target;
    }
    fs::path path;
    Bytes data;
    wstring error;
    void save(bool replace) {
        try {
            if (cancel)
                return;
            auto folder = path.parent_path();
            fs::create_directories(folder);
            GUID id{};
            check(CoCreateGuid(&id));
            wchar_t token[40]{};
            StringFromGUID2(id, token, 40);
            auto temp = folder / token;
            saveFile(temp, data);
            Finally cleanup{[&] { DeleteFileW(temp.c_str()); }};
            if (cancel)
                return;
            if (!MoveFileExW(temp.c_str(), path.c_str(),
                             MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0))) {
                auto reason = GetLastError();
                if (!replace && (reason == ERROR_ALREADY_EXISTS || reason == ERROR_FILE_EXISTS) &&
                    fs::is_regular_file(path)) {
                    phase = Confirm;
                    return;
                }
                need(false);
            }
            phase = Complete;
        } catch (...) {
            error = L"保存失败，请检查程序目录写入权限或文件占用。";
            phase = Error;
        }
    }
    void fetch(wstring url, const fs::path& folder, bool replace) {
        for (size_t attempt = 0; attempt <= 10 && !cancel; ++attempt) {
            bool network = false;
            try {
                count = 0;
                total = 0;
                speed = 0;
                data.clear();
                resumeAt = 0;
                if (!local.empty()) {
                    auto size = fs::file_size(local);
                    need(size > 0 && size <= maxRomSize + (8u << 20));
                    data.resize(size_t(size));
                    need(bool(std::ifstream(local, std::ios::binary)
                                  .read(reinterpret_cast<char*>(data.data()), size)));
                } else {
                    url = url.substr(0, url.find(L'#'));
                    URL_COMPONENTS parts{sizeof(URL_COMPONENTS)};
                    parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength =
                        parts.dwUserNameLength = parts.dwPasswordLength = DWORD(-1);
                    if (url.empty() || url.size() > 16384 ||
                        url.find_first_of(L"\r\n\t\\") != wstring::npos ||
                        !WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || !parts.dwHostNameLength ||
                        parts.dwUserNameLength || parts.dwPasswordLength ||
                        (parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS))
                        throw L"请输入完整的 HTTP 或 HTTPS 直链。";
                    wstring host(parts.lpszHostName, parts.dwHostNameLength);
                    wstring resource =
                        parts.dwUrlPathLength ? wstring(parts.lpszUrlPath, parts.dwUrlPathLength) : L"/";
                    auto leaf = resource;
                    if (parts.dwExtraInfoLength)
                        resource.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
                    resource = encodedResource(resource);
                    network = true;
                    HttpHandle session(WinHttpOpen(L"LiteBox GBA", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                                   nullptr, nullptr, 0));
                    need(WinHttpSetTimeouts(session.value, 8000, 10000, 10000, 15000));
                    HttpHandle connection(WinHttpConnect(session.value, host.c_str(), parts.nPort, 0));
                    HttpHandle request(WinHttpOpenRequest(
                        connection.value, L"GET", resource.c_str(), nullptr, nullptr, nullptr,
                        parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
                    auto h = request.value;
                    DWORD disabled = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
                    need(WinHttpSetOption(h, WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof disabled));
                    need(WinHttpSendRequest(h, nullptr, 0, nullptr, 0, 0, 0) &&
                         WinHttpReceiveResponse(h, nullptr));
                    DWORD status{}, len = sizeof(status);
                    need(WinHttpQueryHeaders(h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                             nullptr, &status, &len, nullptr));
                    if (status == 408 || status == 429 || status == 425 || status >= 500)
                        need(false);
                    if (status != 200)
                        throw L"下载失败，服务器未返回完整文件。";
                    DWORD size{};
                    len = sizeof(size);
                    if (WinHttpQueryHeaders(h, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                                            nullptr, &size, &len, nullptr)) {
                        if (size > maxRomSize + (8u << 20))
                            throw L"下载文件超过 40 MiB。";
                        total = size;
                        data.reserve(size);
                    }
                    wchar_t disposition[4096]{};
                    len = sizeof(disposition);
                    if (!WinHttpQueryHeaders(h, WINHTTP_QUERY_CUSTOM, L"Content-Disposition", disposition,
                                             &len, nullptr))
                        disposition[0] = 0;
                    path = folder / romFilename(leaf, disposition);
                    Bytes buffer(65536);
                    auto stamp = GetTickCount64();
                    size_t previous{};
                    while (!cancel) {
                        DWORD readCount{};
                        need(WinHttpReadData(h, buffer.data(), DWORD(buffer.size()), &readCount));
                        if (!readCount)
                            break;
                        if (readCount > maxRomSize + (8u << 20) - data.size())
                            throw L"下载文件超过 40 MiB。";
                        data.insert(data.end(), buffer.begin(), buffer.begin() + readCount);
                        count = data.size();
                        auto now = GetTickCount64();
                        if (now - stamp >= 500 || data.size() == size) {
                            speed = (data.size() - previous) * 1000 / std::max<ULONGLONG>(1, now - stamp);
                            previous = data.size();
                            stamp = now;
                        }
                    }
                    if (cancel)
                        return;
                    need(!size || size == data.size());
                    network = false;
                }
                validate(folder);
                if (!replace && fs::is_regular_file(path)) {
                    phase = Confirm;
                    return;
                }
                phase = Saving;
                save(replace);
                return;
            } catch (const wchar_t* msg) {
                error = msg;
                break;
            } catch (...) {
                if (!network || attempt >= 10) {
                    error = network ? L"重连 10 次仍未完成，请检查网络。"
                                    : L"无法读取文件，请检查链接、格式或权限。";
                    break;
                }
                retry = attempt + 1;
                resumeAt = GetTickCount64() + retry.load() * 5000;
                while (!cancel && GetTickCount64() < resumeAt)
                    Sleep(100);
            }
        }
        phase = Error;
    }
};
struct DownloadPanel final : Panel {
    Worker& worker;
    fs::path root, folder, output, target, local;
    wstring source;
    std::shared_ptr<RomFetch> job;
    bool skip{}, automatic{};
    wstring note;
    DownloadPanel(Worker& queue, const fs::path& settings, const fs::path& dir)
        : worker(queue), root(settings), folder(dir) {
        automatic = fs::exists(root / L"overwrite-rom");
    }
    ~DownloadPanel() {
        if (job)
            job->cancel = true;
    }
    void action(int id) override {
        if (id == 2) {
            if (!job || job->phase != RomFetch::Saving)
                hide();
            return;
        }
        if (id == 3) {
            skip = !skip;
            redraw();
            return;
        }
        if (id == 4) {
            std::error_code ec;
            fs::remove(root / L"overwrite-rom", ec);
            if (!ec)
                automatic = false;
            redraw();
            return;
        }
        if (id == 5 && !job) {
            local = pickRomZip(h);
            if (local.empty())
                return;
            id = 1;
        }
        if (id != 1)
            return;
        if (job) {
            if (job->phase != RomFetch::Confirm)
                return;
            job->phase = RomFetch::Saving;
            worker.run([pending = job] { pending->save(true); });
            SetTimer(h, 702, 100, nullptr);
        } else {
            auto url = input();
            url.erase(0, url.find_first_not_of(L" \t\r\n"));
            url.erase(url.find_last_not_of(L" \t\r\n") + 1);
            if (local.empty() && (url.empty() || url.size() > 16384)) {
                note = L"请输入有效的下载链接";
                redraw();
                return;
            }
            job = std::make_shared<RomFetch>();
            job->local = local;
            job->target = target;
            source = local.empty() ? url : L"";
            local.clear();
            SetFocus(h);
            ShowWindow(edit, SW_HIDE);
            worker.run([pending = job, url, dir = folder, replace = automatic] {
                pending->fetch(url, dir, replace);
            });
            SetTimer(h, 702, 100, nullptr);
        }
        redraw();
    }
    bool key(UINT vk) override {
        if (vk == VK_RETURN)
            action(1);
        else if (vk == VK_ESCAPE)
            action(2);
        else
            return false;
        return true;
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_TIMER && a == 702 && job) {
            auto phase = job->phase.load();
            if (phase != RomFetch::Downloading && phase != RomFetch::Saving)
                KillTimer(h, 702);
            if (phase == RomFetch::Complete) {
                output = job->path;
                try {
                    if (!source.empty()) {
                        rememberLink(sourcePath(root, output), source);
                        rememberLink(root / L"rom-url.bin", source);
                    } else {
                        std::error_code ec;
                        fs::remove(sourcePath(root, output), ec);
                    }
                } catch (...) {
                }
                if (skip)
                    try {
                        saveFile(root / L"overwrite-rom", {1});
                    } catch (...) {
                    }
                end(1);
            } else if (phase == RomFetch::Error) {
                note = job->error;
                job.reset();
                skip = false;
            }
            redraw();
            return 0;
        }
        return Panel::event(m, a, b);
    }
    void paint(Canvas& g) override {
        g.text(L"从链接下载", box(22, 10, w - 44, 36), pal.ink, 18, true);
        g.text(L"保存至  " + folder.wstring(), box(22, 48, w - 44, 28), pal.sub, 13);
        auto phase = job ? job->phase.load() : RomFetch::Error;
        if (!job) {
            g.fill(box(22, 85, w - 44, 42), pal.panel, 7);
            bool init = !edit;
            field(box(32, 90, w - 64, 32), 14);
            if (init) {
                auto saved = lastLink(target.empty() ? root / L"rom-url.bin" : sourcePath(root, target));
                SetWindowTextW(edit, saved.empty() || saved == previousDefaultRomUrl ? defaultRomUrl
                                                                                     : saved.c_str());
                SetFocus(edit);
            }
            g.text(note.empty() ? L"GBA 或单游戏 ZIP 直链，游戏上限 32 MiB。建议使用 HTTPS。" : note,
                   box(22, 134, w - 44, 36), note.empty() ? pal.sub : 0xe35454, 13);
            if (target.empty())
                button(g, 5, box(218, 183, 96, 38), Icon::Open, false, L"本地 ZIP");
            if (automatic)
                button(g, 4, box(22, 183, 190, 38), Icon::History, false, L"恢复同名覆盖询问");
            button(g, 1, box(w - 122, 183, 100, 38), Icon::Download, false, L"下载", true);
        } else if (phase == RomFetch::Confirm) {
            g.text(L"覆盖同名 ROM？  " + job->path.filename().wstring(), box(22, 82, w - 44, 38), pal.ink,
                   15, true);
            g.text(L"只替换游戏文件，存档和录像会保留。", box(22, 130, w - 44, 32), pal.sub, 13);
            button(g, 3, box(22, 183, 190, 38), skip ? Icon::Check : Icon::Rectangle, skip,
                   L"不再提示，自动覆盖");
            button(g, 1, box(w - 122, 183, 100, 38), Icon::Check, false, L"覆盖", true);
        } else {
            auto size = job->total.load(), done = job->count.load();
            auto until = job->resumeAt.load(), now = GetTickCount64();
            auto message = phase == RomFetch::Saving ? wstring(L"正在保存…")
                           : until > now ? std::format(L"网络中断，{} 秒后重连（{}/10）",
                                                       (until - now + 999) / 1000, job->retry.load())
                           : !job->local.empty()
                               ? wstring(L"正在解压并校验…")
                               : std::format(L"下载 {} KiB  {}  ·  {} KiB/s", done / 1024,
                                             size ? std::to_wstring(done * 100 / size) + L"%" : L"",
                                             job->speed.load() / 1024);
            g.text(message, box(22, 90, w - 44, 42), pal.ink, 16, true);
            if (size)
                g.fill(box(22, 143, (w - 44) * float(std::min(size, done)) / float(size), 5), pal.accent,
                       2);
        }
        if (phase != RomFetch::Saving)
            button(g, 2, box(w - 218, 183, 86, 38), 0, false, L"取消");
    }
};
} // namespace
bool hasDownloadSource(const fs::path& root, const fs::path& rom) {
    return !lastLink(sourcePath(root, rom)).empty();
}
fs::path downloadRom(HWND owner, Worker& queue, const fs::path& settings, const fs::path& target) {
    wstring exe(32768, 0);
    DWORD size = GetModuleFileNameW(nullptr, exe.data(), DWORD(exe.size()));
    need(size && size < exe.size());
    exe.resize(size);
    DownloadPanel panel(queue, settings, arcadeDownloadFolder.empty() ? fs::path(exe).parent_path() / L"ROM" : arcadeDownloadFolder);
    panel.target = target;
    if (panel.run(owner, L"从链接下载", 550, 243) == 1)
        return panel.output;
    return {};
}
} // namespace gba