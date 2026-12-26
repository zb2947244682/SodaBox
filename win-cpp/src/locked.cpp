#include "pack.h"
#include <bcrypt.h>
#include <fstream>
#include <initguid.h>
#include <7zip/Archive/IArchive.h>
#include <7zip/IPassword.h>

namespace pack {
namespace {
// Use a unique file per operation so concurrent readers can unload independently.
fs::path extractReader() {
    auto resource = FindResourceW(nullptr, L"SODA_ARCHIVE", RT_RCDATA);
    need(resource != nullptr);
    auto size = SizeofResource(nullptr, resource);
    auto bytes = LockResource(LoadResource(nullptr, resource));
    need(bytes && size && size < 16777216);
    GUID id{};
    wchar_t name[40]{};
    need(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id, name, 40));
    auto path = fs::temp_directory_path() / (wstring(L"SodaArchive-") + name + L".dll");
    auto output = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (output == INVALID_HANDLE_VALUE)
        throw L"无法在临时目录创建解压组件";
    DWORD written{};
    bool ok = WriteFile(output, bytes, size, &written, nullptr) && written == size;
    if (!CloseHandle(output) || !ok) {
        DeleteFileW(path.c_str());
        throw L"写入临时解压组件失败";
    }
    return path;
}

// Keep the verified file open without write/delete sharing until the loader maps it.
HMODULE loadReader(const fs::path& path) {
    auto file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        throw L"无法读取临时解压组件";
    Finally close{[&] { CloseHandle(file); }};
    LARGE_INTEGER size{};
    need(GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart < 16777216);
    Bytes data(static_cast<size_t>(size.QuadPart));
    DWORD got{};
    need(ReadFile(file, data.data(), DWORD(data.size()), &got, nullptr) && got == data.size());
    BYTE digest[32]{};
    need(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, data.data(), got, digest, sizeof digest) == 0);
    constexpr BYTE pinned[] = {0x50,0x0D,0xB9,0xEB,0x17,0xF3,0xC2,0x1B,0x72,0x9B,0xA4,0x1D,0xD0,0x2E,0xCF,0xE1,0x82,0x3D,0xA0,0x50,0x28,0xC7,0xE4,0xBA,0x12,0x90,0x84,0xCC,0x74,0xCC,0x36,0x4E};
    need(!memcmp(digest, pinned, sizeof digest));
    auto module = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    need(module != nullptr);
    return module;
}

// The SDK retains these interfaces only for the lifetime of Open/Extract/Close.
// Session owns the stream and callbacks until the archive object has been released.
struct Session final : IInStream, ISequentialOutStream, IArchiveOpenCallback,
                       IArchiveExtractCallback, ICryptoGetTextPassword {
    const wstring& password;
    const fs::path& base;
    const Progress& progress;
    vector<Item> items;
    std::ifstream in;
    HANDLE out = INVALID_HANDLE_VALUE;
    bool asked{}, failed{};
    uint64_t left{}, done{}, total{};
    std::exception_ptr error;
    Session(const fs::path& path, const fs::path& folder, const Progress& update, const wstring& pass)
        : password(pass), base(folder), progress(update), in(path, std::ios::binary) { need(in.good()); }
    ~Session() { finish(); }
    void finish() {
        if (out != INVALID_HANDLE_VALUE) {
            CloseHandle(out);
            out = INVALID_HANDLE_VALUE;
        }
    }
    STDMETHOD(QueryInterface)(REFIID id, void** value) noexcept override {
        *value = nullptr;
        if (id == IID_IUnknown || id == IID_IInStream || id == IID_ISequentialInStream)
            *value = static_cast<IInStream*>(this);
        else if (id == IID_ICryptoGetTextPassword)
            *value = static_cast<ICryptoGetTextPassword*>(this);
        else if (id == IID_IArchiveOpenCallback)
            *value = static_cast<IArchiveOpenCallback*>(this);
        else if (id == IID_IArchiveExtractCallback || id == IID_IProgress)
            *value = static_cast<IArchiveExtractCallback*>(this);
        else if (id == IID_ISequentialOutStream)
            *value = static_cast<ISequentialOutStream*>(this);
        else
            return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    STDMETHOD_(ULONG, AddRef)() noexcept override { return 2; }
    STDMETHOD_(ULONG, Release)() noexcept override { return 1; }
    STDMETHOD(CryptoGetTextPassword)(BSTR* text) noexcept override {
        asked = true;
        *text = nullptr;
        if (password.empty())
            return E_ABORT;
        *text = SysAllocString(password.c_str());
        return *text ? S_OK : E_OUTOFMEMORY;
    }
    STDMETHOD(Read)(void* data, UInt32 n, UInt32* count) noexcept override {
        in.read(static_cast<char*>(data), n);
        if (count)
            *count = UInt32(in.gcount());
        return in.bad() ? E_FAIL : S_OK;
    }
    STDMETHOD(Seek)(Int64 offset, UInt32 origin, UInt64* pos) noexcept override {
        if (origin > 2)
            return E_INVALIDARG;
        in.clear();
        in.seekg(offset, origin == 0 ? std::ios::beg : origin == 1 ? std::ios::cur : std::ios::end);
        if (!in)
            return E_FAIL;
        if (pos)
            *pos = UInt64(in.tellg());
        return S_OK;
    }
    STDMETHOD(SetTotal)(const UInt64*, const UInt64*) noexcept override { return S_OK; }
    STDMETHOD(SetCompleted)(const UInt64*, const UInt64*) noexcept override { return S_OK; }
    STDMETHOD(SetTotal)(UInt64) noexcept override { return S_OK; }
    STDMETHOD(SetCompleted)(const UInt64*) noexcept override { return S_OK; }
    STDMETHOD(PrepareOperation)(Int32) noexcept override { return S_OK; }
    STDMETHOD(GetStream)(UInt32 i, ISequentialOutStream** stream, Int32 mode) noexcept override {
        *stream = nullptr;
        if (mode != NArchive::NExtract::NAskMode::kExtract)
            return S_OK;
        try {
            auto& item = items.at(i);
            auto path = base / item.name;
            fs::create_directories(item.folder ? path : path.parent_path());
            if (!item.folder) {
                out = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
                if (out == INVALID_HANDLE_VALUE)
                    throw L"无法创建文件，请检查文件名和重名项";
                left = item.size;
                *stream = this;
                AddRef();
            }
            return S_OK;
        } catch (...) { error = std::current_exception(); return E_ABORT; }
    }
    STDMETHOD(Write)(const void* data, UInt32 n, UInt32* written) noexcept override {
        DWORD count{};
        if (n > left || !WriteFile(out, data, n, &count, nullptr) || count != n)
            return STG_E_WRITEFAULT;
        left -= n;
        done += n;
        if (written)
            *written = n;
        try { progress(done, total); }
        catch (...) { error = std::current_exception(); return E_ABORT; }
        return S_OK;
    }
    STDMETHOD(SetOperationResult)(Int32 code) noexcept override {
        failed = code != 0 || (out != INVALID_HANDLE_VALUE && left != 0);
        finish();
        return failed ? E_ABORT : S_OK;
    }
    void check(HRESULT rc) {
        if (error)
            std::rethrow_exception(error);
        if (failed || rc != S_OK) {
            if (asked && (rc == E_ABORT || rc == S_FALSE || failed))
                throw PasswordRequired{};
            throw L"压缩包损坏或不支持此加密格式";
        }
    }
};

struct Value : PROPVARIANT {
    Value(IInArchive* archive, UInt32 i, PROPID key) {
        PropVariantInit(this);
        need(archive->GetProperty(i, key, this) == S_OK);
    }
    ~Value() { PropVariantClear(this); }
    bool flag() const { return vt == VT_BOOL && boolVal; }
};
} // namespace

