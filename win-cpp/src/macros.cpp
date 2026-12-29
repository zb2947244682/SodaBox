#include "game_panel.hpp"
#include "gba.h"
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
    return v ? std::format(L"宏播放中 · Ctrl+{}{} 停止", gba::standalone && v<=9 ? L"Shift+" : L"", keys[v - 1]) : L"";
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
struct MacroPanel final : GamePanel {
    Macros data;
    wstring game;
    int current = -1;
    bool loop{};
    using GamePanel::GamePanel;
    void select(int i) {
        current = i;
        loop = i >= 0 && data.slots[i].loop;
        if (edit)
            SetWindowText(edit, i < 0 ? L"新宏" : data.slots[i].name.c_str());
    }
    void paint(Canvas& g) override {
        heading(g, Icon::Keyboard, L"按键宏", game);
        bool draft = !data.draft.empty();
        list(g, 74, int(data.slots.size()), current, L"我的宏", L"暂无按键宏", [&](int i) {
            return std::format(L"{}   {}   {}", keys[i], data.slots[i].name,
                               i == data.playing ? L"播放中" : L"");
        });
        float x = split + 34, len = w - x - 38;
        if (!draft && current < 0) {
            g.glyph(Icon::Keyboard, box(x, 116, len, 54), pal.accent, 42);
            g.text(L"录制第一组按键", box(x, 176, len, 36), pal.ink, 18, true, true);
            g.text(L"记录组合键和间隔，支持单次或循环播放。", box(x, 215, len, 36), pal.sub, 13, false,
                   true);
            button(g, 208, box(x + (len - 144) / 2, 270, 144, 40), Icon::Keyboard, false, L"录制新宏",
                   true);
            return;
        }
        auto frames = draft ? data.draft.size() : data.slots[current].frames.size();
        g.text(draft ? L"保存本次录制" : L"宏设置", box(x, 90, len - 122, 34), pal.ink, 16, true);
        button(g, 208, box(w - 154, 90, 116, 34), draft ? Icon::Trash : Icon::Keyboard, true,
               draft ? L"放弃录制" : L"录制新宏");
        nameField(g, box(x, 140, len, 38), draft ? L"新宏" : data.slots[current].name, 32);
        g.text(std::format(L"{} 帧   ·   约 {:.1f} 秒", frames, frames / 59.7), box(x, 185, len, 32),
               pal.sub, 13);
        g.text(L"播放方式", box(x, 228, 88, 36), pal.ink, 14, true);
        button(g, 210, box(x + 90, 228, 92, 36), 0, !loop, L"单次");
        button(g, 211, box(x + 188, 228, 92, 36), 0, loop, L"循环");
        if (!draft) {
            g.text(std::format(L"快捷键   Ctrl + {}{}     再按一次停止", gba::standalone && current<9 ? L"Shift + " : L"", keys[current]), box(x, 276, len, 36),
                   pal.sub, 13);
            button(g, 207, box(x, v - 114, 40, 38), Icon::Trash);
            button(g, 204, box(w - 273, v - 114, 104, 38), Icon::Launch, true,
                   current == data.playing ? L"停止播放" : L"播放");
        }
        button(g, 206, box(w - 161, v - 114, 123, 38), Icon::Save, false, draft ? L"保存新宏" : L"保存设置",
               true);
    }
    void command(int id) override {
        if (id >= 1000) {
            if (data.draft.empty())
                select(id - 1000);
            return;
        }
        if (id == 210 || id == 211) {
            loop = id == 211;
            return;
        }
        int i = current;
        if (id == 208) {
            if (!data.draft.empty()) {
                if (!confirm(h, L"放弃本次录制？", L"放弃"))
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
                if (i < 0 || !confirm(h, L"删除此宏？后续宏的快捷键会依次前移。", L"删除"))
                    return;
                next.erase(next.begin() + i);
            } else {
                wchar_t name[33]{};
                GetWindowText(edit, name, 33);
                if (wstring(name).find_first_not_of(L" \t") == wstring::npos)
                    throw L"请输入名称。";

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
        end(1);
    }
};
void macroDialog(HWND owner, Channel& channel) {
    MacroPanel panel{channel};
    channel.request([&](Engine& e) {
        if (e.macros.damaged)
            throw L"宏文件损坏，请备份并移走存档目录中的 .cheats.macros 文件。";
        e.macros.finish();
        panel.data = e.macros;
        panel.game = e.file.stem().stem().wstring();
    });
    panel.note = L"录制时按 Ctrl+M 结束并命名，每个游戏最多 12 个宏，每次约 30 秒。";
    if (!panel.data.draft.empty())
        panel.note = L"关闭面板会暂存本次录制，退出游戏前请保存。";
    else if (!panel.data.slots.empty())
        panel.select(std::max(0, panel.data.playing));
    panel.offset = std::max(0, panel.current - 5);
    panel.run(owner, L"按键宏", 700, 432);
}
} // namespace cheats
