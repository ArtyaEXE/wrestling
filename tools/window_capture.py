"""Drive the real window of the review package and capture what it shows.

The game runs detached (its own process), the script finds its SDL window, brings it to the front, sends real
Windows messages for the keys and mouse clicks, and copies the window's client area to a PNG. This checks the
picture in the window itself (the wide and the classic frame, the frame toggle, a mouse click on a menu plate and the
quick load) without a human looking at the screen.
"""
import ctypes
import subprocess
import sys
import time
from ctypes import wintypes
from pathlib import Path
from PIL import Image

user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)

SRCCOPY = 0x00CC0020
DIB_RGB_COLORS = 0
WM_KEYDOWN, WM_KEYUP = 0x0100, 0x0101
WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP = 0x0200, 0x0201, 0x0202
VK = {"F11": 0x7A, "F12": 0x7B, "F8": 0x77, "ESC": 0x1B, "UP": 0x26, "DOWN": 0x28, "LEFT": 0x25, "RIGHT": 0x27,
      "ENTER": 0x0D, "SPACE": 0x20, "W": 0x57, "S": 0x53, "A": 0x41, "D": 0x44}
TITLE = "WWF WrestleMania - engine"

user32.FindWindowW.restype = wintypes.HWND
user32.FindWindowW.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR]
user32.GetDC.restype = wintypes.HDC
user32.GetDC.argtypes = [wintypes.HWND]
user32.ReleaseDC.argtypes = [wintypes.HWND, wintypes.HDC]
user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.c_void_p]
user32.ClientToScreen.argtypes = [wintypes.HWND, ctypes.c_void_p]
user32.PrintWindow.argtypes = [wintypes.HWND, wintypes.HDC, wintypes.UINT]
gdi32.CreateCompatibleDC.restype = wintypes.HDC
gdi32.CreateCompatibleDC.argtypes = [wintypes.HDC]
gdi32.CreateCompatibleBitmap.restype = wintypes.HBITMAP
gdi32.CreateCompatibleBitmap.argtypes = [wintypes.HDC, ctypes.c_int, ctypes.c_int]
gdi32.SelectObject.restype = wintypes.HGDIOBJ
gdi32.SelectObject.argtypes = [wintypes.HDC, wintypes.HGDIOBJ]
gdi32.BitBlt.argtypes = [wintypes.HDC, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wintypes.HDC,
                         ctypes.c_int, ctypes.c_int, wintypes.DWORD]
gdi32.GetDIBits.argtypes = [wintypes.HDC, wintypes.HBITMAP, wintypes.UINT, wintypes.UINT, ctypes.c_void_p,
                            ctypes.c_void_p, wintypes.UINT]
gdi32.DeleteObject.argtypes = [wintypes.HGDIOBJ]
gdi32.DeleteDC.argtypes = [wintypes.HDC]


class RECT(ctypes.Structure):
    _fields_ = [("left", ctypes.c_long), ("top", ctypes.c_long), ("right", ctypes.c_long), ("bottom", ctypes.c_long)]


class POINT(ctypes.Structure):
    _fields_ = [("x", ctypes.c_long), ("y", ctypes.c_long)]


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", wintypes.DWORD), ("biWidth", ctypes.c_long), ("biHeight", ctypes.c_long),
                ("biPlanes", wintypes.WORD), ("biBitCount", wintypes.WORD), ("biCompression", wintypes.DWORD),
                ("biSizeImage", wintypes.DWORD), ("biXPelsPerMeter", ctypes.c_long),
                ("biYPelsPerMeter", ctypes.c_long), ("biClrUsed", wintypes.DWORD),
                ("biClrImportant", wintypes.DWORD)]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [("bmiHeader", BITMAPINFOHEADER), ("bmiColors", wintypes.DWORD * 3)]


def hide_console(pid):
    """Hide console windows of the game: conhost owns the visible console, so match by class and title."""
    found = []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def enumerate(hwnd, _):
        name = ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(hwnd, name, 64)
        if name.value != "ConsoleWindowClass":
            return True
        title = ctypes.create_unicode_buffer(512)
        user32.GetWindowTextW(hwnd, title, 512)
        if "wwf_game" in title.value.lower() or "wwf wrestlemania" in title.value.lower():
            found.append(hwnd)
        return True

    user32.EnumWindows(enumerate, 0)
    for hwnd in found:
        user32.ShowWindow(hwnd, 0)  # SW_HIDE


