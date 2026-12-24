#include "soda.h"
#include "pack.h"
#include "download_http.h"
#include <wincrypt.h>
#include <shlwapi.h>
#include <sqlite3.h>
#include <shobjidl.h>
namespace soda {
Bytes read(const fs::path& path, uint64_t limit) {
    auto n = fs::file_size(path);
    require(n <= limit, L"文件过大");
    Bytes b(n);
    require(bool(std::ifstream(path, std::ios::binary).read((char*)b.data(), n)));
    return b;
}
void write(const fs::path& path, std::span<const BYTE> b) {
    auto tmp = dir(path.parent_path()) / unique();
    Finally rm{[&] { DeleteFileW(tmp.c_str()); }};
    std::ofstream f(tmp, std::ios::binary);
    f.write((const char*)b.data(), b.size());
    f.close();
    require(f.good() &&
            MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH));
}
static fs::path record(const fs::path& file, const wchar_t* type) {
    auto path = fs::absolute(file).wstring();
    CharUpperBuffW(path.data(), DWORD(path.size()));
    auto bytes = utf8(path);
    std::array<BYTE, 32> hash{};
    require(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, (BYTE*)bytes.data(), ULONG(bytes.size()),
                       hash.data(), 32) == 0);
    wstring id;
    for (auto b : hash)
        id += std::format(L"{:02X}", b);
    return data / type / id;
}
wstring original(const fs::path& file) {
    try {
        auto bytes = read(record(file, L"origins"), 65536);
        DATA_BLOB input{DWORD(bytes.size()), bytes.data()}, out{};
        if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                                &out))
            return {};
        Finally cleanup{[&] { LocalFree(out.pbData); }};
        return wide(string((char*)out.pbData, out.cbData));
    } catch (...) {
        return {};
    }
}
void remember(const fs::path& file, const wstring& url) {
    auto p = record(file, L"origins");
    if (url.empty()) {
        DeleteFileW(p.c_str());
        return;
    }
    auto bytes = utf8(url);
    DATA_BLOB input{DWORD(bytes.size()), (BYTE*)bytes.data()}, out{};
    require(CryptProtectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out) !=
            0);
    Finally cleanup{[&] { LocalFree(out.pbData); }};
    write(p, {out.pbData, out.cbData});
}
wstring alias(const fs::path& file) {
    auto p = record(file, L"labels");
    if (fs::exists(p)) {
        auto b = read(p, 4096);
        return wide(string(b.begin(), b.end()));
    }
    return file.stem().wstring();
}
void renameGame(const fs::path& file, const wstring& name) {
    auto p = record(file, L"labels");
    if (name.empty()) {
        fs::remove(p);
        return;
    }
    auto b = utf8(name.substr(0, 80));
    write(p, {(BYTE*)b.data(), b.size()});
}
void migrateNames() {
    auto old = data / L"names.json";
    auto flag = data / L"labels.migrated";
    if (!fs::exists(old) || fs::exists(flag))
        return;
    auto b = read(old, 8 << 20);
    sqlite3* db{};
    sqlite3_stmt* query{};
    Finally done{[&] {
        sqlite3_finalize(query);
        sqlite3_close(db);
    }};
    if (sqlite3_open(":memory:", &db) ||
        sqlite3_prepare_v2(db, "SELECT key,value FROM json_each(?) WHERE type='text'", -1, &query, nullptr))
        return;
    sqlite3_bind_text(query, 1, (const char*)b.data(), int(b.size()), SQLITE_STATIC);
    int result;
    while ((result = sqlite3_step(query)) == SQLITE_ROW) {
        auto p = wide((const char*)sqlite3_column_text(query, 0));
        if (fs::path(p).is_absolute() && !fs::exists(record(p, L"labels")))
            renameGame(p, wide((const char*)sqlite3_column_text(query, 1)));
    }
    if (result == SQLITE_DONE)
        write(flag, {});
}
fs::path selectFile(HWND owner, const System& c) {
    ComPtr<IFileOpenDialog> dlg;
    check(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)));
    std::wistringstream in(c.formats);
    wstring ext, filter;
    while (in >> ext)
        filter += (filter.empty() ? L"*." : L";*.") + ext;
    COMDLG_FILTERSPEC f{c.title.c_str(), filter.c_str()};
    check(dlg->SetFileTypes(1, &f));
    check(dlg->SetOptions(FOS_FILEMUSTEXIST | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR));
    if (dlg->Show(owner) != S_OK)
        return {};
    ComPtr<IShellItem> item;
    check(dlg->GetResult(&item));
    PWSTR p{};
    check(item->GetDisplayName(SIGDN_FILESYSPATH, &p));
    Finally release{[&] { CoTaskMemFree(p); }};
    return p;
}
static wstring header(HINTERNET h, DWORD id) {
    DWORD length = 0;
    WinHttpQueryHeaders(h, id, nullptr, nullptr, &length, nullptr);
    if (!length || length > 65536)
        return {};
    wstring text(length / 2, 0);
    if (!WinHttpQueryHeaders(h, id, nullptr, text.data(), &length, nullptr))
        return {};
    text.resize(length / 2);
    return text;
}
static wstring fetch(Task& t, const wstring& url, const fs::path& target, uint64_t limit) {
    using namespace sodaHttp;
    URL_COMPONENTS u{};
    u.dwStructSize = sizeof u;
    u.dwHostNameLength = u.dwUrlPathLength = u.dwExtraInfoLength = u.dwUserNameLength = u.dwPasswordLength =
        DWORD(-1);
    require(url.size() < 8192 && WinHttpCrackUrl(url.c_str(), 0, 0, &u) && u.dwHostNameLength &&
                !u.dwUserNameLength && !u.dwPasswordLength &&
                (u.nScheme == INTERNET_SCHEME_HTTP || u.nScheme == INTERNET_SCHEME_HTTPS),
            L"请填写有效的 HTTP 或 HTTPS 链接");
    wstring host(u.lpszHostName, u.dwHostNameLength),
        path = u.dwUrlPathLength ? wstring(u.lpszUrlPath, u.dwUrlPathLength) : L"/";
    auto resource =
        encodedResource(path + (u.dwExtraInfoLength ? wstring(u.lpszExtraInfo, u.dwExtraInfoLength) : L""));
    for (int attempt = 0;; attempt++) {
        t.test();
        t.report(L"正在连接 " + host);
        try {
            HttpHandle session(
                WinHttpOpen(L"Soda", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0));
            WinHttpSetTimeouts(session.value, 5000, 5000, 6000, 10000);
            HttpHandle server(WinHttpConnect(session.value, host.c_str(), u.nPort, 0));
            HttpHandle request(
                WinHttpOpenRequest(server.value, L"GET", resource.c_str(), nullptr, nullptr, nullptr,
                                   u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
            auto h = request.value;
            DWORD off = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
            need(WinHttpSetOption(h, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off));
            need(WinHttpSendRequest(h, nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(h, nullptr));
            int status = _wtoi(header(h, WINHTTP_QUERY_STATUS_CODE).c_str());
            need(status < 500 && status != 408 && status != 425 && status != 429);
            require(status == 200, L"下载失败 · HTTP " + to_wstring(status));
            auto length = _wtoi64(header(h, WINHTTP_QUERY_CONTENT_LENGTH).c_str());
            require(length >= 0 && uint64_t(length) <= limit, L"文件过大");
            auto mime = lower(header(h, WINHTTP_QUERY_CONTENT_TYPE));
            require(!mime.starts_with(L"text/") && !mime.starts_with(L"application/json"), L"需要游戏直链");
            auto name = path.substr(path.find_last_of('/') + 1),
                 disp = header(h, WINHTTP_QUERY_CONTENT_DISPOSITION);
            if (auto p = StrStrIW(disp.c_str(), L"filename*=UTF-8''"))
                name = p + 17;
            else if (auto q = StrStrIW(disp.c_str(), L"filename="))
                name = q + 9;
            name = name.substr(0, name.find(';'));
            if (name.size() > 1 && name.front() == '"' && name.back() == '"')
                name = name.substr(1, name.size() - 2);
            if (name.find('%') != wstring::npos) {
                auto raw = utf8(name);
                string decoded;
                for (size_t i = 0; i < raw.size(); i++) {
                    if (raw[i] == '%' && i + 2 < raw.size() && isxdigit((unsigned char)raw[i + 1]) &&
                        isxdigit((unsigned char)raw[i + 2])) {
                        decoded += char(std::stoi(raw.substr(i + 1, 2), nullptr, 16));
                        i += 2;
                    } else
                        decoded += raw[i];
                }
                name = wide(decoded);
            }
            std::ofstream file(target, std::ios::binary);
            Bytes b(128 * 1024);
            uint64_t done = 0;
            auto start = GetTickCount64();
            for (;;) {
                t.test();
                DWORD n{};
                need(WinHttpReadData(h, b.data(), DWORD(b.size()), &n));
                if (!n)
                    break;
                done += n;
                require(done <= limit, L"超出平台大小限制");
                require(bool(file.write((char*)b.data(), n)));
                t.report(std::format(L"下载 {:.1f} MiB   {}   {:.1f} KiB/s", done / 1048576.,
                                     length ? to_wstring(done * 100 / length) + L"%" : L"",
                                     done * 1000. / 1024 / (GetTickCount64() - start + 1)));
            }
            file.close();
            require(file.good());
            need(!length || done == uint64_t(length));
            return name;
        } catch (const std::runtime_error&) {
            require(attempt < 10, L"网络错误，已重试 10 次");
            for (int left = 5 * (attempt + 1); left; --left) {
                t.report(std::format(L"网络中断 · {} 秒后重试 {}/10", left, attempt + 1));
                for (int j = 0; j < 10; j++) {
                    t.test();
                    Sleep(100);
                }
            }
        }
    }
}
void bundle(Task& t, const System& c, const fs::path& path) {
    const auto base = path.stem().wstring();
    const auto home = data / c.id;
    const auto root = dir(home / L"exports") / unique();
    require(fs::create_directory(root));
    Finally clean{[&] {
        std::error_code ec;
        fs::remove_all(root, ec);
    }};
    auto folder = dir(root / base);
    auto link = [&](const fs::path& file, const fs::path& dest) {
        if (!fs::is_regular_file(file))
            return;
        std::error_code ec;
        fs::create_hard_link(file, dest, ec);
        if (ec)
            require(fs::copy_file(file, dest));
    };
    link(home / L"saves" / (base + L".srm"), folder / L"portable.srm");
    for (int slot = 1; slot <= 9; slot++) {
        auto state =
            home / L"states" / (base + (slot == 1 ? wstring{} : L".slot-" + to_wstring(slot)) + L".state");
        link(state, folder / state.filename());
    }
    if (!t.clip.empty())
        link(t.clip, folder / t.clip.filename());
    if (!t.start.empty())
        link(t.start, folder / t.start.filename());
    Pic snapshot;
    {
        std::lock_guard lock(t.mutex);
        snapshot = t.frame;
    }
    if (snapshot)
        write(folder / (base + L".png"), png(*snapshot));
    auto marker = root / L"soda-platform.txt";
    auto text = utf8(c.id);
    write(marker, {reinterpret_cast<const BYTE*>(text.data()), text.size()});
    auto target = dir(c.zip().folder()) / (base + L"-" + to_wstring(GetTickCount64()) + L".zip");
    auto saved = pack::create({path, folder, marker}, target, [&](uint64_t done, uint64_t total) {
        t.test();
        t.report(L"导出 ZIP · " + to_wstring(done * 100 / std::max<uint64_t>(1, total)) + L"%");
    });
    t.report(L"已导出 · " + saved.wstring());
}
void install(Task& t, const System& c, const fs::path& local, const wstring& url, const fs::path& replace) {
    auto folder = dir(c.folder()), tmp = folder / unique(), part = folder / unique();
    Finally clean{[&] {
        DeleteFileW(tmp.c_str());
        DeleteFileW(part.c_str());
    }};
    uint64_t limit = 512ULL << 20;
    auto source = local.empty() ? tmp : local;
    wstring name = local.empty() ? fetch(t, url, tmp, limit + (8 << 20)) : local.filename().wstring();
    auto size = fs::file_size(source);
    require(size > 0 && size <= (16ULL << 30), L"文件大小异常");
    DWORD magic = 0;
    std::ifstream(source, std::ios::binary).read((char*)&magic, 4);
    bool zip = magic == 0x04034b50 && c.id != L"arcade";
    if (!zip && c.id != L"arcade")
        require(lower(fs::path(name).extension().wstring()) != L".zip", L"ZIP 格式不正确");
    Bytes ram;
    fs::path ramFolder;
    bool tagged = false, nativeSave = false;
    if (zip) {
        t.report(L"正在校验并解压 ZIP");
        auto a = archive_read_new();
        Finally end{[&] { archive_read_free(a); }};
        archive_read_support_format_zip(a);
        require(archive_read_open_filename_w(a, source.c_str(), 65536) == ARCHIVE_OK, L"无法读取 ZIP");
        archive_entry* entry{};
        int count = 0, rc;
        name.clear();
        while ((rc = archive_read_next_header(a, &entry)) == ARCHIVE_OK) {
            t.test();
            require(++count <= 10000, L"压缩包条目过多");
            auto p = archive_entry_pathname_w(entry);
            require(p != nullptr, L"无法识别文件名");
            fs::path path = p;
            require(!path.has_root_path() &&
                        std::find(path.begin(), path.end(), fs::path(L"..")) == path.end(),
                    L"压缩包路径无效");
            if (archive_entry_filetype(entry) == AE_IFDIR)
                continue;
            require(archive_entry_filetype(entry) == AE_IFREG && !archive_entry_is_encrypted(entry),
                    L"不支持加密文件或链接");
            const bool handheldSave = c.id == L"nds" &&
                                      lower(path.extension().wstring()) == L".sav" &&
                                      path.parent_path() == path.stem();
            if (path == L"soda-platform.txt" || path.filename() == L"portable.srm" || handheldSave) {
                auto n = archive_entry_size(entry);
                bool marker = path == L"soda-platform.txt";
                require(n > 0 && n <= (marker ? 64 : 64 << 20) && (marker ? !tagged : ram.empty()),
                        L"压缩包数据不合法");
                Bytes content(size_t(n), 0);
                size_t pos = 0;
                while (pos < content.size()) {
                    auto got = archive_read_data(a, content.data() + pos, content.size() - pos);
                    require(got > 0, L"存档不完整");
                    pos += size_t(got);
                }
                if (marker) {
                    require(string(content.begin(), content.end()) == utf8(c.id), L"ZIP 平台不匹配");
                    tagged = true;
                } else {
                    nativeSave = handheldSave;
                    ramFolder = path.parent_path();
                    ram = std::move(content);
                }
                continue;
            }
            if (!c.accepts(path))
                continue;
            require(name.empty(), L"请选择仅含一个匹配游戏的 ZIP");
            name = path.filename().wstring();
            std::ofstream out(part, std::ios::binary);
            Bytes buf(131072);
            uint64_t total = 0;
            for (;;) {
                t.test();
                auto n = archive_read_data(a, buf.data(), buf.size());
                if (!n)
                    break;
                require(n > 0 && (total += n) <= limit, L"ZIP 校验失败或游戏过大");
                require(bool(out.write((char*)buf.data(), n)));
            }
            out.close();
            require(out.good());
        }
        require(rc == ARCHIVE_EOF && !name.empty(), L"ZIP 中未找到匹配的游戏或压缩包损坏");
        source = part;
    }
    if (!fs::path(name).has_extension() && c.formats.find(' ') == wstring::npos)
        name += L"." + c.formats;
    require(c.accepts(name) && safe(name), L"文件不属于所选平台");
    size = fs::file_size(source);
    require(size >= 16 && size <= limit, L"文件大小异常");
    std::array<BYTE, 512> head{};
    std::ifstream(source, std::ios::binary).read((char*)head.data(), 512);
    require(head[0] != '<', L"游戏文件头异常");
    if (c.id == L"nds")
        for (int offset : {32, 48}) {
            DWORD pos, len;
            memcpy(&pos, head.data() + offset, 4);
            memcpy(&len, head.data() + offset + 12, 4);
            require(pos >= 512 && len && uint64_t(pos) + len <= size, L"NDS 文件头异常");
        }
    auto target = replace.empty() ? folder / name : replace;
    require(lower(target.extension().wstring()) == lower(fs::path(name).extension().wstring()),
            L"更新格式不一致");
    if (!zip && !local.empty()) {
        t.report(L"正在导入 " + name);
        std::ifstream in(source, std::ios::binary);
        std::ofstream out(part, std::ios::binary);
        Bytes buf(1 << 20);
        for (uint64_t i = 0; i < size;) {
            t.test();
            auto n = std::min<uint64_t>(size - i, buf.size());
            require(bool(in.read((char*)buf.data(), n)) && bool(out.write((char*)buf.data(), n)));
            i += n;
        }
        out.close();
        require(out.good());
        source = part;
    }
    t.test();
    require(MoveFileExW(source.c_str(), target.c_str(), replace.empty() ? 0 : MOVEFILE_REPLACE_EXISTING) !=
                0,
            L"同名文件已存在或正在使用，未覆盖");
    if ((nativeSave || tagged) && !ram.empty() && replace.empty() && ramFolder == target.stem()) {
        auto saved = dir(data / c.id / L"saves") / (target.stem().wstring() + L".srm");
        if (!fs::exists(saved)) {
            auto stage = saved.parent_path() / unique();
            Finally discard{[&] { DeleteFileW(stage.c_str()); }};
            write(stage, ram);
            require(MoveFileW(stage.c_str(), saved.c_str()) != 0, L"游戏已导入，存档已存在或无法写入");
        }
    }
    remember(target, url);
    t.report(L"已保存 · " + target.filename().wstring());
}
} // namespace soda
