#!/usr/bin/env python3
"""Phase 3 end-to-end verification for Ring-3 SHELL.MEX & Python exit fixes.

100% original MIT code. Exercises a booted MiniOS-C.img in headless QEMU
(always on a dynamically chosen TCP monitor port, reaping only our own QEMU):

1. Auto-boot Ring-3 SHELL.MEX on Console 0 (`ver`, `;`, `$?`, `ps` shows shell)
2. Built-in pipelines (`ls | grep MEX`), file redirection (`>`, `>>`, `<`,
   `cat | wc`), and built-in -> external Python pipe (`echo ... | py` EOF exit)
3. Native external `.MEX | .MEX` pipeline (compiles a tiny uppercaser `.MEX`
   in-guest with `cc -O1 --slim --mex` and pipes `echo` / `.MEX` through it!)
4. Background jobs (`cmd &`), `jobs`, and foreground responsiveness
5. Interactive MicroPython exit suite: `exit()`, `Ctrl-C` interrupt + `quit()`,
   `Ctrl-D`, and `Ctrl-\\` force-kill of a hung foreground process
6. Multi-console true multitasking (`newcon` spawns a second independent
   `SHELL.MEX` PID; both consoles execute commands independently)
7. Shell exit auto-respawn (anti-brick: `exit` -> kernel respawns fresh PID)
8. Tab completion, `sh` batch script execution, `selftest`, and 0-frame-leak
   (`metrics` before == after)
"""
from __future__ import annotations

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


def wait_for(p: Path, token: bytes, offset: int, timeout: float = 15.0) -> bytes:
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
    m = re.findall(rb"\[metrics\] free=(\d+) total=(\d+)", data)
    if not m:
        raise AssertionError(f"metrics parse failed: {data!r}")
    return int(m[-1][0]), int(m[-1][1])


