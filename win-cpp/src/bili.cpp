#include "bili.h"
#include "qrcodegen.hpp"
#include <winhttp.h>
#include <wincrypt.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <fstream>
#include <ctime>
#include <format>
extern fs::path dataDir();
namespace bili {
namespace {
using namespace winrt::Windows::Data::Json;
constexpr auto api = L"https://api.bilibili.com";
constexpr auto passport = L"https://passport.bilibili.com/x/passport-login/web/qrcode/";
constexpr uint64_t maxStream = 64ull << 30;
struct Internet {
    HINTERNET h;
    explicit Internet(HINTERNET handle) : h(handle) { need(h != nullptr); }
    Internet(const Internet&) = delete;
    ~Internet() { WinHttpCloseHandle(h); }
};
wstring host(const wstring& url) {
    need(url.starts_with(L"https://") && url.size() < 16384 &&
         url.find_first_of(L"\\\r\n\t #") == wstring::npos && url.find(L'\0') == wstring::npos);
    auto slash = url.find(L'/', 8);
    need(slash != wstring::npos);
    auto name = url.substr(8, slash - 8);
    need(!name.empty() &&
         name.find_first_not_of(L"abcdefghijklmnopqrstuvwxyz0123456789-.") == wstring::npos);
    return name;
}
wstring secure(wstring url) {
    if (url.starts_with(L"http://"))
        url.insert(4, L"s");
    if (url.starts_with(L"//"))
        url.insert(0, L"https:");
    return url;
}
uint64_t number(const wstring& s) {
    need(!s.empty() && s.size() <= 16 && s.find_first_not_of(L"0123456789") == wstring::npos);
    return std::stoull(s);
}
struct Request {
    Internet session, connection, request;
    DWORD status{};
    wstring header(DWORD kind, DWORD* index = nullptr) {
        wchar_t buf[8192]{};
        DWORD len = sizeof(buf);
        if (!WinHttpQueryHeaders(request.h, kind, nullptr, buf, &len, index))
            return {};
        return wstring(buf, len / sizeof(wchar_t));
    }
    Request(const wstring& url, const Cancel& cancel, const wstring& cookie = {}, bool redirect = false,
            INTERNET_PORT mediaPort = 0)
        : session(WinHttpOpen(L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
                              L"Chrome/131.0.0.0 Safari/537.36",
                              WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0)),
          connection(WinHttpConnect(session.h, host(url).c_str(), mediaPort ? mediaPort : 443, 0)),
          request(WinHttpOpenRequest(connection.h, L"GET", url.c_str() + url.find(L'/', 8), nullptr,
                                     url.find(L"/x/space/") != wstring::npos
                                         ? L"https://space.bilibili.com/"
                                         : L"https://www.bilibili.com/",
                                     nullptr, WINHTTP_FLAG_SECURE)) {
        need(!*cancel);
        DWORD flags = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
        need(WinHttpSetOption(request.h, WINHTTP_OPTION_DISABLE_FEATURE, &flags, sizeof(flags)) != 0);
        need(WinHttpSetTimeouts(request.h, 5000, 6000, 8000, 12000) != 0);
        if (!cookie.empty()) {
            need(host(url) == L"api.bilibili.com");
            need(WinHttpAddRequestHeaders(request.h, (L"Cookie: SESSDATA=" + cookie).c_str(), DWORD(-1),
                                          WINHTTP_ADDREQ_FLAG_ADD) != 0);
        }
        need(WinHttpSendRequest(request.h, nullptr, 0, nullptr, 0, 0, 0) &&
             WinHttpReceiveResponse(request.h, nullptr));
        status = DWORD(number(header(WINHTTP_QUERY_STATUS_CODE)));
        if (status == 412 && host(url) == L"api.bilibili.com")
            throw L"平台暂时限制访问，请稍后重新解析";
        bool moved = status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
        need(redirect ? moved : status == 200 || (mediaPort && moved));
    }
    template <class F> void read(const Cancel& cancel, uint64_t limit, F consume) {
        auto length = header(WINHTTP_QUERY_CONTENT_LENGTH);
        auto expected = length.empty() ? 0 : number(length);
        need(expected <= limit);
        uint64_t total = 0;
        Bytes buf(128 * 1024);
        for (;;) {
            DWORD n{};
            need(!*cancel && WinHttpReadData(request.h, buf.data(), DWORD(buf.size()), &n));
            if (!n)
                break;
            total += n;
            need(total <= limit);
            consume(buf.data(), n);
        }
        need(total && (!expected || total == expected));
    }
    Bytes bytes(const Cancel& cancel) {
        Bytes result;
        read(cancel, 8 << 20, [&](BYTE* p, DWORD n) { result.insert(result.end(), p, p + n); });
        return result;
    }
};
JsonObject json(const wstring& url, const Cancel& cancel, const wstring& cookie = {},
                wstring* token = nullptr, const wchar_t* field = L"data") {
    Request req(url, cancel, cookie);
    auto data = req.bytes(cancel);
    auto obj = JsonObject::Parse(
        winrt::to_hstring(std::string_view(reinterpret_cast<char*>(data.data()), data.size())));
    if (obj.GetNamedNumber(L"code") != 0)
        throw L"平台未返回数据，请检查链接、登录状态或稍后重试";
    if (token) {
        DWORD index = 0;
        for (int i = 0; i < 48; i++) {
            auto line = req.header(WINHTTP_QUERY_SET_COOKIE, &index);
            if (line.empty())
                break;
            if (line.starts_with(L"SESSDATA="))
                *token = line.substr(9, line.find(L';') - 9);
        }
    }
    return obj.GetNamedObject(field);
}
wstring str(const JsonObject& o, const wchar_t* key) {
    return wstring(o.GetNamedString(key, L""));
}
fs::path sessionFile() {
    return dataDir() / L"bili.session";
}
Bytes protect(Bytes src, bool encode) {
    DATA_BLOB in{DWORD(src.size()), src.data()}, out{};
    need(encode ? CryptProtectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                                   &out) != 0
                : CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                                     &out) != 0);
    Finally release{[&] {
        SecureZeroMemory(out.pbData, out.cbData);
        LocalFree(out.pbData);
    }};
    return Bytes(out.pbData, out.pbData + out.cbData);
}
bool validToken(const wstring& t) {
    return !t.empty() && t.size() < 4096 &&
           t.find_first_not_of(
               L"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz%+/=,._~-") == wstring::npos;
}
wstring sessionToken() {
    auto path = sessionFile();
    if (!fs::exists(path))
        return {};
    auto n = fs::file_size(path);
    need(n > 0 && n <= 16384);
    Bytes bytes(n);
    need(bool(std::ifstream(path, std::ios::binary).read(reinterpret_cast<char*>(bytes.data()), n)));
    auto raw = protect(std::move(bytes), false);
    wstring token(raw.begin(), raw.end());
    need(validToken(token));
    return token;
}
Pic qr(const wstring& url) {
    need(host(url) == L"account.bilibili.com" && url.size() < 1024);
    auto code =
        qrcodegen::QrCode::encodeText(winrt::to_string(url).c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
    int n = code.getSize() + 8;
    auto pic = std::make_shared<Pixels>(n, n);
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            auto p = &pic->data[4 * (y * n + x)];
            p[0] = p[1] = p[2] = code.getModule(x - 4, y - 4) ? 0 : 255;
            p[3] = 255;
        }
    return pic;
}
} // namespace
bool saved() {
    return fs::exists(sessionFile());
}
wstring account(const Cancel& cancel) {
    auto token = sessionToken();
    if (token.empty())
        return {};
    auto raw = Request(wstring(api) + L"/x/web-interface/nav", cancel, token).bytes(cancel);
    return accountResponse(raw);
}
wstring accountResponse(const Bytes& raw) {
    need(!raw.empty() && raw.size() <= 8 * 1024 * 1024);
    auto obj = JsonObject::Parse(
        winrt::to_hstring(std::string_view(reinterpret_cast<const char*>(raw.data()), raw.size())));
    auto code = obj.GetNamedNumber(L"code");
    if (code == -101)
        return {};
    need(code == 0);
    auto data = obj.GetNamedObject(L"data");
    if (!data.GetNamedBoolean(L"isLogin"))
        return {};
    auto name = str(data, L"uname");
    need(!name.empty());
    return name;
}
void logout() {
    fs::remove(sessionFile());
}
void login(const Cancel& cancel, std::function<void(Pic, wstring)> display) {
    auto data = json(wstring(passport) + L"generate", cancel);
    auto key = str(data, L"qrcode_key");
    need(validToken(key));
    auto image = qr(str(data, L"url"));
    display(image, L"使用哔哩哔哩 App 扫码登录");
    auto deadline = GetTickCount64() + 180000;
    bool scanned = false;
    while (GetTickCount64() < deadline) {
        for (int i = 0; i < 20; i++) {
            need(!*cancel);
            Sleep(100);
        }
        wstring token;
        auto poll = json(wstring(passport) + L"poll?qrcode_key=" + key, cancel, {}, &token);
        auto code = poll.GetNamedNumber(L"code");
        if (code == 86101)
            continue;
        if (code == 86090) {
            if (!scanned)
                display(image, L"已扫码，请在手机上确认");
            scanned = true;
            continue;
        }
        if (code == 86038)
            break;
        need(code == 0);
        if (token.empty()) {
            auto url = str(poll, L"url");
            auto pos = url.find(L"SESSDATA=");
            if (pos != wstring::npos)
                token = url.substr(pos + 9, url.find(L'&', pos) - pos - 9);
        }
        need(validToken(token) && !*cancel);
        auto raw = winrt::to_string(token);
        auto encrypted = protect(Bytes(raw.begin(), raw.end()), true);
        need(!*cancel);
        saveFile(sessionFile(), encrypted);
        return;
    }
    throw L"二维码已过期，请重新扫码";
}
// Extract a link from the original share message, never from a redirect target.
wstring shareTarget(const wstring& input) {
    need(input.size() <= 16384);
    constexpr auto separators = L" \t\r\n\u00a0\u3000【】（）「」《》<>[]()\"'，。！？；：、";
    for (size_t pos = 0; (pos = input.find_first_not_of(separators, pos)) != wstring::npos;) {
        auto end = input.find_first_of(separators, pos);
        auto token = input.substr(pos, end - pos);
        pos = end;
        if (token.starts_with(L"https\\://") || token.starts_with(L"http\\://"))
            token.erase(token.find(L'\\'), 1);
        token = secure(token);
        size_t start = token.starts_with(L"https://") ? 8 : 0;
        auto slash = token.find(L'/', start);
        if (slash == wstring::npos)
            continue;
        auto name = token.substr(start, slash - start);
        if (name == L"b23.tv" || name == L"bili2233.cn" || name == L"www.bilibili.com" ||
            name == L"m.bilibili.com" || name == L"bilibili.com" || name == L"space.bilibili.com") {
            token.resize(token.find_last_not_of(L".,;!") + 1);
            return start ? token : L"https://" + token;
        }
    }
    return input;
}
Link parse(wstring url) {
    url = secure(url.substr(0, url.find(L'#')));
    if (url.starts_with(L"www.bilibili.com/") || url.starts_with(L"bilibili.com/") ||
        url.starts_with(L"m.bilibili.com/"))
        url = L"https://" + url;
    if (url.starts_with(L"https://")) {
        auto name = host(url);
        auto path = url.substr(8 + name.size());
        auto route = path.substr(0, path.find(L'?'));
        if (route.ends_with(L"/"))
            route.pop_back();
        if (name == L"space.bilibili.com") {
            auto slash = route.find(L'/', 1);
            need(slash != wstring::npos && route.substr(slash) == L"/upload/video");
            auto id = route.substr(1, slash - 1);
            need(number(id) > 0);
            return {L"mid=" + id, 1};
        }
        need(name == L"www.bilibili.com" || name == L"m.bilibili.com" || name == L"bilibili.com");
        if (route.starts_with(L"/bangumi/play/ss") || route.starts_with(L"/bangumi/play/ep")) {
            auto id = route.substr(16);
            need(number(id) > 0);
            return {(route[14] == L's' ? L"season_id=" : L"ep_id=") + id, 1};
        }
        need(path.starts_with(L"/video/"));
        url = path.substr(7);
    }
    auto id = url.substr(0, url.find_first_of(L"/?#"));
    Link link{{}, 1};
    if (id.size() == 12 && id.starts_with(L"BV") &&
        id.find_first_not_of(L"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") ==
            wstring::npos)
        link.query = L"bvid=" + id;
    else {
        need((id.starts_with(L"av") || id.starts_with(L"AV")) && number(id.substr(2)) > 0);
        link.query = L"aid=" + id.substr(2);
    }
    auto pos = url.find(L'?');
    while (pos != wstring::npos) {
        auto end = url.find_first_of(L"&#", pos + 1);
        auto item = url.substr(pos + 1, end - pos - 1);
        if (item.starts_with(L"p=")) {
            auto p = number(item.substr(2));
            need(p && p <= 10000);
            link.page = int(p);
            break;
        }
        if (end == wstring::npos || url[end] == L'#')
            break;
        pos = end;
    }
    return link;
}
namespace {
wstring signedQuery(const wstring& query, const Cancel& cancel, const wstring& token,
                    const SessionUpdate& update) {
    Request req(wstring(api) + L"/x/web-interface/nav", cancel, token);
    auto bytes = req.bytes(cancel);
    auto obj = JsonObject::Parse(
        winrt::to_hstring(std::string_view(reinterpret_cast<char*>(bytes.data()), bytes.size())));
    // The signing response also reports session expiry, so long-lived windows need no timer.
    if (!token.empty() && update)
        update(accountResponse(bytes));
    auto wbi = obj.GetNamedObject(L"data").GetNamedObject(L"wbi_img");
    auto key = [](wstring s) { return s.substr(s.rfind(L'/') + 1, 32); };
    auto keys = key(str(wbi, L"img_url")) + key(str(wbi, L"sub_url"));
    need(keys.size() == 64);
    constexpr int order[] = {46, 47, 18, 2,  53, 8, 23, 32, 15, 50, 10, 31, 58, 3,  45, 35,
                             27, 43, 5,  49, 33, 9, 42, 19, 29, 28, 14, 39, 12, 38, 41, 13};
    auto params = query + L"&wts=" + to_wstring(std::time(nullptr));
    auto source = params;
    for (auto i : order)
        source += keys[i];
    auto raw = winrt::to_string(source);
    BYTE hash[16];
    DWORD n = sizeof(hash);
    need(CryptHashCertificate(0, CALG_MD5, 0, reinterpret_cast<BYTE*>(raw.data()), DWORD(raw.size()), hash,
                              &n) &&
         n == 16);
    params += L"&w_rid=";
    for (auto b : hash)
        params += std::format(L"{:02x}", b);
    return params;
}
// Only accept Bilibili media hosts and their HTTPS delivery ports. Each redirect
// goes through the same checks and never inherits a session cookie.
struct Endpoint {
    wstring url;
    INTERNET_PORT port;
};
Endpoint mediaEndpoint(wstring url) {
    url = secure(url);
    auto slash = url.find(L'/', 8);
    auto colon = url.find(L':', 8);
    uint64_t port = 443;
    if (colon < slash) {
        port = number(url.substr(colon + 1, slash - colon - 1));
        url.erase(colon, slash - colon);
    }
    auto name = host(url);
    bool cdn = name.ends_with(L".bilivideo.com") || name.ends_with(L".bilivideo.cn") ||
               name.ends_with(L".bilibili.com") || name.ends_with(L".akamaized.net");
    need((port == 443 && cdn) || (port == 8082 && name.ends_with(L".mcdn.bilivideo.cn")) ||
         (port == 4483 && name.ends_with(L".edge.mountaintoys.cn")));
    return {std::move(url), INTERNET_PORT(port)};
}
std::unique_ptr<Request> mediaRequest(wstring url, const Cancel& cancel) {
    for (int hop = 0; hop < 4; ++hop) {
        need(!*cancel);
        auto endpoint = mediaEndpoint(url);
        auto r = std::make_unique<Request>(endpoint.url, cancel, L"", false, endpoint.port);
        if (r->status == 200)
            return r;
        auto location = r->header(WINHTTP_QUERY_LOCATION);
        if (location.starts_with(L"/") && !location.starts_with(L"//"))
            location = url.substr(0, url.find(L'/', 8)) + location;
        url = secure(location);
    }
    throw std::runtime_error("Redirect limit");
}
void addUrl(Stream& s, wstring url) {
    if (url.empty())
        return;
    url = secure(url);
    try {
        auto endpoint = mediaEndpoint(url);
        if (std::find(s.urls.begin(), s.urls.end(), url) == s.urls.end()) {
            if (endpoint.port == 443) {
                auto it = std::find_if(s.urls.begin(), s.urls.end(),
                                       [](auto& old) { return mediaEndpoint(old).port != 443; });
                s.urls.insert(it, url);
            } else
                s.urls.push_back(url);
        }
    } catch (const std::exception&) {
    }
}
vector<Stream> tracks(const JsonObject& data, bool video, int seconds) {
    auto dash = data.GetNamedObject(L"dash");
    vector<Stream> result;
    auto field = dash.GetNamedValue(video ? L"video" : L"audio", nullptr);
    if (!field || field.ValueType() == JsonValueType::Null)
        return result;
    auto list = field.GetArray();
    need(list.Size() <= 256);
    for (auto item : list) {
        auto o = item.GetObject();
        if (!str(o, L"codecs").starts_with(video ? L"avc1" : L"mp4a"))
            continue;
        auto rate = o.GetNamedNumber(L"bandwidth"), id = o.GetNamedNumber(L"id");
        if (rate <= 0 || rate > 200000000 || id <= 0 || id > 100000)
            continue;
        Stream s;
        s.rate = int(rate);
        s.quality = int(id);
        s.bytes = uint64_t(s.rate) * seconds / 8;
        addUrl(s, str(o, L"baseUrl"));
        addUrl(s, str(o, L"base_url"));
        for (auto key : {L"backupUrl", L"backup_url"}) {
            auto backup = o.GetNamedValue(key, nullptr);
            if (backup && backup.ValueType() == JsonValueType::Array)
                for (auto u : backup.GetArray())
                    if (s.urls.size() < 6)
                        addUrl(s, wstring(u.GetString()));
        }
        if (s.urls.empty())
            continue;
        if (video) {
            if (auto formats = data.GetNamedArray(L"support_formats", nullptr))
                for (auto f : formats)
                    if (f.GetObject().GetNamedNumber(L"quality") == id)
                        s.label = str(f.GetObject(), L"new_description");
            if (s.label.empty())
                s.label = to_wstring(int(std::clamp(o.GetNamedNumber(L"height"), 0., 16384.))) + L"P";
        } else
            s.label = to_wstring(s.rate / 1000) + L" kbps";
        result.push_back(std::move(s));
    }
    std::sort(result.begin(), result.end(), [](auto& a, auto& b) { return a.rate > b.rate; });
    return result;
}
void cover(Video& v, wstring url, const Cancel& cancel) {
    try {
        auto pic = secure(url);
        need(host(pic).ends_with(L".hdslb.com"));
        auto data = Request(pic, cancel).bytes(cancel);
        v.cover = decode({}, &data, 640);
    } catch (...) {
    }
}
wstring idOf(const JsonObject& obj, const wchar_t* key) {
    auto value = obj.GetNamedNumber(key);
    need(value > 0 && value < 9e15 && std::floor(value) == value);
    return to_wstring(uint64_t(value));
}
void addChoice(Listing& list, const JsonObject& item, const wstring& playing) {
    auto bv = str(item, L"bvid");
    if (bv.empty())
        return;
    need(list.items.size() < 10000);
    if (bv == playing)
        list.selected = int(list.items.size());
    list.items.push_back({str(item, L"title"), bv});
}
Video uploads(const Link& link, int page, const Cancel& cancel, const wstring& token,
              const SessionUpdate& update) {
    need(page > 0 && page <= 100000);
    auto query = link.query + L"&order=pubdate&pn=" + to_wstring(page) + L"&ps=30";
    auto data = json(wstring(api) + L"/x/space/wbi/arc/search?" + signedQuery(query, cancel, token, update),
                     cancel, token);
    auto count = data.GetNamedObject(L"page").GetNamedNumber(L"count");
    need(count >= 0 && count <= 3000000);
    Video v;
    auto& list = v.list;
    list.label = L"UP 主投稿 · " + to_wstring(int(count)) + L" 条";
    list.page = page;
    list.pages = std::max(1, (int(count) + 29) / 30);
    for (auto item : data.GetNamedObject(L"list").GetNamedArray(L"vlist"))
        addChoice(list, item.GetObject(), {});
    if (list.items.empty())
        throw L"本页没有公开投稿";
    return v;
}
bool restrictedFlag(const JsonObject& obj, const wchar_t* key) {
    if (!obj.HasKey(key))
        return false;
    auto value = obj.GetNamedValue(key);
    if (value.ValueType() == JsonValueType::Boolean)
        return value.GetBoolean();
    if (value.ValueType() == JsonValueType::Number)
        return value.GetNumber() != 0;
    return true;
}
Video series(const Link& link, const Cancel& cancel, const wstring& token, const SessionUpdate& update) {
    auto data =
        json(wstring(api) + L"/pgc/view/web/season?" + link.query, cancel, token, nullptr, L"result");
    Video v;
    v.title = str(data, L"title");
    v.list.label = v.title;
    auto episodes = data.GetNamedArray(L"episodes");
    need(episodes.Size() && episodes.Size() <= 10000);
    for (auto item : episodes) {
        auto ep = item.GetObject();
        auto id = idOf(ep, L"id");
        if (link.query == L"ep_id=" + id)
            v.list.selected = int(v.list.items.size());
        v.list.items.push_back({str(ep, L"title") + L" " + str(ep, L"long_title"),
                                L"https://www.bilibili.com/bangumi/play/ep" + id});
    }
    if (link.query.starts_with(L"season_id="))
        v.list.selected = 0;
    if (v.list.selected < 0)
        throw L"该集不在正片列表中";
    auto ep = episodes.GetObjectAt(v.list.selected);
    v.title += L" · " + v.list.items[v.list.selected].title;
    v.author = str(data, L"season_title");
    auto duration = ep.GetNamedNumber(L"duration");
    need(duration > 0 && duration < 604800000);
    v.seconds = int(std::ceil(duration / 1000));
    cover(v, str(data, L"cover"), cancel);
    auto rights = data.GetNamedObject(L"rights");
    auto permission = ep.GetNamedObject(L"rights");
    v.restriction = L"当前分集未开放下载";
    if (rights.GetNamedNumber(L"allow_download", 0) != 1 ||
        permission.GetNamedNumber(L"allow_download", 0) != 1 ||
        permission.GetNamedNumber(L"area_limit", 0) != 0)
        return v;
    if (rights.GetNamedNumber(L"only_vip_download", 0) == 1) {
        v.restriction = L"此内容需登录有下载权限的大会员账号";
        if (token.empty())
            return v;
        auto raw = Request(wstring(api) + L"/x/web-interface/nav", cancel, token).bytes(cancel);
        auto name = accountResponse(raw);
        if (update)
            update(name);
        if (name.empty())
            return v;
        auto nav = JsonObject::Parse(
                       winrt::to_hstring(std::string_view(reinterpret_cast<char*>(raw.data()), raw.size())))
                       .GetNamedObject(L"data");
        if (nav.GetNamedNumber(L"vipStatus", 0) != 1)
            return v;
    }
    v.restriction = L"该集仅提供试看、受保护或暂无兼容下载流";
    auto query =
        L"cid=" + idOf(ep, L"cid") + L"&ep_id=" + idOf(ep, L"id") + L"&qn=127&fourk=1&fnver=0&fnval=4048";
    auto play = json(wstring(api) + L"/pgc/player/web/playurl?" + query, cancel, token, nullptr, L"result");
    if (restrictedFlag(play, L"is_drm") || restrictedFlag(play, L"is_preview") ||
        play.GetNamedNumber(L"timelength", 0) < duration * .95 || !play.HasKey(L"dash"))
        return v;
    v.video = tracks(play, true, v.seconds);
    v.audio = tracks(play, false, v.seconds);
    if (!v.audio.empty())
        v.restriction.clear();
    return v;
}
} // namespace
Video resolve(wstring url, const Cancel& cancel, const SessionUpdate& update, int listPage) {
    url = shareTarget(url);
    for (int hop = 0;; ++hop) {
        url = secure(url.substr(0, url.find(L'#')));
        if (!url.starts_with(L"https://b23.tv/") && !url.starts_with(L"https://bili2233.cn/"))
            break;
        if (hop >= 4)
            throw L"短链跳转次数过多";
        auto start = url.find(L'/', 8) + 1;
        auto code = url.substr(start, url.find_first_of(L"/?#", start) - start);
        need(!code.empty() && code.size() <= 128 &&
             code.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") ==
                 wstring::npos);
        Request shortUrl(url.substr(0, start) + code, cancel, {}, true);
        url = shortUrl.header(WINHTTP_QUERY_LOCATION);
        need(url.starts_with(L"https://") || url.starts_with(L"http://") || url.starts_with(L"//"));
    }
    Link link;
    try {
        link = parse(url);
    } catch (...) {
        throw L"请输入视频、番剧、空间投稿链接或 BV / av 号";
    }
    wstring token;
    try {
        token = sessionToken();
    } catch (...) {
        token.clear();
    }
    if (link.query.starts_with(L"mid="))
        return uploads(link, listPage, cancel, token, update);
    if (link.query.starts_with(L"season_id=") || link.query.starts_with(L"ep_id="))
        return series(link, cancel, token, update);
    auto view = json(wstring(api) + L"/x/web-interface/view?" + link.query, cancel, token);
    auto pages = view.GetNamedArray(L"pages");
    if (UINT(link.page) > pages.Size())
        throw L"未找到指定分 P";
    auto page = pages.GetObjectAt(link.page - 1);
    auto cid = page.GetNamedNumber(L"cid"), seconds = page.GetNamedNumber(L"duration");
    need(cid > 0 && cid < 9e15 && seconds > 0 && seconds <= 604800);
    Video v;
    v.seconds = int(seconds);
    v.title = str(view, L"title");
    if (pages.Size() > 1)
        v.title += L" · P" + to_wstring(link.page) + L" " + str(page, L"part");
    v.author = str(view.GetNamedObject(L"owner"), L"name");
    if (auto season = view.GetNamedObject(L"ugc_season", nullptr)) {
        v.list.label = str(season, L"title");
        auto bv = str(view, L"bvid");
        for (auto section : season.GetNamedArray(L"sections"))
            for (auto ep : section.GetObject().GetNamedArray(L"episodes"))
                addChoice(v.list, ep.GetObject(), bv);
    } else if (pages.Size() > 1) {
        v.list.label = L"分 P";
        v.list.selected = link.page - 1;
        need(pages.Size() <= 10000);
        for (UINT i = 0; i < pages.Size(); i++)
            v.list.items.push_back(
                {str(pages.GetObjectAt(i), L"part"), str(view, L"bvid") + L"?p=" + to_wstring(i + 1)});
    }
    auto query = link.query + L"&cid=" + to_wstring(uint64_t(cid)) +
                 L"&fnval=4048&fnver=0&fourk=1&from_client=BROWSER&qn=127";
    JsonObject play{nullptr};
    try {
        play = json(wstring(api) + L"/x/player/wbi/playurl?" + signedQuery(query, cancel, token, update),
                    cancel, token);
        need(play.HasKey(L"dash"));
    } catch (...) {
        play = json(wstring(api) + L"/x/player/playurl?" + query, cancel, token);
    }
    v.video = tracks(play, true, v.seconds);
    v.audio = tracks(play, false, v.seconds);
    if (v.audio.empty()) {
        auto audio = play.GetNamedObject(L"dash").GetNamedValue(L"audio", nullptr);
        if (v.video.empty() ||
            (audio && audio.ValueType() != JsonValueType::Null && audio.GetArray().Size()))
            throw L"未找到兼容的音视频轨道，请检查播放权限";
    }
    cover(v, str(view, L"pic"), cancel);
    return v;
}
void storeDirectory(const fs::path& setting, const fs::path& folder) {
    need(folder.is_absolute() && folder.native().size() < 32768);
    auto raw = winrt::to_string(folder.native());
    saveFile(setting, protect(Bytes(raw.begin(), raw.end()), true));
}
fs::path readDirectory(const fs::path& setting) {
    if (!fs::exists(setting))
        return {};
    auto n = fs::file_size(setting);
    need(n > 0 && n <= 131072);
    Bytes data(n);
    need(bool(std::ifstream(setting, std::ios::binary).read(reinterpret_cast<char*>(data.data()), n)));
    auto raw = protect(std::move(data), false);
    fs::path path(wstring(
        winrt::to_hstring(std::string_view(reinterpret_cast<const char*>(raw.data()), raw.size()))));
    need(path.is_absolute() && path.native().size() < 32768 && path.native().find(L'\0') == wstring::npos);
    return path;
}
// Only an explicit Save As can authorize replacement. Automatic names are claimed by the move itself.
fs::path placeDownload(const fs::path& out, const fs::path& dest, bool overwrite) {
    DWORD flags = MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH;
    if (overwrite)
        flags |= MOVEFILE_REPLACE_EXISTING;
    auto path = dest;
    for (int suffix = 2; suffix <= 10001; ++suffix) {
        if (MoveFileEx(out.c_str(), path.c_str(), flags))
            return path;
        auto error = GetLastError();
        if (overwrite || (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS))
            break;
        path = dest.parent_path() /
               (dest.stem().wstring() + L" (" + to_wstring(suffix) + L")" + dest.extension().wstring());
    }
    throw L"保存失败，请检查文件占用或目标磁盘空间";
}
fs::path download(Stream video, Stream audio, fs::path dest, const Cancel& cancel, Progress report,
                  bool overwrite) {
    GUID guid{};
    check(CoCreateGuid(&guid));
    wchar_t id[40]{};
    need(StringFromGUID2(guid, id, 40) > 0);
    auto dir = dataDir() / id;
    need(fs::create_directory(dir));
    Finally cleanup{[&] {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }};
    uint64_t done = 0;
    auto fetch = [&](const Stream& track, fs::path path) {
        for (auto& url : track.urls) {
            need(!*cancel);
            try {
                auto r = mediaRequest(url, cancel);
                std::ofstream file(path, std::ios::binary | std::ios::trunc);
                auto tick = GetTickCount64();
                uint64_t received = 0, previous = 0;
                r->read(cancel, maxStream, [&](BYTE* p, DWORD n) {
                    if (!file.write(reinterpret_cast<char*>(p), n))
                        throw L"写入失败，请检查磁盘空间";
                    received += n;
                    auto now = GetTickCount64();
                    if (now - tick >= 250) {
                        report(done + received, double(received - previous) * 1000 / double(now - tick),
                               false);
                        previous = received;
                        tick = now;
                    }
                });
                file.close();
                if (!file)
                    throw L"临时文件写入失败";
                std::ifstream checkFile(path, std::ios::binary);
                char magic[8];
                need(checkFile.read(magic, 8) && !memcmp(magic + 4, "ftyp", 4));
                done += received;
                return;
            } catch (const std::exception&) {
            }
        }
        throw L"媒体下载失败，请重新解析或检查网络";
    };
    fs::path vid, aud;
    if (!video.urls.empty()) {
        vid = dir / L"video.mp4";
        fetch(video, vid);
    }
    if (!audio.urls.empty()) {
        aud = dir / L"audio.m4a";
        fetch(audio, aud);
    }
    need(!vid.empty() || !aud.empty());
    report(done, 0, true);
    auto out = dir / (vid.empty() ? L"out.mp3" : L"out.mp4");
    try {
        convert(vid, aud, out, cancel);
    } catch (...) {
        throw L"转换失败，请检查 Windows 媒体组件和磁盘空间";
    }
    need(!*cancel && fs::file_size(out) > 0);
    return placeDownload(out, dest, overwrite);
}
} // namespace bili
