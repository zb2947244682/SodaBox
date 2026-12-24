#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include "tools.h"

namespace diagnostics {
using Lines = vector<wstring>;

int portOf(const wstring& s) {
    if (s.empty() || s.size() > 5 || s.find_first_not_of(L"0123456789") != wstring::npos)
        return 0;
    int p = std::stoi(s);
    return p <= 65535 ? p : 0;
}

wstring errorText(DWORD code) {
    wchar_t msg[512]{};
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0, msg, 512,
                   nullptr);
    return to_wstring(code) + L"  " + msg;
}

void listeners(Lines& lines, int family, int filter) {
    DWORD bytes = 0;
    Bytes data;
    DWORD rc = ERROR_INSUFFICIENT_BUFFER;
    for (int retry = 0; retry < 4 && rc == ERROR_INSUFFICIENT_BUFFER; ++retry) {
        data.resize(bytes);
        rc = GetExtendedTcpTable(data.empty() ? nullptr : data.data(), &bytes, TRUE, family,
                                 TCP_TABLE_OWNER_PID_LISTENER, 0);
    }
    if (rc) {
        lines.push_back(L"读取监听表失败  " + errorText(rc));
        return;
    }
    auto add = [&](auto* table) {
        for (DWORD i = 0; i < table->dwNumEntries; ++i) {
            auto& row = table->table[i];
            int p = ntohs(USHORT(row.dwLocalPort));
            if (filter && p != filter)
                continue;
            wchar_t addr[64]{};
            if constexpr (requires { row.ucLocalAddr; })
                InetNtopW(family, row.ucLocalAddr, addr, 64);
            else
                InetNtopW(family, &row.dwLocalAddr, addr, 64);
            lines.push_back(L"TCP  " + to_wstring(p) + L"      PID  " + to_wstring(row.dwOwningPid) +
                            L"      " + addr);
        }
    };
    if (family == AF_INET)
        add(reinterpret_cast<MIB_TCPTABLE_OWNER_PID*>(data.data()));
    else
        add(reinterpret_cast<MIB_TCP6TABLE_OWNER_PID*>(data.data()));
}

Lines run(int mode, wstring host, const std::atomic_bool& cancel) {
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa))
        return {L"无法启动网络组件"};
    Finally cleanup{[] { WSACleanup(); }};
    host.erase(0, host.find_first_not_of(L" \t\r\n"));
    host.erase(host.find_last_not_of(L" \t\r\n") + 1);
    if (mode == 3) {
        int filter = portOf(host);
        if (!host.empty() && !filter)
            return {L"请输入 1 至 65535 的端口号，留空查看全部监听端口"};
        Lines rows;
        listeners(rows, AF_INET, filter);
        listeners(rows, AF_INET6, filter);
        if (rows.empty())
            rows.push_back(L"本机没有匹配的 TCP 监听端口");
        return rows;
    }
    int port = 0;
    if (mode == 2) {
        auto split = host.rfind(':');
        if (split == wstring::npos || !(port = portOf(host.substr(split + 1))))
            return {L"请输入主机和端口，例如 127.0.0.1:443"};
        host.resize(split);
    }
    if (host.empty() || host.size() > 253 || host.find_first_of(L" /:\t\r\n") != wstring::npos)
        return {L"请输入域名或 IPv4 地址"};
    ADDRINFOW hints{}, *list = nullptr;
    hints.ai_family = AF_INET;
    int err = GetAddrInfoW(host.c_str(), nullptr, &hints, &list);
    if (err)
        return {L"解析失败  " + errorText(err)};
    Finally release{[&] { FreeAddrInfoW(list); }};
    auto address = *reinterpret_cast<sockaddr_in*>(list->ai_addr);
    wchar_t ip[32]{};
    InetNtopW(AF_INET, &address.sin_addr, ip, 32);
    if (cancel)
        return {};
    if (mode == 2) {
        address.sin_port = htons(USHORT(port));
        SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (sock == INVALID_SOCKET)
            return {errorText(WSAGetLastError())};
        Finally close{[&] { closesocket(sock); }};
        u_long nonblocking = 1;
        if (ioctlsocket(sock, FIONBIO, &nonblocking))
            return {errorText(WSAGetLastError())};
        auto start = GetTickCount64();
        err = connect(sock, reinterpret_cast<sockaddr*>(&address), sizeof(address)) ? WSAGetLastError() : 0;
        if (err == WSAEWOULDBLOCK) {
            fd_set writable{}, failed{};
            FD_SET(sock, &writable);
            FD_SET(sock, &failed);
            timeval timeout{3, 0};
            int ready = select(0, nullptr, &writable, &failed, &timeout);
            if (!ready)
                err = WSAETIMEDOUT;
            else if (ready < 0)
                err = WSAGetLastError();
            else {
                int len = sizeof(err);
                if (getsockopt(sock, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&err), &len))
                    err = WSAGetLastError();
            }
        }
        return {wstring(ip) + L":" + to_wstring(port),
                err ? L"连接失败  " + errorText(err)
                    : L"连接成功  " + to_wstring(GetTickCount64() - start) + L" ms"};
    }
    HANDLE icmp = IcmpCreateFile();
    if (icmp == INVALID_HANDLE_VALUE)
        return {errorText(GetLastError())};
    Finally close{[&] { IcmpCloseHandle(icmp); }};
    Lines rows{L"Ping  " + host + L"  [" + ip + L"]"};
    int ok = 0;
    DWORD sum = 0;
    for (int i = 1; i <= 4 && !cancel; ++i) {
        char payload[32]{};
        alignas(ICMP_ECHO_REPLY) BYTE buffer[sizeof(ICMP_ECHO_REPLY) + 64]{};
        auto count = IcmpSendEcho(icmp, address.sin_addr.s_addr, payload, sizeof(payload), nullptr, buffer,
                                  sizeof(buffer), 1000);
        auto& reply = *reinterpret_cast<ICMP_ECHO_REPLY*>(buffer);
        DWORD status = count ? reply.Status : GetLastError();
        wstring line = to_wstring(i) + L"     ";
        if (status == IP_SUCCESS) {
            ++ok;
            sum += reply.RoundTripTime;
            line += to_wstring(reply.RoundTripTime) + L" ms      TTL " + to_wstring(reply.Options.Ttl);
        } else
            line += status == IP_REQ_TIMED_OUT ? L"请求超时" : L"无有效回复  " + errorText(status);
        rows.push_back(line);
        if (i < 4 && !cancel)
            Sleep(250);
    }
    rows.push_back(L"收到 " + to_wstring(ok) + L" / 4      丢包 " + to_wstring((4 - ok) * 25) + L"%" +
                   (ok ? L"      平均 " + to_wstring(sum / ok) + L" ms" : L""));
    return rows;
}

