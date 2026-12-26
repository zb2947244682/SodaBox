#include "cheats.h"
#include <fstream>
#include <format>
namespace cheats {
constexpr size_t maxFrames = 1792; // approximately 30 seconds at 59.7 Hz
constexpr wchar_t keys[] = L"1234567890-=";
void Macros::load(fs::path path) {
    *this = {};
    file = std::move(path);
    try {
        if (!fs::exists(file))
            return;
        std::ifstream in(file, std::ios::binary);
        auto read = [&](void* p, size_t n) { need(bool(in.read((char*)p, n))); };
        auto word = [&] {
            WORD n;
            read(&n, sizeof n);
            return n;
        };
        need(word() == 0x4d01);
        auto count = word();
        need(count <= 12);
        for (int i = 0; i < count; ++i) {
            Macro m;
            auto len = word(), frames = word(), loop = word();
            need(len && len <= 32 && frames && frames <= maxFrames && loop <= 1);
            m.name.resize(len);
            m.frames.resize(frames);
            m.loop = loop != 0;
            read(m.name.data(), len * sizeof(wchar_t));
            read(m.frames.data(), frames * sizeof(WORD));
            slots.push_back(std::move(m));
        }
        need(in.peek() == EOF);
    } catch (...) {
        slots.clear();
        damaged = true;
    }
}
void Macros::save(vector<Macro> next) {
    need(next.size() <= 12 && !damaged);
    Bytes bytes;
    auto append = [&](const void* p, size_t n) {
        auto b = static_cast<const BYTE*>(p);
        bytes.insert(bytes.end(), b, b + n);
    };
    auto word = [&](size_t n) {
        WORD v = WORD(n);
        append(&v, sizeof v);
    };
    word(0x4d01);
    word(next.size());
    for (auto& m : next) {
        need(!m.name.empty() && m.name.size() <= 32 && !m.frames.empty() && m.frames.size() <= maxFrames);
        word(m.name.size());
        word(m.frames.size());
        word(m.loop);
        append(m.name.data(), m.name.size() * sizeof(wchar_t));
        append(m.frames.data(), m.frames.size() * sizeof(WORD));
    }
    saveFile(file, bytes);
    slots = std::move(next);
    playing = -1;
    draft.clear();
}
void Macros::finish() {
    recording = false;
    // Keep releases and trailing pauses so the next loop starts with a new press.
}
void Macros::toggle(int slot) {
    if (recording || slot < -1 || !draft.empty() || slot >= int(slots.size()))
        return;
    playing = slot == playing ? -1 : slot;
    cursor = 0;
}
unsigned Macros::step(unsigned input) {
    if (recording) {
        if (input || !draft.empty())
            draft.push_back(WORD(input));
        if (draft.size() >= maxFrames)
            finish();
    } else if (playing >= 0) {
        auto& m = slots[playing];
        input |= m.frames[cursor++];
        if (cursor == m.frames.size()) {
            cursor = 0;
            if (!m.loop)
                playing = -1;
        }
    }
    return input;
}
unsigned Channel::input(Engine& e, unsigned buttons) {
    auto& m = e.macros;
    auto result = m.step(buttons);
    int now = m.recording ? -1 : !m.draft.empty() ? -2 : m.playing + 1;
    if (state.load() != now)
        state = now;
    return result;
}
wstring Channel::status() const {
    int v = state;
    if (v == -1)
        return L"● 宏录制中 · Ctrl+M 结束";
    if (v == -2)
        return L"宏录制完成 · Ctrl+M 保存";
    return v ? std::format(L"宏播放中 · Ctrl+{} 停止", keys[v - 1]) : L"";
}
bool Channel::shortcut(UINT key, HANDLE signal) {
    int index = key == '0'                 ? 9
                : key >= '1' && key <= '9' ? int(key - '1')
                : key == VK_OEM_MINUS      ? 10
                : key == VK_OEM_PLUS       ? 11
                                           : -1;
    if (index < 0)
        return false;
    wake = signal;
    try {
        request([&](Engine& e) { e.macros.toggle(index); });
    } catch (...) {
        return false;
    }
    return true;
}
struct MacroPanel {
    Channel& channel;
    Macros data;
    HWND h{};
    int selected() { return int(SendDlgItemMessage(h, 201, LB_GETCURSEL, 0, 0)); }
    void select() {
        int i = selected();
        bool fresh = !data.draft.empty();
        SetDlgItemText(h, 202, fresh ? L"新宏" : i < 0 ? L"" : data.slots[i].name.c_str());
        CheckDlgButton(h, 203, !fresh && i >= 0 && data.slots[i].loop ? BST_CHECKED : BST_UNCHECKED);
        for (int id : {204, 206, 207})
            EnableWindow(GetDlgItem(h, id), i >= 0);
        if (fresh) {
            EnableWindow(GetDlgItem(h, 201), FALSE);
            EnableWindow(GetDlgItem(h, 206), TRUE);
            SetDlgItemText(h, 206, L"保存新宏");
            SetDlgItemText(h, 208, L"放弃本次录制");
            auto note = std::format(L"已录制 {} 帧，请命名并保存。关闭窗口会暂存到本次游戏结束。",
                                    data.draft.size());
            SetDlgItemText(h, 209, note.c_str());
        }
    }
    void command(int id) {
        int i = selected();
        if (id == IDCANCEL) {
            EndDialog(h, 0);
            return;
        }
        if (id == 208) {
            if (!data.draft.empty()) {
                if (MessageBox(h, L"放弃本次录制？", L"按键宏", MB_YESNO) != IDYES)
                    return;
                channel.request([](Engine& e) { e.macros.draft.clear(); });
            } else {
                if (data.slots.size() >= 12)
                    throw L"最多 12 个宏，请先删除一个。";
                channel.request([](Engine& e) {
                    e.macros.playing = -1;
                    e.macros.draft.clear();
                    e.macros.recording = true;
                });
            }
        } else if (id == 204 || id == 205) {
            channel.request([&](Engine& e) { e.macros.toggle(id == 204 ? i : -1); });
        } else if (id == 206 || id == 207) {
            auto next = data.slots;
            if (id == 207) {
                if (i < 0 ||
                    MessageBox(h, L"删除此宏？后续宏的快捷键会依次前移。", L"按键宏", MB_YESNO) != IDYES)
                    return;
                next.erase(next.begin() + i);
            } else {
                wchar_t name[33]{};
                GetDlgItemText(h, 202, name, 33);
                if (wstring(name).find_first_not_of(L" \t") == wstring::npos)
                    throw L"请输入名称。";
                bool loop = IsDlgButtonChecked(h, 203) == BST_CHECKED;
                if (!data.draft.empty())
                    next.push_back({name, data.draft, loop});
                else if (i >= 0) {
                    next[i].name = name;
                    next[i].loop = loop;
                } else
                    return;
            }
            channel.request([&](Engine& e) { e.macros.save(std::move(next)); });
        } else
            return;
        EndDialog(h, 1);
    }
    static INT_PTR CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
        auto self = (MacroPanel*)GetWindowLongPtr(h, DWLP_USER);
        try {
            if (m == WM_INITDIALOG) {
                self = (MacroPanel*)lp;
                self->h = h;
                SetWindowLongPtr(h, DWLP_USER, lp);
                SendDlgItemMessage(h, 202, EM_SETLIMITTEXT, 32, 0);
                int index = 0;
                for (auto& macro : self->data.slots) {
                    auto label = std::format(L"{}   {} · {:.1f}s {}", keys[index++], macro.name,
                                             macro.frames.size() / 59.7, macro.loop ? L"循环" : L"单次");
                    SendDlgItemMessage(h, 201, LB_ADDSTRING, 0, LPARAM(label.c_str()));
                }
                auto playing = self->data.playing;
                if (self->data.draft.empty())
                    SendDlgItemMessage(h, 201, LB_SETCURSEL, playing >= 0 ? playing : 0, 0);
                if (playing >= 0)
                    SetDlgItemText(h, 204, L"播放 / 停止");
                self->select();
                return TRUE;
            }
            if (m != WM_COMMAND || !self)
                return FALSE;
            if (LOWORD(wp) == 201 && HIWORD(wp) == LBN_SELCHANGE)
                self->select();
            else if (HIWORD(wp) == BN_CLICKED)
                self->command(LOWORD(wp));
            else
                return FALSE;
        } catch (const wchar_t* why) {
            MessageBox(h, why, L"按键宏", MB_ICONWARNING);
        } catch (...) {
            MessageBox(h, L"无法保存宏，请检查存档目录权限。", L"按键宏", MB_ICONWARNING);
        }
        return TRUE;
    }
};
void macroDialog(HWND owner, Channel& channel) {
    MacroPanel panel{channel};
    channel.request([&](Engine& e) {
        if (e.macros.damaged)
            throw L"宏文件损坏，请备份并移走存档目录中的 .cheats.macros 文件。";
        e.macros.finish();
        panel.data = e.macros;
    });
    need(DialogBoxParam(GetModuleHandle(nullptr), MAKEINTRESOURCE(731), owner, MacroPanel::proc,
                        LPARAM(&panel)) != -1);
}
} // namespace cheats
