"""Exercise native Windows key routing, the worker, and BASIC's keyboard scan.

Usage: python tests/gui_keyboard_windows.py EXE ROMDIR OUTPUTDIR
Runs isolated instances; only posts keys to their own canvas, never global input.
Removing wxWANTS_CHARS from the canvas must make the Return checks fail.
"""
import ctypes as c
from ctypes import wintypes as w
import pathlib
import re
import subprocess
import sys
import time

u = c.WinDLL("user32", use_last_error=True)
g = c.WinDLL("gdi32", use_last_error=True)
callback = c.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
u.EnumWindows.argtypes = [callback, w.LPARAM]
u.EnumChildWindows.argtypes = [w.HWND, callback, w.LPARAM]
u.GetWindowThreadProcessId.argtypes = [w.HWND, c.POINTER(w.DWORD)]
u.IsWindowVisible.argtypes = [w.HWND]
u.IsWindowVisible.restype = w.BOOL
u.GetClassNameW.argtypes = [w.HWND, w.LPWSTR, c.c_int]
u.GetWindowTextW.argtypes = [w.HWND, w.LPWSTR, c.c_int]
u.SetWindowTextW.argtypes = [w.HWND, w.LPCWSTR]
u.GetClientRect.argtypes = [w.HWND, c.POINTER(w.RECT)]
u.PostMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
u.SendMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
u.SendMessageW.restype = w.LPARAM
u.GetDC.argtypes = [w.HWND]
u.GetDC.restype = w.HDC
u.ReleaseDC.argtypes = [w.HWND, w.HDC]
u.SetForegroundWindow.argtypes = [w.HWND]
u.PrintWindow.argtypes = [w.HWND, w.HDC, w.UINT]
u.PrintWindow.restype = w.BOOL
g.CreateCompatibleDC.argtypes = [w.HDC]
g.CreateCompatibleDC.restype = w.HDC
g.CreateCompatibleBitmap.argtypes = [w.HDC, c.c_int, c.c_int]
g.CreateCompatibleBitmap.restype = w.HBITMAP
g.SelectObject.argtypes = [w.HDC, w.HGDIOBJ]
g.SelectObject.restype = w.HGDIOBJ
g.DeleteObject.argtypes = [w.HGDIOBJ]
g.DeleteDC.argtypes = [w.HDC]
g.GetPixel.argtypes = [w.HDC, c.c_int, c.c_int]
g.GetPixel.restype = w.DWORD


def windows(parent=None):
    found = []
    @callback
    def collect(hwnd, _):
        found.append(hwnd)
        return True
    if parent:
        u.EnumChildWindows(parent, collect, 0)
    else:
        u.EnumWindows(collect, 0)
    return found


