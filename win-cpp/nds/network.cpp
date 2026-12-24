#include "soda.h"
#include <iphlpapi.h>
#include <wincrypt.h>
namespace soda {
static bool local(in_addr addr) {
    auto n = ntohl(addr.s_addr);
    return (n >> 24) == 10 || (n >> 24) == 127 || (n >> 16) == 0xc0a8 || (n >> 20) == 0xac1 ||
           (n >> 16) == 0xa9fe;
}
wstring ips() {
    ULONG size = 16384;
    Bytes b(size);
    auto p = (IP_ADAPTER_ADDRESSES*)b.data();
    if (GetAdaptersAddresses(AF_INET, 0, nullptr, p, &size) == ERROR_BUFFER_OVERFLOW) {
        b.resize(size);
        p = (IP_ADAPTER_ADDRESSES*)b.data();
        if (GetAdaptersAddresses(AF_INET, 0, nullptr, p, &size))
            return {};
    }
    wstring out;
    for (; p; p = p->Next)
        if (p->OperStatus == IfOperStatusUp && p->IfType != IF_TYPE_SOFTWARE_LOOPBACK)
            for (auto u = p->FirstUnicastAddress; u; u = u->Next) {
                auto addr = ((sockaddr_in*)u->Address.lpSockaddr)->sin_addr;
                wchar_t text[48]{};
                if (local(addr) && InetNtopW(AF_INET, &addr, text, 48))
                    out += wstring(text) + L"   ";
            }
    return out;
}
struct Socket {
    Task& task;
    SOCKET s;
    bool room=false;
    Socket(Task& t, SOCKET v = socket(AF_INET, SOCK_STREAM, 0)) : task(t), s(v) {
        require(s != INVALID_SOCKET, L"网络连接失败");
        u_long on = 1;
        ioctlsocket(s, FIONBIO, &on);
    }
    ~Socket() { closesocket(s); }
    void wait(bool writing, ULONGLONG end) {
        for (;;) {
            task.test();
            if(room)require(task.hosting);
            require(GetTickCount64() < end, L"连接超时");
            WSAPOLLFD p{s, SHORT(writing ? POLLOUT : POLLIN), 0};
            int n = WSAPoll(&p, 1, 150);
            require(n >= 0, L"连接异常");
            if (n)
                return;
        }
    }
    void io(void* bytes, int length, bool writing) {
        auto p = (char*)bytes;
        auto end = GetTickCount64() + 15000;
        while (length) {
            task.test();
            int n = writing ? send(s, p, length, 0) : recv(s, p, length, 0);
            if (n == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) {
                wait(writing, end);
                continue;
            }
            require(n > 0, L"连接已断开");
            p += n;
            length -= n;
        }
    }
    void line(string text) {
        text += '\n';
        io(text.data(), int(text.size()), true);
    }
    string line() {
        string text;
        auto deadline = GetTickCount64() + 10000;
        while (text.size() < 2048 && GetTickCount64() < deadline) {
            char c;
            io(&c, 1, false);
            if (c == '\n')
                return text;
            require(c >= 32 && c <= 126, L"传输头异常");
            text += c;
        }
        throw wstring(L"传输头过长");
    }
    DWORD number() {
        DWORD n;
        io(&n, 4, false);
        return ntohl(n);
    }
    void stream(const fs::path& path, uint64_t length, bool sendFile) {
        std::fstream f(path, std::ios::binary | (sendFile ? std::ios::in : std::ios::out));
        require(f.good());
        BCRYPT_HASH_HANDLE digest{};
        require(!BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &digest, nullptr, 0, nullptr, 0, 0));
        Finally cleanup{[&] { BCryptDestroyHash(digest); }};
        Bytes buf(256 << 10);
        std::array<BYTE, 32> hash{}, peer{};
        for (uint64_t i = 0; i < length;) {
            int n = int(std::min<uint64_t>(length - i, buf.size()));
            if (sendFile)
                require(bool(f.read((char*)buf.data(), n)));
            io(buf.data(), n, sendFile);
            if (!sendFile)
                require(bool(f.write((char*)buf.data(), n)));
            require(!BCryptHashData(digest, buf.data(), ULONG(n), 0));
            i += n;
            task.report(L"正在传输 · " + to_wstring(i * 100 / length) + L"%");
        }
        f.close();
        require(f.good() && !BCryptFinishHash(digest, hash.data(), 32, 0));
        if (sendFile)
            io(hash.data(), 32, true);
        else {
            io(peer.data(), 32, false);
            require(peer == hash, L"SHA-256 校验失败");
        }
    }
};
static string encode(const wstring& text) {
    auto b = utf8(text);
    DWORD n{};
    auto flag = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    require(CryptBinaryToStringA((BYTE*)b.data(), DWORD(b.size()), flag, nullptr, &n));
    string result(n, 0);
    require(CryptBinaryToStringA((BYTE*)b.data(), DWORD(b.size()), flag, result.data(), &n));
    result.resize(n);
    return result;
}
static wstring decodeName(const string& name) {
    DWORD n{};
    string result(name.size(), 0);
    n = DWORD(result.size());
    require(CryptStringToBinaryA(name.c_str(), DWORD(name.size()), CRYPT_STRING_BASE64,
                                 (BYTE*)result.data(), &n, nullptr, nullptr));
    result.resize(n);
    return wide(result);
}
void transfer(Task& t, const System& c, const fs::path& file, const string& pin) {
    bool sending = !file.empty();
    require(!sending || c.accepts(file), L"请选择正确的平台");
    Socket listener(t);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(46219);
    int one = 1;
    setsockopt(listener.s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (char*)&one, 4);
    require(bind(listener.s, (sockaddr*)&addr, sizeof addr) == 0 && !listen(listener.s, 2),
            L"传输端口已占用");
    auto end = GetTickCount64() + 300000;
    t.report((sending ? L"发送 " : L"接收 ") + c.title + L" · 请用手机扫码确认");
    for (int attempt = 0; attempt < 8; attempt++) {
        listener.wait(false, end);
        int length = sizeof addr;
        Socket peer(t, accept(listener.s, (sockaddr*)&addr, &length));
        if (!local(addr.sin_addr))
            continue;
        string header;
        try {
            header = peer.line();
        } catch (...) {
            t.test();
            continue;
        }
        string expected = "SODA1 " + pin + (sending ? " GET " : " PUT ") + utf8(c.id);
        if (sending ? header != expected : !header.starts_with(expected + " ")) {
            try {
                peer.line("NO");
            } catch (...) {
            }
            continue;
        }
        if (sending) {
            auto size = fs::file_size(file);
            peer.line("OK " + utf8(c.id) + " " + std::to_string(size) + " " +
                      encode(file.filename().wstring()));
            require(peer.line() == "READY", L"手机未准备好");
            peer.stream(file, size, true);
            require(peer.line() == "OK", L"手机未确认接收");
            t.report(L"手机已接收 · " + file.filename().wstring());
            return;
        }
        std::istringstream parser(header.substr(expected.size()));
        uint64_t n;
        string name, extra;
        require((parser >> n >> name) && !(parser >> extra) && n >= 16 && n <= (16ULL << 30),
                L"文件大小异常");
        auto incoming = decodeName(name);
        require(safe(incoming) && c.accepts(incoming), L"文件名或平台不符");
        auto dest = dir(c.folder()) / incoming, tmp = c.folder() / unique();
        Finally cleanup{[&] { DeleteFileW(tmp.c_str()); }};
        require(!fs::exists(dest), L"同名文件已存在");
        peer.line("READY");
        peer.stream(tmp, n, false);
        t.test();
        require(MoveFileW(tmp.c_str(), dest.c_str()) != 0, L"未覆盖同名文件");
        peer.line("OK");
        t.report(L"已收到 · " + incoming);
        return;
    }
    throw wstring(L"配对失败次数过多");
}
// Same stream as Android CouchServer. Keep compression and socket waits off the core thread.
void host(Task& t,const System& c,const wstring& address,DWORD pin){
    t.closeRoom();
    t.hosting=true;
    t.server=std::jthread([&t,c,address,pin]{
        Finally finish{[&]{
            t.connected=false;t.pad2=0;
            for(auto& axis:t.axes)axis=0;
            std::lock_guard lock(t.mutex);
            t.samples.clear();t.invitation.clear();t.hosting=false;
        }};
        try{
            Apartment apartment(COINIT_MULTITHREADED);
            Socket listener(t);
            listener.room=true;
            sockaddr_in endpoint{};
            endpoint.sin_family=AF_INET;
            require(InetPtonW(AF_INET,address.c_str(),&endpoint.sin_addr)==1 && local(endpoint.sin_addr));
            int length=sizeof endpoint;
            require(!bind(listener.s,(sockaddr*)&endpoint,length) && !listen(listener.s,1) &&
                !getsockname(listener.s,(sockaddr*)&endpoint,&length));
            {
                std::lock_guard lock(t.mutex);
                t.invitation=std::format(L"{}:{} {:08}",address,ntohs(endpoint.sin_port),pin);
                t.status=L"局域网邀请 · "+t.invitation;
            }
            auto deadline=GetTickCount64()+120000;
            for(int attempt=0;attempt<5;++attempt){
                listener.wait(false,deadline);
                sockaddr_in from{};length=sizeof from;
                Socket peer(t,accept(listener.s,(sockaddr*)&from,&length));
                peer.room=true;
                if(!local(from.sin_addr)) continue;
                auto id=utf8(c.id);
                try {
                    if(peer.number()!=0x534f4402 || peer.number()!=pin)continue;
                    USHORT len;
                    peer.io(&len,2,false);
                    if(ntohs(len)!=id.size())continue;
                    string name(id.size(),0);
                    peer.io(name.data(),int(name.size()),false);
                    if(name!=id)continue;
                } catch(...){if(!t.hosting || t.stop)return;continue;}
                DWORD hello[]{htonl(0x534f4402),htonl(t.rate.load())};
                peer.io(hello,8,true);
                t.connected=true;
                t.report(t.viewer ? L"局域网观众已连接" : L"双人房 · 2P 已连接");
                ULONGLONG next=0,heartbeat=GetTickCount64(),last=heartbeat;
                Pic sent;
                while(t.hosting && !t.stop){
                    u_long waiting{};
                    for(int i=0;i<32 && !ioctlsocket(peer.s,FIONREAD,&waiting) && waiting>=10;++i){
                        USHORT packet[5];
                        peer.io(packet,10,false);
                        last=GetTickCount64();
                        if(!t.viewer){
                            t.pad2=ntohs(packet[0]);
                            for(int axis=0;axis<4;++axis)t.axes[axis]=short(ntohs(packet[axis+1]));
                        }
                    }
                    auto now=GetTickCount64();
                    require(now-last<5000);
                    if(now<next){Sleep(4);continue;}
                    next=now+33;
                    Pic image;
                    vector<short> pcm;
                    int angle;
                    {
                        std::lock_guard lock(t.mutex);
                        image=t.raw;angle=t.rotation;pcm.swap(t.samples);
                    }
                    if(!image || (image==sent && pcm.empty())){
                        if(now-heartbeat>=1000){DWORD zero=0;peer.io(&zero,4,true);heartbeat=now;}
                        continue;
                    }
                    sent=image;
                    auto scale=std::min(1.,800./std::max(image->w,image->h));
                    auto jpeg=converted(*image,std::max(1u,UINT(image->w*scale)),std::max(1u,UINT(image->h*scale)),0,1);
                    require(jpeg.size()<=1048576);
                    DWORD header[]{htonl(DWORD(jpeg.size())),htonl(angle)},count=htonl(DWORD(pcm.size()));
                    for(auto& sample:pcm)sample=short(htons(USHORT(sample)));
                    peer.io(header,8,true);peer.io(jpeg.data(),int(jpeg.size()),true);
                    peer.io(&count,4,true);peer.io(pcm.data(),int(pcm.size()*2),true);
                    heartbeat=now;
                }
                break;
            }
        }catch(...){}
        if(!t.stop)t.report(L"局域网邀请或会话已结束");
    });
}
void join(Task& t, const System& c, const wstring& address) {
    auto text = address;
    std::replace(text.begin(), text.end(), L':', L' ');
    std::wistringstream in(text);
    wstring ip, pin, extra;
    int port;
    sockaddr_in a{};
    require((in >> ip >> port >> pin) && !(in >> extra) && port >= 1024 && port <= 65535 &&
                pin.size() == 8 && pin.find_first_not_of(L"0123456789") == wstring::npos &&
                InetPtonW(AF_INET, ip.c_str(), &a.sin_addr) == 1 && local(a.sin_addr),
            L"请填写局域网 IP、端口和 8 位邀请码");
    a.sin_family = AF_INET;
    a.sin_port = htons(u_short(port));
    Socket s(t);
    if (connect(s.s, (sockaddr*)&a, sizeof a)) {
        require(WSAGetLastError() == WSAEWOULDBLOCK, L"房间连接失败");
        s.wait(true, GetTickCount64() + 6000);
    }
    int one = 1;
    setsockopt(s.s, IPPROTO_TCP, TCP_NODELAY, (char*)&one, 4);
    auto id = utf8(c.id);
    DWORD hello[]{htonl(0x534f4402), htonl(std::stoul(pin))};
    auto len = htons(u_short(id.size()));
    s.io(hello, 8, true);
    s.io(&len, 2, true);
    s.io(id.data(), int(id.size()), true);
    require(s.number() == 0x534f4402, L"邀请或版本不匹配");
    auto rate = s.number();
    require(rate >= 8000 && rate <= 96000);
    Audio audio;
    std::jthread sender([&](std::stop_token stop) {
        try {
            while (!stop.stop_requested()) {
                USHORT pad[5]{htons(USHORT(t.inputMask()))};
                s.io(pad, 10, true);
                Sleep(16);
            }
        } catch (...) {
            shutdown(s.s, SD_BOTH);
        }
    });
    t.report(L"局域网观战 · 已连接");
    for (;;) {
        auto size = s.number();
        if (!size)
            continue;
        auto angle = s.number();
        require(size <= 1048576 && angle < 4);
        Bytes image(size);
        s.io(image.data(), int(size), false);
        auto samples = s.number();
        require(samples <= 16384 && !(samples % 2));
        Bytes pcm(samples * 2);
        s.io(pcm.data(), int(pcm.size()), false);
        for(size_t i=0;i<pcm.size();i+=2)std::swap(pcm[i],pcm[i+1]);
        if (!t.mute)
            audio.play(pcm.data(), pcm.size(), rate);
        auto pic = decode({}, &image, 800);
        require(pic && pic->w <= 800 && pic->h <= 800);
        t.video(pic, int(angle));
    }
}
} // namespace soda
