"""Local Windows desktop integration test. Requires an interactive desktop.
Run from win with py tests/interop.py [--rust path-to-original-exe].
The desktop is streamed to loopback only. No screenshots are saved.
"""
import argparse
import ctypes as ct
import json
import os
from pathlib import Path
import socket
import subprocess
import time
from ctypes import wintypes as wt

base = Path(__file__).resolve().parents[1]
native = base / "dist/嘻哈投屏.exe"
temp = base / "build/interop"
prefs = temp / "FlashCast/preferences.json"
prefs.parent.mkdir(parents=True, exist_ok=True)
prefs.write_text(json.dumps(dict(full=False, sound=False, preset=0, unattended=True)))
user = ct.windll.user32
user.SetProcessDPIAware()
user.PostMessageW.argtypes = (wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM)
user.GetWindowThreadProcessId.argtypes = (wt.HWND, ct.POINTER(wt.DWORD))
user.GetWindowTextW.argtypes = (wt.HWND, wt.LPWSTR, ct.c_int)


def window(proc):
    found = []

    @ct.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def enum(h, _):
        pid = wt.DWORD()
        user.GetWindowThreadProcessId(h, ct.byref(pid))
        if pid.value == proc.pid:
            name = ct.create_unicode_buffer(512)
            user.GetWindowTextW(h, name, len(name))
            if "嘻哈投屏" in name.value:
                found.append(h)
        return True

    user.EnumWindows(enum, 0)
    return found[0] if found else None


def start(exe, log, send):
    flags = ["--window-pos", "-4800,0", "--log-to", str(log)]
    if exe == native:
        flags += ["--diagnostic"]
    if send:
        flags += ["--cast-to", "127.0.0.1"]
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 0
    return subprocess.Popen([str(exe), *flags], env={**os.environ, "LOCALAPPDATA": str(temp)},
                            startupinfo=startup)


def close(proc):
    if proc.poll() is None:
        hwnd = window(proc)
        for _ in range(20):
            if hwnd or proc.poll() is not None:
                break
            time.sleep(0.1)
            hwnd = window(proc)
        if hwnd:
            user.PostMessageW(hwnd, 0x10, 0, 0)
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.terminate()
            proc.wait()
            raise AssertionError("timeout closing test process")
    assert proc.returncode == 0, proc.returncode


def run(rx, tx, tag):
    print(tag, flush=True)
    plog, qlog = (temp / (tag + part + ".txt") for part in ("-rx", "-tx"))
    p = start(rx, plog, False)
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
            probe.settimeout(0.25)
            for _ in range(24):
                probe.sendto(b"JDJYCAST-DISCOVER-V1", ("127.0.0.1", 9334))
                try:
                    raw = probe.recv(2048)
                    assert json.loads(raw)["port"] == 9333
                    break
                except (socket.timeout, ConnectionResetError):
                    time.sleep(0.15)
            else:
                raise AssertionError("discovery timeout")
        q = start(tx, qlog, True)
        try:
            time.sleep(4)
            assert window(p) and window(q)
            if rx == tx == native:
                h = window(p)
                title = ct.create_unicode_buffer(256)
                for key, full in ((0x7A, True), (27, False)):
                    user.SendMessageW.argtypes = (wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM)
                    # F11 is ignored until the first frame is available.
                    deadline = time.monotonic() + 15
                    while True:
                        user.SendMessageW(h, 0x100, key, 0)
                        user.GetWindowTextW(h, title, 256)
                        if ("全屏" in title.value) == full:
                            break
                        assert full and time.monotonic() < deadline, title.value
                        assert p.poll() is None and q.poll() is None
                        time.sleep(0.2)
                # Let the sender observe LIVE before requesting PAUSED.
                time.sleep(1)
            if tx == native:
                for key in (32, 32):
                    user.PostMessageW(window(q), 0x100, key, 0)
                    time.sleep(1)
        finally:
            close(q)
        time.sleep(0.5)
    finally:
        close(p)
    for path, exe in [(plog, rx), (qlog, tx)]:
        if exe != native:
            continue
        log = path.read_text(encoding="utf-8-sig")
        print(log)
        assert ("加密 · RTP" if rx == tx else "兼容 · 明文") in log
        if path == plog:
            assert "解码首帧" in log
        else:
            # Adaptive rate control can display 网络较弱 with a LIVE reply.
            # Check the peer's actual acknowledgement on both sides of PAUSED.
            before, pause, after = log.partition("[PAUSED]")
            assert pause and "[LIVE]" in before and "[LIVE]" in after
    if rx != native:
        assert "开始出画" in plog.read_text(encoding="utf-8-sig")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--rust", type=Path)
    args = parser.parse_args()
    run(native, native, "native")
    if args.rust:
        run(native, args.rust, "rust-to-cpp")
        run(args.rust, native, "cpp-to-rust")
    print("Interop OK")
