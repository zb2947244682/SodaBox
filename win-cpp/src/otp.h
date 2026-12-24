#pragma once
#include "base.h"
namespace otp {
struct Account {
    wstring issuer, name, secret, type = L"TOTP", algorithm = L"SHA1", note, group, tags, icon = L"letter";
    int digits = 6, period = 30, color{}, order{};
    long long counter{}, uses{}, last{}, created{}, deleted{};
    bool star{}, pin{};
    wstring title() const {
        return issuer.empty() ? name : name.empty() ? issuer : issuer + L"  ·  " + name;
    }
    bool duplicate(const Account& b) const {
        return issuer == b.issuer && name == b.name && secret == b.secret;
    }
    void validate();
};
using List = vector<Account>;
enum Format { Encrypted, Json, Csv, Links };
wstring code(const Account&, long long seconds, bool next = false);
wstring link(const Account&);
List parse(wstring);
Bytes encode(const List&, Format, const wstring& password = L"", bool local = false);
List unpack(Bytes, const wstring& password = L"");
List load(const fs::path&);
void save(const fs::path&, const List&);
List readBackup(const fs::path&, const wstring&);
List scan(const Pixels&);
int merge(List&, const List&, int strategy);
fs::path dialog(HWND, int format = -1);
bool copyCode(HWND, const wstring&);
void clearCopy(HWND);
Pic cameraFrame(UINT, UINT, const BYTE*, size_t, size_t, LONG);
List cameraScan(const std::atomic_bool&, const std::function<void(Pic)>&);
} // namespace otp
