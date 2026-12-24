#include "otp.h"
#include <bcrypt.h>
#include <wincrypt.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <fstream>
#include <ctime>
#include <bit>
#include <map>
#include "quirc/quirc.h"
namespace otp {
namespace {
using namespace winrt::Windows::Data::Json;
constexpr size_t maxFile = 8 << 20, maxRows = 5000;
constexpr wchar_t alphabet[] = L"ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
wstring upper(wstring s) {
    for (auto& c : s)
        if (c >= L'a' && c <= L'z')
            c -= 32;
    return s;
}
Bytes base32(const wstring& s) {
    Bytes bytes;
    unsigned value = 0, bits = 0;
    for (auto c : s) {
        auto pos = wcschr(alphabet, c);
        need(pos && c);
        value = (value << 5) | unsigned(pos - alphabet);
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            bytes.push_back(BYTE(value >> bits));
        }
    }
    need(!bytes.empty() && bits < 5);
    return bytes;
}
wstring base32Text(std::string_view bytes) {
    wstring out;
    unsigned value = 0, bits = 0;
    for (unsigned char c : bytes) {
        value = (value << 8) | c;
        bits += 8;
        while (bits >= 5) {
            bits -= 5;
            out += alphabet[(value >> bits) & 31];
        }
    }
    if (bits)
        out += alphabet[(value << (5 - bits)) & 31];
    return out;
}
Bytes utf8(const wstring& s) {
    auto t = winrt::to_string(s);
    return Bytes(t.begin(), t.end());
}
wstring wide(std::string_view s) {
    if (s.empty())
        return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0);
    need(n > 0);
    wstring out(n, 0);
    need(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), out.data(), n) == n &&
         out.find(L'\0') == wstring::npos);
    return out;
}
wstring escape(const wstring& s) {
    wstring out;
    constexpr auto hex = L"0123456789ABCDEF";
    for (auto c : utf8(s)) {
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || strchr("-_.~", c))
            out += c;
        else {
            out += L'%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}
wstring unescape(const wstring& s) {
    auto str = winrt::to_string(s);
    std::string out;
    for (size_t i = 0; i < str.size(); i++) {
        if (str[i] != '%') {
            out += str[i];
            continue;
        }
        need(i + 2 < str.size() && isxdigit(BYTE(str[i + 1])) && isxdigit(BYTE(str[i + 2])));
        out += char(std::stoi(str.substr(i + 1, 2), nullptr, 16));
        i += 2;
    }
    return wide(out);
}
long long number(const wstring& s) {
    size_t end{};
    auto value = std::stoll(s, &end);
    need(end == s.size());
    return value;
}
int integer(const wstring& s) {
    auto n = number(s);
    need(n >= INT_MIN && n <= INT_MAX);
    return int(n);
}
// TokenShield v1 stores the iteration count in network byte order, followed by salt, IV and ciphertext +
// tag.
Bytes crypt(Bytes& data, const wstring& password, bool encrypt) {
    need(!password.empty() && password.size() <= 1024);
    Bytes header = {'T', 'S', 'B', 'K', 1, 0, 9, 0x27, 0xc0};
    if (encrypt) {
        header.resize(37);
        need(BCryptGenRandom(nullptr, header.data() + 9, 28, BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0);
    } else {
        need(data.size() > 53 && std::equal(header.begin(), header.begin() + 5, data.begin()));
        header.assign(data.begin(), data.begin() + 37);
    }
    unsigned rounds = 0;
    for (int i = 5; i < 9; i++)
        rounds = (rounds << 8) | header[i];
    need(rounds >= 100000 && rounds <= 5000000);
    auto pwd = utf8(password);
    BYTE key[32]{};
    Finally wipe{[&] {
        SecureZeroMemory(key, sizeof key);
        SecureZeroMemory(pwd.data(), pwd.size());
    }};
    need(BCryptDeriveKeyPBKDF2(BCRYPT_HMAC_SHA256_ALG_HANDLE, pwd.data(), ULONG(pwd.size()),
                               header.data() + 9, 16, rounds, key, sizeof key, 0) >= 0);
    BCRYPT_KEY_HANDLE handle{};
    need(BCryptGenerateSymmetricKey(BCRYPT_AES_GCM_ALG_HANDLE, &handle, nullptr, 0, key, sizeof key, 0) >=
         0);
    Finally release{[&] { BCryptDestroyKey(handle); }};
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = header.data() + 25;
    info.cbNonce = 12;
    info.cbTag = 16;
    ULONG n = ULONG(encrypt ? data.size() : data.size() - 53), written{};
    Bytes out(encrypt ? n + 53 : n);
    if (encrypt) {
        std::copy(header.begin(), header.end(), out.begin());
        info.pbTag = out.data() + 37 + n;
        need(BCryptEncrypt(handle, data.data(), n, &info, nullptr, 0, out.data() + 37, n, &written, 0) >=
             0);
    } else {
        info.pbTag = data.data() + 37 + n;
        need(BCryptDecrypt(handle, data.data() + 37, n, &info, nullptr, 0, out.data(), n, &written, 0) >=
             0);
    }
    need(written == n);
    return out;
}
} // namespace
void Account::validate() {
    need(secret.size() <= 2048 && issuer.size() <= 512 && name.size() <= 512 && note.size() <= 4096 &&
         group.size() <= 512 && tags.size() <= 4096);
    secret = upper(secret);
    std::erase_if(secret, [](wchar_t c) { return iswspace(c) || c == '-'; });
    while (!secret.empty() && secret.back() == '=')
        secret.pop_back();
    base32(secret);
    type = upper(type);
    algorithm = upper(algorithm);
    std::erase(algorithm, L'-');
    need(type == L"TOTP" || type == L"HOTP" || type == L"STEAM");
    if (type == L"STEAM") {
        digits = 5;
        period = 30;
        algorithm = L"SHA1";
    } else
        need(digits >= 6 && digits <= 8);
    need(algorithm == L"SHA1" || algorithm == L"SHA256" || algorithm == L"SHA512");
    need(period >= 1 && period <= 3600 && counter >= 0 && counter <= 9007199254740991LL && uses >= 0 &&
         uses <= 9007199254740991LL && deleted >= 0);
}
wstring code(const Account& a, long long seconds, bool next) {
    auto key = base32(a.secret);
    uint64_t factor = std::byteswap(uint64_t(a.type == L"HOTP" ? a.counter : seconds / a.period) + next);
    BYTE digest[64]{};
    ULONG n = a.algorithm == L"SHA1" ? 20 : a.algorithm == L"SHA256" ? 32 : 64;
    auto provider = n == 20   ? BCRYPT_HMAC_SHA1_ALG_HANDLE
                    : n == 32 ? BCRYPT_HMAC_SHA256_ALG_HANDLE
                              : BCRYPT_HMAC_SHA512_ALG_HANDLE;
    need(BCryptHash(provider, key.data(), ULONG(key.size()), reinterpret_cast<BYTE*>(&factor), 8, digest,
                    n) >= 0);
    int offset = digest[n - 1] & 15;
    unsigned value = digest[offset] & 127;
    for (int i = 1; i <= 3; i++)
        value = (value << 8) | digest[offset + i];
    if (a.type == L"STEAM") {
        wstring text;
        for (int i = 0; i < 5; i++) {
            text += L"23456789BCDFGHJKMNPQRTVWXY"[value % 26];
            value /= 26;
        }
        return text;
    }
    auto text = L"00000000" + to_wstring(value);
    return text.substr(text.size() - a.digits);
}
wstring link(const Account& a) {
    wstring result = L"otpauth://" +
                     wstring(a.type == L"HOTP"    ? L"hotp"
                             : a.type == L"STEAM" ? L"steam"
                                                  : L"totp") +
                     L"/";
    if (!a.issuer.empty())
        result += escape(a.issuer) + L":";
    result += escape(a.name) + L"?secret=" + a.secret + L"&issuer=" + escape(a.issuer);
    if (a.type == L"STEAM")
        return result + L"&encoder=steam";
    result += L"&algorithm=" + a.algorithm + L"&digits=" + to_wstring(a.digits);
    return result +
           (a.type == L"HOTP" ? L"&counter=" + to_wstring(a.counter) : L"&period=" + to_wstring(a.period));
}
namespace {
std::map<wstring, wstring> query(const wstring& url) {
    std::map<wstring, wstring> params;
    auto i = url.find('?');
    need(i != wstring::npos);
    while (i < url.size()) {
        auto end = url.find('&', i + 1);
        auto pair = url.substr(i + 1, end - i - 1);
        auto sep = pair.find('=');
        if (sep != wstring::npos)
            params[pair.substr(0, sep)] = unescape(pair.substr(sep + 1));
        i = end;
    }
    return params;
}
Account fromUri(const wstring& url) {
    need(url.starts_with(L"otpauth://"));
    auto p = query(url);
    auto slash = url.find('/', 10), end = url.find('?');
    need(slash < end);
    Account a;
    a.type = url.substr(10, slash - 10);
    auto label = unescape(url.substr(slash + 1, end - slash - 1));
    auto sep = label.find(':');
    a.name = label.substr(sep + 1);
    a.issuer = p[L"issuer"];
    if (a.issuer.empty() && sep != wstring::npos)
        a.issuer = label.substr(0, sep);
    a.secret = p[L"secret"];
    if (upper(p[L"encoder"]) == L"STEAM")
        a.type = L"STEAM";
    if (p.contains(L"algorithm"))
        a.algorithm = p[L"algorithm"];
    if (p.contains(L"counter"))
        a.counter = number(p[L"counter"]);
    if (p.contains(L"period"))
        a.period = integer(p[L"period"]);
    if (p.contains(L"digits"))
        a.digits = integer(p[L"digits"]);
    return a;
}

// Google Authenticator migration payload uses a repeated length-delimited account.
struct Proto {
    std::string_view bytes;
    uint64_t varint() {
        uint64_t n = 0;
        for (int shift = 0; shift <= 63; shift += 7) {
            need(!bytes.empty());
            BYTE c = BYTE(bytes.front());
            bytes.remove_prefix(1);
            need(shift < 63 || c <= 1);
            n |= uint64_t(c & 127) << shift;
            if (c < 128)
                return n;
        }
        throw std::runtime_error("protobuf");
    }
    void fields(auto fn) {
        while (!bytes.empty()) {
            auto key = varint();
            need(key >= 8);
            uint64_t value = 0;
            std::string_view s;
            if ((key & 7) == 0)
                value = varint();
            else {
                need((key & 7) == 2);
                auto len = varint();
                need(len <= bytes.size());
                s = bytes.substr(0, len);
                bytes.remove_prefix(len);
            }
            fn(key >> 3, value, s);
        }
    }
};
void migration(const wstring& uri, List& out) {
    auto text = query(uri)[L"data"];
    need(!text.empty() && text.size() < 65536);
    for (auto& c : text)
        if (c == '-')
            c = '+';
        else if (c == '_')
            c = '/';
    Bytes data(text.size());
    DWORD n = DWORD(data.size());
    need(CryptStringToBinaryW(text.c_str(), DWORD(text.size()), CRYPT_STRING_BASE64, data.data(), &n,
                              nullptr, nullptr) != 0);
    auto before = out.size();
    Proto{{reinterpret_cast<char*>(data.data()), n}}.fields(
        [&](uint64_t field, uint64_t, std::string_view account) {
            if (field != 1)
                return;
            Account a;
            Proto{account}.fields([&](uint64_t id, uint64_t val, std::string_view s) {
                switch (id) {
                case 1:
                    a.secret = base32Text(s);
                    break;
                case 2:
                    a.name = wide(s);
                    break;
                case 3:
                    a.issuer = wide(s);
                    break;
                case 4:
                    need(val <= 3);
                    a.algorithm = val == 3 ? L"SHA512" : val == 2 ? L"SHA256" : L"SHA1";
                    break;
                case 5:
                    need(val <= 2);
                    a.digits = val == 2 ? 8 : 6;
                    break;
                case 6:
                    need(val <= 2);
                    a.type = val == 1 ? L"HOTP" : L"TOTP";
                    break;
                case 7:
                    need(val <= LLONG_MAX);
                    a.counter = val;
                    break;
                }
            });
            if (!a.issuer.empty() && a.name.starts_with(a.issuer + L":"))
                a.name.erase(0, a.issuer.size() + 1);
            out.push_back(a);
            need(out.size() <= maxRows);
        });
    need(out.size() > before);
}
const vector<wstring> columns = {L"issuer",    L"accountName", L"secret",     L"type",      L"algorithm",
                                 L"digits",    L"period",      L"counter",    L"note",      L"group",
                                 L"tags",      L"colorArgb",   L"iconKey",    L"starred",   L"pinned",
                                 L"sortOrder", L"useCount",    L"lastUsedAt", L"createdAt", L"deleted"};
vector<wstring> cells(const Account& a) {
    return {a.issuer,
            a.name,
            a.secret,
            a.type,
            a.algorithm,
            to_wstring(a.digits),
            to_wstring(a.period),
            to_wstring(a.counter),
            a.note,
            a.group,
            a.tags,
            to_wstring(a.color),
            a.icon,
            a.star ? L"true" : L"false",
            a.pin ? L"true" : L"false",
            to_wstring(a.order),
            to_wstring(a.uses),
            to_wstring(a.last),
            to_wstring(a.created),
            to_wstring(a.deleted)};
}
Account fromCells(const vector<wstring>& c) {
    Account a;
    a.issuer = c[0];
    a.name = c[1];
    a.secret = c[2];
    a.type = c[3];
    a.algorithm = c[4];
    a.digits = integer(c[5]);
    a.period = integer(c[6]);
    a.counter = number(c[7]);
    a.note = c[8];
    a.group = c[9];
    a.tags = c[10];
    a.color = integer(c[11]);
    a.icon = c[12];
    a.star = upper(c[13]) == L"TRUE";
    a.pin = upper(c[14]) == L"TRUE";
    a.order = integer(c[15]);
    a.uses = number(c[16]);
    a.last = number(c[17]);
    a.created = number(c[18]);
    a.deleted = number(c[19]);
    return a;
}
wstring csvRow(const vector<wstring>& c) {
    wstring result;
    for (size_t i = 0; i < columns.size() - 1; i++) {
        if (i)
            result += L',';
        if (c[i].find_first_of(L",\r\n\"") == wstring::npos)
            result += c[i];
        else {
            result += '"';
            for (auto ch : c[i]) {
                result += ch;
                if (ch == '"')
                    result += ch;
            }
            result += '"';
        }
    }
    return result + L"\r\n";
}
List csv(const wstring& src) {
    vector<wstring> row, head;
    wstring field;
    bool quoted = false;
    List out;
    for (size_t i = 0; i <= src.size(); i++) {
        auto ch = i < src.size() ? src[i] : L'\n';
        if (ch == '"') {
            if (quoted && i + 1 < src.size() && src[i + 1] == '"') {
                field += ch;
                i++;
            } else
                quoted = !quoted;
        } else if (!quoted && (ch == ',' || ch == '\n' || ch == '\r')) {
            if (ch != ',' && row.empty() && field.empty())
                continue;
            need(row.size() < 64);
            row.push_back(std::exchange(field, {}));
            if (ch == ',')
                continue;
            if (head.empty()) {
                head = std::move(row);
                row.clear();
                for (int j = 0; j < 3; j++)
                    need(std::count(head.begin(), head.end(), columns[j]) == 1);
                continue;
            }
            need(row.size() == head.size());
            auto values = cells({});
            for (size_t j = 0; j < head.size(); j++) {
                auto pos = std::find(columns.begin(), columns.end() - 1, head[j]);
                if (pos != columns.end() - 1 && !row[j].empty())
                    values[pos - columns.begin()] = row[j];
            }
            out.push_back(fromCells(values));
            need(out.size() <= maxRows);
            row.clear();
        } else
            field += ch;
    }
    need(!quoted);
    return out;
}
JsonObject object(const Account& a, bool local) {
    JsonObject obj;
    auto values = cells(a);
    for (size_t i = 0; i < values.size() - (local ? 0 : 1); i++) {
        auto& s = values[i];
        if (i == 10) {
            JsonArray tags;
            size_t start = 0;
            while (start < s.size()) {
                auto end = s.find('|', start);
                tags.Append(JsonValue::CreateStringValue(s.substr(start, end - start)));
                if (end == wstring::npos)
                    break;
                start = end + 1;
            }
            obj.SetNamedValue(columns[i], tags);
        } else if (i == 13 || i == 14)
            obj.SetNamedValue(columns[i], JsonValue::CreateBooleanValue(s == L"true"));
        else if (i < 5 || i == 8 || i == 9 || i == 12)
            obj.SetNamedValue(columns[i], JsonValue::CreateStringValue(s));
        else
            obj.SetNamedValue(columns[i], JsonValue::CreateNumberValue(double(number(s))));
    }
    return obj;
}
List json(const wstring& text, bool local) {
    // Older 2FA exports contain the account array without a TokenShield envelope.
    const bool legacy = !local && text.starts_with(L"[");
    bool aegis = false;
    JsonArray array{nullptr};
    if (legacy) {
        array = JsonArray::Parse(text);
    } else {
        auto root = JsonObject::Parse(text);
        aegis = !local && root.HasKey(L"db");
        if (!aegis)
            need(root.GetNamedString(L"format") == L"tokenshield" && root.GetNamedNumber(L"version") == 1);
        array =
            aegis ? root.GetNamedObject(L"db").GetNamedArray(L"entries") : root.GetNamedArray(L"accounts");
    }
    need(array.Size() <= maxRows);
    List out;
    for (auto item : array) {
        auto obj = item.GetObject();
        if (legacy) {
            need(obj.HasKey(L"accountName") || obj.HasKey(L"issuer"));
            need(obj.GetNamedValue(L"secret").ValueType() == JsonValueType::String);
        }
        if (aegis) {
            auto info = obj.GetNamedObject(L"info");
            obj.SetNamedValue(L"accountName", obj.GetNamedValue(L"name"));
            obj.SetNamedValue(L"starred",
                              JsonValue::CreateBooleanValue(obj.GetNamedBoolean(L"favorite", false)));
            auto groups = obj.GetNamedArray(L"groups", JsonArray{});
            if (groups.Size())
                obj.SetNamedValue(L"group", groups.GetAt(0));
            for (auto key : {L"secret", L"algorithm", L"digits", L"period", L"counter"})
                if (info.HasKey(key))
                    obj.SetNamedValue(key, info.GetNamedValue(key));
            if (info.HasKey(L"algo"))
                obj.SetNamedValue(L"algorithm", info.GetNamedValue(L"algo"));
        }
        auto c = cells({});
        for (size_t i = 0; i < c.size() - (local ? 0 : 1); i++) {
            if (!obj.HasKey(columns[i]))
                continue;
            auto v = obj.GetNamedValue(columns[i]);
            if (i == 10) {
                for (auto t : v.GetArray()) {
                    if (!c[i].empty())
                        c[i] += L'|';
                    c[i] += t.GetString();
                }
            } else if (v.ValueType() == JsonValueType::String)
                c[i] = v.GetString();
            else if (v.ValueType() == JsonValueType::Number) {
                double n = v.GetNumber();
                need(fabs(n) <= 9007199254740991. && floor(n) == n);
                c[i] = to_wstring(static_cast<long long>(n));
            } else
                c[i] = v.GetBoolean() ? L"true" : L"false";
        }
        out.push_back(fromCells(c));
    }
    return out;
}
Bytes read(const fs::path& path) {
    auto size = fs::file_size(path);
    need(size > 0 && size <= maxFile + 4096);
    Bytes data(size);
    need(bool(std::ifstream(path, std::ios::binary).read(reinterpret_cast<char*>(data.data()), size)));
    return data;
}
Bytes protectLocal(Bytes& data, bool encrypt) {
    DATA_BLOB src{DWORD(data.size()), data.data()}, dst{};
    need(encrypt ? CryptProtectData(&src, L"LiteBox OTP", nullptr, nullptr, nullptr,
                                    CRYPTPROTECT_UI_FORBIDDEN, &dst) != 0
                 : CryptUnprotectData(&src, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                                      &dst) != 0);
    Finally clean{[&] {
        SecureZeroMemory(dst.pbData, dst.cbData);
        LocalFree(dst.pbData);
    }};
    return Bytes(dst.pbData, dst.pbData + dst.cbData);
}
} // namespace
List parse(wstring s) {
    need(s.size() <= maxFile);
    auto start = s.find_first_not_of(L"\ufeff \r\n\t");
    need(start != wstring::npos);
    s.erase(0, start);
    List out;
    if (s.front() == '{' || s.front() == '[')
        out = json(s, false);
    else if (s.starts_with(L"otpauth")) {
        size_t pos = 0;
        while (pos < s.size()) {
            auto end = s.find_first_of(L"\r\n", pos);
            auto uri = s.substr(pos, end - pos);
            uri.erase(uri.find_last_not_of(L" \t") + 1);
            if (uri.starts_with(L"otpauth-migration://"))
                migration(uri, out);
            else
                out.push_back(fromUri(uri));
            need(out.size() <= maxRows);
            pos = s.find_first_not_of(L" \t\r\n", end);
        }
    } else
        out = csv(s);
    need(!out.empty());
    for (auto& a : out)
        a.validate();
    return out;
}
Bytes encode(const List& accounts, Format format, const wstring& password, bool local) {
    need(accounts.size() <= maxRows);
    wstring text;
    if (format == Csv || format == Links) {
        if (format == Csv)
            text = csvRow(columns);
        for (auto& a : accounts)
            text += format == Csv ? csvRow(cells(a)) : link(a) + L"\r\n";
    } else {
        JsonObject root;
        JsonArray array;
        for (auto& a : accounts)
            array.Append(object(a, local));
        root.SetNamedValue(L"format", JsonValue::CreateStringValue(L"tokenshield"));
        root.SetNamedValue(L"version", JsonValue::CreateNumberValue(1));
        root.SetNamedValue(L"exportedAt", JsonValue::CreateNumberValue(double(time(nullptr)) * 1000));
        root.SetNamedValue(L"accounts", array);
        text = root.Stringify();
    }
    auto bytes = utf8(text);
    need(bytes.size() <= maxFile);
    if (format != Encrypted)
        return bytes;
    Finally wipe{[&] { SecureZeroMemory(bytes.data(), bytes.size()); }};
    need(password.size() >= 8);
    return crypt(bytes, password, true);
}
List unpack(Bytes bytes, const wstring& password) {
    if (bytes.size() >= 4 && memcmp(bytes.data(), "TSBK", 4) == 0)
        bytes = crypt(bytes, password, false);
    Finally wipe{[&] { SecureZeroMemory(bytes.data(), bytes.size()); }};
    return parse(wide({reinterpret_cast<char*>(bytes.data()), bytes.size()}));
}
List load(const fs::path& path) {
    if (!fs::exists(path))
        return {};
    auto data = read(path);
    auto bytes = protectLocal(data, false);
    Finally wipe{[&] { SecureZeroMemory(bytes.data(), bytes.size()); }};
    auto accounts = json(wide({reinterpret_cast<char*>(bytes.data()), bytes.size()}), true);
    for (auto& a : accounts)
        a.validate();
    return accounts;
}
void save(const fs::path& path, const List& accounts) {
    auto bytes = encode(accounts, Json, L"", true);
    Finally wipe{[&] { SecureZeroMemory(bytes.data(), bytes.size()); }};
    saveFile(path, protectLocal(bytes, true));
}
List scan(const Pixels& pic) {
    need(pic.w >= 21 && pic.h >= 21 && pic.w <= 3072 && pic.h <= 3072 &&
         pic.data.size() == size_t(pic.w) * pic.h * 4);
    std::unique_ptr<quirc, decltype(&quirc_destroy)> q(quirc_new(), quirc_destroy);
    need(q && quirc_resize(q.get(), pic.w, pic.h) == 0);
    auto pixels = quirc_begin(q.get(), nullptr, nullptr);
    for (size_t i = 0; i < pic.data.size(); i += 4)
        pixels[i / 4] =
            BYTE(255 - pic.data[i + 3] + (pic.data[i] + 2 * pic.data[i + 1] + pic.data[i + 2]) / 4);
    quirc_end(q.get());
    List out;
    for (int i = 0; i < quirc_count(q.get()); i++) {
        quirc_code qr{};
        quirc_data data{};
        quirc_extract(q.get(), i, &qr);
        if (quirc_decode(&qr, &data) != QUIRC_SUCCESS) {
            quirc_flip(&qr);
            if (quirc_decode(&qr, &data) != QUIRC_SUCCESS)
                continue;
        }
        need(data.payload_len > 0 && size_t(data.payload_len) <= sizeof data.payload);
        auto uri = wide({reinterpret_cast<char*>(data.payload), size_t(data.payload_len)});
        need(uri.starts_with(L"otpauth"));
        auto entries = parse(uri);
        need(out.size() + entries.size() <= maxRows);
        out.insert(out.end(), entries.begin(), entries.end());
    }
    need(!out.empty());
    return out;
}
List readBackup(const fs::path& path, const wstring& password) {
    if (supported(path))
        return scan(*decode(path, nullptr, 3072));
    return unpack(read(path), password);
}
int merge(List& list, const List& imports, int strategy) {
    int duplicates = 0;
    for (auto a : imports) {
        auto it =
            std::find_if(list.begin(), list.end(), [&](auto& b) { return !b.deleted && a.duplicate(b); });
        if (!a.created)
            a.created = time(nullptr) * 1000;
        if (it != list.end()) {
            duplicates++;
            if (strategy == 1)
                continue;
            if (strategy == 2) {
                *it = a;
                continue;
            }
        }
        list.push_back(a);
        need(list.size() <= maxRows);
    }
    return duplicates;
}
} // namespace otp