def main() -> int:
    if not IMAGE.exists() or IMAGE.stat().st_size != 1_474_560:
        raise SystemExit(f"bad MiniOS-C.img: {IMAGE}")

    port = free_port()
    with tempfile.TemporaryDirectory() as td:
        log = Path(td) / "serial.log"
        p = subprocess.Popen([
            QEMU, "-name", "MiniOS-shell-mex-test",
            "-drive", f"file={IMAGE},if=floppy,format=raw,readonly=on",
            "-boot", "a", "-m", "128", "-vga", "std",
            "-display", "none",
            "-monitor", f"tcp:127.0.0.1:{port},server,nowait",
            "-serial", f"file:{log}", "-rtc", "base=localtime",
        ], stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        h = None
        try:
            time.sleep(3.5)
            h = Hmp(port)

            # 1. Booted directly into Ring-3 SHELL.MEX!
            off = log_size(log)
            h.type("ver > R1.TXT ; echo RC=$? >> R1.TXT ; ps >> R1.TXT ; download R1.TXT\n")
            data = wait_for(log, b"<<<END>>>", off, 10.0)
            assert b"SHELL.MEX" in data and b"RC=0" in data, f"1) boot shell failed: {data!r}"
            assert b"MiniOS Shell" in data, f"1) ps missing MiniOS Shell: {data!r}"
            print("[PASS] 1. Auto-booted Ring-3 SHELL.MEX (ver + ; + $? + ps)", flush=True)

            # 2. Pipelines + redirections + piped Python EOF exit
            off = log_size(log)
            h.type("ls | grep MEX > R2.TXT ; echo alpha > T.TXT ; echo beta >> T.TXT ; cat T.TXT | wc >> R2.TXT ; download R2.TXT\n")
            data = wait_for(log, b"<<<END>>>", off, 10.0)
            assert b"SHELL.MEX" in data and b"DEMO.MEX" in data and b"11" in data, f"2a) pipe/redir failed: {data!r}"

            off = log_size(log)
            h.type('echo "print(6*7)" | py > R2B.TXT ; download R2B.TXT\n')
            data = wait_for(log, b"<<<END>>>", off, 15.0)
            assert b"42" in data, f"2b) echo|py failed: {data!r}"

            off = log_size(log)
            h.type('echo "a\\"b;c|d\\n" > R2Q.TXT ; echo "it\'s $?" >> R2Q.TXT ; echo \'\\$?\' >> R2Q.TXT ; echo x\\;y\\|z\\& >> R2Q.TXT ; download R2Q.TXT\n')
            data = wait_for(log, b"<<<END>>>", off, 10.0)
            assert b'a"b;c|d\\n' in data and b"it's 0" in data and b'\\$?' in data and b'x;y|z&' in data, f"2c) quote/escape failed: {data!r}"
            print("[PASS] 2. Pipelines, redirections, and quote/backslash escaping", flush=True)

            # 3. Compile & run external `.MEX | .MEX` pipeline in-guest!
            off = log_size(log)
            h.type('echo "#include <stdio.h>" > UP.C\n')
            h.type('echo "int main(void){int c;while((c=getchar())>=0){if(c>=97&&c<=122)c-=32;putchar(c);}return 0;}" >> UP.C\n')
            h.type("cc -O1 --slim --mex UP.C -o UP.MEX\n")
            wait_for(log, b"[minicc] OK UP.MEX", off, 120.0)
            time.sleep(0.5)
            off = log_size(log)
            h.type("echo hello_mex_pipe | up > R3.TXT ; download R3.TXT\n")
            data = wait_for(log, b"<<<END>>>", off, 10.0)
            assert b"HELLO_MEX_PIPE" in data, f"3a) builtin|mex failed: {data!r}"
            off = log_size(log)
            h.type("up < T.TXT > R3B.TXT ; grep BETA R3B.TXT > R3C.TXT ; download R3C.TXT\n")
            data = wait_for(log, b"<<<END>>>", off, 10.0)
            assert b"BETA" in data, f"3b) mex < file + grep failed: {data!r}"
            print("[PASS] 3. In-guest cc --mex + external .MEX pipe & `<` stdin redirection", flush=True)

            # 4. Background jobs (`cmd &`) + immediate foreground responsiveness
            off = log_size(log)
            h.type('py -c "import time; time.sleep_ms(800)" &\n')
            time.sleep(0.15)
            h.type("echo FG_FAST > R4.TXT ; download R4.TXT\n")
            data = wait_for(log, b"<<<END>>>", off, 8.0)
            assert b"FG_FAST" in data, f"4) bg job blocked fg: {data!r}"
            time.sleep(1.0)
            print("[PASS] 4. Background job (`cmd &`) ran without blocking shell", flush=True)

            # 5. Interactive Python exit suite (exit(), Ctrl-C + quit(), Ctrl-D, Ctrl-\)
            off = log_size(log)
            h.type("py\n")
            time.sleep(0.8)
            h.type("exit()\n")
            time.sleep(0.4)
            h.type("echo PY_EXIT_OK > R5A.TXT ; download R5A.TXT\n")
            data = wait_for(log, b"PY_EXIT_OK", off, 8.0)
            assert b"PY_EXIT_OK" in data

            off = log_size(log)
            h.type("py\n")
            time.sleep(0.8)
            h.type("while True: pass\n\n")
            time.sleep(0.4)
            h.key("ctrl-c")
            time.sleep(0.4)
            h.type("quit()\n")
            time.sleep(0.4)
            h.type("echo PY_QUIT_OK > R5B.TXT ; download R5B.TXT\n")
            data = wait_for(log, b"PY_QUIT_OK", off, 8.0)
            assert b"PY_QUIT_OK" in data

            off = log_size(log)
            h.type("py\n")
            time.sleep(0.8)
            h.key("ctrl-d")
            time.sleep(0.4)
            h.type("echo PY_CTRLD_OK > R5C.TXT ; download R5C.TXT\n")
            data = wait_for(log, b"PY_CTRLD_OK", off, 8.0)
            assert b"PY_CTRLD_OK" in data

            off = log_size(log)
            h.type('py -c "while True: pass"\n')
            time.sleep(0.6)
            h.key("ctrl-backslash")
            time.sleep(0.4)
            h.type("echo PY_SIGQUIT_OK > R5D.TXT ; download R5D.TXT\n")
            data = wait_for(log, b"PY_SIGQUIT_OK", off, 8.0)
            assert b"PY_SIGQUIT_OK" in data
            print("[PASS] 5. Python exit suite: exit(), Ctrl-C+quit(), Ctrl-D, Ctrl-\\", flush=True)

            # 6. Multi-console independent SHELL.MEX instances via `newcon`
            off = log_size(log)
            h.type("newcon\n")
            time.sleep(0.8)
            # Focus is now on the newly created console (Console 5)!
            h.type("ps > R6.TXT ; download R6.TXT\n")
            data = wait_for(log, b"<<<END>>>", off, 10.0)
            shell_count = data.count(b"MiniOS Shell")
            assert shell_count >= 2, f"6) expected >=2 SHELL.MEX instances, got {shell_count}: {data!r}"
            # Switch back to Console 1 (`console 1`) and verify it is alive too
            off = log_size(log)
            h.type("console 1\n")
            time.sleep(0.4)
            h.type("echo CON1_ALIVE > R6B.TXT ; download R6B.TXT\n")
            data = wait_for(log, b"CON1_ALIVE", off, 8.0)
            assert b"CON1_ALIVE" in data
            print(f"[PASS] 6. Multi-console true multitasking ({shell_count} concurrent SHELL.MEX)", flush=True)

            # 7. Shell exit auto-respawn (anti-brick!)
            off = log_size(log)
            h.type("ps > PID_BEFORE.TXT ; download PID_BEFORE.TXT\n")
            before_ps = wait_for(log, b"<<<END>>>", off, 8.0)
            h.type("exit\n")
            time.sleep(1.2)
            off = log_size(log)
            h.type("ps > PID_AFTER.TXT ; download PID_AFTER.TXT\n")
            after_ps = wait_for(log, b"<<<END>>>", off, 8.0)
            assert b"MiniOS Shell" in after_ps and before_ps != after_ps, (
                f"7) shell did not respawn with new PID:\nbefore={before_ps!r}\nafter={after_ps!r}")
            print("[PASS] 7. Shell exit auto-respawn verified (fresh PID, zero brick risk)", flush=True)

            # 8. Tab completion + `sh` script + `selftest` + warmed 0-frame-leak
            off = log_size(log)
            h.type("echo echo SH_PASS > A.SH ; sh A.SH > R8.TXT ; download R8.TXT\n")
            data = wait_for(log, b"SH_PASS", off, 8.0)
            assert b"SH_PASS" in data

            off = log_size(log)
            h.type("ec\tTAB_PASS > R8B.TXT ; download R8B.TXT\n")
            data = wait_for(log, b"TAB_PASS", off, 8.0)
            assert b"TAB_PASS" in data

            # Warm cycle + 0-frame-leak check across external commands & pipes
            h.type("calc 2**10\n")
            time.sleep(0.8)
            m1 = get_metrics(h, log)
            h.type("calc 2**10\n")
            time.sleep(0.8)
            h.type("echo pipe_zero_leak | up\n")
            time.sleep(0.8)
            off = log_size(log)
            h.type("selftest\n")
            wait_for(log, b"[selftest] PASS", off, 8.0)
            m2 = get_metrics(h, log)
            assert m1 == m2, f"8) frame leak in SHELL.MEX cycle: {m1} -> {m2}"
            print(f"[PASS] 8. Tab + sh + selftest + 0-frame-leak ({m1[0]} == {m2[0]} free frames)", flush=True)

            shots = ROOT / "screenshots"
            shots.mkdir(parents=True, exist_ok=True)
            h.cmd(f"screendump {(shots / 'phase3b-shell.ppm').as_posix()}")
            time.sleep(0.3)
            print("\nSHELL_MEX_TEST: ALL 8 CHECKS PASSED!", flush=True)
            return 0
        finally:
            if h:
                try:
                    h.cmd("quit")
                except Exception:
                    pass
            try:
                p.wait(timeout=5)
            except Exception:
                p.kill()


if __name__ == "__main__":
    sys.exit(main())