def border(hwnd):
    # The picture is centred in the canvas (the button row can make the canvas
    # wider than the picture), so sample the C64 border at the top centre.
    rect = w.RECT()
    u.GetClientRect(hwnd, c.byref(rect))
    dc = u.GetDC(hwnd)
    memory = g.CreateCompatibleDC(dc)
    bitmap = g.CreateCompatibleBitmap(dc, rect.right, 16)
    previous = g.SelectObject(memory, bitmap)
    try:
        # Request a client paint rather than sampling desktop pixels, which
        # can be occluded by another application during an automated test.
        # The canvas is an OpenGL window; flag 1 (PW_CLIENTONLY) does not capture
        # its content. 3 adds PW_RENDERFULLCONTENT, which asks DWM for the composed picture.
        assert u.PrintWindow(hwnd, memory, 3), "Canvas capture failed"
        return g.GetPixel(memory, rect.right // 2, 10)
    finally:
        g.SelectObject(memory, previous)
        g.DeleteObject(bitmap)
        g.DeleteDC(memory)
        u.ReleaseDC(hwnd, dc)


def describe(frame):
    result = []
    for hwnd in [frame, *windows(frame)]:
        kind = c.create_unicode_buffer(128)
        title = c.create_unicode_buffer(512)
        u.GetClassNameW(hwnd, kind, len(kind))
        u.GetWindowTextW(hwnd, title, len(title))
        if kind.value == "msctls_statusbar32":
            # WM_GETTEXT is marshalled by Windows across processes. Never use
            # SB_GETTEXT here: WM_USER messages do not marshal a local pointer.
            u.SendMessageW(hwnd, 0x0d, len(title), c.addressof(title))
        result.append((kind.value, title.value))
    return result


exe, roms, output = (pathlib.Path(p).resolve() for p in sys.argv[1:4])
output.mkdir(parents=True, exist_ok=True)
for extended in (False, True):
    name = "keypad-enter" if extended else "enter"
    data = output / name
    data.mkdir(exist_ok=True)
    with (data / "process.log").open("w") as log:
        process = subprocess.Popen([str(exe), "--rom-dir", str(roms),
                                    "--data-dir", str(data), "--silent"], cwd=exe.parent, stdout=log, stderr=log)
        frame = None
        try:
            for _ in range(100):
                for hwnd in windows():
                    pid = w.DWORD()
                    u.GetWindowThreadProcessId(hwnd, c.byref(pid))
                    # wx creates hidden helper windows before the frame; the
                    # frame itself can also be observed before its canvas exists.
                    if pid.value == process.pid and u.IsWindowVisible(hwnd) and windows(hwnd):
                        frame = hwnd
                        break
                if frame:
                    break
                time.sleep(.1)
            assert frame, "Emulator window did not appear"
            # The emulator's canvas is its largest child (the other is status).
            def area(hwnd):
                r = w.RECT()
                u.GetClientRect(hwnd, c.byref(r))
                return r.right * r.bottom
            canvas = max(windows(frame), key=area)
            u.SetWindowTextW(frame, f"C64 automated keyboard test ({name})")
            # Native test messages target our own process. Windows may deny
            # foreground acquisition by automation; supply the matching
            # activation notification so the worker is not intentionally paused.
            u.SendMessageW(frame, 0x6, 1, 0)
            # Startup activation can arrive asynchronously after the frame is
            # visible. Wait for actual emulated boot progress, not a fixed sleep.
            for _ in range(150):
                state = " ".join(text for _, text in describe(frame))
                if "Paused" in state:
                    u.SendMessageW(frame, 0x6, 1, 0)
                frames = re.search(r"(\d+) frames", state)
                if frames and int(frames.group(1)) >= 180 and "Paused" not in state:
                    break
                time.sleep(.1)
            else:
                raise AssertionError(f"Test window did not advance through boot: {describe(frame)}")
            before = border(canvas)
            dialog_code = u.SendMessageW(canvas, 0x87, 0, 0)
            def key(vk, extended=False):
                flags = 1 | (u.MapVirtualKeyW(vk, 0) << 16) | (int(extended) << 24)
                assert u.PostMessageW(canvas, 0x100, vk, flags)
                time.sleep(.1)
                assert u.PostMessageW(canvas, 0x101, vk, flags | 0xc0000000)
                time.sleep(.1)
            for letter in "POKE53280,2":
                key(188 if letter == "," else ord(letter))
            key(13, extended)
            # BASIC must execute the typed command, changing the border to red.
            for _ in range(50):
                after = border(canvas)
                red, green, blue = after & 255, (after >> 8) & 255, (after >> 16) & 255
                if red > green * 1.4 and red > blue * 1.4:
                    break
                time.sleep(.1)
            else:
                raise AssertionError(f"{name}: BASIC did not execute POKE; border={before:06x}->{after:06x}, dlgcode={dialog_code:x}, windows={describe(frame)}")
            print(f"PASS {name}: native key -> wx -> worker -> BASIC POKE -> red border")
        finally:
            if frame:
                u.PostMessageW(frame, 0x10, 0, 0)
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                process.terminate()
                process.wait(timeout=5)
