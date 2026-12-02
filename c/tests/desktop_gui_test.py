#!/usr/bin/env python3
"""Ring-3 desktop shell + Paint GUI regression test.

Boots ``MiniOS-C.img`` against a freshly seeded FAT32 ``D:`` volume, drives
the guest through QEMU's PS/2 mouse and keyboard (HMP monitor) and asserts
on screen pixels plus the on-disk image.

Why it exists
-------------
The desktop and Paint are pixel-addressed UIs.  Verifying them by hand means
recomputing the icon grid, the menu item offsets and the dialog button
rectangles from the C source every single time - and a 20 px mistake costs a
full cold boot to discover.  This file derives those coordinates from the
sources instead (``Layout`` / ``menus()``) and asserts on the result, so a
change in ``files/main.c`` either still passes or fails with a message
naming the constant that moved.

What it covers
--------------
1. default desktop layout (7 system icons, D:/DESKTOP entries start in col 1)
2. theme change through the shell -> persisted to LAYOUT.CFG
3. Paint launches, Save-As prompt opens/cancels, and a save to
   D:/DESKTOP/ART.PPM really lands on the FAT32 volume
4. system-icon and file-icon context menus + the Properties dialogs
5. icon drag & drop, and the new position surviving a cold reboot

Run:
    python c/tests/desktop_gui_test.py
"""

from __future__ import annotations

import os
import re
import socket
import subprocess
import sys
import tempfile
import time
from collections import Counter
from pathlib import Path

from PIL import Image

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))

from fat32_test import create_seeded_fat32_disk  # noqa: E402

QEMU = os.environ.get(
    "MINIOS_QEMU",
    r"C:\msys64\ucrt64\bin\qemu-system-i386.exe" if os.name == "nt"
    else "qemu-system-i386",
)
IMAGE = ROOT / "MiniOS-C.img"
FILES_SRC = ROOT / "sdk" / "apps" / "files" / "main.c"
UI_KIT = ROOT / "sdk" / "include" / "ui_kit.h"
GUI_SRC = ROOT / "c" / "gui.c"

# 8.3 directory-entry name fields, used to prove a file reached the volume.
DIRENT_ART = b"ART     PPM"
DIRENT_LAYOUT = b"LAYOUT  CFG"

KEYMAP = {
    " ": "spc", "-": "minus", "=": "equal", ".": "dot", ",": "comma",
    "/": "slash", "\\": "backslash", ";": "semicolon", "'": "apostrophe",
    "[": "bracket_left", "]": "bracket_right", "\n": "ret", "\t": "tab",
    "_": "shift-minus", ":": "shift-semicolon",
    "!": "shift-1", "@": "shift-2", "#": "shift-3", "$": "shift-4",
    "%": "shift-5", "^": "shift-6", "&": "shift-7", "*": "shift-8",
    "(": "shift-9", ")": "shift-0", "+": "shift-equal",
    "{": "shift-bracket_left", "}": "shift-bracket_right",
    "|": "shift-backslash", "~": "shift-grave_accent",
    "<": "shift-comma", ">": "shift-dot", "?": "shift-slash",
}


def step(title: str) -> None:
    print(f"[gui] {title}")


# ---------------------------------------------------------------------------
# Geometry, derived from the C sources instead of hand-computed
# ---------------------------------------------------------------------------
def _need(pattern: str, text: str, where: Path, what: str,
          flags: int = 0) -> re.Match[str]:
    m = re.search(pattern, text, flags)
    if not m:
        raise AssertionError(
            f"{what}: pattern {pattern!r} no longer matches {where.relative_to(ROOT)}"
            f" - update c/tests/desktop_gui_test.py")
    return m


