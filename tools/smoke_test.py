#!/usr/bin/env python3
"""MiniOS smoke test: boot both video modes and exercise basic commands.

The long-term 0-frame-leak assertion needs a guest metrics channel; this
version verifies boot, command injection, and non-blank screenshots.
"""
import os
import re
import shutil
import socket
import subprocess
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
IMAGE = ROOT / "MiniOS-C.img"
QEMU = os.environ.get(
    "MINIOS_QEMU",
    r"C:\msys64\ucrt64\bin\qemu-system-i386.exe" if os.name == "nt"
    else "qemu-system-i386",
)
KEYMAP = {
    " ": "spc", "\n": "ret", "\t": "tab", "-": "minus", ".": "dot",
    "/": "slash", "=": "equal", "*": "shift-8", "(": "shift-9",
    ")": "shift-0", "+": "shift-equal", ":": "shift-semicolon",
    "_": "shift-minus", ",": "comma", ";": "semicolon",
    "'": "apostrophe", "\\": "backslash", "[": "bracket_left",
    "]": "bracket_right", "<": "shift-comma", ">": "shift-dot",
    '"': "shift-apostrophe", "{": "shift-bracket_left",
    "}": "shift-bracket_right", "!": "shift-1", "@": "shift-2",
    "#": "shift-3", "$": "shift-4", "%": "shift-5", "^": "shift-6",
    "&": "shift-7", "|": "shift-backslash", "?": "shift-slash",
    "~": "shift-grave_accent",
}


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


class Hmp:
    def __init__(self, port):
        for _ in range(40):
            try:
                self.s = socket.create_connection(("127.0.0.1", port), timeout=5)
                break
            except OSError:
                time.sleep(0.15)
        self.s.settimeout(0.2)
        time.sleep(0.2)
        self._drain()

    def _drain(self):
        try:
            while self.s.recv(4096):
                pass
        except Exception:
            pass

    def cmd(self, line):
        self.s.sendall((line + "\n").encode())
        time.sleep(0.03)
        self._drain()

    def key(self, k):
        self.cmd("sendkey " + k)

    def type(self, text):
        for c in text:
            if c == "\n":
                self.key("ret")
            elif "A" <= c <= "Z":
                self.key("shift-" + c.lower())
            else:
                self.key(KEYMAP.get(c, c))
            time.sleep(0.02)


def image_nonblank(path):
    data = Path(path).read_bytes()
    m = re.match(rb"^P6\s+(\d+)\s+(\d+)\s+(\d+)\s", data)
    if not m:
        return False
    w, h = int(m.group(1)), int(m.group(2))
    pix = data[m.end():]
    if len(pix) < w * h * 3:
        return False
    return len(set(pix[: w * h * 3])) > 2


def parse_metrics(log, offset=0):
    try:
        vals = re.findall(rb"\[metrics\] free=(\d+) total=(\d+)",
                          Path(log).read_bytes()[offset:])
        return vals[-1] if vals else None
    except Exception:
        return None


def boot(img, serial_log, display_name, extra_drives=None):
    port = free_port()
    mon = f"tcp:127.0.0.1:{port},server,nowait"
    cmd = [
        QEMU, "-name", display_name,
        "-drive", f"file={img},if=floppy,format=raw,readonly=on",
        "-boot", "a", "-m", "128", "-vga", "std",
        "-display", "none", "-monitor", mon,
        "-serial", f"file:{serial_log}", "-rtc", "base=localtime",
    ]
    for extra in extra_drives or []:
        cmd += ["-drive", f"file={extra},if=ide,format=raw"]
    p = subprocess.Popen(cmd, stdout=subprocess.DEVNULL,
                         stderr=subprocess.STDOUT)
    time.sleep(4.0)
    return p, Hmp(port)


