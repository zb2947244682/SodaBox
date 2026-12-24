#include "otp.h"
#include "pack.h"
#include "tools.h"
#include "qrcodegen.hpp"
#include <commctrl.h>
#include <ctime>
#include <fstream>
#include <set>
#include <sstream>
#include <tuple>
#include <winrt/base.h>
extern fs::path dataDir();
namespace otp {
namespace {
DWORD copied{};
bool put(UINT format, const void* data, size_t size) {
    if (!format)
        return false;
    auto block = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!block)
        return false;
    if (auto p = GlobalLock(block)) {
        memcpy(p, data, size);
        GlobalUnlock(block);
        if (SetClipboardData(format, block))
            return true;
    }
    GlobalFree(block);
    return false;
}
} // namespace
bool copyCode(HWND owner, const wstring& code) {
    {
        if (!OpenClipboard(owner))
            return false;
        Finally close{[] { CloseClipboard(); }};
        DWORD zero = 0;
        if (!EmptyClipboard() ||
            !put(RegisterClipboardFormat(L"ExcludeClipboardContentFromMonitorProcessing"), &zero, 4) ||
            !put(RegisterClipboardFormat(L"CanIncludeInClipboardHistory"), &zero, 4) ||
            !put(RegisterClipboardFormat(L"CanUploadToCloudClipboard"), &zero, 4) ||
            !put(CF_UNICODETEXT, code.c_str(), (code.size() + 1) * sizeof(wchar_t)))
            return false;
    } // Windows can change the sequence number when the clipboard closes.
    copied = GetClipboardSequenceNumber();
    return true;
}
void clearCopy(HWND owner) {
    if (!copied || !OpenClipboard(owner))
        return;
    Finally close{[] { CloseClipboard(); }};
    if (GetClipboardOwner() == owner && GetClipboardSequenceNumber() == copied)
        EmptyClipboard();
    copied = 0;
}
namespace {
struct Entry {
    wstring label, value;
    bool secret{};
    std::unique_ptr<Window> control;
    HWND handle{};
};
struct Form : Panel {
    wstring heading, help, error;
    vector<Entry> fields;
    std::function<void()> accept;
    void add(wstring label, wstring value = {}, bool secret = false) {
        fields.push_back({label, value, secret});
    }
    bool ask(HWND parent, const wstring& title, const wstring& description) {
        heading = title;
        help = description;
        return run(parent, L"汽水盒子", 510, 164 + 42 * float(fields.size())) == 1;
    }
    void paint(Canvas& g) override {
        g.text(heading, box(22, 8, w - 60, 40), pal.ink, 18, true);
        g.text(help, box(22, 46, w - 44, 32), pal.sub, 13);
        float y = 82;
        for (auto& f : fields) {
            g.text(f.label, box(22, y, 100, 35), pal.sub, 13);
            g.fill(box(126, y, w - 148, 35), pal.panel, 7);
            bool init = !f.control;
            placeField(f.control, f.handle, box(135, y + 2, w - 168, 31), 14);
            if (init) {
                if (f.secret)
                    maskInput(*f.control);
                SetWindowText(f.handle, f.value.c_str());
                if (&f == &fields.front())
                    SetFocus(f.handle);
            }
            y += 42;
        }
        g.text(error, box(22, v - 64, w - 230, 48), 0xe35454, 13, false, false, true);
        button(g, 2, box(w - 204, v - 57, 80, 37), 0, false, L"取消");
        button(g, 1, box(w - 116, v - 57, 94, 37), 0, false, L"确定", true);
    }
    void action(int id) override {
        if (id != 1) {
            hide();
            return;
        }
        for (auto& f : fields)
            f.value = fieldValue(*f.control);
        try {
            accept();
            end(1);
        } catch (...) {
            redraw();
        }
    }
    bool key(UINT k) override {
        if (k == VK_ESCAPE)
            hide();
        else if (k == VK_RETURN)
            action(1);
        else if (k == VK_TAB) {
            for (size_t i = 0; i < fields.size(); i++)
                if (GetFocus() == fields[i].handle) {
                    SetFocus(
                        fields[(i + (GetKeyState(VK_SHIFT) < 0 ? fields.size() - 1 : 1)) % fields.size()]
                            .handle);
                    break;
                }
        } else
            return false;
        return true;
    }
};
bool password(HWND owner, wstring& pwd, bool creating) {
    Form f;
    f.add(L"备份密码", {}, true);
    if (creating)
        f.add(L"确认密码", {}, true);
    f.accept = [&] {
        pwd = f.fields[0].value;
        f.error = L"密码不能为空，最长 1024 个字符";
        need(!pwd.empty() && pwd.size() <= 1024);
        if (creating) {
            f.error = L"密码至少需要 8 个字符";
            need(pwd.size() >= 8);
            f.error = L"两次密码不一致";
            need(pwd == f.fields[1].value);
        }
    };
    return f.ask(owner, creating ? L"设置备份密码" : L"解密令盾备份",
                 creating ? L"请设置至少 8 个字符的密码，忘记后无法恢复。"
                          : L"请输入导出 .tsbk 文件时设置的密码。");
}
bool editAccount(HWND owner, Account& a, bool adding) {
    Form f;
    f.add(L"发行方", a.issuer);
    f.add(L"账号名", a.name);
    f.add(L"Base32 密钥", a.secret, true);
    f.add(L"类型", a.type);
    f.add(L"算法", a.algorithm);
    f.add(L"位数", to_wstring(a.digits));
    f.add(L"周期 / 计数", to_wstring(a.type == L"HOTP" ? a.counter : a.period));
    f.add(L"分组", a.group);
    f.add(L"标签（| 分隔）", a.tags);
    f.add(L"备注", a.note);
    f.accept = [&] {
        auto& values = f.fields;
        a.issuer = values[0].value;
        a.name = values[1].value;
        a.secret = values[2].value;
        a.type = values[3].value;
        a.algorithm = values[4].value;
        f.error = L"请填写发行方或账号名";
        need(!a.title().empty());
        f.error = L"请输入有效位数和周期或计数";
        auto numeric = [](const wstring& s) {
            need(!s.empty() && s.find_first_not_of(L"0123456789") == wstring::npos);
            return std::stoll(s);
        };
        auto digits = numeric(values[5].value);
        need(digits <= 8);
        a.digits = int(digits);
        auto factor = numeric(values[6].value);
        if (!_wcsicmp(a.type.c_str(), L"HOTP"))
            a.counter = factor;
        else {
            need(factor <= 3600);
            a.period = int(factor);
        }
        a.group = values[7].value;
        a.tags = values[8].value;
        a.note = values[9].value;
        f.error = L"检查 Base32 密钥、类型、算法、位数及周期";
        a.validate();
    };
    return f.ask(owner, adding ? L"手动添加账号" : L"编辑账号",
                 L"TOTP / HOTP / Steam     SHA1 / SHA256 / SHA512     6–8 位，HOTP 填计数");
}
struct QR : Panel {
    qrcodegen::QrCode matrix;
    explicit QR(const wstring& uri)
        : matrix(qrcodegen::QrCode::encodeText(winrt::to_string(uri).c_str(),
                                               qrcodegen::QrCode::Ecc::MEDIUM)) {}
    void paint(Canvas& g) override {
        g.text(L"迁移账号", box(20, 8, w - 80, 40), pal.ink, 18, true);
        button(g, 1, box(w - 53, 8, 36, 36), Icon::Close);
        int n = matrix.getSize();
        float scale = floorf((std::min(w, v - 102) - 12) * dpi / (n + 8)) / dpi;
        float left = roundf((w - n * scale) * .5f * dpi) / dpi,
              top = roundf((v - n * scale) * .5f * dpi) / dpi;
        g.fill(box(left - 4 * scale, top - 4 * scale, (n + 8) * scale, (n + 8) * scale), 0xffffff);
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++)
                if (matrix.getModule(x, y))
                    g.fill(box(left + x * scale, top + y * scale, scale, scale), 0);
        g.text(L"二维码包含密钥，请仅用自己的验证器扫描。", box(12, v - 49, w - 24, 34), pal.sub, 13, false,
               true);
    }
    void action(int) override { hide(); }
};
struct ImportPreview final : Panel {
    const List& existing;
    const List& incoming;
    vector<bool> chosen, duplicate;
    int strategy = 1, offset{}, count{}, conflicts{};
    static constexpr int page = 5;
    ImportPreview(const List& current, const List& added)
        : existing(current), incoming(added), chosen(added.size(), true), duplicate(added.size()) {
        refresh();
    }
    void refresh() {
        using Identity = std::tuple<std::wstring_view, std::wstring_view, std::wstring_view>;
        std::set<Identity> seen;
        for (auto& a : existing)
            if (!a.deleted)
                seen.emplace(a.issuer, a.name, a.secret);
        count = conflicts = 0;
        for (size_t i = 0; i < incoming.size(); i++) {
            auto& a = incoming[i];
            duplicate[i] = chosen[i] && !seen.emplace(a.issuer, a.name, a.secret).second;
            count += chosen[i];
            conflicts += duplicate[i];
        }
        if (!conflicts)
            strategy = 1;
        if (h)
            redraw();
    }
    List selection() const {
        List picked;
        for (size_t i = 0; i < incoming.size(); i++)
            if (chosen[i])
                picked.push_back(incoming[i]);
        return picked;
    }
    void action(int id) override {
        if (id >= 100) {
            auto i = id - 100;
            if (i < int(chosen.size()))
                chosen[i] = !chosen[i];
        } else if (id == 10)
            std::fill(chosen.begin(), chosen.end(), count != int(chosen.size()));
        else if (id == 11)
            offset = std::max(0, offset - page);
        else if (id == 12 && offset + page < int(chosen.size()))
            offset += page;
        else if (id >= 1 && id <= 3)
            strategy = id;
        else if (id == 20 && count)
            end(strategy);
        else if (id == 21)
            hide();
        refresh();
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_MOUSEWHEEL) {
            action(GET_WHEEL_DELTA_WPARAM(a) > 0 ? 11 : 12);
            return 0;
        }
        return Panel::event(m, a, b);
    }
    void paint(Canvas& g) override {
        g.text(L"导入预览", box(22, 8, 190, 40), pal.ink, 19, true);
        button(g, 21, box(w - 51, 8, 36, 36), Icon::Close);
        g.text(L"已选 " + to_wstring(count) + L" / " + to_wstring(incoming.size()) + L" 个账号，其中 " +
                   to_wstring(conflicts) + L" 个重复",
               box(22, 54, w - 170, 36), pal.sub);
        button(g, 10, box(w - 137, 54, 115, 36), Icon::SelectAll, false,
               count == int(chosen.size()) ? L"取消全选" : L"全选");
        for (int i = offset; i < std::min(offset + page, int(incoming.size())); i++) {
            auto& a = incoming[i];
            float y = 100 + (i - offset) * 46.f;
            auto r = box(20, y, w - 40, 42);
            g.fill(r, hot == i + 100 ? pal.soft : pal.panel, 8);
            g.glyph(chosen[i] ? Icon::Check : Icon::Rectangle, box(26, y, 38, 42),
                    chosen[i] ? pal.accent : pal.sub);
            g.text(a.title(), box(69, y, w - 244, 42), pal.ink, 14, true);
            g.text(duplicate[i] ? L"重复" : a.type, box(w - 109, y, 80, 42),
                   duplicate[i] ? 0xe05454 : pal.sub, 13, false, true);
            buttons.emplace_back(100 + i, r);
        }
        if (conflicts) {
            button(g, 1, box(20, 342, 100, 34), 0, strategy == 1, L"跳过重复");
            button(g, 2, box(125, 342, 100, 34), 0, strategy == 2, L"覆盖重复");
            button(g, 3, box(230, 342, 100, 34), 0, strategy == 3, L"保留两份");
        }
        if (incoming.size() > page) {
            button(g, 11, box(w - 164, 342, 32, 34), Icon::Prev);
            g.text(to_wstring(offset / page + 1) + L" / " + to_wstring((incoming.size() + page - 1) / page),
                   box(w - 132, 342, 78, 34), pal.sub, 13, false, true);
            button(g, 12, box(w - 54, 342, 32, 34), Icon::Next);
        }
        g.text(strategy == 2 ? L"覆盖会替换原有备注和 HOTP 计数。" : L"确认后才写入本机账号库。",
               box(22, v - 64, w - 258, 44), pal.sub, 13);
        button(g, 21, box(w - 231, v - 61, 82, 40), 0, false, L"取消");
        if (count)
            button(g, 20, box(w - 142, v - 61, 120, 40), 0, false, L"确认导入", true);
    }
};
struct ScanPanel final : Panel {
    Pic frame;
    ComPtr<ID2D1Bitmap> texture;
    List accounts;
    wstring message = L"正在打开摄像头…";
    void drop() override { texture.Reset(); }
    void action(int) override { hide(); }
    void paint(Canvas& g) override {
        g.text(L"摄像头扫码", box(20, 6, w - 80, 44), pal.ink, 18, true);
        button(g, 1, box(w - 52, 7, 36, 36), Icon::Close);
        if (frame) {
            float scale = std::min((w - 40) / frame->w, (v - 128) / frame->h);
            float cx = frame->w * scale, cy = frame->h * scale;
            g.bitmap(*frame, texture, box((w - cx) / 2, 54 + (v - 128 - cy) / 2, cx, cy));
        }
        g.text(message, box(20, v - 62, w - 142, 46), pal.sub, 13, false, false, true);
        button(g, 2, box(w - 116, v - 56, 96, 36), 0, false, L"关闭");
    }
};
List useCamera(HWND owner, Worker& worker) {
    auto panel = std::make_shared<ScanPanel>();
    auto cancel = std::make_shared<std::atomic_bool>(false);
    Finally stop{[&] { *cancel = true; }};
    worker.run([weak = std::weak_ptr(panel), cancel] {
        auto pending = std::make_shared<std::atomic_bool>(false);
        List entries;
        bool error = false;
        try {
            entries = cameraScan(*cancel, [&](Pic image) {
                if (*cancel || pending->exchange(true))
                    return;
                post([weak, pending, image] {
                    *pending = false;
                    if (auto ui = weak.lock()) {
                        ui->texture.Reset();
                        ui->frame = image;
                        ui->message = L"请对准验证器二维码，识别成功或 30 秒后停止。";
                        ui->redraw();
                    }
                });
            });
        } catch (...) {
            error = true;
        }
        if (*cancel)
            return;
        post([weak, error, entries = std::move(entries)]() mutable {
            if (auto ui = weak.lock()) {
                if (!entries.empty()) {
                    ui->accounts = std::move(entries);
                    ui->end(1);
                    return;
                }
                ui->frame.reset();
                ui->drop();
                ui->message = error ? L"摄像头不可用，请检查权限或改用二维码图片。"
                                    : L"未识别到验证器二维码，已停止扫码。";
                ui->redraw();
            }
        });
    });
    panel->run(owner, L"令盾 · 扫码", 548, 490);
    return std::move(panel->accounts);
}
struct Shield : ToolWindow {
    fs::path path;
    Worker worker;
    List items;
    vector<int> matches;
    std::set<int> selected;
    wstring group, status;
    int retries{}, offset{}, sort{}, generation{}, shift{}, timeout = 30, retention = 30;
    long long lastBackup{};
    bool stars{}, trash{}, privacy{}, preview{}, busy{}, failed{}, selecting{};
    static constexpr int rows = 11;
    static constexpr float listTop = 164, pitch = 37, listHeight = rows * pitch - 3;
    int wheel = 0;
    float grab = -1;
    int maxOffset() const { return std::max(0, int(matches.size()) - rows); }
    R thumb() const {
        float size = std::max(28.f, listHeight * rows / std::max(rows, int(matches.size())));
        return box(w - 16, listTop + (listHeight - size) * offset / std::max(1, maxOffset()), 6, size);
    }
    void scrollTo(int targetRow) {
        offset = std::clamp(targetRow, 0, maxOffset());
        dismissTooltip();
        hot = 0;
        redraw();
    }
    void filter() {
        matches.clear();
        auto term = edit ? input() : L"";
        for (int i = 0; i < int(items.size()); i++) {
            auto& a = items[i];
            if (bool(a.deleted) != trash || (stars && !a.star) || (!group.empty() && group != a.group))
                continue;
            auto text = a.title() + L" " + a.note + L" " + a.group + L" " + a.tags;
            if (!term.empty() &&
                FindStringOrdinal(FIND_FROMSTART, text.c_str(), -1, term.c_str(), -1, TRUE) < 0)
                continue;
            matches.push_back(i);
        }
        std::stable_sort(matches.begin(), matches.end(), [&](int i, int j) {
            auto& a = items[i];
            auto& b = items[j];
            if (trash)
                return a.deleted > b.deleted;
            if (a.pin != b.pin)
                return a.pin;
            if (sort == 1)
                return a.created > b.created;
            if (sort == 2)
                return a.last > b.last;
            if (sort == 3)
                return a.uses > b.uses;
            if (sort == 4)
                return a.order < b.order;
            return _wcsicmp(a.title().c_str(), b.title().c_str()) < 0;
        });
        offset = std::min(offset, maxOffset());
        redraw();
    }
    void change() override {
        offset = wheel = 0;
        filter();
    }
    void resetFilter() {
        stars = trash = selecting = false;
        selected.clear();
        group.clear();
        offset = 0;
        if (edit)
            SetWindowText(edit, L"");
        filter();
    }
    fs::path settings() { return path.parent_path() / L"otp-settings.txt"; }
    void prefs(bool writing) {
        if (writing) {
            std::ostringstream out;
            out << privacy << ' ' << preview << ' ' << sort << ' ' << shift << ' ' << timeout << ' '
                << retention << ' ' << lastBackup;
            auto text = out.str();
            saveFile(settings(), Bytes(text.begin(), text.end()));
            return;
        }
        bool mask{}, next{};
        int mode{}, seconds{}, expire{}, days{};
        std::ifstream in(settings());
        if (in >> mask >> next >> mode >> seconds >> expire >> days && mode >= 0 && mode <= 4 &&
            seconds >= -86400 && seconds <= 86400 && expire >= 0 && expire <= 3600 && days >= 1 &&
            days <= 365) {
            privacy = mask;
            preview = next;
            sort = mode;
            shift = seconds;
            timeout = expire;
            retention = days;
            in >> lastBackup;
        }
    }
    void show() {
        if (h && IsWindowVisible(h)) {
            if (IsIconic(h)) {
                ShowWindow(h, SW_RESTORE);
                SetForegroundWindow(h);
                redraw();
            } else
                hide();
            return;
        }
        if (path.empty())
            path = dataDir() / L"otp.dat";
        open(0, L"汽水盒子 · 令盾验证码", 680, 612);

        try {
            prefs(false);
            items = load(path);
            auto count = std::erase_if(items, [&](auto& a) {
                return a.deleted && a.deleted < (time(nullptr) - retention * 86400LL) * 1000;
            });
            if (count)
                save(path, items);
            failed = false;
            auto active = std::count_if(items.begin(), items.end(), [](auto& a) { return !a.deleted; });
            bool due = lastBackup < time(nullptr) - 30 * 86400LL ||
                       std::any_of(
                           items.begin(), items.end(),
                           [&](auto& a) { return !a.deleted && a.created / 1000 > lastBackup; });
            status =
                active && due ? L"建议导出全部账号的加密备份" : L"本机加密保存";
            resetFilter();
            if (edit)
                SetFocus(edit);
        } catch (...) {
            failed = true;
            items.clear();
            status = L"无法读取本机账号库。已停止写入，请检查 Windows 用户或数据文件。";
        }
    }
    void hide() override {
        grab = -1;
        if (GetCapture() == h)
            ReleaseCapture();
        ++generation;
        busy = false;
        items.clear();
        matches.clear();
        selected.clear();
        KillTimer(h, 61);
        Window::hide();
    }
    void commit(List list, wstring message, bool reset = false) {
        need(!failed);
        save(path, list);
        items = std::move(list);
        status = std::move(message);
        selected.clear();
        selecting = false;
        if (reset)
            resetFilter();
        else
            filter();
    }
    void importList(const List& added) {
        ImportPreview previewPanel(items, added);
        int strategy = previewPanel.run(h, L"令盾 · 导入预览", 560, 462);
        if (!strategy)
            return;
        auto updated = items;
        int duplicates = merge(updated, previewPanel.selection(), strategy);
        auto n = previewPanel.count - (strategy == 1 ? duplicates : 0);
        commit(std::move(updated), L"已导入 " + to_wstring(n) + L" 个账号", true);
    }
    void transfer(fs::path file, int format, List entries = {}, wstring pwd = {}) {
        busy = true;
        status = format < 0 ? L"正在读取备份…" : L"正在写入备份…";
        redraw();
        worker.run([this, gen = ++generation, file, format, entries = std::move(entries),
                    pwd = std::move(pwd)]() mutable {
            Finally clean{[&] { SecureZeroMemory(pwd.data(), pwd.size() * sizeof(wchar_t)); }};
            List parsed;
            bool ok = false;
            try {
                if (format < 0)
                    parsed = readBackup(file, pwd);
                else
                    saveFile(file, encode(entries, Format(format), pwd));
                ok = true;
            } catch (...) {
            }
            post([this, gen, format, ok, parsed = std::move(parsed), count = entries.size()] {
                if (gen != generation)
                    return;
                busy = false;
                status = !ok          ? (format < 0 ? L"导入失败，请检查密码、二维码或文件格式。"
                                                    : L"导出失败，请检查目标目录及可用空间。")
                         : format < 0 ? L"已取消导入"
                                      : L"已导出 " + to_wstring(count) + L" 个账号";
                redraw();
                if (ok && format == Encrypted &&
                    count == size_t(std::count_if(items.begin(), items.end(),
                                                  [](auto& a) { return !a.deleted; }))) {
                    lastBackup = time(nullptr);
                    prefs(true);
                }
                if (ok && format < 0)
                    try {
                        importList(parsed);
                    } catch (...) {
                        status = L"保存失败，原账号未变更。";
                    }
            });
        });
    }
    void chooseImport() {
        auto file = dialog(h);
        if (file.empty())
            return;
        wstring pwd;
        char header[4]{};
        if (std::ifstream(file, std::ios::binary).read(header, 4) && !memcmp(header, "TSBK", 4) &&
            !password(h, pwd, false))
            return;
        transfer(file, -1, {}, std::move(pwd));
    }
    void exportList(List entries) {
        if (entries.empty()) {
            status = L"没有可导出的账号";
            return;
        }
        int choice = popupMenu(h,
                               {{1, L"加密备份  ·  .tsbk", Icon::Lock},
                                {2, L"明文 JSON", Icon::Document},
                                {3, L"明文 CSV", Icon::Grid},
                                {4, L"验证器链接 TXT", Icon::Text}},
                               L"导出 " + to_wstring(entries.size()) + L" 个账号");
        if (!choice)
            return;
        wstring pwd;
        if (choice == 1) {
            if (!password(h, pwd, true))
                return;
        } else if (!confirm(
                       h, L"明文文件包含全部所选密钥。任何拿到文件的人都能生成验证码。请仅保存在可信位置。",
                       L"导出明文"))
            return;
        auto file = dialog(h, choice - 1);
        if (!file.empty())
            transfer(file, choice - 1, std::move(entries), std::move(pwd));
    }

