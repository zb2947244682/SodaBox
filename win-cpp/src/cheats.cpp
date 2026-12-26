#include "cheats.h"
#include <mgba/core/core.h>
#include <format>
#include <fstream>
#include <sstream>
#include <commdlg.h>
extern "C" bool gbaCodes(mCore*, char**, const bool*, int);
namespace cheats {
constexpr unsigned limit = 128 * 1024;
static void require(bool ok, const wchar_t* why = L"代码格式错误，请检查地址、数值和位数。") {
    if (!ok)
        throw why;
}
static wstring trim(const wstring& s) {
    auto a = s.find_first_not_of(L" \t\r\n");
    return a == wstring::npos ? L"" : s.substr(a, s.find_last_not_of(L" \t\r\n") - a + 1);
}
static Group normalize(Group g) {
    g.name = trim(g.name);
    require(!g.name.empty() && g.name.size() <= 64 && g.name.find_first_of(L"\r\n") == wstring::npos,
            L"请填写 1 至 64 个字符的名称。");
    for (auto& c : g.code) {
        if (c >= 0xff01 && c <= 0xff5e)
            c -= 0xfee0;
        if (c == '+')
            c = '\n';
    }
    std::wistringstream in(g.code);
    g.code.clear();
    unsigned count = 0;
    for (wstring line; std::getline(in, line);) {
        std::erase_if(line, [](wchar_t c) { return iswspace(c) != 0; });
        if (line.empty())
            continue;
        require(++count <= 128, L"每组最多 128 行。");
        for (auto& c : line)
            c = towupper(c);
        if (line.size() == 12 || line.size() == 16)
            line.insert(8, L" ");
        auto n = line.size();
        require(n >= 11 && (line[8] == ':' ? (n == 11 || n == 13 || n == 17)
                                           : (line[8] == ' ' && (n == 13 || n == 17))));
        for (size_t i = 0; i < n; i++)
            if (i != 8)
                require(iswxdigit(line[i]) != 0);
        if (count > 1)
            g.code += L"\n";
        g.code += line;
    }
    require(count != 0, L"请填写代码。");
    return g;
}
static Bytes encode(const vector<Group>& groups) {
    wstring s;
    for (auto& g : groups) {
        if (!g.on)
            s += L"!disabled\n";
        s += L"# " + g.name + L"\n" + g.code + L"\n";
    }
    if (s.empty())
        return {};
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0, nullptr,
                                nullptr);
    require(n > 0 && n <= int(limit), L"代码总量不能超过 128 KiB。");
    Bytes bytes(n);
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), int(s.size()), (char*)bytes.data(), n,
                        nullptr, nullptr);
    return bytes;
}
static vector<Group> readGroups(const fs::path& path, bool imported) {
    auto n = fs::file_size(path);
    require(n <= limit, L"文件不能超过 128 KiB。");
    if (!n && !imported)
        return {};
    std::string bytes(size_t(n), 0);
    need(bool(std::ifstream(path, std::ios::binary).read(bytes.data(), n)));
    wstring text(size_t(n), 0);
    int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), int(n), text.data(), int(n));
    require(len > 0 && bytes.find('\0') == std::string::npos, L"请使用 UTF-8 文本。");
    text.resize(len);
    std::wistringstream in(text.substr(text.front() == 0xfeff ? 1 : 0));
    vector<Group> groups;
    Group cur{L"", L"", !imported};
    bool off = false;
    auto finish = [&] {
        if (cur.name.empty() && cur.code.empty())
            return;
        if (cur.name.empty())
            cur.name = L"金手指 " + to_wstring(groups.size() + 1);
        require(groups.size() < 128, L"每个游戏最多 128 组。");
        groups.push_back(normalize(cur));
    };
    for (wstring row; std::getline(in, row);) {
        row = trim(row);
        if (row.empty() || row.starts_with(L";") || row.starts_with(L"//"))
            continue;
        if (!_wcsicmp(row.c_str(), L"!disabled"))
            off = true;
        else if (row.front() == '#' || (row.front() == '[' && row.back() == ']')) {
            finish();
            cur = {trim(row.front() == '#' ? row.substr(1) : row.substr(1, row.size() - 2)), L"",
                   !off && !imported};
            off = false;
        } else
            cur.code += row + L"\n";
    }
    finish();
    require(!groups.empty(), L"没有找到代码。");
    return groups;
}
static Write parseDS(const wstring& row) {
    unsigned addr = std::stoul(row.substr(0, 8), nullptr, 16),
             value = std::stoul(row.substr(9), nullptr, 16);
    unsigned width = unsigned(row.size() - 9) / 2;
    if (row[8] == ' ') {
        require(row.size() == 17 && (addr >> 28) <= 2, L"NDS 仅支持 0、1、2 型直接写入。");
        width = 4u >> (addr >> 28);
        addr &= 0xfffffff;
    }
    unsigned offset = addr - 0x02000000;
    require(offset <= 0x400000 - width && value < (1ull << (width * 8)),
            L"请检查数值和 NDS 地址范围 02000000 至 023FFFFF。");
    return {offset, width, value};
}
void Engine::replace(vector<Group> next, bool persist) {
    require(next.size() <= 128, L"每个游戏最多 128 组。");
    vector<Write> staged;
    std::string codes[128];
    char* rows[128]{};
    bool enabled[128]{};
    for (size_t i = 0; i < next.size(); i++) {
        auto& g = next[i];
        g = normalize(g);
        if (gba) {
            for (auto c : g.code)
                codes[i].push_back(char(c));
            rows[i] = codes[i].data();
            enabled[i] = g.on;
        } else {
            std::wistringstream in(g.code);
            for (wstring row; std::getline(in, row);) {
                auto w = parseDS(row);
                if (g.on)
                    staged.push_back(w);
            }
        }
    }
    if (gba) {
        require(gbaCodes(nullptr, rows, enabled, int(next.size())), L"mGBA 不支持此代码，或代码组不完整。");
        for (size_t i = 0; i < next.size(); i++) {
            // strtok_s split the validation copy in place. Restore separators for installation.
            std::replace(codes[i].begin(), codes[i].end(), '\0', '\n');
            rows[i] = codes[i].data();
        }
    }
    if (persist)
        saveFile(file, encode(next));
    if (gba)
        need(gbaCodes(gba, rows, enabled, int(next.size())));
    groups = std::move(next);
    writes = std::move(staged);
}
void Engine::start(fs::path path, mCore* core) {
    *this = {};
    file = std::move(path);
    gba = core;
    macros.load(fs::path(file).replace_extension(L".macros"));
    try {
        if (fs::exists(file))
            replace(readGroups(file, false), false);
    } catch (...) {
        damaged = true;
    }
}
static std::span<BYTE> bank(mCore* core, unsigned id) {
    size_t size = 0;
    auto ptr = (BYTE*)core->getMemoryBlock(core, id, &size);
    require(ptr && size == (id == 2 ? 0x40000 : 0x8000), L"无法读取 GBA 工作内存。");
    return {ptr, size};
}
Bytes Engine::snapshot() {
    if (!gba) {
        require(ram.size() == 0x400000, L"当前核心未提供 NDS 主内存。");
        return {ram.begin(), ram.end()};
    }
    auto a = bank(gba, 2), b = bank(gba, 3);
    Bytes result(a.begin(), a.end());
    result.insert(result.end(), b.begin(), b.end());
    return result;
}
void Engine::poke(Write w) {
    auto mem = ram;
    if (gba) {
        bool internal = w.offset >= 0x40000;
        mem = bank(gba, internal ? 3 : 2);
        if (internal)
            w.offset -= 0x40000;
    }
    require((w.width == 1 || w.width == 2 || w.width == 4) && size_t(w.offset) + w.width <= mem.size());
    memcpy(mem.data() + w.offset, &w.value, w.width);
}
void Engine::apply() {
    if (ram.size() == 0x400000)
        for (auto w : writes)
            poke(w);
}
static unsigned number(const Bytes& data, unsigned offset, unsigned width) {
    unsigned n = 0;
    memcpy(&n, data.data() + offset, width);
    return n;
}
void Search::filter(Bytes now, int mode, unsigned target) {
    if (mode < 2) {
        offsets.clear();
        for (unsigned i = 0; i + width <= now.size(); i += width)
            if (mode == 1 || number(now, i, width) == target)
                offsets.push_back(i);
    } else {
        require(!last.empty() && last.size() == now.size(), L"请先开始搜索。");
        std::erase_if(offsets, [&](unsigned i) {
            auto a = number(last, i, width), b = number(now, i, width);
            switch (mode) {
            case 2:
                return b != target;
            case 3:
                return b <= a;
            case 4:
                return b >= a;
            case 5:
                return b == a;
            default:
                return b != a;
            }
        });
    }
    last = std::move(now);
}
// The UI requests a bounded rendezvous. No emulator pointer escapes the frame thread.
void Channel::request(std::function<void(Engine&)> fn) {
    std::unique_lock guard(lock);
    std::exception_ptr error;
    job = [&](Engine& e) {
        try {
            fn(e);
        } catch (...) {
            error = std::current_exception();
        }
    };
    pending = true;
    if (wake)
        SetEvent(wake);
    if (!done.wait_for(guard, std::chrono::seconds(3), [&] { return !pending; })) {
        pending = false;
        job = {};
        throw L"游戏未响应，请返回游戏后重试。";
    }
    if (error)
        std::rethrow_exception(error);
}
void Channel::service(Engine& e) {
    if (!pending)
        return;
    std::lock_guard guard(lock);
    if (!pending)
        return;
    job(e);
    job = {};
    pending = false;
    done.notify_one();
}

