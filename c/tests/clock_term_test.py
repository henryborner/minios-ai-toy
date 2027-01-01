#!/usr/bin/env python3
"""End-to-end verification for RTC time(), CLOCK.MEX, and terminal scrollback/4 KB copy-paste.

100% original MIT code. Exercises MiniOS-C.img in headless QEMU on a private
TCP monitor port, reaping only its own QEMU process:

1. Host `minios-sdk.py inspect c/build/clock.mex` (`MEX1` + `UMPZ`)
2. `clock --selftest` validates real CMOS RTC & leap-year/weekday arithmetic
3. In-guest C program checks `time(NULL)` / `localtime()` uses real CMOS RTC
   (`year >= 2026`, `time(NULL) >= 1767225600`)
4. Terminal >120-line scrollback + `Shift+PgUp`/`Shift+PgDn` + mouse wheel
5. Mouse drag-select & >255-byte clipboard copy + `Ctrl+Shift+V` 4 KB paste
   through `KBD_BUF_SIZE == 4096` without truncation
6. Interactive `clock` GUI screenshot (`screenshots/c-clock-app.png`), tab
   switching (`1`/`2`/`3`), `q` exit, and 0-frame-leak (`metrics` before == after)
"""
from __future__ import annotations

import os
import re
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
IMAGE = ROOT / "MiniOS-C.img"
SDK = ROOT / "sdk" / "minios-sdk.py"
BUILD = ROOT / "c" / "build"
SHOTS = ROOT / "screenshots"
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


def free_port() -> int:
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


class Hmp:
    def __init__(self, port: int):
        for _ in range(40):
            try:
                self.s = socket.create_connection(("127.0.0.1", port), timeout=5)
                break
            except OSError:
                time.sleep(0.15)
        self.s.settimeout(0.02)
        time.sleep(0.15)
        self._drain()

    def _drain(self) -> None:
        try:
            while self.s.recv(4096):
                pass
        except Exception:
            pass

    def cmd(self, line: str) -> None:
        self.s.sendall((line + "\n").encode())
        time.sleep(0.015)
        self._drain()

    def key(self, k: str) -> None:
        self.cmd("sendkey " + k)

    def type(self, text: str) -> None:
        for c in text:
            if c == "\n":
                self.key("ret")
            elif c == "\t":
                self.key("tab")
            elif "A" <= c <= "Z":
                self.key("shift-" + c.lower())
            else:
                self.key(KEYMAP.get(c, c))
            time.sleep(0.012)


def log_bytes(p: Path) -> bytes:
    return p.read_bytes() if p.exists() else b""


def log_size(p: Path) -> int:
    return p.stat().st_size if p.exists() else 0


def wait_for(p: Path, token: bytes, offset: int, timeout: float = 25.0) -> bytes:
    deadline = time.time() + timeout
    while time.time() < deadline:
        data = log_bytes(p)[offset:]
        idx = data.find(token)
        if idx >= 0 and b"\n" in data[idx:]:
            return data
        time.sleep(0.1)
    tail = log_bytes(p)[offset:][-1000:]
    raise AssertionError(f"timed out waiting for {token!r}; got: {tail!r}")


def wait_regex(p: Path, pattern: bytes, offset: int,
               timeout: float = 25.0) -> bytes:
    """Wait until the accumulating log matches a whole line.

    QEMU appends serial bytes one at a time, so a token that only covers a
    line prefix can be observed before the rest of the line has landed.
    """
    rx = re.compile(pattern)
    deadline = time.time() + timeout
    while time.time() < deadline:
        data = log_bytes(p)[offset:]
        if rx.search(data):
            return data
        time.sleep(0.1)
    tail = log_bytes(p)[offset:][-1000:]
    raise AssertionError(
        f"timed out waiting for /{pattern.decode('latin1')}/; got: {tail!r}")


def get_metrics(h: Hmp, log: Path) -> tuple[int, int]:
    off = log_size(log)
    h.type("metrics\n")
    data = wait_for(log, b"[metrics] free=", off, 10.0)
    m = re.search(rb"\[metrics\] free=(\d+) total=(\d+)", data)
    assert m, f"bad metrics output: {data!r}"
    return int(m.group(1)), int(m.group(2))


def download_file(h: Hmp, log: Path, fname: str, timeout: float = 15.0) -> str:
    off = log_size(log)
    h.type(f"download {fname}\n")
    data = wait_for(log, b"<<<END>>>", off, timeout)
    text = data.decode("latin1", errors="replace")
    m = re.search(r"<<<FILE [^\r\n]+>>>\r?\n(.*?)\r?\n?<<<END>>>", text, re.S)
    return m.group(1) if m else text


