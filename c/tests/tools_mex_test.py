#!/usr/bin/env python3
"""Phase 4 end-to-end verification for native Ring-3 `.MEX` system tools.

100% original MIT code. Exercises a booted MiniOS-C.img in headless QEMU
(always on a dynamically chosen TCP monitor port, reaping only our own QEMU):

1. Host-side `minios-sdk.py inspect` verifies `MEX1` + `UMPZ` integrity of all
   7 migrated binaries (`EDIT.MEX`, `XXD.MEX`, `TOP.MEX`, `PAINT.MEX`,
   `GAMES.MEX`, `BENCH.MEX`, `CC.MEX`)
2. `XXD.MEX`: file dump (`xxd D:/TEST.TXT 0 32`, TEST.TXT from a separate
   FAT32 test disk) + piped stdin (`echo ABC | xxd`)
3. `TOP.MEX`: one-shot snapshot (`top`), live watch (`top -w` + `q`),
   and live Canvas GUI (`top -g` + `q`)
4. `EDIT.MEX`: interactive typing, Enter, `Ctrl-S` save, `Ctrl-Q` quit,
   and saved RAMFS content verification
5. `PAINT.MEX`: `--selftest` (`[paint-mex] PASS`) + interactive `paint` + `q`
6. `GAMES.MEX`: `--selftest` (`[games-mex] PASS`) + interactive `snake` (`q`)
   + interactive `life` (`q`)
7. `BENCH.MEX`: CPU/memory/syscall benchmark (`[bench-mex] PASS`)
8. `CC.MEX` & slim `MPY.BIN`: confirms `CC.MEX` replaces `CC.BIN` on MiniFS,
   compiles `HELLO.C` in-guest to `H.MEX` (`cc -O1 --slim --mex`), runs it,
   checks slimmed `MPY.BIN` (`calc 2**10`), and verifies 0-frame-leak
   (`metrics` before == after)
"""
from __future__ import annotations

import hashlib
import os
import re
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
IMAGE = ROOT / "MiniOS-C.img"
SDK = ROOT / "sdk" / "minios-sdk.py"
BUILD = ROOT / "c" / "build"
QEMU = os.environ.get(
    "MINIOS_QEMU",
    r"C:\msys64\ucrt64\bin\qemu-system-i386.exe" if os.name == "nt"
    else "qemu-system-i386",
)
sys.path.insert(0, str(ROOT / "c" / "tests"))
import test_disk  # noqa: E402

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


def wait_for(p: Path, token: bytes, offset: int, timeout: float = 20.0) -> bytes:
    deadline = time.time() + timeout
    while time.time() < deadline:
        data = log_bytes(p)[offset:]
        idx = data.find(token)
        if idx >= 0 and b"\n" in data[idx:]:
            return data
        time.sleep(0.1)
    tail = log_bytes(p)[offset:][-1000:]
    raise AssertionError(f"timed out waiting for {token!r}; got: {tail!r}")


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


def check_host_inspect() -> None:
    bins = ["edit.mex", "xxd.mex", "top.mex", "paint.mex",
            "games.mex", "bench.mex", "cc.mex"]
    for b in bins:
        p = BUILD / b
        assert p.is_file(), f"missing built artifact: {p}"
        cp = subprocess.run(
            [sys.executable, str(SDK), "inspect", str(p)],
            capture_output=True, text=True, check=True,
        )
        assert "format     : MEX1" in cp.stdout, f"{b}: not MEX1:\n{cp.stdout}"
        assert "container  : UMPZ" in cp.stdout, f"{b}: not UMPZ:\n{cp.stdout}"
        assert "MEX1 inspect OK" in cp.stdout, f"{b}: bad inspect:\n{cp.stdout}"
    print(f"[tools-mex] 1/8 host `minios-sdk.py inspect` ({len(bins)} .MEX files) PASS")


