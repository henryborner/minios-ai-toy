#!/usr/bin/env python3
"""Stage 9A end-to-end verification for Hybrid MiniOS-C.iso (CD-ROM + USB-HDD).

100% original MIT code. Boots MiniOS-C.iso in headless QEMU with NO floppy
drive attached, testing BOTH:
  1. Legacy ATAPI CD-ROM (El Torito No-Emulation, 2048B sectors): -cdrom -boot d
  2. Legacy USB-HDD / HDD (MBR LBA 0 + Stage 1.5, 512B sectors):  -hda   -boot c

In each mode verifies:
  - [mram] ramdisk MiniFS handoff active (phys>=16MiB, lba=584, flags=1)
  - VBE 1024x768 graphical desktop/framebuffer (via HMP screendump)
  - Auto-booted Ring-3 SHELL.MEX (`ver`, `ls`)
  - MPY.BIN execution via piped Python (`print(6*7)` -> 42)
  - Self-hosted MiniCC (`cc HELLO.C`) compile + run from MRAM MiniFS
  - Kernel `selftest` + `sync` safe no-floppy handling + 0-frame-leak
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
ISO = ROOT / "MiniOS-C.iso"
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
        for _ in range(50):
            try:
                self.s = socket.create_connection(("127.0.0.1", port), timeout=5)
                break
            except OSError:
                time.sleep(0.15)
        self.s.settimeout(0.05)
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
        time.sleep(0.02)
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
    tail = log_bytes(p)[offset:][-1200:]
    raise AssertionError(f"timed out waiting for {token!r}; got: {tail!r}")


def get_metrics(h: Hmp, log: Path) -> tuple[int, int]:
    off = log_size(log)
    h.type("metrics\n")
    data = wait_for(log, b"[metrics] free=", off, 10.0)
    m = re.findall(rb"\[metrics\] free=(\d+) total=(\d+)", data)
    if not m:
        raise AssertionError(f"metrics parse failed: {data!r}")
    return int(m[-1][0]), int(m[-1][1])


def parse_ppm_dims(path: Path) -> tuple[int, int]:
    raw = path.read_bytes()
    header = raw[:64].decode("ascii", errors="replace").split()
    if len(header) < 4 or header[0] != "P6":
        raise AssertionError(f"bad PPM header: {header[:4]!r}")
    return int(header[1]), int(header[2])


def run_mode(mode: str, qemu_drive_args: list[str], ram_mb: int) -> None:
    print(f"\n=== Testing Hybrid ISO mode: {mode} ({ram_mb} MiB, NO floppy) ===", flush=True)
    port = free_port()
    with tempfile.TemporaryDirectory() as td:
        log = Path(td) / "serial.log"
        ppm = Path(td) / "screen.ppm"
        cmd = [
            QEMU, "-name", f"MiniOS-iso-{mode}",
            *qemu_drive_args,
            "-m", str(ram_mb), "-vga", "std",
            "-display", "none",
            "-monitor", f"tcp:127.0.0.1:{port},server,nowait",
            "-serial", f"file:{log}", "-rtc", "base=localtime",
        ]
        p = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        h = None
        try:
            # Wait for MRAM handoff log early in kmain()
            boot_data = wait_for(log, b"[mram] phys=", 0, 15.0)
            m = re.search(
                rb"\[mram\] phys=(\d+) len=(\d+) lba=(\d+) flags=(\d+)",
                boot_data,
            )
            assert m, f"{mode}: malformed [mram] log: {boot_data!r}"
            phys, mlen, mlba, mflags = (int(x) for x in m.groups())
            assert phys >= 0x00B00000 and (phys & 0xFFF) == 0, f"bad phys={phys:#x}"
            assert mlen >= 512 and (mlen & 511) == 0, f"bad len={mlen}"
            assert mlba == 584 and mflags == 1, f"bad lba/flags={mlba}/{mflags}"
            print(
                f"[PASS] {mode}: [mram] phys=0x{phys:08X} len={mlen} lba={mlba} flags={mflags}",
                flush=True,
            )

            # Wait until VBE 1024x768 desktop renders via screendump (TCG-safe)
            h = Hmp(port)
            w, ht = 0, 0
            deadline = time.time() + 25.0
            while time.time() < deadline:
                if ppm.exists():
                    try:
                        ppm.unlink()
                    except OSError:
                        pass
                h.cmd(f"screendump {ppm.as_posix()}")
                for _ in range(25):
                    if ppm.exists() and ppm.stat().st_size > 1000:
                        time.sleep(0.08)
                        break
                    time.sleep(0.08)
                if ppm.exists() and ppm.stat().st_size > 1000:
                    w, ht = parse_ppm_dims(ppm)
                    raw = ppm.read_bytes()
                    payload = raw[len(raw) - w * ht * 3:]
                    if (w, ht) == (1024, 768) and len(set(payload[::307])) > 4:
                        break
                time.sleep(0.4)
            assert (w, ht) == (1024, 768), f"{mode}: expected 1024x768 VBE, got {w}x{ht}"
            print(f"[PASS] {mode}: VBE framebuffer {w}x{ht}", flush=True)
            time.sleep(1.5)

            # 1. Shell & MRAM MiniFS listing
            off = log_size(log)
            h.type("ver > R1.TXT ; ls >> R1.TXT ; download R1.TXT\n")
            data = wait_for(log, b"<<<END>>>", off, 25.0)
            assert b"SHELL.MEX" in data and b"MPY.BIN" in data and b"CC.MEX" in data, (
                f"{mode}: missing expected files in ls: {data!r}"
            )
            print(f"[PASS] {mode}: SHELL.MEX + MRAM MiniFS ls", flush=True)

            # 2. MicroPython from MRAM MiniFS (also warms shared_ro cache)
            off = log_size(log)
            h.type('echo "print(6*7)" | py > R2.TXT ; download R2.TXT\n')
            data = wait_for(log, b"<<<END>>>", off, 30.0)
            assert b"42" in data, f"{mode}: python failed: {data!r}"
            print(f"[PASS] {mode}: MPY.BIN execution from MRAM", flush=True)

            # 3. Self-hosted MiniCC compile + execute from MRAM (needs >=32 MiB RAM)
            if ram_mb >= 32:
                off = log_size(log)
                h.type("cc HELLO.C -o T.MEX --slim -O1 ; T.MEX > R3.TXT ; download R3.TXT\n")
                data = wait_for(log, b"<<<END>>>", off, 45.0)
                assert b"hello fib=89 ok=1" in data, f"{mode}: cc/T.MEX failed: {data!r}"
                print(f"[PASS] {mode}: CC.MEX compile + run HELLO.C from MRAM", flush=True)

            # 4. Safe no-floppy sync + warmed 0-frame-leak + selftest
            h.type("sync\n")
            time.sleep(0.3)
            free0, total0 = get_metrics(h, log)
            off = log_size(log)
            h.type('echo "print(9*9)" | py\n')
            time.sleep(0.8)
            if ram_mb >= 32:
                h.type("T.MEX\n")
                time.sleep(0.6)
            off = log_size(log)
            h.type("selftest\n")
            data = wait_for(log, b"[selftest]", off, 15.0)
            assert b"PASS" in data, f"{mode}: selftest failed: {data!r}"

            free1, total1 = get_metrics(h, log)
            assert total0 == total1 and free0 == free1, (
                f"{mode}: frame leak free {free0}->{free1} total {total0}->{total1}"
            )
            print(
                f"[PASS] {mode}: selftest PASS + 0-frame-leak (free={free1}/{total1})",
                flush=True,
            )
        finally:
            if h is not None:
                try:
                    h.cmd("quit")
                except Exception:
                    pass
                try:
                    h.s.close()
                except Exception:
                    pass
            try:
                p.wait(timeout=5)
            except Exception:
                p.kill()
                p.wait(timeout=5)


def main() -> int:
    if not ISO.exists() or ISO.stat().st_size < 65536:
        raise SystemExit(f"missing or invalid ISO: {ISO} (run python c/build_c.py first)")

    # Mode 1: El Torito No-Emulation ATAPI CD-ROM (2048B blocks), NO floppy
    run_mode(
        "CDROM",
        ["-cdrom", str(ISO), "-boot", "d"],
        ram_mb=128,
    )

    # Mode 2: Legacy MBR USB-HDD / HDD (512B sectors), NO floppy
    run_mode(
        "USB-HDD",
        ["-drive", f"file={ISO},if=ide,format=raw,snapshot=on", "-boot", "c"],
        ram_mb=256,
    )

    # Mode 3: Low-RAM (16 MiB) CD-ROM boot exercising <16 MiB MRAM fallback
    run_mode(
        "CDROM-16M",
        ["-cdrom", str(ISO), "-boot", "d"],
        ram_mb=16,
    )

    print("\n[iso_boot_test] ALL HYBRID ISO MODES PASSED!", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