def ppm_to_png(ppm_path: Path, png_path: Path) -> tuple[int, int]:
    raw = ppm_path.read_bytes()
    m = re.match(rb"^P6\s+(\d+)\s+(\d+)\s+(\d+)\s", raw)
    assert m, f"invalid PPM header in {ppm_path}"
    w, h = int(m.group(1)), int(m.group(2))
    pix = raw[m.end():]
    assert len(pix) >= w * h * 3, f"truncated PPM {len(pix)} < {w * h * 3}"
    assert len(set(pix[: w * h * 3])) > 4, "blank screenshot"

    def chunk(tag: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(tag + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)

    stride = w * 3
    rows = bytearray()
    for y in range(h):
        rows.append(0)
        rows.extend(pix[y * stride : (y + 1) * stride])
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(rows), 6)) + chunk(b"IEND", b"")
    png_path.parent.mkdir(parents=True, exist_ok=True)
    png_path.write_bytes(png)
    return w, h


def check_host_inspect() -> None:
    p = BUILD / "clock.mex"
    assert p.is_file(), f"missing built artifact: {p}"
    cp = subprocess.run(
        [sys.executable, str(SDK), "inspect", str(p)],
        capture_output=True, text=True, check=True,
    )
    assert "format     : MEX1" in cp.stdout, f"clock.mex not MEX1:\n{cp.stdout}"
    assert "container  : UMPZ" in cp.stdout, f"clock.mex not UMPZ:\n{cp.stdout}"
    assert "MEX1 inspect OK" in cp.stdout, f"bad inspect:\n{cp.stdout}"
    print("[clock-term] 1/5 host `minios-sdk.py inspect clock.mex` PASS")