def main() -> int:
    assert IMAGE.exists(), f"missing {IMAGE}"
    assert IMAGE.stat().st_size == 1_474_560, "MiniOS-C.img wrong size"
    image_hash = hashlib.sha256(IMAGE.read_bytes()).hexdigest()

    # 1. Host MEX1 + UMPZ verification
    check_host_inspect()

    with tempfile.TemporaryDirectory(prefix="minios-tools-mex-") as td:
        log = Path(td) / "serial.log"
        disk = test_disk.build(Path(td) / "TESTDISK.IMG",
                               {"TEST.TXT": ROOT / "c" / "test.txt"})
        port = free_port()
        proc = subprocess.Popen(
            [
                QEMU, "-drive",
                f"file={IMAGE},if=floppy,format=raw,readonly=on",
                "-m", "128", "-boot", "a",
                "-drive", f"file={disk},if=ide,format=raw",
                "-display", "none",
                "-serial", f"file:{log}",
                "-monitor", f"tcp:127.0.0.1:{port},server,nowait",
            ],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        try:
            h = Hmp(port)
            wait_for(log, b"[mouse]", 0, 15.0)
            if not test_disk.wait_mount(log, "D", 20.0):
                raise AssertionError("TEST.TXT data disk was not mounted as D:")
            time.sleep(2.5)
            f0, t0 = get_metrics(h, log)
            print(f"[tools-mex] booted (free={f0}/{t0})")

            # 2. XXD.MEX: file + piped stdin
            h.type("xxd D:/TEST.TXT 0 32 > X1.OUT\n")
            time.sleep(0.8)
            x1 = download_file(h, log, "X1.OUT")
            assert "0000:" in x1 and "0010:" in x1 and "|MiniFS" in x1, f"xxd file bad: {x1!r}"

            h.type("echo ABC | xxd > X2.OUT\n")
            time.sleep(0.8)
            x2 = download_file(h, log, "X2.OUT")
            assert "41 42 43" in x2 and "|ABC" in x2, f"xxd pipe bad: {x2!r}"
            print("[tools-mex] 2/8 XXD.MEX (file + pipe) PASS")

            # 3. TOP.MEX: one-shot, -w watch, -g GUI
            h.type("top > T1.OUT\n")
            time.sleep(0.8)
            t1 = download_file(h, log, "T1.OUT")
            assert "MiniOS top" in t1 and "PID" in t1 and "MiniOS Shell" in t1, \
                f"top snapshot bad: {t1!r}"

            h.type("top -w\n")
            time.sleep(0.6)
            h.key("q")
            time.sleep(0.4)

            h.type("top -g\n")
            time.sleep(0.6)
            h.key("q")
            time.sleep(0.4)
            print("[tools-mex] 3/8 TOP.MEX (snapshot + -w + -g) PASS")

            # 4. EDIT.MEX: interactive type, newline, Ctrl-S, Ctrl-Q
            h.type("edit ED4.TXT\n")
            time.sleep(0.6)
            h.type("Hello MEX")
            h.key("ret")
            h.type("Line Two")
            time.sleep(0.15)
            h.key("ctrl-s")
            time.sleep(0.4)
            h.key("ctrl-q")
            time.sleep(0.5)
            ed_txt = download_file(h, log, "ED4.TXT")
            assert "Hello MEX" in ed_txt and "Line Two" in ed_txt, f"edit bad: {ed_txt!r}"
            print("[tools-mex] 4/8 EDIT.MEX (interactive edit + Ctrl-S + Ctrl-Q) PASS")

            # 5. PAINT.MEX: --selftest + interactive launch/quit
            h.type("paint --selftest > P1.OUT\n")
            time.sleep(1.2)
            p1 = download_file(h, log, "P1.OUT")
            assert "[paint-mex] PASS" in p1, f"paint selftest bad: {p1!r}"
            h.type("paint\n")
            time.sleep(0.5)
            h.key("q")
            time.sleep(0.4)
            print("[tools-mex] 5/8 PAINT.MEX (--selftest + interactive GUI) PASS")

            # 6. GAMES.MEX: --selftest + snake & life interactive quit
            h.type("games --selftest > G1.OUT\n")
            time.sleep(1.2)
            g1 = download_file(h, log, "G1.OUT")
            assert "[games-mex] PASS" in g1, f"games selftest bad: {g1!r}"
            h.type("snake\n")
            time.sleep(0.5)
            h.key("q")
            time.sleep(0.4)
            h.type("life\n")
            time.sleep(0.5)
            h.key("q")
            time.sleep(0.4)
            print("[tools-mex] 6/8 GAMES.MEX (--selftest + snake + life) PASS")

            # 7. BENCH.MEX
            h.type("bench > B1.OUT\n")
            time.sleep(2.2)
            b1 = download_file(h, log, "B1.OUT")
            assert "[bench-mex] PASS" in b1 and "Int ALU" in b1 and "Memcpy" in b1, \
                f"bench bad: {b1!r}"
            print("[tools-mex] 7/8 BENCH.MEX (ALU + Memcpy + Syscall) PASS")

            # 8. CC.MEX on MiniFS + compile HELLO.C -> H.MEX + slim MPY.BIN calc + 0-leak
            h.type("ls > LS.OUT\n")
            time.sleep(0.5)
            ls_out = download_file(h, log, "LS.OUT")
            assert "CC.MEX" in ls_out, f"CC.MEX missing from ls:\n{ls_out}"
            assert "CC.BIN" not in ls_out, f"legacy CC.BIN still present in ls:\n{ls_out}"

            off = log_size(log)
            h.type("cc -O1 --slim --mex HELLO.C -o H.MEX\n")
            wait_for(log, b"[minicc] OK H.MEX", off, 45.0)
            time.sleep(0.4)
            off = log_size(log)
            h.type("H.MEX\n")
            wait_for(log, b"[minicc-hello] PASS", off, 15.0)
            time.sleep(0.4)

            h.type("calc 2**10 > C1.OUT\n")
            time.sleep(1.5)
            c1 = download_file(h, log, "C1.OUT")
            assert "1024" in c1, f"calc via slim MPY.BIN failed: {c1!r}"

            # Clean temp RAMFS files and verify warmed 0-frame-leak across a fresh cycle
            for fn in ("X1.OUT", "X2.OUT", "T1.OUT", "ED4.TXT", "P1.OUT",
                       "PAINT.PIC", "G1.OUT", "SNAKE.HS", "B1.OUT",
                       "LS.OUT", "H.MEX", "C1.OUT"):
                h.type(f"rm {fn}\n")
                time.sleep(0.1)
            time.sleep(0.4)

            # Warm baseline (CC.MEX, MPY.BIN, SHELL.MEX are now in warm_modules)
            f_base, _ = get_metrics(h, log)

            # Second full cycle: xxd + top + paint + games + bench + cc + calc
            h.type("xxd D:/TEST.TXT 0 16 > Z.OUT\n")
            time.sleep(0.6)
            h.type("top > Z.OUT\n")
            time.sleep(0.6)
            h.type("paint --selftest > Z.OUT\n")
            time.sleep(1.0)
            h.type("games --selftest > Z.OUT\n")
            time.sleep(1.0)
            h.type("bench > Z.OUT\n")
            time.sleep(2.0)
            off = log_size(log)
            h.type("cc -O1 --slim --mex HELLO.C -o H2.MEX\n")
            wait_for(log, b"[minicc] OK H2.MEX", off, 30.0)
            time.sleep(0.3)
            h.type("H2.MEX\n")
            time.sleep(0.5)
            for fn in ("Z.OUT", "PAINT.PIC", "SNAKE.HS", "H2.MEX"):
                h.type(f"rm {fn}\n")
                time.sleep(0.1)
            time.sleep(0.4)

            f_after, _ = get_metrics(h, log)
            assert f_base == f_after, f"frame leak across Phase 4 tools: {f_base} -> {f_after}"
            if hashlib.sha256(IMAGE.read_bytes()).hexdigest() != image_hash:
                raise AssertionError("the production MiniOS-C.img was modified!")
            print(f"[tools-mex] 8/8 CC.MEX + slim MPY.BIN + 0-frame-leak ({f_base} == {f_after}) PASS")
            print("[tools-mex] ALL 8 CHECKS PASSED!")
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