struct Editor {
    Channel& channel;
    Search& search;
    HWND h{};
    bool gba{};
    vector<Group> groups;
    fs::path file;
    LRESULT msg(int id, UINT m, WPARAM a = 0, LPARAM b = 0) { return SendDlgItemMessage(h, id, m, a, b); }
    void set(int id, const wstring& s) { SetDlgItemText(h, id, s.c_str()); }
    wstring get(int id) {
        wstring s(GetWindowTextLength(GetDlgItem(h, id)) + 1, 0);
        s.resize(GetDlgItemText(h, id, s.data(), int(s.size())));
        return s;
    }
    int selected() { return int(msg(101, LB_GETCURSEL)); }
    void load() {
        int i = selected();
        set(105, i < 0 ? L"" : groups[i].name);
        wstring body;
        if (i >= 0)
            for (auto c : groups[i].code) {
                if (c == '\n')
                    body += '\r';
                body += c;
            }
        set(107, body);
        for (int id : {103, 104})
            EnableWindow(GetDlgItem(h, id), i >= 0);
        set(103, i >= 0 && groups[i].on ? L"停用" : L"启用");
    }
    void list(int index) {
        msg(101, LB_RESETCONTENT);
        for (auto& g : groups)
            msg(101, LB_ADDSTRING, 0, LPARAM(((g.on ? L"●  " : L"○  ") + g.name).c_str()));
        msg(101, LB_SETCURSEL, index);
        load();
    }
    void commit(vector<Group> next, int index) {
        for (size_t i = 0; i < next.size(); i++)
            for (size_t j = 0; j < i; j++)
                require(next[i].code != next[j].code, L"相同代码已存在。");
        channel.request([&](Engine& e) {
            require(file == e.file, L"游戏已切换，请重新打开。");
            e.replace(next, true);
            e.apply();
        });
        groups = std::move(next);
        list(index);
        set(126, L"已保存。停用不会撤销已写入的数据。");
    }
    unsigned address(unsigned offset) {
        return gba && offset >= 0x40000 ? 0x03000000 + offset - 0x40000 : 0x02000000 + offset;
    }
    void results() {
        msg(125, LB_RESETCONTENT);
        if (search.last.empty())
            return;
        set(121, std::format(L"共 {} 项，显示前 200 项。继续游戏后可再次筛选。", search.offsets.size()));
        for (size_t i = 0; i < std::min<size_t>(200, search.offsets.size()); i++) {
            unsigned off = search.offsets[i];
            auto line = std::format(L"{:08X}    {}", address(off), number(search.last, off, search.width));
            msg(125, LB_ADDSTRING, 0, LPARAM(line.c_str()));
        }
    }
    unsigned value(int id, unsigned width) {
        auto s = get(id);
        require(!s.empty() && s.size() <= 10 && s.find_first_not_of(L"0123456789") == wstring::npos,
                L"请输入十进制非负整数。");
        auto n = std::stoull(s);
        require(n < (1ull << (8 * width)), L"数值超出了当前位数范围。");
        return unsigned(n);
    }
    void transfer(bool save) {
        wchar_t path[32768]{};
        OPENFILENAMEW d{sizeof(d)};
        d.hwndOwner = h;
        d.lpstrFilter = L"UTF-8 文本\0*.txt\0所有文件\0*.*\0";
        d.lpstrDefExt = L"txt";
        d.lpstrFile = path;
        d.nMaxFile = 32768;
        d.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
                  (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
        if (save) {
            require(!groups.empty(), L"还没有代码。");
            if (GetSaveFileName(&d)) {
                saveFile(path, encode(groups));
                set(126, L"已导出全部代码。");
            }
        } else if (GetOpenFileName(&d)) {
            auto next = groups;
            for (auto& g : readGroups(path, true))
                if (std::none_of(next.begin(), next.end(), [&](auto& old) { return old.code == g.code; }))
                    next.push_back(g);
            int added = int(next.size() - groups.size());
            if (added)
                commit(std::move(next), int(groups.size()));
            set(126, std::format(L"已导入 {} 组，重复项已跳过。新代码默认关闭。", added));
        }
    }
    void action(int id) {
        int i = selected();
        if (id == IDCANCEL) {
            EndDialog(h, 0);
            return;
        }
        if (id == 102) {
            msg(101, LB_SETCURSEL, WPARAM(-1));
            load();
            SetFocus(GetDlgItem(h, 105));
            return;
        }
        if (id == 108 || id == 109) {
            transfer(id == 109);
            return;
        }
        if (id >= 114 && id <= 120) {
            unsigned width = 1u << msg(112, CB_GETCURSEL);
            require(id <= 115 || width == search.width, L"修改位数后请重新搜索。");
            unsigned n = (id == 114 || id == 116) ? value(113, width) : 0;
            Bytes bytes;
            channel.request([&](Engine& e) { bytes = e.snapshot(); });
            search.width = width;
            search.filter(std::move(bytes), id - 114, n);
            results();
            return;
        }
        auto next = groups;
        if (id == 123 || id == 124) {
            int index = int(msg(125, LB_GETCURSEL));
            require(index >= 0, L"请先选中一条搜索结果。");
            auto off = search.offsets.at(index), n = value(122, search.width);
            if (id == 123) {
                channel.request([&](Engine& e) { e.poke({off, search.width, n}); });
                set(126, L"已修改一次。已锁定的地址将继续使用锁定值。");
                return;
            }
            auto addr = address(off);
            i = int(next.size());
            next.push_back({std::format(L"锁定 {:08X}", addr),
                            std::format(L"{:08X}:{:0{}X}", addr, n, search.width * 2), true});
        } else if (id == 110 || id == 111) {
            auto g = normalize({get(105), get(107), id == 111 || (i >= 0 && groups[i].on)});
            if (i < 0) {
                i = int(next.size());
                next.push_back(g);
            } else
                next[i] = g;
        } else if (id == 103 && i >= 0)
            next[i].on = !next[i].on;
        else if (id == 104 && i >= 0) {
            if (MessageBox(h, L"删除选中的代码组？", L"金手指", MB_YESNO | MB_ICONQUESTION) != IDYES)
                return;
            next.erase(next.begin() + i);
            i = -1;
        } else
            return;
        commit(std::move(next), i);
    }
    static INT_PTR CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
        auto self = (Editor*)GetWindowLongPtr(h, DWLP_USER);
        try {
            if (m == WM_INITDIALOG) {
                self = (Editor*)lp;
                self->h = h;
                SetWindowLongPtr(h, DWLP_USER, lp);
                SetWindowText(h, (L"金手指 · " + self->file.stem().stem().wstring()).c_str());
                self->set(106, self->gba ? L"每行一条 · 地址:值、CodeBreaker、GameShark"
                                         : L"每行一条 · 地址:值、Action Replay 0/1/2 型");
                for (auto s : {L"8 位", L"16 位", L"32 位"})
                    self->msg(112, CB_ADDSTRING, 0, LPARAM(s));
                self->msg(112, CB_SETCURSEL, self->search.width / 2);
                self->msg(105, EM_SETLIMITTEXT, 64);
                self->msg(107, EM_SETLIMITTEXT, 8192);
                self->list(self->groups.empty() ? -1 : 0);
                self->results();
                return TRUE;
            }
            if (m != WM_COMMAND || !self)
                return FALSE;
            if (LOWORD(wp) == 101 && HIWORD(wp) == LBN_SELCHANGE)
                self->load();
            else if (HIWORD(wp) == BN_CLICKED)
                self->action(LOWORD(wp));
            else
                return FALSE;
        } catch (const wchar_t* why) {
            MessageBox(h, why, L"金手指", MB_ICONWARNING);
        } catch (...) {
            MessageBox(h, L"操作失败，请检查文件内容和目录权限。", L"金手指", MB_ICONWARNING);
        }
        return TRUE;
    }
};
void macroDialog(HWND, Channel&);
void Channel::show(HWND owner, HANDLE signal, bool macros) {
    wake = signal;
    try {
        if (macros) {
            macroDialog(owner, *this);
            return;
        }
        Editor editor{*this, search};
        request([&](Engine& e) {
            require(!e.damaged, L"本地金手指文件损坏，请先备份并移走存档目录中的 .cheats.txt 文件。");
            require(e.gba || !e.ram.empty(), L"游戏尚未提供可用的主内存。");
            editor.gba = e.gba != nullptr;
            editor.groups = e.groups;
            editor.file = e.file;
            if (searchFile != e.file) {
                search = {};
                searchFile = e.file;
            }
        });
        need(DialogBoxParam(GetModuleHandle(nullptr), MAKEINTRESOURCE(730), owner, Editor::proc,
                            LPARAM(&editor)) != -1);
    } catch (const wchar_t* why) {
        MessageBox(owner, why, L"金手指", MB_ICONWARNING);
    } catch (...) {
        MessageBox(owner, L"无法打开金手指。", L"金手指", MB_ICONWARNING);
    }
}
} // namespace cheats