def exercise(prefix, img, serial):
    shots_dir = ROOT / "screenshots"
    shots_dir.mkdir(parents=True, exist_ok=True)
    shot1 = shots_dir / f"smoke-{prefix}-boot.ppm"
    shot2 = shots_dir / f"smoke-{prefix}-cmd.ppm"
    p, h = boot(img, serial, "MiniOS-smoke-" + prefix)
    try:
        h.cmd(f"screendump {shot1.as_posix()}")
        time.sleep(0.3)
        if not image_nonblank(shot1):
            raise AssertionError("blank boot screen: " + prefix)
        h.type("calc 2**10\n")
        time.sleep(1.2)
        h.type("selftest\n")
        time.sleep(0.8)
        if b"[selftest] PASS" not in Path(serial).read_bytes():
            raise AssertionError("guest selftest failed: " + prefix)
        m1 = Path(serial).stat().st_size
        h.type("metrics\n")
        time.sleep(0.5)
        before = parse_metrics(serial, m1)
        h.type("calc 2**10\n")
        time.sleep(1.0)
        h.type("selftest\n")
        time.sleep(0.8)
        m2 = Path(serial).stat().st_size
        h.type("metrics\n")
        time.sleep(0.5)
        after = parse_metrics(serial, m2)
        if before is None or after is None:
            raise AssertionError("missing new metrics: " + prefix)
        if before != after:
            raise AssertionError("frame leak %s -> %s (%s)" % (before, after, prefix))
        h.cmd(f"screendump {shot2.as_posix()}")
        time.sleep(0.3)
        if not image_nonblank(shot2):
            raise AssertionError("blank command screen: " + prefix)
        if prefix == "640":
            shot3 = shots_dir / "smoke-vbe-canvas32.ppm"
            # Compact in-guest MicroPython check: exact 24-bit colors must
            # survive rgb32 -> canvas clear/blit32 -> 32bpp present.
            # Keep the command below the shell's LINE_MAX (256 bytes).
            one_line = (
                "py -c \"import minios,time;c=minios.Canvas('T');"
                "c.clear(minios.rgb32(12,24,48));"
                "b=bytes([1,2,3,0,4,5,6,0,7,8,9,0,10,11,12,0]);"
                "c.blit32(8,8,2,2,b);"
                "c.present();time.sleep_ms(20000)\"\n"
            )
            if len(one_line.rstrip("\n")) >= 250:
                raise AssertionError("32bpp smoke command exceeds shell LINE_MAX")
            h.type(one_line)
            time.sleep(10.0)
            h.cmd(f"screendump {shot3.as_posix()}")
            time.sleep(0.3)
            raw = shot3.read_bytes()
            m = re.match(rb"^P6\s+(\d+)\s+(\d+)\s+255\s", raw)
            if not m:
                raise AssertionError("invalid ppm header for " + str(shot3))
            pix = raw[m.end():]
            # blit32 stores little-endian u32 pixels: 0x00030201 -> (3,2,1).
            wanted = {bytes((3, 2, 1)), bytes((6, 5, 4)), bytes((9, 8, 7)),
                      bytes((12, 11, 10))}
            missing = set(wanted)
            bg = bytes((12, 24, 48))
            bg_count = 0
            for i in range(0, min(len(pix), 1024 * 768 * 3), 3):
                c3 = pix[i:i + 3]
                if c3 in missing:
                    missing.discard(c3)
                if c3 == bg:
                    bg_count += 1
            if missing:
                raise AssertionError(
                    "32bpp canvas lost exact colors: " + repr(sorted(missing)))
            if bg_count < 1000:
                raise AssertionError(
                    "32bpp canvas clear area missing (%d exact bg pixels)" % bg_count)
    finally:
        h.cmd("quit")
        try:
            p.wait(timeout=5)
        except Exception:
            p.kill()
    return shot1, shot2


def regression(img):
    serial = Path(tempfile.mkdtemp()) / "regress.log"
    p, h = boot(img, serial, "MiniOS-regress")
    try:
        h.type("regress\n")
        expected = [
            b"REGRESS SYNC_FAIL",
            b"REGRESS APPEND 0AB",
            b"REGRESS SEEKEND 3",
            b"REGRESS STATUSES 5 5",
        ]
        deadline = time.time() + 12
        data = b""
        while time.time() < deadline:
            data = serial.read_bytes() if serial.exists() else b""
            if all(x in data for x in expected):
                break
            time.sleep(0.25)
        for want in expected:
            if want not in data:
                raise AssertionError("regression missing: " + want.decode())
    finally:
        h.cmd("quit")
        try:
            p.wait(timeout=5)
        except Exception:
            p.kill()


def main():
    if not IMAGE.exists():
        raise SystemExit("missing MiniOS-C.img")
    if IMAGE.stat().st_size != 1474560:
        raise SystemExit("bad image size %d" % IMAGE.stat().st_size)
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        serial = td / "serial.log"
        # 640x480 / 1024x768 normal boot
        exercise("640", IMAGE, serial)
        regression(IMAGE)
        # force VGA fallback
        vga = td / "MiniOS-320.img"
        shutil.copyfile(IMAGE, vga)
        b = bytearray(vga.read_bytes())
        b[577 * 512 + 0x1FD] = 1
        vga.write_bytes(b)
        exercise("320", vga, td / "serial320.log")
    print("SMOKE PASS: VBE + forced 320x200 boot, command, screenshot and warmed 0-leak checks")


if __name__ == "__main__":
    main()
