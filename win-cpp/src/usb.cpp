#include "usb.h"
#include <winioctl.h>
#include <wbemidl.h>
namespace usb {
namespace {
struct Handle {
    HANDLE value;
    explicit Handle(HANDLE h) : value(h) { need(value != INVALID_HANDLE_VALUE); }
    Handle(const Handle&) = delete;
    ~Handle() { CloseHandle(value); }
};
DWORD diskNumber(const wstring& id, bool requireUsb) {
    Handle h(CreateFile(id.substr(0, id.size() - 1).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                        OPEN_EXISTING, 0, nullptr));
    DWORD got{};
    STORAGE_DEVICE_NUMBER dev{};
    need(DeviceIoControl(h.value, IOCTL_STORAGE_GET_DEVICE_NUMBER, nullptr, 0, &dev, sizeof(dev), &got,
                         nullptr) &&
         got >= sizeof(dev) && dev.DeviceType == FILE_DEVICE_DISK);
    if (requireUsb) {
        STORAGE_PROPERTY_QUERY query{};
        query.PropertyId = StorageDeviceProperty;
        query.QueryType = PropertyStandardQuery;
        alignas(STORAGE_DEVICE_DESCRIPTOR) BYTE buf[4096]{};
        need(DeviceIoControl(h.value, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), buf, sizeof(buf),
                             &got, nullptr) &&
             got >= sizeof(STORAGE_DEVICE_DESCRIPTOR));
        auto desc = reinterpret_cast<STORAGE_DEVICE_DESCRIPTOR*>(buf);
        need(desc->BusType == BusTypeUsb && desc->RemovableMedia);
    }
    return dev.DeviceNumber;
}
wstring volume(const fs::path& dir) {
    wchar_t root[MAX_PATH]{}, id[MAX_PATH]{};
    need(GetVolumePathName(dir.c_str(), root, MAX_PATH) &&
         GetVolumeNameForVolumeMountPoint(root, id, MAX_PATH));
    return id;
}
Drive inspect(wstring root) {
    need(GetDriveType(root.c_str()) == DRIVE_REMOVABLE);
    Drive d;
    d.root = root;
    d.id = volume(root);
    d.disk = diskNumber(d.id, true);
    wchar_t win[MAX_PATH]{}, label[MAX_PATH]{};
    need(GetWindowsDirectory(win, MAX_PATH) && diskNumber(volume(win), false) != d.disk);
    ULARGE_INTEGER free{}, total{};
    DWORD flags{};
    need(GetVolumeInformation(d.id.c_str(), label, MAX_PATH, &d.serial, nullptr, &flags, nullptr, 0) &&
         !(flags & FILE_READ_ONLY_VOLUME));
    need(GetDiskFreeSpaceEx(d.id.c_str(), &free, &total, nullptr) != 0);
    d.free = free.QuadPart;
    d.capacity = total.QuadPart;
    d.label = label;
    return d;
}
void verify(const Drive& d) {
    auto now = inspect(d.root);
    need(d.id == now.id && d.serial == now.serial && d.disk == now.disk && d.capacity == now.capacity);
}
struct Bstr {
    BSTR value;
    explicit Bstr(const wchar_t* s) : value(SysAllocString(s)) { need(value != nullptr); }
    Bstr(const Bstr&) = delete;
    ~Bstr() { SysFreeString(value); }
    operator BSTR() const { return value; }
};
struct Variant : VARIANT {
    Variant() { VariantInit(this); }
    Variant(const Variant&) = delete;
    ~Variant() { VariantClear(this); }
};
void formatVolume(const Drive& d, const wchar_t* type, const wstring& label, const Cancel& cancel) {
    ComPtr<IWbemLocator> locator;
    check(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&locator)));
    ComPtr<IWbemServices> service;
    check(locator->ConnectServer(Bstr(L"ROOT\\Microsoft\\Windows\\Storage"), nullptr, nullptr, nullptr,
                                 WBEM_FLAG_CONNECT_USE_MAX_WAIT, nullptr, nullptr, &service));
    check(CoSetProxyBlanket(service.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                            RPC_C_AUTHN_LEVEL_PKT_PRIVACY, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr,
                            EOAC_NONE));
    ComPtr<IEnumWbemClassObject> volumes;
    check(service->CreateInstanceEnum(
        Bstr(L"MSFT_Volume"), WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_ENSURE_LOCATABLE, nullptr, &volumes));
    for (;;) {
        ComPtr<IWbemClassObject> vol;
        ULONG count{};
        check(volumes->Next(10000, 1, &vol, &count));
        need(count == 1);
        Variant path;
        check(vol->Get(L"Path", 0, &path, nullptr, nullptr));
        if (path.vt != VT_BSTR || !path.bstrVal || _wcsicmp(d.id.c_str(), path.bstrVal))
            continue;
        Variant target;
        check(vol->Get(L"__PATH", 0, &target, nullptr, nullptr));
        need(target.vt == VT_BSTR && target.bstrVal);
        ComPtr<IWbemClassObject> cls, method, args, result;
        check(service->GetObject(Bstr(L"MSFT_Volume"), 0, nullptr, &cls, nullptr));
        check(cls->GetMethod(L"Format", 0, &method, nullptr));
        check(method->SpawnInstance(0, &args));
        auto put = [&](const wchar_t* key, const wchar_t* value) {
            Variant v;
            v.vt = VT_BSTR;
            v.bstrVal = SysAllocString(value);
            need(v.bstrVal != nullptr);
            check(args->Put(key, 0, &v, 0));
        };
        put(L"FileSystem", type);
        put(L"FileSystemLabel", label.c_str());
        Variant no;
        no.vt = VT_BOOL;
        no.boolVal = VARIANT_FALSE;
        check(args->Put(L"Full", 0, &no, 0));
        check(args->Put(L"Force", 0, &no, 0));
        verify(d);
        need(!*cancel);
        check(
            service->ExecMethod(target.bstrVal, Bstr(L"Format"), 0, nullptr, args.Get(), &result, nullptr));
        Variant code;
        check(result->Get(L"ReturnValue", 0, &code, nullptr, nullptr));
        need(code.vt == VT_I4 && code.lVal == 0);
        return;
    }
}
void plain(const fs::path& p) {
    auto attrs = GetFileAttributes(p.c_str());
    need(attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_REPARSE_POINT));
}
struct Transfer {
    const Cancel& cancel;
    Report report;
    State state;
    ULONGLONG tick{};
    static DWORD CALLBACK progress(LARGE_INTEGER, LARGE_INTEGER done, LARGE_INTEGER, LARGE_INTEGER, DWORD,
                                   DWORD, HANDLE, HANDLE, LPVOID ctx) {
        auto& t = *static_cast<Transfer*>(ctx);
        if (*t.cancel)
            return PROGRESS_CANCEL;
        auto now = GetTickCount64();
        if (now - t.tick >= 150) {
            t.tick = now;
            try {
                t.report({t.state.bytes + uint64_t(done.QuadPart), t.state.skipped});
            } catch (...) {
                return PROGRESS_CANCEL;
            }
        }
        return PROGRESS_CONTINUE;
    }
};
} // namespace
vector<Drive> enumerate() {
    vector<Drive> result;
    auto drives = GetLogicalDrives();
    for (int i = 0; i < 26; i++)
        if (drives & (1u << i)) {
            try {
                result.push_back(inspect(wstring(1, wchar_t(L'A' + i)) + L":\\"));
            } catch (...) {
            }
        }
    return result;
}
Plan scan(fs::path source, const Cancel& cancel) {
    Plan plan;
    plan.source = fs::canonical(source);
    plain(plan.source);
    for (auto& entry : fs::recursive_directory_iterator(plan.source)) {
        need(!*cancel);
        plain(entry.path());
        auto rel = entry.path().lexically_relative(plan.source);
        need(!rel.empty() && !rel.is_absolute() && *rel.begin() != L"..");
        if (entry.is_directory())
            plan.folders.push_back(rel);
        else {
            need(entry.is_regular_file());
            auto size = entry.file_size();
            need(size <= UINT64_MAX - plan.total);
            plan.files.emplace_back(rel, size);
            plan.total += size;
        }
    }
    if (plan.files.empty())
        throw L"源目录没有文件，已停止";
    return plan;
}
State copy(const Plan& plan, const fs::path& target, bool append, const Cancel& cancel, Report report) {
    Transfer t{cancel, report, {}};
    for (auto& rel : plan.folders) {
        need(!*cancel);
        fs::create_directory(target / rel);
        plain(target / rel);
    }
    GUID guid{};
    check(CoCreateGuid(&guid));
    wchar_t id[40]{};
    need(StringFromGUID2(guid, id, 40) > 0);
    auto tmp = target / (wstring(id) + L".tmp");
    for (auto& [rel, size] : plan.files) {
        need(!*cancel);
        auto dest = target / rel, src = plan.source / rel;
        plain(src);
        need(fs::file_size(src) == size);
        if (fs::exists(dest)) {
            plain(dest);
            if (append && fs::file_size(dest) == size) {
                t.state.bytes += size;
                ++t.state.skipped;
                continue;
            }
        }
        need(CopyFileEx(src.c_str(), tmp.c_str(), Transfer::progress, &t, nullptr,
                        COPY_FILE_FAIL_IF_EXISTS) != 0);
        Finally cleanup{[&] { DeleteFile(tmp.c_str()); }};
        need(!*cancel && fs::file_size(tmp) == size);
        need(MoveFileEx(tmp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING) != 0);
        t.state.bytes += size;
    }
    report(t.state);
    return t.state;
}
void execute(const Plan& plan, const Drive& drive, int mode, int ordinal, const Cancel& cancel,
             Report report) {
    verify(drive);
    need(diskNumber(volume(plan.source), false) != drive.disk);
    if (mode) {
        if (plan.total > drive.capacity)
            throw L"容量不足";
        need(!*cancel);
        auto label = L"U" + to_wstring(ordinal);
        try {
            formatVolume(drive, mode == 1 ? L"NTFS" : L"exFAT", label, cancel);
        } catch (...) {
            throw L"格式化失败，已停止";
        }
        auto now = inspect(drive.root);
        need(now.disk == drive.disk && now.id == drive.id && now.label == label);
    }
    need(!*cancel);
    copy(plan, drive.id, mode == 0, cancel, report);
}
void shutdown() {
    HANDLE token{};
    need(OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token) != 0);
    Handle guard(token);
    TOKEN_PRIVILEGES privileges{}, previous{};
    privileges.PrivilegeCount = 1;
    need(LookupPrivilegeValue(nullptr, SE_SHUTDOWN_NAME, &privileges.Privileges[0].Luid) != 0);
    privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    DWORD n{};
    need(AdjustTokenPrivileges(token, FALSE, &privileges, sizeof(previous), &previous, &n) &&
         GetLastError() == ERROR_SUCCESS);
    Finally reset{[&] { AdjustTokenPrivileges(token, FALSE, &previous, 0, nullptr, nullptr); }};
    need(ExitWindowsEx(EWX_POWEROFF, SHTDN_REASON_MAJOR_APPLICATION | SHTDN_REASON_FLAG_PLANNED) != 0);
}
} // namespace usb