struct Panel final : ToolWindow {
    int mode = 1, page = 0;
    static constexpr int perPage = 9;
    Lines rows;
    wstring inputs[4]{L"", L"127.0.0.1", L"127.0.0.1", L""};
    std::unique_ptr<Window> portField;
    HWND portEdit{};
    void splitEndpoint() {
        auto value = input();
        auto pos = value.find(L':');
        if (pos == wstring::npos || value.rfind(L':') != pos)
            return;
        SetWindowTextW(portEdit, value.substr(pos + 1).c_str());
        SetWindowTextW(edit, value.substr(0, pos).c_str());
    }
    void choosePort() {
        splitEndpoint();
        vector<Option> options = {{443, L"HTTPS"},       {80, L"HTTP"},       {8080, L"HTTP 备用"},
                                  {8443, L"HTTPS 备用"}, {22, L"SSH"},        {23, L"Telnet"},
                                  {21, L"FTP"},          {3389, L"远程桌面"}, {445, L"SMB"},
                                  {53, L"DNS（TCP）"},   {25, L"SMTP"},       {465, L"SMTPS"},
                                  {993, L"IMAPS"},       {3306, L"MySQL"},    {5432, L"PostgreSQL"},
                                  {1433, L"SQL Server"}, {6379, L"Redis"},    {27017, L"MongoDB"}};
        for (auto& item : options) {
            item.shortcut = to_wstring(item.id);
            item.chosen = item.shortcut == fieldValue(*portField);
        }
        int choice = popupMenu(h, options, L"常用 TCP 端口");
        if (choice > 0) {
            SetWindowTextW(portEdit, to_wstring(choice).c_str());
            SetFocus(portEdit);
        }
    }
    bool busy = false;
    std::atomic_bool cancel = false;
    Worker worker;
    void start() {
        if (busy || !edit)
            return;
        auto target = input();
        if (mode == 2) {
            if (!portEdit)
                return;
            splitEndpoint();
            target = input();
            auto number = fieldValue(*portField);
            if (!portOf(number)) {
                rows = {L"端口号应为 1 至 65535 之间的整数"};
                SetFocus(portEdit);
                redraw();
                return;
            }
            target.erase(target.find_last_not_of(L" \t\r\n") + 1);
            target += L":" + number;
        }
        busy = true;
        cancel = false;
        rows.clear();
        page = 0;
        redraw();
        worker.run([this, m = mode, target] {
            Lines result;
            try {
                result = run(m, target, cancel);
            } catch (...) {
                result = {L"诊断失败，请检查输入后重试"};
            }
            post([this, result = std::move(result)] {
                busy = false;
                if (!cancel)
                    rows = result;
                redraw();
            });
        });
    }
    void hide() override {
        cancel = true;
        Window::hide();
    }
    bool key(UINT k) override {
        if (k == VK_TAB && mode == 2 && portEdit) {
            SetFocus(GetFocus() == portEdit ? edit : portEdit);
            return true;
        }
        if (k == VK_RETURN) {
            start();
            return true;
        }
        if (k == VK_ESCAPE) {
            hide();
            return true;
        }
        return false;
    }
    void action(int id) override {
        ToolWindow::action(id);
        if (busy)
            return;
        if (id >= 1 && id <= 3 && mode != id && edit) {
            inputs[mode] = input();
            mode = id;
            if (portEdit && mode != 2)
                ShowWindow(portEdit, SW_HIDE);
            rows.clear();
            page = 0;
            SetWindowTextW(edit, inputs[mode].c_str());
            SetFocus(edit);
            if (mode == 3)
                start();
        }
        if (id == 7 && mode == 2 && portEdit)
            choosePort();
        if (id == 4)
            start();
        if (id == 5 && page > 0)
            --page;
        if (id == 6 && (page + 1) * perPage < int(rows.size()))
            ++page;
        redraw();
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_MOUSEWHEEL) {
            action(GET_WHEEL_DELTA_WPARAM(a) > 0 ? 5 : 6);
            return 0;
        }
        return ToolWindow::event(m, a, b);
    }
    void paint(Canvas& g) override {
        header(g, Icon::Monitor, L"网络诊断");
        const wchar_t* labels[] = {L"", L"Ping", L"TCP 测端口", L"本机端口扫描"};
        for (int i = 1; i <= 3; ++i)
            button(g, i, box(20 + (i - 1) * 168, 72, 160, 38), 0, mode == i, labels[i]);
        g.text(mode == 1   ? L"域名或 IPv4 地址   ·   发送 4 次 ICMP 请求"
               : mode == 2 ? L"域名或 IPv4 地址   ·   超时 3 秒"
                           : L"本机 TCP 监听表   ·   输入端口号筛选，留空显示全部",
               box(24, 116, w - 48, 32), pal.sub, 14);
        float hostWidth = w - (mode == 2 ? 416 : 184);
        if (mode == 2) {
            float x = w - 384;
            g.text(L"端口", box(x + 4, 116, 112, 32), pal.sub, 14);
            g.fill(box(x, 154, 104, 42), pal.panel, 9);
            bool initPort = !portEdit;
            placeField(portField, portEdit, box(x + 12, 159, 80, 32), 15);
            if (initPort)
                SetWindowTextW(portEdit, L"443");
            button(g, 7, box(x + 112, 154, 108, 42), 0, true, L"常用端口 ▾");
        }
        g.fill(box(20, 154, hostWidth, 42), pal.panel, 9);
        bool init = !edit;
        field(box(32, 159, hostWidth - 24, 32));
        if (init) {
            SetWindowTextW(edit, inputs[mode].c_str());
            SetFocus(edit);
        }
        button(g, 4, box(w - 152, 154, 132, 42), 0, false,
               busy        ? L"检测中…"
               : mode == 3 ? L"刷新"
                           : L"开始检测",
               !busy);
        g.fill(box(20, 214, w - 40, 290), pal.panel, 10);
        if (rows.empty())
            g.text(busy ? L"正在获取结果…" : L"按 Enter 开始检测", box(20, 314, w - 40, 70), pal.sub, 15,
                   false, true);
        for (int i = 0; i < perPage && page * perPage + i < int(rows.size()); ++i)
            g.text(rows[page * perPage + i], box(38, 224 + i * 30, w - 76, 30), pal.ink, 15);
        if (mode == 3 && !rows.empty()) {
            g.text(L"第 " + to_wstring(page + 1) + L" / " +
                       to_wstring((rows.size() + perPage - 1) / perPage) + L" 页    ·    滚轮翻页",
                   box(24, 510, 300, 40), pal.sub, 13);
            button(g, 5, box(w - 110, 512, 40, 36), Icon::Prev);
            button(g, 6, box(w - 64, 512, 40, 36), Icon::Next);
        }
    }
} panel;
} // namespace diagnostics
void showNetwork() {
    diagnostics::panel.open(42, L"汽水盒子 · 网络诊断", 704, 560);
}
void stopNetwork() {
    diagnostics::panel.cancel = true;
    diagnostics::panel.worker.finish();
}