def find_window(deadline=20.0):
    end = time.time() + deadline
    while time.time() < end:
        hwnd = user32.FindWindowW(None, TITLE)
        if hwnd:
            return hwnd
        time.sleep(0.2)
    return 0


def client_rect(hwnd):
    r = RECT()
    user32.GetClientRect(hwnd, ctypes.byref(r))
    return r.right - r.left, r.bottom - r.top


def client_origin(hwnd):
    p = POINT(0, 0)
    user32.ClientToScreen(hwnd, ctypes.byref(p))
    return p.x, p.y


def capture(hwnd, path):
    """Copy the window's client area from the screen to a PNG (the window is brought to the front first)."""
    user32.ShowWindow(hwnd, 9)  # SW_RESTORE
    user32.SetWindowPos(hwnd, -1, 0, 0, 0, 0, 0x0001 | 0x0002 | 0x0040)  # HWND_TOPMOST, no move/size, show
    user32.SetForegroundWindow(hwnd)
    user32.BringWindowToTop(hwnd)
    time.sleep(0.35)
    w, h = client_rect(hwnd)
    x, y = client_origin(hwnd)
    screen = user32.GetDC(0)
    mem = gdi32.CreateCompatibleDC(screen)
    bmp = gdi32.CreateCompatibleBitmap(screen, w, h)
    old = gdi32.SelectObject(mem, bmp)
    printed = bool(user32.PrintWindow(hwnd, mem, 2))  # PW_RENDERFULLCONTENT: the window's own contents
    if not printed:
        gdi32.BitBlt(mem, 0, 0, w, h, screen, x, y, SRCCOPY)
    info = BITMAPINFO()
    info.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    info.bmiHeader.biWidth = w
    info.bmiHeader.biHeight = -h  # top-down
    info.bmiHeader.biPlanes = 1
    info.bmiHeader.biBitCount = 32
    info.bmiHeader.biCompression = 0
    buffer = ctypes.create_string_buffer(w * h * 4)
    gdi32.GetDIBits(mem, bmp, 0, h, buffer, ctypes.byref(info), DIB_RGB_COLORS)
    gdi32.SelectObject(mem, old)
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mem)
    user32.ReleaseDC(0, screen)
    Image.frombuffer("RGBA", (w, h), buffer, "raw", "BGRA", 0, 1).convert("RGB").save(path)
    return w, h


def focus_window(hwnd):
    """Make the window the active one (SDL delivers mouse buttons to the focused window)."""
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    target = user32.GetWindowThreadProcessId(hwnd, None)
    current = kernel32.GetCurrentThreadId()
    attached = bool(user32.AttachThreadInput(current, target, True))
    user32.SetForegroundWindow(hwnd)
    user32.SetActiveWindow(hwnd)
    user32.SetFocus(hwnd)
    if attached:
        user32.AttachThreadInput(current, target, False)
    time.sleep(0.3)


def key(hwnd, name, hold=0.12):
    vk = VK[name]
    scan = user32.MapVirtualKeyW(vk, 0)  # SDL takes the scancode from the message's lParam
    down = 1 | (scan << 16)
    up = 0xC0000001 | (scan << 16)
    user32.PostMessageW(hwnd, WM_KEYDOWN, vk, down)
    time.sleep(hold)
    user32.PostMessageW(hwnd, WM_KEYUP, vk, up)
    time.sleep(0.25)


def click(hwnd, x, y):
    lparam = (y << 16) | (x & 0xFFFF)
    user32.PostMessageW(hwnd, WM_MOUSEMOVE, 0, lparam)
    time.sleep(0.1)
    user32.PostMessageW(hwnd, WM_LBUTTONDOWN, 1, lparam)
    time.sleep(0.1)
    user32.PostMessageW(hwnd, WM_LBUTTONUP, 0, lparam)
    time.sleep(0.3)


