#include "tools.h"
#include <format>

fs::path openVideo(HWND);
namespace {
wstring mb(uintmax_t bytes) {
    return std::format(L"{:.2f} MB", bytes / 1000000.);
}

struct Compressor final : ToolWindow {
    fs::path source, target, temp;
    HANDLE process{};
    ULONGLONG started{};
    uintmax_t original{};
    bool hevc = true, pixels = false, done = false;
    int quality = 1;
    std::unique_ptr<Window> fields[3];
    HWND edits[3]{};
    wstring status = L"另存为 MP4，保留原视频和原始帧率。";

    int value(int i) {
        wchar_t buf[8]{};
        if (!edits[i] || GetWindowTextLengthW(edits[i]) > 4 || !GetWindowTextW(edits[i], buf, 8))
            return 0;
        int n = 0;
        for (auto c : wstring(buf)) {
            if (c < '0' || c > '9')
                return 0;
            n = n * 10 + c - '0';
        }
        return n;
    }
    void start() {
        if (source.empty()) {
            status = L"请先选择视频";
            return;
        }
        int a = value(pixels ? 1 : 0), b = value(2);
        wstring filter;
        if (pixels) {
            if (a < 16 || b < 16 || a > 8192 || b > 8192 || a % 2 || b % 2 || a * b > 33554432) {
                status = L"宽高须为 16 至 8192 的偶数，总像素不超过 3355 万";
                return;
            }
            filter = std::format(L"scale={}:{}:force_original_aspect_ratio=decrease:force_divisible_by=2:"
                                 L"flags=lanczos,pad={}:{}:(ow-iw)/2:(oh-ih)/2",
                                 a, b, a, b);
        } else {
            if (a < 1 || a > 100) {
                status = L"请输入 1 至 100 的整数百分比";
                return;
            }
            filter = std::format(
                L"scale=max(2\\,trunc(iw*{}/200)*2):max(2\\,trunc(ih*{}/200)*2):flags=lanczos", a, a);
        }
        auto output = saveMediaAs(h, false, source.stem().wstring() + L"-压缩");
        if (output.empty())
            return;
        std::error_code ec;
        if (fs::equivalent(source, output, ec)) {
            status = L"不能覆盖原视频，请另选文件名";
            return;
        }
        if (!output.is_absolute() || output.native().find(L'"') != wstring::npos)
            return;
        target = output;
        GUID id{};
        if (FAILED(CoCreateGuid(&id)))
            return;
        wchar_t guid[48]{};
        StringFromGUID2(id, guid, 48);
        temp = target.parent_path() / (wstring(guid) + L".mp4");
        wchar_t path[32768]{};
        GetModuleFileNameW(nullptr, path, 32768);
        auto engine = fs::path(path).parent_path() / L"SodaFFmpeg.exe";
        wstring command = L"\"" + engine.wstring() +
                          L"\" -nostdin -hide_banner -loglevel error -n -protocol_whitelist file -i \"" +
                          source.wstring() + L"\" -map 0:V:0 -map 0:a:0? -vf \"" + filter +
                          L",setsar=1\" -c:v " + (hevc ? L"libx265" : L"libx264") +
                          L" -preset medium -crf " + to_wstring(18 + quality * 4) +
                          (hevc ? L" -tag:v hvc1" : L"") +
                          L" -pix_fmt yuv420p -enc_time_base:v demux -fps_mode vfr -c:a aac -b:a 160k "
                          L"-movflags +faststart \"" +
                          temp.wstring() + L"\"";
        STARTUPINFOW si{sizeof(si)};
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(engine.c_str(), command.data(), nullptr, nullptr, FALSE,
                            CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr,
                            engine.parent_path().c_str(), &si, &pi)) {
            status = L"无法启动编码器，请检查随包的 SodaFFmpeg.exe";
            return;
        }
        CloseHandle(pi.hThread);
        process = pi.hProcess;
        started = GetTickCount64();
        status = L"正在准备压缩…";
        SetTimer(h, 501, 350, nullptr);
    }
    void tick(bool cancel = false) {
        if (!process)
            return;
        if (cancel) {
            TerminateProcess(process, 1);
            WaitForSingleObject(process, INFINITE);
        }
        std::error_code ec;
        auto size = fs::file_size(temp, ec);
        if (ec)
            size = 0;
        if (WaitForSingleObject(process, 0) == WAIT_TIMEOUT) {
            status = L"压缩中   ·   " + to_wstring((GetTickCount64() - started) / 1000) +
                     L" 秒   ·   已写入 " + mb(size);
        } else {
            KillTimer(h, 501);
            DWORD result = 1;
            GetExitCodeProcess(process, &result);
            CloseHandle(process);
            process = nullptr;
            if (cancel || result || !size) {
                fs::remove(temp, ec);
                status = cancel ? L"已取消压缩" : L"编码失败，请检查视频是否完整、输出目录权限和磁盘空间";
            } else if (!MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                status = L"目标被占用，已保留为 " + temp.filename().wstring();
                target = temp;
                done = true;
            } else {
                done = true;
                status = L"已完成   " + mb(original) + L" → " + mb(size) +
                         std::format(L"   ·   体积变化 {:+.1f}%", 100. * size / original - 100.);
            }
        }
        redraw();
    }
    LRESULT event(UINT m, WPARAM a, LPARAM b) override {
        if (m == WM_TIMER && a == 501) {
            tick();
            return 0;
        }
        return ToolWindow::event(m, a, b);
    }
    void action(int id) override {
        if (id >= 900) {
            ToolWindow::action(id == 902 && process ? 901 : id);
            return;
        }
        if (process) {
            if (id == 10)
                tick(true);
            return;
        }
        if (id == 11) {
            ShellExecuteW(h, L"open", target.parent_path().c_str(), nullptr, nullptr, SW_SHOW);
            return;
        }
        done = false;
        status = L"另存为 MP4，保留原视频和原始帧率。";
        if (id == 1) {
            auto file = openVideo(h);
            if (!file.empty()) {
                std::error_code ec;
                auto bytes = fs::file_size(file, ec);
                if (ec || !bytes)
                    status = L"无法读取该视频";
                else {
                    source = file;
                    original = bytes;
                }
            }
        }
        if (id == 2 || id == 3)
            hevc = id == 2;
        if (id >= 4 && id <= 6)
            quality = id - 4;
        if (id == 7 || id == 8)
            pixels = id == 8;
        if (id == 9)
            start();
        redraw();
    }
    void paint(Canvas& g) override {
        header(g, Icon::Monitor, L"视频压缩");
        g.fill(box(22, 76, w - 44, 62), pal.panel, 10);
        g.text(source.empty() ? L"选择 MP4、MKV、MOV 或 M4V 视频" : source.filename().wstring(),
               box(38, 78, w - 210, 32), pal.ink, 15, true);
        g.text(source.empty() ? L"本地编码，无需上传" : mb(original), box(38, 107, w - 210, 26), pal.sub,
               13);
        button(g, 1, box(w - 162, 87, 128, 40), Icon::Folder, false, L"选择视频");
        auto label = [&](float y, const wchar_t* t) { g.text(t, box(26, y, 100, 40), pal.ink, 15, true); };
        label(156, L"视频编码");
        button(g, 2, box(136, 156, 238, 40), 0, hevc, L"H.265 / HEVC · 高效");
        button(g, 3, box(384, 156, 238, 40), 0, !hevc, L"H.264 · 兼容");
        label(210, L"画面质量");
        const wchar_t* names[] = {L"高清优先", L"均衡", L"体积优先"};
        for (int i = 0; i < 3; i++)
            button(g, 4 + i, box(136 + i * 166.f, 210, 154, 40), 0, quality == i, names[i]);
        label(264, L"分辨率");
        button(g, 7, box(136, 264, 110, 40), 0, !pixels, L"百分比");
        button(g, 8, box(254, 264, 110, 40), 0, pixels, L"像素");
        for (int i = 0; i < 3; i++) {
            if ((i != 0) != pixels) {
                if (edits[i])
                    ShowWindow(edits[i], SW_HIDE);
                continue;
            }
            float x = i == 2 ? 520.f : 388.f;
            g.fill(box(x, 264, 100, 40), pal.panel, 8);
            bool init = !edits[i];
            placeField(fields[i], edits[i], box(x + 10, 269, 80, 30), 15);
            if (init)
                SetWindowTextW(edits[i], i == 0 ? L"100" : i == 1 ? L"1280" : L"720");
            EnableWindow(edits[i], !process);
        }
        g.text(pixels ? L"×" : L"%", box(493, 264, 24, 40), pal.sub, 16);
        g.text(pixels ? L"宽 × 高（像素）  ·  保持比例，空白区域补黑边"
                      : L"100% 保持原尺寸，50% 将宽高各缩小一半",
               box(136, 310, 480, 30), pal.sub, 13);
        g.fill(box(22, 356, w - 44, 1), pal.line);
        g.text(status, box(24, 369, w - 48, 36), pal.ink, 14, true);
        if (done)
            button(g, 11, box(24, 416, 166, 40), Icon::Folder, false, L"打开输出目录");
        else
            g.text(process ? L"关闭按钮将最小化，压缩会继续" : L"选择保存位置后开始编码",
                   box(26, 416, 345, 40), pal.sub, 13);
        button(g, process ? 10 : 9, box(w - 185, 416, 160, 40), 0, false,
               process ? L"取消压缩" : L"开始压缩", true);
    }
};
Compressor video;
} // namespace
void showCompression() {
    video.open(43, L"汽水盒子 · 视频压缩", 650, 478);
}
void stopCompression() {
    video.tick(true);
}