class Layout:
    """Icon-grid geometry taken from sdk/apps/files/main.c."""

    def __init__(self) -> None:
        src = FILES_SRC.read_text(encoding="utf-8", errors="replace")

        def num(name: str) -> int:
            m = _need(rf"#define\s+{name}\s+(\d+)\b", src, FILES_SRC, name)
            return int(m.group(1))

        self.step_x = num("DESK_STEP_X")
        self.step_y = num("DESK_STEP_Y")
        self.tile_w = num("DESK_TILE_W")
        self.tile_h = num("DESK_TILE_H")
        self.sys_count = num("DESK_SYS_COUNT")
        # "*ox = 18 + g_item_col[idx] * DESK_STEP_X;"
        self.origin_x = int(_need(r"\*ox\s*=\s*(\d+)\s*\+\s*g_item_col",
                                  src, FILES_SRC, "grid origin x").group(1))
        self.origin_y = int(_need(r"\*oy\s*=\s*(\d+)\s*\+\s*g_item_row",
                                  src, FILES_SRC, "grid origin y").group(1))
        self.margin = int(_need(r"int cols = \(w - (\d+)\) / DESK_STEP_X",
                                src, FILES_SRC, "grid margin").group(1))

        kit = UI_KIT.read_text(encoding="utf-8", errors="replace")
        popup = _need(r"static inline int ui_menu_popup\(.*?return clicked;",
                      kit, UI_KIT, "ui_menu_popup body", re.S).group(0)
        self.menu_pad = int(_need(r"int ph = (\d+);", popup, UI_KIT, "menu padding").group(1))
        self.menu_item = int(_need(r"int item_h = (\d+);", popup, UI_KIT, "menu item height").group(1))
        self.menu_sep = int(_need(r"int sep_h = (\d+);", popup, UI_KIT, "menu separator height").group(1))

    def cols(self, canvas_w: int) -> int:
        return max(1, min(12, (canvas_w - self.margin) // self.step_x))

    def rows(self, canvas_h: int) -> int:
        return max(1, min(10, (canvas_h - self.margin) // self.step_y))

    def tile(self, col: int, row: int) -> tuple[int, int]:
        return (self.origin_x + col * self.step_x,
                self.origin_y + row * self.step_y)

    def cell_center(self, col: int, row: int) -> tuple[int, int]:
        x, y = self.tile(col, row)
        return (x + self.tile_w // 2, y + self.tile_h // 2)

    def glyph_band(self, col: int, row: int) -> tuple[int, int, int, int]:
        """Icon artwork only - excludes the label row under the tile."""
        x, y = self.tile(col, row)
        return (x + 6, y + 4, self.tile_w - 12, 40)


class Menu:
    """A context menu as the desktop actually defines it."""

    def __init__(self, items: list[str], width: int, layout: Layout) -> None:
        self.items = items
        self.width = width
        self.layout = layout

    def height(self) -> int:
        h = self.layout.menu_pad
        for it in self.items:
            h += self.layout.menu_sep if it.startswith("---") else self.layout.menu_item
        return h

    def item_center(self, x: int, y: int, index: int) -> tuple[int, int]:
        iy = y + 3
        for i, it in enumerate(self.items):
            h = self.layout.menu_sep if it.startswith("---") else self.layout.menu_item
            if i == index:
                return (x + 16, iy + h // 2)
            iy += h
        raise AssertionError(f"menu has no item {index}")


def _array(src: str, name: str) -> list[str]:
    m = _need(rf'const char \*const {name}\[(\d+)\]\s*=\s*\{{(.*?)\}};',
              src, FILES_SRC, name, re.S)
    labels = [s.encode().decode("unicode_escape")
              for s in re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(2))]
    declared = int(m.group(1))
    if len(labels) != declared:
        raise AssertionError(
            f"{name}: declared [{declared}] but {len(labels)} initialisers")
    return labels


def menus(layout: Layout) -> dict[int, Menu]:
    """Map desktop context-menu popup id -> Menu, read from files/main.c."""
    src = FILES_SRC.read_text(encoding="utf-8", errors="replace")
    sites = re.findall(
        r"ui_menu_popup\(&ui,\s*(\d+),\s*d_ctx_x,\s*d_ctx_y,\s*(\d+),\s*(\w+),",
        src)
    if not sites:
        raise AssertionError("no desktop ui_menu_popup call sites found")
    out: dict[int, Menu] = {}
    for pid, width, array in sites:
        out[int(pid)] = Menu(_array(src, array), int(width), layout)
    return out


# ---------------------------------------------------------------------------
# Screen helpers
# ---------------------------------------------------------------------------
def _bytes(img: Image.Image, rect: tuple[int, int, int, int]) -> bytes:
    x, y, w, h = rect
    return img.crop((x, y, x + w, y + h)).tobytes()


def majority(img: Image.Image, rect: tuple[int, int, int, int]) -> tuple[int, int, int]:
    raw = _bytes(img, rect)
    counts = Counter(raw[i:i + 3] for i in range(0, len(raw), 3))
    rgb = counts.most_common(1)[0][0]
    return (rgb[0], rgb[1], rgb[2])


def count_off(img: Image.Image, rect: tuple[int, int, int, int],
              rgb: tuple[int, int, int], tol: int = 16) -> int:
    raw = _bytes(img, rect)
    n = 0
    for i in range(0, len(raw), 3):
        if (abs(raw[i] - rgb[0]) > tol or abs(raw[i + 1] - rgb[1]) > tol
                or abs(raw[i + 2] - rgb[2]) > tol):
            n += 1
    return n


def blank_fraction(img: Image.Image, rect: tuple[int, int, int, int]) -> float:
    """How much of a region is one single colour (i.e. bare wallpaper)."""
    raw = _bytes(img, rect)
    counts = Counter(raw[i:i + 3] for i in range(0, len(raw), 3))
    return counts.most_common(1)[0][1] / (rect[2] * rect[3])


def differs(a: Image.Image, b: Image.Image, rect: tuple[int, int, int, int],
            tol: int = 16) -> int:
    pa = _bytes(a, rect)
    pb = _bytes(b, rect)
    n = 0
    for i in range(0, min(len(pa), len(pb)), 3):
        if (abs(pa[i] - pb[i]) > tol or abs(pa[i + 1] - pb[i + 1]) > tol
                or abs(pa[i + 2] - pb[i + 2]) > tol):
            n += 1
    return n


# ---------------------------------------------------------------------------
# QEMU session
# ---------------------------------------------------------------------------
def free_port() -> int:
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


class Monitor:
    """HMP client with a tracked pointer position.

    ``move_to`` zeroes first (the guest clamps at 0, so a long negative burst
    parks the pointer in the corner) which makes absolute placement reliable.
    ``push_to`` moves relative without zeroing, which is what a drag needs.
    """

    def __init__(self, port: int):
        for _ in range(60):
            try:
                self.sock = socket.create_connection(("127.0.0.1", port), timeout=5)
                break
            except OSError:
                time.sleep(0.2)
        else:
            raise RuntimeError("QEMU monitor did not accept a connection")
        self.sock.settimeout(0.3)
        time.sleep(0.25)
        self._drain()
        self.x = 0
        self.y = 0

    def _drain(self) -> None:
        try:
            while self.sock.recv(65536):
                pass
        except Exception:
            pass

    def cmd(self, line: str, settle: float = 0.12) -> None:
        self.sock.sendall((line + "\n").encode())
        time.sleep(settle)
        self._drain()

    def _rel(self, dx: int, dy: int) -> None:
        if dx or dy:
            self.cmd(f"mouse_move {dx} {dy}", settle=0.02)

    def move_to(self, x: int, y: int, chunk: int = 60) -> None:
        for _ in range(40):
            self._rel(-chunk, -chunk)
        self.x, self.y = 0, 0
        self.push_to(x, y, chunk)

    def push_to(self, x: int, y: int, chunk: int = 60) -> None:
        dx, dy = x - self.x, y - self.y
        while dx or dy:
            sx = max(-chunk, min(chunk, dx))
            sy = max(-chunk, min(chunk, dy))
            self._rel(sx, sy)
            dx -= sx
            dy -= sy
        self.x, self.y = x, y
        time.sleep(0.04)

    def press(self, right: bool = False) -> None:
        self.cmd(f"mouse_button {2 if right else 1}", settle=0.05)
        time.sleep(0.05)

    def release(self) -> None:
        self.cmd("mouse_button 0", settle=0.05)
        time.sleep(0.05)

    def click(self, x: int, y: int, right: bool = False, settle: float = 0.25) -> None:
        self.move_to(x, y)
        self.press(right)
        self.release()
        time.sleep(settle)

    def drag(self, src: tuple[int, int], dst: tuple[int, int], steps: int = 6) -> None:
        self.move_to(*src)
        self.press()
        time.sleep(0.12)
        for i in range(1, steps + 1):
            self.push_to(src[0] + (dst[0] - src[0]) * i // steps,
                         src[1] + (dst[1] - src[1]) * i // steps)
            time.sleep(0.05)
        time.sleep(0.12)
        self.release()
        time.sleep(0.4)

    def key(self, name: str, gap: float = 0.03) -> None:
        self.cmd("sendkey " + name, settle=gap)

    def type(self, text: str, gap: float = 0.03) -> None:
        for ch in text:
            if ch.isalpha() and ch.isupper():
                self.key("shift-" + ch.lower(), gap)
            elif ch.isdigit() or ch.isalpha():
                self.key(ch.lower(), gap)
            elif ch in KEYMAP:
                self.key(KEYMAP[ch], gap)
            else:
                raise ValueError(f"unmapped character {ch!r}")
            time.sleep(gap)

    def shot(self, path: Path, settle: float = 0.45,
             keep: bool = True) -> Image.Image:
        path.parent.mkdir(parents=True, exist_ok=True)
        ppm = path.with_suffix(".ppm")
        self.cmd(f'screendump "{ppm.as_posix()}"', settle=settle)
        if not ppm.exists():
            raise RuntimeError("screendump produced no file")
        with Image.open(ppm) as im:
            out = im.convert("RGB")
        out.load()
        if keep:
            out.save(path)                # keep the frame for failure triage
        ppm.unlink(missing_ok=True)
        return out


class Session:
    def __init__(self, disk: Path, log: Path, shots: Path, name: str):
        self.log = log
        self.shots = shots
        self.port = free_port()
        self.shot_n = 0
        self.proc = subprocess.Popen([
            QEMU, "-name", name,
            "-drive", f"file={IMAGE},if=floppy,format=raw,readonly=on",
            "-drive", f"file={disk},if=ide,format=raw",
            "-boot", "a", "-m", "128", "-vga", "std",
            "-display", "none",
            "-monitor", f"tcp:127.0.0.1:{self.port},server,nowait",
            "-serial", f"file:{log}", "-rtc", "base=localtime",
        ], stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        self.mon = Monitor(self.port)
        deadline = time.time() + 40.0
        while time.time() < deadline:
            if log.exists() and log.stat().st_size > 500:
                break
            time.sleep(0.25)
        time.sleep(4.5)

    def __enter__(self) -> "Session":
        return self

    def __exit__(self, *exc) -> None:
        try:
            self.mon.cmd("quit", settle=0.3)
        except Exception:
            pass
        try:
            self.proc.wait(timeout=5)
        except Exception:
            self.proc.kill()

    def shot(self, label: str) -> Image.Image:
        self.shot_n += 1
        return self.mon.shot(self.shots / f"{self.shot_n:02d}-{label}.png")

    def peek(self) -> Image.Image:
        """Screendump without keeping a file - for polling."""
        return self.mon.shot(self.shots / "_peek.png", keep=False)


# ---------------------------------------------------------------------------
# Checks
# ---------------------------------------------------------------------------
# A horizontal strip near the top of the canvas: the desktop canvas owns row 0
# and no window can be opened above y=60, so this is always bare wallpaper.
WALLPAPER_STRIP = (300, 8, 600, 24)

# The inline Save-As / Open card drawn by Paint's draw_prompt_overlay().
PROMPT_RECT = (290, 220, 360, 95)


def wallpaper(img: Image.Image) -> tuple[int, int, int]:
    """Flat backdrop colour, proven uniform so a covering window cannot fool it."""
    x, y, w, h = WALLPAPER_STRIP
    raw = _bytes(img, WALLPAPER_STRIP)
    counts = Counter(raw[i:i + 3] for i in range(0, len(raw), 3))
    rgb, n = counts.most_common(1)[0]
    if n < (w * h) * 98 // 100:
        raise AssertionError(
            "wallpaper sample is not uniform - something is drawn over the top"
            f" of the desktop at {WALLPAPER_STRIP}")
    return (rgb[0], rgb[1], rgb[2])


class Desktop:
    def __init__(self, mon: Monitor, layout: Layout, shot_h: int, taskbar_h: int):
        self.mon = mon
        self.layout = layout
        self.canvas_w = 1024          # VBE smoke resolution
        self.canvas_h = shot_h - taskbar_h
        self.menus = menus(layout)

    def bg(self, img: Image.Image):
        return wallpaper(img)

    def has_icon(self, img: Image.Image, col: int, row: int) -> bool:
        # tol is tight on purpose: the Terminal glyph (0x1C2430) is only ~15
        # levels away from the midnight wallpaper, so a loose tolerance would
        # make an icon look like empty background.
        band = self.layout.glyph_band(col, row)
        return count_off(img, band, self.bg(img), tol=8) > 80

    def require_clear(self, img: Image.Image, what: str) -> None:
        """Assert no window is left over the middle of the desktop."""
        rect = (200, 100, 620, 340)
        frac = blank_fraction(img, rect)
        if frac < 0.97:
            raise AssertionError(
                f"{what}: desktop centre is not bare wallpaper"
                f" ({frac:.1%} uniform) - a window is still open")

    def expect(self, img: Image.Image, present: dict[tuple[int, int], str],
               absent: list[tuple[int, int]]) -> None:
        for (col, row), why in present.items():
            if not self.has_icon(img, col, row):
                raise AssertionError(f"expected an icon at cell ({col},{row}) [{why}]")
        for (col, row) in absent:
            if self.has_icon(img, col, row):
                raise AssertionError(f"expected cell ({col},{row}) to be empty")

    def open_menu(self, x: int, y: int, popup_id: int) -> Menu:
        menu = self.menus[popup_id]
        if x + menu.width > self.canvas_w - 4 or y + menu.height() > self.canvas_h:
            raise AssertionError(
                f"click point ({x},{y}) would make popup {popup_id} get clamped;"
                " pick a point that does not")
        self.mon.click(x, y, right=True, settle=0.5)
        return menu

    def click_menu_item(self, x: int, y: int, menu: Menu, index: int) -> None:
        ix, iy = menu.item_center(x, y, index)
        self.mon.click(ix, iy, settle=0.4)

    def modal_rect(self, has_line2: bool) -> tuple[int, int, int, int]:
        """ui_modal_confirm geometry (mw=344, mh=122/106, no clamping here)."""
        mw = min(344, self.canvas_w - 24)
        mh = 122 if has_line2 else 106
        return ((self.canvas_w - mw) // 2, (self.canvas_h - mh) // 2, mw, mh)

    def modal_button(self, has_line2: bool, which: str) -> tuple[int, int]:
        mx, my, mw, mh = self.modal_rect(has_line2)
        by = my + mh - 34
        bx = mx + mw - (176 if which == "ok" else 90)
        return (bx + 39, by + 12)


def check_default_layout(desk: Desktop, sess: Session) -> Image.Image:
    step("default desktop layout (console still open: column 0 and column 9 only)")
    img = sess.shot("default-layout")
    present = {(0, r): "system icon" for r in range(desk.layout.sys_count)}
    # the boot console window occupies the middle, so probe only cells it
    # cannot reach: column 0, column 9 and the last row
    absent = [(0, 7), (9, 0), (9, 1), (9, 2)]
    desk.expect(img, present, absent)
    return img


def check_theme_persist(desk: Desktop, sess: Session, mon: Monitor) -> tuple[int, int, int]:
    step("theme change through the shell")
    before = desk.bg(sess.shot("theme-before"))
    mon.type("theme midnight\n")
    time.sleep(1.5)
    after_img = sess.shot("theme-after")
    after = desk.bg(after_img)
    if after == before:
        raise AssertionError(
            f"wallpaper did not change ({before} -> {after}) after 'theme midnight'")
    # the desktop should keep every icon where it was
    desk.expect(after_img,
                {(0, r): "system icon after theme change" for r in range(desk.layout.sys_count)},
                [])
    return after


def check_paint(desk: Desktop, sess: Session, mon: Monitor) -> None:
    step("Paint launch")
    before_launch = sess.shot("before-paint")
    mon.type("paint\n")
    time.sleep(3.0)
    opened = sess.shot("paint-open")
    if differs(before_launch, opened, (150, 90, 700, 500)) < 20000:
        raise AssertionError("Paint window did not appear after 'paint'")

    step("Paint Save-As prompt opens and cancels")
    before = sess.peek()
    mon.key("a")
    time.sleep(0.8)
    with_prompt = sess.shot("paint-prompt")
    if differs(before, with_prompt, PROMPT_RECT) < 500:
        raise AssertionError("Save-As prompt overlay did not appear")
    mon.key("esc")
    time.sleep(0.8)
    if differs(before, sess.peek(), PROMPT_RECT) > 200:
        raise AssertionError("Save-As prompt did not close on Esc")

    step("Paint saves D:/DESKTOP/ART.PPM (600x420 P6 = ~756 KB on FAT32)")
    mon.key("a")
    time.sleep(0.8)
    for _ in range(45):                       # the box is pre-filled with the path
        mon.key("backspace", gap=0.05)
        time.sleep(0.03)
    time.sleep(0.6)
    mon.type("D:/DESKTOP/ART.PPM")
    time.sleep(0.8)
    typed = sess.shot("paint-saved-as-typed")
    mon.key("ret")
    # the writer blocks the whole app, so poll for the overlay to go away
    deadline = time.time() + 120
    while time.time() < deadline:
        time.sleep(2.0)
        if differs(typed, sess.peek(), PROMPT_RECT) > 2000:
            sess.shot("paint-saved")
            break
    else:
        raise AssertionError(
            "Paint never finished saving D:/DESKTOP/ART.PPM (overlay still up)")
    mon.key("q")                              # quit Paint, hand focus back to the shell
    time.sleep(2.0)


def check_desktop_menus(desk: Desktop, sess: Session, mon: Monitor) -> None:
    step("close the console window so the desktop is unobstructed")
    mon.type("close\n")
    time.sleep(1.5)
    clean = sess.shot("desktop-clean")
    desk.require_clear(clean, "after closing the console")
    # now the whole desktop is ours - check the D:/DESKTOP entry as well.
    # Cells far from the first free slot are safe to require empty even though
    # the ART.PPM written by the Paint check may have landed in one.
    desk.expect(clean,
                {**{(0, r): "system icon" for r in range(desk.layout.sys_count)},
                 (1, 0): "WELCOME.TXT from the seeded D:/DESKTOP"},
                [(0, 7), (5, 5), (6, 6), (9, 2)])

    step("system icon context menu -> Properties")
    x, y = desk.layout.cell_center(0, 0)
    menu = desk.open_menu(x, y, 612)
    opened = sess.shot("sys-ctx-menu")
    if differs(clean, opened, (x, y, menu.width, menu.height())) < 200:
        raise AssertionError("system context menu did not render")
    props = menu.items.index("Properties...")
    desk.click_menu_item(x, y, menu, props)
    dialog = sess.shot("sys-properties")
    mx, my, mw, mh = desk.modal_rect(True)
    if majority(dialog, (mx + 20, my + 40, mw - 40, 20)) == desk.bg(dialog):
        raise AssertionError("system Properties dialog card is missing")
    desk.mon.click(*desk.modal_button(True, "close"), settle=0.5)
    if majority(sess.shot("sys-properties-closed"),
                (mx + 20, my + 40, mw - 40, 20)) != desk.bg(clean):
        raise AssertionError("system Properties dialog did not close")

    step("file icon context menu -> Properties")
    x, y = desk.layout.cell_center(1, 0)      # WELCOME.TXT
    menu = desk.open_menu(x, y, 611)
    sess.shot("file-ctx-menu")
    props = menu.items.index("Properties...")
    desk.click_menu_item(x, y, menu, props)
    dialog = sess.shot("file-properties")
    if majority(dialog, (mx + 20, my + 40, mw - 40, 20)) == desk.bg(dialog):
        raise AssertionError("file Properties dialog card is missing")
    desk.mon.click(*desk.modal_button(True, "close"), settle=0.5)


def check_drag(desk: Desktop, sess: Session) -> None:
    step("drag the Paint icon from cell (0,4) to (0,7)")
    src = desk.layout.cell_center(0, 4)
    dst = desk.layout.cell_center(0, 7)
    mon = sess.mon
    mon.drag(src, dst)
    mon.click(desk.canvas_w // 3, desk.canvas_h // 2, settle=0.5)   # drop the selection
    img = sess.shot("after-drag")
    desk.expect(img, {(0, 7): "Paint after drag"}, [(0, 4)])
    return img


def check_reboot(desk: Desktop, sess: Session, theme_bg) -> None:
    step("cold reboot: layout and theme must come back")
    img = sess.shot("reboot")
    if desk.bg(img) != theme_bg:
        raise AssertionError(
            f"theme was not restored: wallpaper {desk.bg(img)} != {theme_bg}")
    desk.expect(img, {(0, 7): "Paint still at (0,7)"}, [(0, 4)])


# ---------------------------------------------------------------------------
def main() -> int:
    if not IMAGE.exists():
        raise SystemExit("missing MiniOS-C.img - run: python c/build_c.py")
    if IMAGE.stat().st_size != 1474560:
        raise SystemExit(f"bad image size {IMAGE.stat().st_size}")

    layout = Layout()
    taskbar_h = int(_need(r"#define TASKBAR_H\s+\(UI_HI \? (\d+) :",
                          GUI_SRC.read_text(encoding="utf-8", errors="replace"),
                          GUI_SRC, "TASKBAR_H").group(1))

    work = Path(tempfile.mkdtemp(prefix="minios-gui-"))
    shots = work / "shots"
    disk = work / "fat32_hd.img"
    create_seeded_fat32_disk(disk)
    step(f"workdir {work}")

    theme_bg = None
    try:
        with Session(disk, work / "serial-1.log", shots, "MiniOS-gui-1") as sess:
            desk = Desktop(sess.mon, layout, 768, taskbar_h)
            check_default_layout(desk, sess)
            theme_bg = check_theme_persist(desk, sess, sess.mon)
            check_paint(desk, sess, sess.mon)
            check_desktop_menus(desk, sess, sess.mon)
            check_drag(desk, sess)

        # the save must have reached the FAT32 volume
        raw = disk.read_bytes()
        if DIRENT_ART not in raw:
            raise AssertionError("PAINT.MEX did not create D:/DESKTOP/ART.PPM")
        step("D:/DESKTOP/ART.PPM present on the volume")
        if DIRENT_LAYOUT not in raw:
            raise AssertionError("LAYOUT.CFG was never written by the desktop")
        step("D:/DESKTOP/LAYOUT.CFG present on the volume")

        with Session(disk, work / "serial-2.log", shots, "MiniOS-gui-2") as sess:
            desk = Desktop(sess.mon, layout, 768, taskbar_h)
            check_reboot(desk, sess, theme_bg)
    except AssertionError as exc:
        print(f"[FAIL] {exc}")
        print(f"[FAIL] screenshots kept in {shots}")
        return 1

    print("GUI PASS: desktop layout, context menus, Properties dialogs, "
          "theme + icon-layout persistence, Paint save to D:/DESKTOP")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