def main():
    directory = Path(sys.argv[1]).resolve()
    out = Path(sys.argv[2]).resolve()
    scenario = sys.argv[3] if len(sys.argv) > 3 else "window"
    out.mkdir(parents=True, exist_ok=True)
    exe = directory / "wwf_game.exe"
    # A fresh working directory: the game's display.txt is written there, the assets stay in the package.
    work = out / (scenario + "-run")
    work.mkdir(exist_ok=True)
    (work / "quick.state").write_bytes((directory / "states" / "battle.state").read_bytes())
    process = subprocess.Popen([str(exe), "--prog", str(directory / "data"), "--gen", str(directory / "gen"),
                                "--img", str(directory / "img"), "--sound", str(directory / "sounds"),
                                "--main-menu", "--no-sound"],
                               cwd=work, creationflags=0x00000008)  # DETACHED_PROCESS
    hwnd = find_window()
    if not hwnd:
        print("window not found")
        return 1
    hide_console(process.pid)
    time.sleep(0.5)
    try:
        time.sleep(2.0)  # the menu's opening
        w, h = capture(hwnd, out / (scenario + "-wide.png"))
        print("window", w, "x", h)
        if scenario == "toggle":
            key(hwnd, "F12")
            capture(hwnd, out / (scenario + "-classic.png"))
            key(hwnd, "F12")
            capture(hwnd, out / (scenario + "-wide-again.png"))
        elif scenario == "keys":
            time.sleep(3.0)
            key(hwnd, "S")
            capture(hwnd, out / (scenario + "-down.png"))
            key(hwnd, "ENTER")
            time.sleep(2.0)
            capture(hwnd, out / (scenario + "-enter.png"))
        elif scenario == "mouse":
            # PLAY is the main menu's top-left plate: classic box (12,70)-(184,128), centre (98,99). The wide picture
            # puts the classic canvas at kWideLeft and fills a 16:9 window: x from (game_x + kWideLeft) * w / 533,
            # y from game_y * h / 254 (the non-square pixel: the scales differ). The menu ignores clicks while the
            # stone doors are moving, so wait for them to open.
            time.sleep(3.0)
            focus_window(hwnd)
            w, h = client_rect(hwnd)
            px = (98 + 66) * w / 533.0
            py = 99 * h / 254.0
            click(hwnd, int(px), int(py))
            time.sleep(0.4)
            click(hwnd, int(px), int(py))  # the first click only focuses the window (SDL's focus-click policy)
            time.sleep(1.5)
            capture(hwnd, out / (scenario + "-after-play.png"))
        elif scenario == "mouse-settings":
            time.sleep(3.0)
            focus_window(hwnd)
            w, h = client_rect(hwnd)
            px = (98 + 66) * w / 533.0
            py = 159 * h / 254.0
            click(hwnd, int(px), int(py))
            time.sleep(1.5)
            capture(hwnd, out / (scenario + "-after-settings.png"))
        elif scenario == "f8":
            key(hwnd, "F8")
            time.sleep(1.5)
            capture(hwnd, out / (scenario + "-loaded.png"))
        elif scenario == "revert":
            # A trial applied through APPLY and not kept: the 15 s timer must put the previous mode back.
            for name in ("S", "ENTER"):
                key(hwnd, name)
            time.sleep(0.8)
            for name in ("S", "D", "ENTER"):
                key(hwnd, name)
            time.sleep(0.8)
            key(hwnd, "D")  # candidate: Borderless
            for _ in range(8):
                key(hwnd, "S")
            key(hwnd, "ENTER")  # APPLY: the trial starts
            time.sleep(3.0)
            capture(hwnd, out / (scenario + "-trial.png"))
            time.sleep(16.0)  # no keep
            capture(hwnd, out / (scenario + "-reverted.png"))
        elif scenario == "fullscreen-start":
            # display.txt already says mode fullscreen: the game opens in it.
            time.sleep(3.0)
            capture(hwnd, out / (scenario + "-fullscreen.png"))
        elif scenario == "mouse-real":
            # A real click through SendInput (the window is topmost): SDL handles it as a normal user click.
            time.sleep(3.0)
            focus_window(hwnd)
            w, h = client_rect(hwnd)
            ox, oy = client_origin(hwnd)
            px = int((98 + 66) * w / 533.0)
            py = int(99 * h / 254.0)
            for _ in range(2):  # the first click may only focus the window
                user32.SetCursorPos(ox + px, oy + py)
                time.sleep(0.2)
                user32.mouse_event(0x0002, 0, 0, 0, 0)  # LEFTDOWN
                time.sleep(0.1)
                user32.mouse_event(0x0004, 0, 0, 0, 0)  # LEFTUP
                time.sleep(0.5)
            time.sleep(1.5)
            capture(hwnd, out / (scenario + "-after-play.png"))
        elif scenario == "alt-tab":
            # Apply a Borderless trial, switch away with Alt+Tab, do not keep: the 15 s timer must revert.
            for name in ("S", "ENTER"):
                key(hwnd, name)
            time.sleep(0.8)
            for name in ("S", "D", "ENTER"):
                key(hwnd, name)
            time.sleep(0.8)
            key(hwnd, "D")  # candidate: Borderless
            for _ in range(8):
                key(hwnd, "S")
            key(hwnd, "ENTER")  # APPLY
            time.sleep(2.0)
            capture(hwnd, out / (scenario + "-trial.png"))
            # Alt+Tab: leave the game (a real switch to the next window).
            user32.keybd_event(0x12, 0, 0, 0)  # ALT down
            user32.keybd_event(0x09, 0, 0, 0)  # TAB down
            user32.keybd_event(0x09, 0, 2, 0)  # TAB up
            user32.keybd_event(0x12, 0, 2, 0)  # ALT up
            time.sleep(16.0)
            capture(hwnd, out / (scenario + "-reverted.png"))
        elif scenario == "f11-confirm":
            # F11 from the main menu: the shared Keep Changes / Revert dialog over the menu; KEEP the trial (Borderless),
            # then F11 back to Windowed and REVERT it; display.txt must keep the kept mode.
            time.sleep(2.0)
            key(hwnd, "F11")
            time.sleep(1.2)
            capture(hwnd, out / (scenario + "-dialog.png"))
            key(hwnd, "ENTER")  # KEEP CHANGES
            time.sleep(0.8)
            capture(hwnd, out / (scenario + "-kept.png"))
            key(hwnd, "F11")
            time.sleep(1.2)
            capture(hwnd, out / (scenario + "-dialog2.png"))
            key(hwnd, "D")  # focus REVERT
            time.sleep(0.3)
            key(hwnd, "ENTER")
            time.sleep(0.8)
            capture(hwnd, out / (scenario + "-reverted.png"))
        elif scenario == "display-modes":
            # Settings -> Display. The page edits candidates; APPLY (the row above BACK) makes a trial, KEEP keeps it.
            # Windowed -> Borderless -> Fullscreen, then a mode change left unconfirmed for the 15 s revert.
            for name in ("S", "ENTER"):
                key(hwnd, name)
            time.sleep(0.8)
            for name in ("S", "D", "ENTER"):
                key(hwnd, name)
            time.sleep(0.8)
            capture(hwnd, out / (scenario + "-windowed.png"))
            key(hwnd, "D")  # candidate: Borderless
            for _ in range(8):
                key(hwnd, "S")
            key(hwnd, "ENTER")  # APPLY: the trial starts
            time.sleep(1.5)
            capture(hwnd, out / (scenario + "-borderless-trial.png"))
            key(hwnd, "ENTER")  # KEEP CHANGES
            time.sleep(0.8)
            capture(hwnd, out / (scenario + "-borderless-kept.png"))
            for _ in range(9):
                key(hwnd, "W")
            key(hwnd, "D")  # candidate: Fullscreen
            for _ in range(8):
                key(hwnd, "S")
            key(hwnd, "ENTER")
            time.sleep(2.0)
            capture(hwnd, out / (scenario + "-fullscreen-trial.png"))
            key(hwnd, "ENTER")  # KEEP
            time.sleep(0.8)
            capture(hwnd, out / (scenario + "-fullscreen-kept.png"))
            # A mode change applied and NOT kept: after 15 s the previous (fullscreen) mode must come back.
            for _ in range(9):
                key(hwnd, "W")
            key(hwnd, "D")  # Fullscreen -> Windowed
            for _ in range(8):
                key(hwnd, "S")
            key(hwnd, "ENTER")
            time.sleep(1.5)
            capture(hwnd, out / (scenario + "-revert-trial.png"))
            time.sleep(16.0)
            capture(hwnd, out / (scenario + "-revert-done.png"))
        elif scenario == "display":
            # Settings (main menu: down, enter), then Display (down, right, enter), then FRAME (down x4), right.
            for name in ("S", "ENTER"):
                key(hwnd, name)
            time.sleep(0.8)
            for name in ("S", "D", "ENTER"):
                key(hwnd, name)
            time.sleep(0.8)
            for _ in range(4):
                key(hwnd, "S")
            capture(hwnd, out / (scenario + "-page.png"))
            key(hwnd, "D")
            time.sleep(0.5)
            capture(hwnd, out / (scenario + "-frame-changed.png"))
        print("captured")
        return 0
    finally:
        process.kill()
        try:
            process.wait(timeout=5)
        except Exception:
            pass


if __name__ == "__main__":
    sys.exit(main())