vector<Item> lockedRead(const fs::path& file, const fs::path& base, const Progress& update,
                        const vector<int>& selected, const wstring& password, void (*validate)(const fs::path&)) {
    Session s(file, base, update, password);
    auto reader = extractReader();
    Finally removeReader{[&] { DeleteFileW(reader.c_str()); }};
    auto module = loadReader(reader);
    Finally free{[&] { FreeLibrary(module); }};
    using Factory = HRESULT(WINAPI*)(const GUID*, const GUID*, void**);
    auto create = reinterpret_cast<Factory>(GetProcAddress(module, "CreateObject"));
    need(create != nullptr);
    char sig[8]{};
    s.in.read(sig, 8);
    s.in.clear();
    s.in.seekg(0);
    BYTE type = !memcmp(sig, "Rar!", 4) ? (sig[6] == 1 ? 0xcc : 3) : !memcmp(sig, "7z", 2) ? 7 : 1;
    GUID format{0x23170F69, 0x40C1, 0x278A, {0x10, 0, 0, 1, 0x10, type, 0, 0}};
    IInArchive* archive{};
    need(create(&format, &IID_IInArchive, reinterpret_cast<void**>(&archive)) == S_OK);
    Finally release{[&] { archive->Close(); archive->Release(); }};
    s.check(archive->Open(&s, nullptr, &s));
    UInt32 count{};
    need(archive->GetNumberOfItems(&count) == S_OK && count <= 200000);
    vector<UInt32> indices;
    uint64_t all = 0;
    for (UInt32 i = 0; i < count; ++i) {
        update(0, 0);
        Value path(archive, i, kpidPath), size(archive, i, kpidSize), attrs(archive, i, kpidAttrib);
        need(path.vt == VT_BSTR && path.bstrVal && wcslen(path.bstrVal) == SysStringLen(path.bstrVal));
        fs::path name(path.bstrVal);
        validate(name);
        if (Value(archive, i, kpidSymLink).vt != VT_EMPTY || Value(archive, i, kpidHardLink).vt != VT_EMPTY ||
            Value(archive, i, kpidIsAltStream).flag() || Value(archive, i, kpidIsAnti).flag() ||
            (attrs.vt == VT_UI4 && (attrs.ulVal & FILE_ATTRIBUTE_REPARSE_POINT)))
            throw L"不支持链接或特殊文件";
        bool folder = Value(archive, i, kpidIsDir).flag();
        need(folder || size.vt == VT_UI8);
        auto bytes = folder ? 0 : size.uhVal.QuadPart;
        need(bytes <= (256ull << 30) - all);
        all += bytes;
        s.items.push_back({name, bytes, folder});
        if (selected.empty() || std::binary_search(selected.begin(), selected.end(), int(i))) {
            s.total += bytes;
            indices.push_back(i);
        }
    }
    if (!base.empty() && !indices.empty()) {
        s.check(archive->Extract(indices.data(), UInt32(indices.size()), 0, &s));
        need(s.done == s.total);
        update(s.done, s.total);
    }
    return std::move(s.items);
}
} // namespace pack