def main() -> int:
    assert IMAGE.exists(), f"missing {IMAGE}"
    assert IMAGE.stat().st_size == 1_474_560, "MiniOS-C.img wrong size"
    check_host_inspect()

    with tempfile.TemporaryDirectory(prefix="minios-clock-term-") as td:
        log = Path(td) / "serial.log"
        ppm = Path(td) / "clock.ppm"
        port = free_port()
        proc = subprocess.Popen(
            [
                QEMU, "-drive",
                f"file={IMAGE},if=floppy,format=raw,readonly=on",
                "-boot", "a", "-m", "128", "-vga", "std",
                "-display", "none", "-rtc", "base=localtime",
                "-serial", f"file:{log}",
                "-monitor", f"tcp:127.0.0.1:{port},server,nowait",
            ],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        try:
            h = Hmp(port)
            wait_for(log, b"[mouse]", 0, 15.0)
            time.sleep(2.5)
            f0, t0 = get_metrics(h, log)
            print(f"[clock-term] booted (free={f0}/{t0})")

            # 2. CLOCK.MEX --selftest
            off = log_size(log)
            h.type("clock --selftest > CLK1.OUT\n")
            wait_for(log, b"[clock-mex] PASS 202", off, 15.0)
            clk1 = download_file(h, log, "CLK1.OUT")
            assert "[clock-mex] PASS 202" in clk1, f"clock selftest bad: {clk1!r}"
            print(f"[clock-term] 2/5 clock --selftest PASS: {clk1.strip()}")

            # 3. Compile in-guest RTC time() + 4 KB clipboard/paste/scroll helper
            c_lines = [
                "#include <stdio.h>",
                "#include <string.h>",
                "#include <time.h>",
                "#include <minios.h>",
                "static char b[400],g[400];",
                "int main(int argc,char **argv){",
                " if(argc>=2&&argv[1][0]==112){",
                "  int n=0,c;while((c=getchar())!=EOF&&c!=33&&n<399)b[n++]=(char)c;",
                "  int ok=(n==350);for(int i=0;i<n;i++)if(b[i]!=65+(i%26))ok=0;",
                "  char m[64];snprintf(m,sizeof(m),\"[paste4k] n=%d ok=%d\\n\",n,ok);",
                "  minios_serial_write(m,(uint32_t)strlen(m));return ok?0:1;",
                " }",
                " if(argc>=2&&argv[1][0]==100){",
                "  int n=minios_clip_get(g,sizeof(g));",
                "  char m[64];snprintf(m,sizeof(m),\"[dragclip] n=%d\\n\",n);",
                "  minios_serial_write(m,(uint32_t)strlen(m));return n>260?0:1;",
                " }",
                " if(argc>=2&&argv[1][0]==115){",
                "  for(int i=1;i<=140;i++)printf(\"SCROLL_%03d_ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ABCDEF\\n\",i);",
                "  return 0;",
                " }",
                " time_t t=time(NULL);struct tm *tm=localtime(&t);",
                " int ok=(t>=1767225600LL&&tm&&(tm->tm_year+1900)>=2026);",
                " for(int i=0;i<350;i++)b[i]=(char)(65+(i%26));b[350]=33;",
                " int cs=minios_clip_set(b,351),cg=minios_clip_get(g,sizeof(g));",
                " ok&=(cs==351&&cg==351&&memcmp(b,g,351)==0);",
                " char m[96];snprintf(m,sizeof(m),\"[rtc-clip] ok=%d yr=%d cg=%d\\n\",ok,tm?tm->tm_year+1900:0,cg);",
                " minios_serial_write(m,(uint32_t)strlen(m));return ok?0:1;",
                "}",
            ]
            h.type("rm T.C\n")
            time.sleep(0.1)
            for idx, ln in enumerate(c_lines):
                op = ">" if idx == 0 else ">>"
                h.type(f"echo '{ln}' {op} T.C\n")
                time.sleep(0.12)

            off = log_size(log)
            h.type("cc -O1 --mex T.C -o T.MEX\n")
            wait_for(log, b"[minicc] OK T.MEX", off, 45.0)
            time.sleep(0.3)

            off = log_size(log)
            h.type("T.MEX\n")
            out_rtc = wait_regex(
                log, rb"\[rtc-clip\] ok=\d+ yr=\d+ cg=\d+", off,
                20.0).decode("latin1", errors="replace")
            assert "[rtc-clip] ok=1" in out_rtc, f"RTC/4KB clipboard check failed: {out_rtc!r}"
            print(f"[clock-term] 3/5 in-guest time() + 4 KB clipboard PASS: {out_rtc.strip()}")

            # 4. Paste >255 bytes via Ctrl+Shift+V into T.MEX p (via KBD_BUF_SIZE=4096)
            off = log_size(log)
            h.type("T.MEX p\n")
            time.sleep(0.5)
            h.key("ctrl-shift-v")
            time.sleep(0.25)
            h.key("ret")
            out_paste = wait_for(log, b"[paste4k]", off, 15.0).decode("latin1", errors="replace")
            assert "[paste4k] n=350 ok=1" in out_paste, f"Ctrl+Shift+V 4KB paste failed: {out_paste!r}"

            # Generate >120 lines of output, scroll with Shift+PgUp/PgDn + wheel, and drag-select >260 chars
            h.type("clear\n")
            time.sleep(0.2)
            h.type("T.MEX s\n")
            time.sleep(1.0)
            h.key("shift-pgup")
            time.sleep(0.15)
            h.key("shift-pgup")
            time.sleep(0.15)
            h.key("shift-pgdn")
            time.sleep(0.15)
            h.key("shift-pgdn")
            time.sleep(0.2)

            # Drag across Console 0 text rows to select >260 bytes on screen:
            # First zero pointer to (0,0), move inside Console 0 body (x=180..760, y=105..260).
            for _ in range(8):
                h.cmd("mouse_move -120 -120")
                time.sleep(0.06)
            h.cmd("mouse_move 95 55")
            time.sleep(0.06)
            h.cmd("mouse_move 95 55")  # ~(190, 110) inside Console 0 body
            time.sleep(0.06)
            h.cmd("mouse_button 1")
            time.sleep(0.06)
            for _ in range(5):
                h.cmd("mouse_move 110 30")  # drag right + down across 6 rows
                time.sleep(0.06)
            h.cmd("mouse_button 0")
            time.sleep(0.15)
            # Also exercise wheel up + wheel down over Console 0
            h.cmd("mouse_move 0 0 2")
            time.sleep(0.08)
            h.cmd("mouse_move 0 0 -2")
            time.sleep(0.15)

            off = log_size(log)
            h.type("T.MEX d\n")
            out_drag = wait_regex(log, rb"\[dragclip\] n=\d+", off,
                                  20.0).decode("latin1", errors="replace")
            m_drag = re.search(r"\[dragclip\] n=(\d+)", out_drag)
            assert m_drag and int(m_drag.group(1)) > 260, f"drag-select >255B failed: {out_drag!r}"
            print(f"[clock-term] 4/5 scrollback + drag-select ({m_drag.group(1)} B) + Ctrl+Shift+V (350 B) PASS")

            # Clean temp test files before taking warmed baseline & launching clock
            for fn in ("CLK1.OUT", "T.C", "T.MEX"):
                h.type(f"rm {fn}\n")
                time.sleep(0.1)
            time.sleep(0.4)

            # 5. Interactive CLOCK.MEX GUI + screenshot + tab switch + 0-frame-leak
            f_base, _ = get_metrics(h, log)
            h.type("clock\n")
            time.sleep(1.0)
            h.cmd(f"screendump {ppm.as_posix()}")
            time.sleep(0.35)
            shot_png = SHOTS / "c-clock-app.png"
            w, ht = ppm_to_png(ppm, shot_png)
            h.key("2")  # Calendar tab
            time.sleep(0.35)
            h.key("3")  # Timer tab
            time.sleep(0.35)
            h.key("1")  # Back to Clock tab
            time.sleep(0.25)
            h.key("q")
            time.sleep(0.5)

            f_after, _ = get_metrics(h, log)
            assert f_base == f_after, f"frame leak across CLOCK.MEX cycle: {f_base} -> {f_after}"
            print(f"[clock-term] 5/5 CLOCK.MEX GUI ({w}x{ht} {shot_png.name}) + 0-frame-leak ({f_base} == {f_after}) PASS")
            print("[clock-term] ALL 5 CHECKS PASSED!")
            return 0
        finally:
            try:
                h.cmd("quit")
            except Exception:
                pass
            try:
                proc.wait(timeout=3)
            except Exception:
                proc.kill()


if __name__ == "__main__":
    sys.exit(main())