    void addAccount() {
        int cmd = popupMenu(h,
                            {{1, L"输入密钥", Icon::Keyboard},
                             {2, L"粘贴验证器或 Google 迁移链接", Icon::Clipboard},
                             {3, L"从二维码图片或备份导入", Icon::Open},
                             {4, L"摄像头扫码", Icon::Capture}},
                            L"添加账号");
        if (cmd == 1) {
            Account a;
            a.group = group;
            if (editAccount(h, a, true))
                importList({a});
        } else if (cmd == 2) {
            Form f;
            List list;
            f.add(L"验证器链接", {}, true);
            f.accept = [&] {
                f.error = L"链接无效，请检查内容";
                list = parse(f.fields[0].value);
            };
            if (f.ask(h, L"粘贴链接", L"支持 otpauth:// 和 otpauth-migration://"))
                importList(list);
        } else if (cmd == 3)
            chooseImport();
        else if (cmd == 4) {
            auto list = useCamera(h, worker);
            if (!list.empty())
                importList(list);
        }
    }
    void settingsMenu() {
        int cmd = popupMenu(h,
                            {{1, L"隐私模式", Icon::Lock, L"", privacy},
                             {2, L"预览下一码", Icon::Next, L"", preview},
                             {3, L"时间与清理设置", Icon::History},
                             {4, L"排序方式", Icon::Grid},
                             {5, L"管理分组", Icon::Folder},
                             {6, L"回收站", Icon::Trash}},
                            L"令盾设置");
        if (cmd == 1)
            privacy = !privacy;
        if (cmd == 2)
            preview = !preview;
        if (cmd == 3) {
            Form form;
            form.add(L"时间偏移 / 秒", to_wstring(shift));
            form.add(L"清剪贴板 / 秒", to_wstring(timeout));
            form.add(L"回收站 / 天", to_wstring(retention));
            form.accept = [&] {
                form.error = L"请按范围填写整数";
                auto num = [&](int i, int low, int high) {
                    auto& s = form.fields[i].value;
                    size_t end;
                    int n = std::stoi(s, &end);
                    need(end == s.size() && n >= low && n <= high);
                    return n;
                };
                int delta = num(0, -86400, 86400), delay = num(1, 0, 3600), days = num(2, 1, 365);
                shift = delta;
                timeout = delay;
                retention = days;
            };
            if (!form.ask(h, L"时间与清理", L"偏移 ±86400 秒，剪贴板 0–3600 秒（0 关闭），回收站 1–365 天"))
                return;
        }
        if (cmd == 4) {
            int mode = popupMenu(
                h, {{1, L"名称"}, {2, L"最新添加"}, {3, L"最近使用"}, {4, L"使用次数"}, {5, L"手动排序"}},
                L"置顶优先");
            if (mode)
                sort = mode - 1;
        }
        if (cmd == 5) {
            chooseGroup(true);
            return;
        }
        if (cmd == 6) {
            resetFilter();
            trash = true;
        }
        if (cmd) {
            prefs(true);
            filter();
        }
    }
    void chooseGroup(bool manage) {
        std::set<wstring> groups;
        for (auto& a : items)
            if (!a.deleted && !a.group.empty())
                groups.insert(a.group);
        vector<Option> options;
        if (!manage)
            options.push_back({1, L"全部分组", Icon::Grid});
        for (auto& s : groups)
            options.push_back({int(options.size() + 1), s, Icon::Folder});
        if (options.empty()) {
            status = L"在编辑账号或批量移动时填写分组名即可创建分组";
            return;
        }
        int cmd = popupMenu(h, options, manage ? L"选择要重命名或移除的分组" : L"按分组筛选");
        if (!cmd)
            return;
        if (!manage) {
            group = cmd == 1 ? L"" : options[cmd - 1].name;
            change();
            return;
        }
        auto original = options[cmd - 1].name;
        Form f;
        f.add(L"分组名", original);
        f.accept = [&] {
            f.error = L"名称过长";
            need(f.fields[0].value.size() <= 512);
        };
        if (f.ask(h, L"管理分组", L"留空即可解除分组，组内账号会保留。")) {
            auto updated = items;
            for (auto& a : updated)
                if (a.group == original)
                    a.group = f.fields[0].value;
            commit(std::move(updated), L"已更新分组", true);
        }
    }
    void batch() {
        int cmd = popupMenu(h,
                            {{1, L"全选筛选结果", Icon::SelectAll},
                             {2, L"批量移动分组", Icon::Folder},
                             {3, L"批量加星", Icon::StarFill},
                             {4, L"取消星标", Icon::Star},
                             {5, L"移入回收站", Icon::Trash},
                             {6, L"结束多选", Icon::Close}},
                            L"已选 " + to_wstring(selected.size()) + L" 个账号");
        if (!cmd)
            return;
        if (cmd == 1) {
            selected.insert(matches.begin(), matches.end());
            return;
        }
        if (cmd == 6) {
            selecting = false;
            selected.clear();
            return;
        }
        if (selected.empty()) {
            status = L"请先勾选账号";
            return;
        }
        wstring targetGroup;
        if (cmd == 2) {
            Form f;
            f.add(L"分组名");
            f.accept = [&] {
                f.error = L"名称过长";
                need(f.fields[0].value.size() <= 512);
            };
            if (!f.ask(h, L"移动分组", L"可直接创建新组，留空则移出分组。"))
                return;
            targetGroup = f.fields[0].value;
        }
        if (cmd == 5 && !confirm(h, L"将所有选中的账号移入回收站？", L"移入回收站"))
            return;
        auto updated = items;
        for (auto i : selected) {
            if (cmd == 2)
                updated[i].group = targetGroup;
            if (cmd == 3 || cmd == 4)
                updated[i].star = cmd == 3;
            if (cmd == 5)
                updated[i].deleted = time(nullptr) * 1000;
        }
        commit(std::move(updated), L"已更新选中账号");
    }
    void accountMenu(int i) {
        auto updated = items;
        auto& a = updated[i];
        if (trash) {
            int cmd = popupMenu(h, {{1, L"恢复", Icon::Undo}, {2, L"永久删除", Icon::Trash}}, a.title());
            if (cmd == 1)
                a.deleted = 0;
            else if (cmd == 2 && confirm(h, L"永久删除此账号？此操作无法撤销。", L"永久删除"))
                updated.erase(updated.begin() + i);
            else
                return;
            commit(std::move(updated), cmd == 1 ? L"账号已恢复" : L"已永久删除");
            return;
        }
        vector<Option> options{
            {1, L"编辑账号", Icon::Edit},       {2, a.pin ? L"取消置顶" : L"置顶", Icon::Up},
            {3, L"显示迁移二维码", Icon::Grid}, {4, L"导出此账号", Icon::Save},
            {5, L"账号详情", Icon::Info},       {6, L"移入回收站", Icon::Trash}};
        if (sort == 4) {
            options.push_back({7, L"上移", Icon::Prev});
            options.push_back({8, L"下移", Icon::Next});
        }
        int cmd = popupMenu(h, options, a.title());
        switch (cmd) {
        case 1:
            if (!editAccount(h, a, false))
                return;
            break;
        case 2:
            a.pin = !a.pin;
            break;
        case 3: {
            QR qr(link(a));
            qr.run(h, L"令盾 · 迁移", 428, 524);
            return;
        }
        case 4:
            exportList({a});
            return;
        case 5:
            confirm(
                h,
                a.title() + L"\n" + a.type + L" · " + a.algorithm + L" · " + to_wstring(a.digits) +
                    L" 位 · " +
                    (a.type == L"HOTP" ? L"计数 " + to_wstring(a.counter) : to_wstring(a.period) + L" 秒") +
                    L"\n使用 " + to_wstring(a.uses) + L" 次  " + a.group + L"  " + a.tags + L"\n" + a.note,
                L"关闭", true);
            return;
        case 6:
            if (!confirm(h, L"将此账号移入回收站？保留 " + to_wstring(retention) + L" 天。", L"移入回收站"))
                return;
            a.deleted = time(nullptr) * 1000;
            break;
        case 7:
        case 8: {
            int pos = int(std::find(matches.begin(), matches.end(), i) - matches.begin());
            int other = pos + (cmd == 7 ? -1 : 1);
            if (other < 0 || other >= int(matches.size()) || items[matches[other]].pin != a.pin)
                return;
            for (int k = 0; k < int(matches.size()); k++)
                updated[matches[k]].order = k;
            std::swap(a.order, updated[matches[other]].order);
            break;
        }
        default:
            return;
        }
        commit(std::move(updated), L"已更新账号");
    }
    void rowAction(int id) {
        int i = (id - 1000) / 10, cmd = id % 10;
        if (i >= int(items.size()))
            return;
        if (trash || cmd == 3) {
            accountMenu(i);
            return;
        }
        if (selecting) {
            if (!selected.erase(i))
                selected.insert(i);
            return;
        }
        auto updated = items;
        auto& a = updated[i];
        if (cmd == 1)
            a.star = !a.star;
        if (cmd == 2) {
            need(a.type == L"HOTP" && a.counter < 9007199254740991LL);
            a.counter++;
        }
        if (cmd == 0) {
            need(copyCode(h, code(a, time(nullptr) + shift)));
            KillTimer(h, 62);
            retries = 10;
            if (timeout)
                SetTimer(h, 62, timeout * 1000, nullptr);
            a.last = time(nullptr) * 1000;
            if (a.uses < 9007199254740991LL)
                a.uses++;
        }
        commit(std::move(updated),
               cmd == 0
                   ? (timeout ? L"已复制  ·  " + to_wstring(timeout) + L" 秒后自动清除" : L"已复制验证码")
                   : L"已更新账号");
    }
    void action(int id) override {
        if (id == 901 || id == 902) {
            ToolWindow::action(id);
            return;
        }
        if (busy || failed)
            return;
        try {
            if (id == 1)
                addAccount();
            if (id == 2)
                chooseImport();
            if (id == 3) {
                List entries;
                if (selecting) {
                    for (auto i : selected)
                        entries.push_back(items[i]);
                } else
                    for (auto i : matches)
                        entries.push_back(items[i]);
                exportList(std::move(entries));
            }
            if (id == 4) {
                stars = !stars;
                change();
            }
            if (id == 5)
                chooseGroup(false);
            if (id == 6)
                settingsMenu();
            if (id == 7) {
                if (selecting)
                    batch();
                else
                    selecting = true;
            }
            if (id == 10)
                resetFilter();
            if (id == 11 && confirm(h, L"永久删除回收站中所有账号？此操作无法撤销。", L"清空回收站")) {
                auto list = items;
                std::erase_if(list, [](auto& a) { return a.deleted != 0; });
                commit(std::move(list), L"回收站已清空");
            }
            if (id >= 1000)
                rowAction(id);
        } catch (...) {
            status = L"操作失败，请检查输入内容、剪贴板或文件权限。";
        }
        redraw();
    }
    bool key(UINT k) override {
        if (k == VK_ESCAPE)
            hide();
        else if (k == VK_RETURN && !matches.empty())
            action(1000 + matches[offset] * 10);
        else if (k == VK_NEXT || k == VK_PRIOR)
            scrollTo(offset + (k == VK_NEXT ? rows : -rows));
        else if (k == VK_HOME || k == VK_END)
            scrollTo(k == VK_HOME ? 0 : maxOffset());
        else
            return false;
        return true;
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        P pt{GET_X_LPARAM(b) / dpi, GET_Y_LPARAM(b) / dpi};
        if (m == WM_CAPTURECHANGED || m == WM_CANCELMODE)
            grab = -1;
        if (grab >= 0 && (m == WM_MOUSEMOVE || m == WM_LBUTTONUP)) {
            float travel = listHeight - height(thumb());
            if (travel > 0)
                scrollTo(int(std::lround((pt.y - listTop - grab) * maxOffset() / travel)));
            if (m == WM_LBUTTONUP) {
                grab = -1;
                ReleaseCapture();
            }
            return 0;
        }
        if (m == WM_LBUTTONDOWN && maxOffset() && hit(box(w - 20, listTop, 14, listHeight), pt)) {
            auto bar = thumb();
            if (pt.y < bar.top || pt.y >= bar.bottom)
                scrollTo(offset + (pt.y < bar.top ? -rows : rows));
            else {
                grab = pt.y - bar.top;
                dismissTooltip();
                SetCapture(h);
            }
            return 0;
        }
        if (m == WM_MOUSEWHEEL) {
            if (grab < 0 && !down) {
                wheel += GET_WHEEL_DELTA_WPARAM(a) * 3;
                int step = wheel / WHEEL_DELTA;
                wheel %= WHEEL_DELTA;
                if (step)
                    scrollTo(offset - step);
            }
            return 0;
        }
        if (m == WM_TIMER && a == 61) {
            KillTimer(h, 61);
            if (IsWindowVisible(h) && !IsIconic(h))
                redraw();
            return 0;
        }
        if (m == WM_TIMER && a == 62) {
            KillTimer(h, 62);
            clearCopy(h);
            if (!copied) {
                status = L"本机加密保存";
                if (IsWindowVisible(h))
                    redraw();
            }
            if (copied && --retries > 0)
                SetTimer(h, 62, 100, nullptr);
            return 0;
        }
        return ToolWindow::event(m, a, b);
    }
    const wchar_t* hint(int id) const override {
        if (id == 6)
            return L"隐私、排序、分组和回收站";
        if (id == 4)
            return L"仅显示星标账号";
        if (id == 3)
            return selecting ? L"导出选中账号" : L"导出当前筛选的所有账号";
        if (id >= 1000 && !trash && !selecting) {
            switch (id % 10) {
            case 0:
                return L"复制验证码";
            case 1:
                return L"切换星标";
            case 2:
                return L"计数加一";
            case 3:
                return L"编辑、迁移与删除";
            }
        }
        return nullptr;
    }
    void paint(Canvas& g) override {
        header(g, Icon::Lock, L"令盾验证码");
        button(g, 6, box(w - 136, 10, 38, 38), Icon::More);
        g.fill(box(20, 73, 318, 40), pal.panel, 9);
        g.glyph(Icon::Search, box(26, 73, 34, 40), pal.sub);
        bool init = !edit;
        field(box(63, 77, 263, 32), 14);
        if (init) {
            SendMessage(edit, EM_SETCUEBANNER, 0, LPARAM(L"搜索账号、分组、备注或标签"));
            SetFocus(edit);
        }
        if (!trash) {
            button(g, 2, box(349, 73, 98, 40), Icon::Open, false, L"导入");
            button(g, 3, box(449, 73, 102, 40), Icon::Save, false, L"导出");
            button(g, 1, box(556, 73, 104, 40), Icon::Next, false, L"添加", true);
            button(g, 5, box(20, 124, 155, 32), Icon::Folder, !group.empty(),
                   group.empty() ? L"全部分组" : group);
            button(g, 4, box(181, 124, 74, 32), Icon::Star, stars, L"星标");
            button(g, 7, box(260, 124, 134, 32), Icon::SelectAll, selecting,
                   selecting ? L"已选 " + to_wstring(selected.size()) + L" · 操作" : L"多选");
        } else {
            button(g, 10, box(364, 73, 130, 40), Icon::Prev, false, L"返回账号");
            button(g, 11, box(505, 73, 155, 40), Icon::Trash, false, L"清空回收站");
            g.text(L"回收站  ·  保留 " + to_wstring(retention) + L" 天", box(24, 124, 320, 32), pal.sub);
        }
        g.text(to_wstring(matches.size()) + L" 个账号", box(w - 134, 124, 120, 32), pal.sub, 13, false,
               true);
        if (matches.empty()) {
            g.glyph(Icon::Lock, box(w / 2 - 36, 243, 72, 72), pal.accent, 48);
            g.text(failed          ? L"账号库不可用"
                   : trash         ? L"回收站为空"
                   : items.empty() ? L"添加第一个验证器账号"
                                   : L"没有匹配的账号",
                   box(20, 319, w - 40, 38), pal.ink, 19, true, true);
            g.text(trash ? L"在这里恢复误删的账号" : L"导入令盾备份、二维码图片或链接，也可手动输入密钥",
                   box(18, 359, w - 36, 33), pal.sub, 14, false, true);
        }
        auto now = time(nullptr) + shift;
        bool ticking = false;
        for (int pos = 0; pos < rows && offset + pos < int(matches.size()); pos++) {
            int index = matches[offset + pos], id = 1000 + index * 10;
            auto& a = items[index];
            bool hotp = a.type == L"HOTP";
            float y = listTop + pos * pitch;
            auto card = box(20, y, w - 41, 34);
            g.fill(card, hot == id || selected.contains(index) ? pal.soft : pal.panel, 7);
            if (selecting)
                button(g, id, box(24, y + 1, 34, 32),
                       selected.contains(index) ? Icon::Check : Icon::Rectangle, selected.contains(index));
            else if (!trash)
                button(g, id + 1, box(24, y + 1, 34, 32), a.star ? Icon::StarFill : Icon::Star, a.star);
            bool next = preview && !hotp && !privacy;
            float codeX = next ? 282.f : 366.f;
            g.text((a.pin ? L"置顶  ·  " : L"") + a.title(),
                   box(trash ? 32.f : 64.f, y, trash ? 360.f : codeX - 70, 34), pal.ink, 14, true);
            if (trash)
                g.text(L"已删除  ·  点击恢复或永久删除", box(397, y, 215, 34), pal.sub, 13);
            else {
                g.text(privacy ? L"••••••" : code(a, now), box(codeX, y, 118, 34), pal.accent, 21, true,
                       true);
                if (next)
                    g.text(L"下个 " + code(a, now, true), box(402, y, 100, 34), pal.sub, 12, false, true);
                if (hotp) {
                    g.text(L"#" + to_wstring(a.counter), box(488, y, selecting ? 114.f : 73.f, 34), pal.sub,
                           13, false, true);
                    if (!selecting)
                        button(g, id + 2, box(566, y + 1, 34, 32), Icon::Next);
                } else {
                    ticking = true;
                    int left = a.period - int(now % a.period);
                    UINT color = left <= 5 ? 0xe05454 : pal.accent;
                    g.text(to_wstring(left) + L" 秒", box(509, y + 1, 84, 25), color, 13, true, true);
                    g.fill(box(520, y + 26, 62, 2), pal.line, 1);
                    g.fill(box(520, y + 26, 62.f * left / a.period, 2), color, 1);
                }
            }
            if (!selecting)
                button(g, id + 3, box(618, y + 1, 34, 32), Icon::More);
            buttons.emplace_back(id, card);
        }
        if (ticking && !IsIconic(h)) {
            SYSTEMTIME t;
            GetSystemTime(&t);
            SetTimer(h, 61, 1005 - t.wMilliseconds, nullptr);
        }
        if (maxOffset()) {
            g.fill(box(w - 16, listTop, 6, listHeight), pal.line, 3);
            g.fill(thumb(), grab >= 0 ? pal.accent : pal.sub, 3);
        }
        g.text(status, box(23, v - 41, w - 46, 40), failed ? 0xe05454 : pal.sub, 13, false, false, true);
    }
} shield;
} // namespace
} // namespace otp
bool pack::askPassword(HWND owner, wstring& value, bool retry) {
    otp::Form form;
    form.add(L"压缩包密码", {}, true);
    form.accept = [&] {
        form.error = L"请输入 1 到 1024 个字符";
        auto& text = form.fields[0].value;
        need(!text.empty() && text.size() <= 1024);
        value = text;
        SecureZeroMemory(text.data(), text.size() * sizeof(wchar_t));
    };
    return form.ask(owner, L"解压密码", retry ? L"密码不正确或文件损坏，请重试。" : L"此压缩包已加密，请输入密码。");
}
void toggleOtp() {
    otp::shield.show();
}
void stopOtp() {
    auto& s = otp::shield;
    if (s.h) {
        s.hide();
        otp::clearCopy(s.h);
    }
    s.worker.finish();
    s.dispose();
}
