#include "game_panel.hpp"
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

struct Editor final : GamePanel {
    Search& search;
    bool gba{}, finding{};
    vector<Group> groups;
    fs::path file;
    int current = -1, resultIndex = -1;
    unsigned bits;
    HWND code{}, targetValue{}, newValue{};
    std::unique_ptr<Window> targetField, newField;
    HFONT font{};
    HBRUSH brush{};
    float fontDpi{};
    WNDPROC previous{};
    Editor(Channel& c, Search& s) : GamePanel(c), search(s), bits(s.width) {
        note = L"请先备份存档。停用不会撤销已经写入的数据。";
    }
    ~Editor() {
        if (code)
            DestroyWindow(code);
        if (font)
            DeleteObject(font);
        if (brush)
            DeleteObject(brush);
    }
    static LRESULT CALLBACK codeProc(HWND hwnd, UINT m, WPARAM a, LPARAM b) {
        auto self = reinterpret_cast<Editor*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
        if (m == WM_KEYDOWN) {
            if (a == VK_ESCAPE) {
                self->hide();
                return 0;
            }
            if (a == VK_TAB) {
                SetFocus(self->edit);
                return 0;
            }
            if (a == 'A' && (GetKeyState(VK_CONTROL) & 0x8000)) {
                SendMessage(hwnd, EM_SETSEL, 0, -1);
                return 0;
            }
        }
        return CallWindowProc(self->previous, hwnd, m, a, b);
    }
    bool key(UINT k) override {
        if (k == VK_TAB) {
            SetFocus(finding ? (GetFocus() == targetValue ? newValue : targetValue) : code);
            return true;
        }
        return GamePanel::key(k);
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_CTLCOLOREDIT && HWND(b) == code) {
            auto dc = HDC(a);
            SetTextColor(dc, RGB(pal.ink >> 16, pal.ink >> 8, pal.ink));
            SetBkColor(dc, RGB(pal.panel >> 16, pal.panel >> 8, pal.panel));
            if (!brush)
                brush = CreateSolidBrush(GetBkColor(dc));
            return LRESULT(brush);
        }
        if (m == WM_COMMAND && HWND(b) == code)
            redraw();
        return GamePanel::event(m, a, b);
    }
    wstring get(HWND control) {
        wstring s(GetWindowTextLength(control) + 1, 0);
        s.resize(GetWindowText(control, s.data(), int(s.size())));
        return s;
    }
    void load(int i) {
        current = i;
        SetWindowText(edit, i < 0 ? L"" : groups[i].name.c_str());
        wstring body;
        if (i >= 0)
            for (auto c : groups[i].code) {
                if (c == '\n')
                    body += '\r';
                body += c;
            }
        SetWindowText(code, body.c_str());
    }
    void multiline(Canvas& g, R r) {
        bool first = !code;
        if (first) {
            code = CreateWindowEx(0, L"EDIT", L"",
                                  WS_CHILD | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | ES_NOHIDESEL,
                                  0, 0, 0, 0, h, nullptr, GetModuleHandle(nullptr), nullptr);
            need(code != nullptr);
            SetWindowLongPtr(code, GWLP_USERDATA, LONG_PTR(this));
            previous = (WNDPROC)SetWindowLongPtr(code, GWLP_WNDPROC, LONG_PTR(codeProc));
            SendMessage(code, EM_SETLIMITTEXT, 8192, 0);
            load(groups.empty() ? -1 : 0);
        }
        if (fontDpi != dpi) {
            fontDpi = dpi;
            auto old = font;
            font = CreateFont(-lround(16 * dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH,
                              L"Consolas");
            SendMessage(code, WM_SETFONT, WPARAM(font), TRUE);
            if (old)
                DeleteObject(old);
        }
        SetWindowPos(code, nullptr, lround((r.left + 11) * dpi), lround((r.top + 9) * dpi),
                     lround((width(r) - 22) * dpi), lround((height(r) - 18) * dpi),
                     SWP_NOACTIVATE | SWP_NOZORDER | SWP_SHOWWINDOW);
        outline(g, r, code);
    }
    void paint(Canvas& g) override {
        heading(g, Icon::Star, L"金手指", file.stem().stem().wstring());
        button(g, 10, box(18, 69, 112, 36), Icon::Document, !finding, L"我的代码");
        button(g, 11, box(136, 69, 112, 36), Icon::Search, finding, L"搜索数值");
        if (finding) {
            list(g, 116, int(search.offsets.size()), resultIndex, L"地址  /  上次值",
                 search.last.empty() ? L"搜索结果将显示在这里" : L"没有匹配的地址", [&](int i) {
                     auto off = search.offsets[i];
                     return std::format(L"{:08X}    {}", address(off),
                                        number(search.last, off, search.width));
                 });
            float x = split + 34, len = w - x - 38;
            g.text(L"数值位数", box(x, 132, 85, 34), pal.ink, 14, true);
            for (int j = 0; j < 3; j++)
                button(g, 20 + j, box(x + 90 + j * 78.f, 132, 72, 34), 0, bits == (1u << j),
                       to_wstring(8 << j) + L" 位");
            g.text(L"当前值（十进制）", box(x, 175, len, 26), pal.sub, 13);
            auto fieldBox = [&](std::unique_ptr<Window>& child, HWND& handle, float y) {
                placeField(child, handle, box(x + 10, y + 4, len - 244, 30), 15);
                SendMessage(handle, EM_SETLIMITTEXT, 10, 0);
                outline(g, box(x, y, len - 224, 38), handle);
            };
            fieldBox(targetField, targetValue, 205);
            button(g, 114, box(x + len - 212, 205, 100, 38), Icon::Search, false, L"新搜索", true);
            button(g, 115, box(x + len - 106, 205, 106, 38), 0, true, L"未知初值");
            g.text(L"返回游戏让数值变化，再按上次结果筛选", box(x, 255, len, 30), pal.sub, 13);
            const wchar_t* modes[] = {L"等于输入值", L"增加", L"减少", L"变化", L"不变"};
            float step = (len - 36) / 5;
            for (int j = 0; j < 5; j++)
                button(g, 116 + j, box(x + step * j + (j ? 40 : 0), 290, step + (j ? -5 : 35), 35), 0, true,
                       modes[j]);
            g.line({x, 345}, {x + len, 345}, pal.line);
            g.text(resultIndex < 0 ? L"选择左侧地址，再输入新值"
                                   : std::format(L"新值 · {:08X}", address(search.offsets[resultIndex])),
                   box(x, 357, len, 30), pal.ink, 14, true);
            fieldBox(newField, newValue, 397);
            button(g, 123, box(x + len - 212, 397, 98, 38), 0, true, L"修改一次");
            button(g, 124, box(x + len - 108, 397, 108, 38), Icon::Lock, false, L"保存并锁定", true);
            return;
        }
        button(g, 108, box(w - 313, 69, 84, 36), Icon::Open, false, L"导入");
        button(g, 109, box(w - 225, 69, 84, 36), Icon::Save, false, L"导出");
        button(g, 102, box(w - 126, 69, 108, 36), Icon::Edit, false, L"新建代码", true);
        list(g, 116, int(groups.size()), current, L"代码组", L"暂无代码\n在右侧填写或从文件导入",
             [&](int i) { return (groups[i].on ? L"●  " : L"○  ") + groups[i].name; });
        float x = split + 34, len = w - x - 38;
        g.text(L"名称", box(x, 128, len - 140, 30), pal.ink, 14, true);
        if (current >= 0) {
            button(g, 103, box(w - 174, 128, 88, 30), groups[current].on ? Icon::Check : Icon::Power,
                   groups[current].on, groups[current].on ? L"已启用" : L"已停用");
            button(g, 104, box(w - 76, 128, 38, 30), Icon::Trash);
        }
        nameField(g, box(x, 165, len, 38), L"", 64);
        g.text(L"代码", box(x, 211, 50, 32), pal.ink, 14, true);
        g.text(gba ? L"每行一条 · 地址:值、CodeBreaker、GameShark"
                   : L"每行一条 · 地址:值、Action Replay 0/1/2 型",
               box(x + 48, 211, len - 48, 32), pal.sub, 12);
        multiline(g, box(x, 246, len, v - 384));
        button(g, 110, box(w - 267, v - 119, 96, 38), Icon::Save, true, L"保存");
        button(g, 111, box(w - 161, v - 119, 123, 38), Icon::Check, false, L"保存并启用", true);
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
        load(index);
        offset = std::max(0, index - rows + 1);
        setNote(L"已保存。停用不会撤销已写入的数据。");
    }
    unsigned address(unsigned pos) {
        return gba && pos >= 0x40000 ? 0x03000000 + pos - 0x40000 : 0x02000000 + pos;
    }
    void setNote(wstring text) { note = std::move(text); }
    unsigned value(HWND id, unsigned width) {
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
                setNote(L"已导出全部代码。");
            }
        } else if (GetOpenFileName(&d)) {
            auto next = groups;
            for (auto& g : readGroups(path, true))
                if (std::none_of(next.begin(), next.end(), [&](auto& old) { return old.code == g.code; }))
                    next.push_back(g);
            int added = int(next.size() - groups.size());
            if (added)
                commit(std::move(next), int(groups.size()));
            setNote(std::format(L"已导入 {} 组，重复项已跳过。新代码默认关闭。", added));
        }
    }
    void command(int id) override {
        if (id == 10 || id == 11) {
            finding = id == 11;
            SetFocus(h);
            for (HWND child : {edit, code, targetValue, newValue})
                if (child)
                    ShowWindow(child, SW_HIDE);
            offset = std::max(0, (finding ? resultIndex : current) - rows + 1);
            note = finding ? L"仅搜索工作内存。新搜索会替换上次结果。"
                           : L"请先备份存档。停用不会撤销已经写入的数据。";
            return;
        }
        if (id >= 1000) {
            if (finding)
                resultIndex = id - 1000;
            else
                load(id - 1000);
            return;
        }
        if (id >= 20 && id <= 22) {
            bits = 1u << (id - 20);
            return;
        }
        int i = current;
        if (id == 102) {
            load(-1);
            SetFocus(edit);
            return;
        }
        if (id == 108 || id == 109) {
            transfer(id == 109);
            return;
        }
        if (id >= 114 && id <= 120) {
            unsigned width = bits;
            require(id <= 115 || width == search.width, L"修改位数后请重新搜索。");
            unsigned n = (id == 114 || id == 116) ? value(targetValue, width) : 0;
            Bytes bytes;
            channel.request([&](Engine& e) { bytes = e.snapshot(); });
            search.width = width;
            search.filter(std::move(bytes), id - 114, n);
            resultIndex = -1;
            offset = 0;
            note = std::format(L"找到 {} 项。滚轮或翻页按钮可浏览结果。", search.offsets.size());
            return;
        }
        auto next = groups;
        if (id == 123 || id == 124) {
            int index = resultIndex;
            require(index >= 0, L"请先选中一条搜索结果。");
            auto off = search.offsets.at(index), n = value(newValue, search.width);
            if (id == 123) {
                channel.request([&](Engine& e) { e.poke({off, search.width, n}); });
                setNote(L"已修改一次。已锁定的地址将继续使用锁定值。");
                return;
            }
            auto addr = address(off);
            i = int(next.size());
            next.push_back({std::format(L"锁定 {:08X}", addr),
                            std::format(L"{:08X}:{:0{}X}", addr, n, search.width * 2), true});
        } else if (id == 110 || id == 111) {
            auto g = normalize({get(edit), get(code), id == 111 || (i >= 0 && groups[i].on)});
            if (i < 0) {
                i = int(next.size());
                next.push_back(g);
            } else
                next[i] = g;
        } else if (id == 103 && i >= 0)
            next[i].on = !next[i].on;
        else if (id == 104 && i >= 0) {
            if (!confirm(h, L"删除选中的代码组？", L"删除"))
                return;
            next.erase(next.begin() + i);
            i = -1;
        } else
            return;
        commit(std::move(next), i);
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
        editor.bits = search.width;
        editor.run(owner, L"金手指", 806, 550);
    } catch (const wchar_t* why) {
        confirm(owner, why, L"知道了", true);
    } catch (...) {
        confirm(owner, L"无法打开游戏工具。", L"知道了", true);
    }
}
} // namespace cheats
