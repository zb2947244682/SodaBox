"""Smoke-test the packaged Win32 window by PID, without touching the desktop cursor."""
import ctypes as ct
from ctypes import wintypes as wt
import socket
import time
from interop import user, native, start, close, window, temp

user.SendMessageW.argtypes = (wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM)
user.GetClientRect.argtypes = (wt.HWND, ct.POINTER(wt.RECT))
user.GetDpiForWindow.argtypes = (wt.HWND,)
user.FindWindowExW.argtypes = (wt.HWND, wt.HWND, wt.LPCWSTR, wt.LPCWSTR)
user.FindWindowExW.restype = wt.HWND
user.IsWindowVisible.argtypes = (wt.HWND,)


def signal(message):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.settimeout(0.5)
        s.sendto(message.encode(), ("127.0.0.1", 9333))
        return s.recv(2048).decode().split(" ")[3]


def exercise(compact=False):
    proc = start(native, temp / "click.txt", False)
    try:
        time.sleep(0.7)
        h = window(proc)
        assert h
        title = ct.create_unicode_buffer(256)
        user.GetWindowTextW(h, title, 256)
        assert "ZUI" in title.value and "C++23" in title.value and "Direct2D" in title.value
        if compact:
            user.SetWindowPos.argtypes = (wt.HWND, wt.HWND, ct.c_int, ct.c_int,
                                          ct.c_int, ct.c_int, wt.UINT)
            assert user.SetWindowPos(h, None, 0, 0, 920, 620, 0x16)
            time.sleep(0.15)
        r = wt.RECT()
        user.GetClientRect(h, ct.byref(r))
        k = min(user.GetDpiForWindow(h) / 96, r.right / 1060, r.bottom / 690)
        width, height = r.right / k, r.bottom / k
        print("Window", r.right, r.bottom, "scale", k)
        user.SendMessageW(h, 15, 0, 0)

        def click(x, y):
            point = round(x * k) + (round(y * k) << 16)
            user.SendMessageW(h, 0x201, 1, point)
            user.SendMessageW(h, 0x202, 0, point)
            time.sleep(0.12)
            user.SendMessageW(h, 15, 0, 0)

        # Toggle unattended, accept one session and reject takeover.
        click(width-332, 201)
        a, b = "a" * 32, "b" * 32
        assert signal(f"FC2 {a} 1 PLAY Check") == "ASK"
        time.sleep(0.2)
        user.SendMessageW(h, 15, 0, 0)
        click(width/2 + 105, height/2 + 55)
        assert signal(f"FC2 {a} 2 PLAY Check") == "READY"
        assert signal(f"FC2 {b} 1 PLAY Check") == "BUSY"
        click(width-540, height-87)
        assert signal(f"FC2 {a} 3 PLAY Check") == "DENY"
        assert signal(f"FC2 {b} 2 PLAY Check") == "ASK"
        time.sleep(0.2)
        user.SendMessageW(h, 0x100, 27, 0)
        time.sleep(0.2)
        assert signal(f"FC2 {b} 3 PLAY Check") == "DENY"
        # A fresh sender must also be denied after switching to encrypted only.
        b = "c" * 32
        click(width-332, 380)
        assert signal(f"FC2 {b} 2 PLAY Check") == "DENY"
        click(194, 74)
        click(width-198, 190)
        edit = user.FindWindowExW(h, None, "Edit", None)
        user.GetWindowLongW.argtypes = (wt.HWND, ct.c_int)
        assert edit and user.GetWindowLongW(edit, -16) & 0x10000000
        user.SendMessageW(edit, 0x100, 27, 0)
        assert not user.GetWindowLongW(edit, -16) & 0x10000000
        user.SendMessageW(h, 0x20A, (-480 & 65535) << 16, 0)
        time.sleep(0.1)
        click(81, 75)
        assert signal(f"FC2 {b} 3 PLAY Check") == "DENY"
        print("Input OK")
    finally:
        close(proc)


if __name__ == "__main__":
    exercise()
    exercise(compact=True)
