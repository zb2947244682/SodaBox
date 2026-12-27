#include "pack.h"
#include <archive.h>
#include <archive_entry.h>
#include <fstream>
#include <set>
namespace pack {
namespace {
constexpr size_t limit = 200000;
constexpr uint64_t maxBytes = 256ull << 30;
bool sameName(const fs::path& a, const fs::path& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}
struct Stage {
    fs::path dir;
    explicit Stage(const fs::path& parent) {
        GUID id{};
        check(CoCreateGuid(&id));
        wchar_t name[40]{};
        StringFromGUID2(id, name, 40);
        dir = parent / name;
        need(fs::create_directory(dir));
    }
    ~Stage() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    fs::path publish(const fs::path& target, bool folder, Layout layout = Layout::Preserve) {
        auto src = dir / L"content";
        // Inspect the staged output so implicit folders and partial selections work too.
        // Publish the child directly, keeping the same atomic no-overwrite rename.
        if (folder && layout == Layout::AvoidDuplicateRoot) {
            fs::directory_iterator it(src), end;
            if (it != end && it->is_directory() && sameName(it->path().filename(), target.filename())) {
                auto child = it->path();
                if (++it == end)
                    src = std::move(child);
            }
        }
        for (int i = 0; i < 10000; i++) {
            auto dest = target;
            if (i)
                dest = target.parent_path() /
                       ((folder ? target.filename() : target.stem()).wstring() + L" (" + to_wstring(i) +
                        L")" + (folder ? L"" : target.extension().wstring()));
            if (MoveFileW(src.c_str(), dest.c_str()))
                return dest;
            need(fs::exists(dest));
        }
        throw L"重名文件过多，请更换目标位置";
    }
};
void valid(const fs::path& path) {
    if (path.empty() || path.has_root_path() || path.native().size() > 4096)
        throw L"压缩包包含不安全的路径";
    int depth = 0;
    for (auto& part : path) {
        auto s = part.native();
        auto stem = s.substr(0, s.find(L'.'));
        while (!stem.empty() && stem.back() == L' ')
            stem.pop_back();
        CharUpperBuffW(stem.data(), DWORD(stem.size()));
        if (++depth > 128 || s.empty() || s.back() == L'.' || s.back() == L' ' ||
            s.find_first_of(L":<>|?*\"") != wstring::npos ||
            std::any_of(s.begin(), s.end(), [](auto c) { return c < 32; }) || stem == L"CON" ||
            stem == L"PRN" || stem == L"AUX" || stem == L"NUL" || stem == L"CONIN$" || stem == L"CONOUT$" ||
            (stem.size() == 4 && (stem.starts_with(L"COM") || stem.starts_with(L"LPT")) &&
             wstring(L"0123456789¹²³").contains(stem.back())))
            throw L"压缩包包含不安全或 Windows 不支持的名称";
    }
}
void ok(int code) {
    if (code != ARCHIVE_OK)
        throw L"压缩包损坏、加密或格式不受支持";
}
} // namespace
fs::path create(const vector<fs::path>& paths, fs::path target, Progress update, Layout layout) {
    need(!paths.empty());
    // ISO9660 converts wide entry names through the thread locale.
    auto prev = _configthreadlocale(_ENABLE_PER_THREAD_LOCALE);
    std::string old = setlocale(LC_CTYPE, nullptr);
    need(setlocale(LC_CTYPE, ".UTF8") != nullptr);
    Finally restore{[&] {
        setlocale(LC_CTYPE, old.c_str());
        _configthreadlocale(prev);
    }};
    vector<std::pair<fs::path, Item>> files;
    std::set<wstring> roots;
    uint64_t total = 0;
    for (auto& root : paths) {
        auto key = root.filename().wstring();
        CharUpperBuffW(key.data(), DWORD(key.size()));
        if (!roots.insert(key).second)
            throw L"存在同名项目，请先移除重复项";
        bool contents = layout == Layout::AvoidDuplicateRoot && paths.size() == 1 &&
                        sameName(root.filename(), target.stem());
        auto add = [&](const fs::path& p) {
            update(0, 0);
            auto flags = GetFileAttributesW(p.c_str());
            if (flags == INVALID_FILE_ATTRIBUTES || (flags & FILE_ATTRIBUTE_REPARSE_POINT))
                throw L"无法读取源文件或包含链接";
            bool folder = (flags & FILE_ATTRIBUTE_DIRECTORY) != 0;
            auto name = p.lexically_relative(contents && p != root ? root : root.parent_path());
            valid(name);
            if (!_wcsicmp(target.extension().c_str(), L".iso") && p.filename().native().size() > 103)
                throw L"ISO 文件名不能超过 103 个字符，请缩短后重试";
            uint64_t bytes = folder ? 0 : fs::file_size(p);
            if (files.size() >= limit || bytes > maxBytes - total)
                throw L"超出 20 万项或 256 GiB 上限";
            total += bytes;
            files.emplace_back(p, Item{name, bytes, folder});
        };
        add(root);
        if (fs::is_directory(root)) {
            fs::recursive_directory_iterator it(root), end;
            // Validate the root before traversing it. Keep its entry only if empty.
            if (contents && it != end)
                files.pop_back();
            for (; it != end; ++it)
                add(it->path());
        }
    }
    Stage stage(target.parent_path());
    auto a = archive_write_new();
    need(a != nullptr);
    Finally release{[&] { archive_write_free(a); }};
    if (!_wcsicmp(target.extension().c_str(), L".iso")) {
        ok(archive_write_set_format_iso9660(a));
        ok(archive_write_set_options(a, "iso-level=3,joliet=long,!rockridge"));
    } else if (!_wcsicmp(target.extension().c_str(), L".7z"))
        ok(archive_write_set_format_7zip(a));
    else {
        need(!_wcsicmp(target.extension().c_str(), L".zip"));
        ok(archive_write_set_format_zip(a));
        ok(archive_write_set_options(a, "zip:hdrcharset=UTF-8"));
    }
    ok(archive_write_open_filename_w(a, (stage.dir / L"content").c_str()));
    Bytes buf(131072);
    uint64_t done = 0;
    for (auto& [file, item] : files) {
        update(done, total);
        auto e = archive_entry_new();
        need(e != nullptr);
        Finally cleanup{[&] { archive_entry_free(e); }};
        archive_entry_copy_pathname_w(e, item.name.generic_wstring().c_str());
        archive_entry_set_filetype(e, item.folder ? AE_IFDIR : AE_IFREG);
        archive_entry_set_perm(e, item.folder ? 0755 : 0644);
        archive_entry_set_size(e, item.size);
        WIN32_FILE_ATTRIBUTE_DATA info{};
        need(GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &info) != 0);
        auto t = info.ftLastWriteTime;
        archive_entry_set_mtime(
            e, ((int64_t(t.dwHighDateTime) << 32) + t.dwLowDateTime) / 10000000 - 11644473600LL, 0);
        ok(archive_write_header(a, e));
        if (!item.folder) {
            std::ifstream in(file, std::ios::binary);
            need(in.good());
            for (auto left = item.size; left;) {
                auto n = std::min<uint64_t>(left, buf.size());
                need(bool(in.read((char*)buf.data(), n)));
                need(archive_write_data(a, buf.data(), n) == int64_t(n));
                left -= n;
                done += n;
                update(done, total);
            }
            need(in.peek() == EOF && !in.bad());
        }
        ok(archive_write_finish_entry(a));
    }
    ok(archive_write_close(a));
    update(done, total);
    return stage.publish(target, false);
}
vector<Item> read(const fs::path& file, fs::path& target, Progress update, const vector<int>& selected,
                  uint64_t expectedBytes, const wstring& password, Layout layout) {
    auto a = archive_read_new();
    need(a != nullptr);
    Finally release{[&] { archive_read_free(a); }};
    if (!pack::supported(file))
        throw L"仅支持 ZIP、7z、RAR 和 ISO";
    ok(archive_read_support_format_iso9660(a));
    ok(archive_read_support_format_zip(a));
    ok(archive_read_support_format_7zip(a));
    ok(archive_read_support_format_rar(a));
    ok(archive_read_support_format_rar5(a));
    ok(archive_read_open_filename_w(a, file.c_str(), 131072));
    std::unique_ptr<Stage> stage;
    fs::path base;
    if (!target.empty()) {
        stage = std::make_unique<Stage>(target.parent_path());
        base = stage->dir / L"content";
        need(fs::create_directory(base));
    }
    auto protectedArchive = [&] {
        if (stage) {
            stage = std::make_unique<Stage>(target.parent_path());
            base = stage->dir / L"content";
            need(fs::create_directory(base));
        }
        auto result = lockedRead(file, base, update, selected, password, valid);
        if (stage)
            target = stage->publish(target, true, layout);
        return result;
    };
    if (!password.empty())
        return protectedArchive();
    vector<Item> items;
    uint64_t done = 0, total = 0;
    Bytes buf(131072);
    archive_entry* e{};
    for (;;) {
        update(done, expectedBytes);
        int rc = archive_read_next_header(a, &e);
        if (rc == ARCHIVE_EOF)
            break;
        if (rc != ARCHIVE_OK && _wcsicmp(file.extension().c_str(), L".iso"))
            return protectedArchive();
        ok(rc);
        if (archive_entry_is_encrypted(e))
            return protectedArchive();
        auto p = archive_entry_pathname_w(e);
        bool folder = archive_entry_filetype(e) == AE_IFDIR;
        if (!p || archive_entry_symlink_w(e) || archive_entry_hardlink_w(e) ||
            (!folder && archive_entry_filetype(e) != AE_IFREG))
            throw L"不支持链接或特殊文件";
        fs::path name = p;
        if (folder && !name.has_filename())
            name = name.parent_path();
        if (folder && name == L".")
            continue;
        if (!name.empty() && *name.begin() == L".")
            name = fs::path(name.native().substr(2));
        valid(name);
        uint64_t size = archive_entry_size(e);
        if (items.size() >= limit || size > maxBytes - total)
            throw L"超出 20 万项或 256 GiB 上限";
        total += size;
        items.push_back({name, size, folder});
        if (!stage || (!selected.empty() &&
                       !std::binary_search(selected.begin(), selected.end(), int(items.size() - 1))))
            continue;
        auto out = base / name;
        if (folder) {
            fs::create_directories(out);
            continue;
        }
        fs::create_directories(out.parent_path());
        HANDLE handle =
            CreateFileW(out.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            throw L"无法创建文件，请检查路径长度或包内重名";
        Finally close{[&] { CloseHandle(handle); }};
        uint64_t left = size;
        for (;;) {
            auto n = archive_read_data(a, buf.data(), buf.size());
            if (!n)
                break;
            if (n < 0 || uint64_t(n) > left)
                throw L"解压失败，请检查密码保护或文件完整性";
            DWORD written{};
            need(WriteFile(handle, buf.data(), DWORD(n), &written, nullptr) && written == DWORD(n));
            left -= n;
            done += n;
            update(done, expectedBytes);
        }
        need(!left);
        auto seconds = archive_entry_mtime(e);
        if (seconds > 0 && seconds < 32503680000LL) {
            uint64_t ticks = (seconds + 11644473600LL) * 10000000;
            FILETIME ft{DWORD(ticks), DWORD(ticks >> 32)};
            SetFileTime(handle, nullptr, nullptr, &ft);
        }
    }
    ok(archive_read_close(a));
    update(done, expectedBytes);
    if (stage)
        target = stage->publish(target, true, layout);
    return items;
}
} // namespace pack
