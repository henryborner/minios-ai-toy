#!/usr/bin/env python3
"""Stage 9B end-to-end verification for 64-bit UEFI boot (BOOTX64.EFI + OVMF).

100% original MIT code. Boots MiniOS 2.0 under 64-bit UEFI firmware (OVMF) via
qemu-system-x86_64 with NO Legacy BIOS / CSM and NO floppy drive, testing:
  1. UEFI CD-ROM (MiniOS-C.iso via El Torito Platform 0xEF)
  2. UEFI USB-HDD (MiniOS-C.iso via MBR Partition Type 0xEF)
  3. Direct FAT16 ESP (c/build/efiboot.img, raw FAT volume)

In each mode verifies:
  - BOOTX64.EFI -> 64->32 trampoline -> unmodified 32-bit kernel.bin
  - [vbe2] GOP 1024x768x32 handoff + non-blank 1024x768 framebuffer
  - [mram] ramdisk MiniFS handoff active (lba=584, flags=1)
  - Ring-3 SHELL.MEX interactive keyboard input (`ver`, `ls`)
  - MPY.BIN execution (`print(6*7)` -> 42) + CC.MEX compile/run `HELLO.C`
  - Kernel `selftest PASS` + warmed 0-frame-leak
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
ESP_IMG = ROOT / "c" / "build" / "efiboot.img"
QEMU64 = os.environ.get(
    "MINIOS_QEMU64",
    r"C:\msys64\ucrt64\bin\qemu-system-x86_64.exe" if os.name == "nt"
    else "qemu-system-x86_64",
)

OVMF_CANDIDATES = [
    os.environ.get("MINIOS_OVMF", ""),
    r"C:\msys64\ucrt64\share\qemu\edk2-x86_64-code.fd",
    "/usr/share/OVMF/OVMF_CODE_4M.fd",
    "/usr/share/OVMF/OVMF_CODE.fd",
    "/usr/share/ovmf/OVMF.fd",
    "/usr/share/qemu/OVMF.fd",
    "/usr/share/edk2/ovmf/OVMF_CODE.fd",
]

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


def find_ovmf() -> Path:
    for c in OVMF_CANDIDATES:
        if c and Path(c).is_file():
            return Path(c)
    raise SystemExit("OVMF UEFI firmware not found; install ovmf or set MINIOS_OVMF")


def free_port() -> int:
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


class Hmp:
    def __init__(self, port: int):
        for _ in range(60):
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
            time.sleep(0.015)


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


def parse_ppm_dims_and_nonblank(path: Path) -> tuple[int, int]:
    raw = path.read_bytes()
    header = raw[:64].decode("ascii", errors="replace").split()
    if len(header) < 4 or header[0] != "P6":
        raise AssertionError(f"bad PPM header: {header[:4]!r}")
    w, ht = int(header[1]), int(header[2])
    expected = w * ht * 3
    if len(raw) < expected + 12:
        raise AssertionError(f"truncated PPM ({len(raw)} B for {w}x{ht})")
    # Verify framebuffer is non-blank (contains multiple distinct pixel colors)
    payload = raw[len(raw) - expected:]
    sample = payload[::307]
    assert len(set(sample)) > 4, f"framebuffer appears blank ({w}x{ht})"
    return w, ht


def wait_for_desktop_ppm(h: Hmp, ppm: Path, log: Path, timeout: float = 30.0) -> tuple[int, int]:
    deadline = time.time() + timeout
    last_err = "screendump not created"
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
            try:
                return parse_ppm_dims_and_nonblank(ppm)
            except AssertionError as e:
                last_err = str(e)
        time.sleep(0.4)
    tail = log_bytes(log)[-1200:]
    raise AssertionError(f"desktop did not render within {timeout}s ({last_err}); serial={tail!r}")


def run_uefi_mode(mode: str, ovmf: Path, drive_args: list[str], ram_mb: int,
                  run_cc: bool = True, extra_args: list[str] | None = None,
                  min_total_frames: int = 0) -> None:
    print(f"\n=== Testing UEFI 64-bit mode: {mode} ({ram_mb} MiB, OVMF, NO floppy) ===", flush=True)
    port = free_port()
    with tempfile.TemporaryDirectory() as td:
        log = Path(td) / "serial.log"
        ppm = Path(td) / "screen.ppm"
        cmd = [
            QEMU64, "-name", f"MiniOS-uefi-{mode}",
            *(extra_args or []),
            "-drive", f"if=pflash,format=raw,readonly=on,file={ovmf}",
            *drive_args,
            "-m", str(ram_mb),
            "-vga", "std",
            "-net", "none",
            "-display", "none",
            "-monitor", f"tcp:127.0.0.1:{port},server,nowait",
            "-serial", f"file:{log}",
            "-rtc", "base=localtime",
        ]
        p = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        h = None
        try:
            boot_data = wait_for(log, b"[vbe2] ", 0, 25.0)
            m_mram = re.search(
                rb"\[mram\] phys=(\d+) len=(\d+) lba=(\d+) flags=(\d+)",
                boot_data,
            )
            assert m_mram, f"{mode}: missing [mram] before [vbe2]: {boot_data!r}"
            phys, mlen, mlba, mflags = (int(x) for x in m_mram.groups())
            assert phys >= 0x00B00000 and (phys & 0xFFF) == 0, f"bad phys={phys:#x}"
            assert mlba == 584 and mflags == 1, f"bad lba/flags={mlba}/{mflags}"

            m_vbe = re.search(
                rb"\[vbe2\] (\d+)x(\d+) pitch=(\d+) phys_hi=(\d+) phys_lo=(\d+)",
                boot_data,
            )
            assert m_vbe, f"{mode}: malformed [vbe2]: {boot_data!r}"
            vw, vh, vpitch, vhi, vlo = (int(x) for x in m_vbe.groups())
            assert (vw, vh) == (1024, 768) and vpitch >= 4096, f"bad vbe2: {m_vbe.groups()}"
            print(
                f"[PASS] {mode}: BOOTX64.EFI -> [mram] phys=0x{phys:08X} + "
                f"[vbe2] {vw}x{vh} pitch={vpitch} lfb=0x{(vhi<<32)|vlo:X}",
                flush=True,
            )

            h = Hmp(port)
            sw, sh = wait_for_desktop_ppm(h, ppm, log, timeout=30.0)
            assert (sw, sh) == (1024, 768), f"{mode}: expected 1024x768, got {sw}x{sh}"
            print(f"[PASS] {mode}: non-blank GOP desktop {sw}x{sh}", flush=True)
            time.sleep(1.5)

            off = log_size(log)
            h.type("ver > R1.TXT ; ls >> R1.TXT ; download R1.TXT\n")
            data = wait_for(log, b"<<<END>>>", off, 25.0)
            assert b"SHELL.MEX" in data and b"MPY.BIN" in data and b"CC.MEX" in data, (
                f"{mode}: missing expected files in ls: {data!r}"
            )
            print(f"[PASS] {mode}: SHELL.MEX + MRAM MiniFS ls under UEFI", flush=True)

            off = log_size(log)
            h.type('echo "print(6*7)" | py > R2.TXT ; download R2.TXT\n')
            data = wait_for(log, b"<<<END>>>", off, 30.0)
            assert b"42" in data, f"{mode}: python failed: {data!r}"
            print(f"[PASS] {mode}: MPY.BIN execution under UEFI", flush=True)

            if run_cc:
                off = log_size(log)
                h.type("cc HELLO.C -o T.MEX --slim -O1 ; T.MEX > R3.TXT ; download R3.TXT\n")
                data = wait_for(log, b"<<<END>>>", off, 45.0)
                assert b"hello fib=89 ok=1" in data, f"{mode}: cc/T.MEX failed: {data!r}"
                print(f"[PASS] {mode}: CC.MEX compile + run HELLO.C under UEFI", flush=True)

            free0, total0 = get_metrics(h, log)
            off = log_size(log)
            h.type('echo "print(9*9)" | py ; selftest\n')
            data = wait_for(log, b"[selftest]", off, 35.0)
            assert b"PASS" in data, f"{mode}: selftest failed: {data!r}"

            free1, total1 = get_metrics(h, log)
            assert total0 == total1 and free0 == free1, (
                f"{mode}: frame leak free {free0}->{free1} total {total0}->{total1}"
            )
            if min_total_frames > 0:
                assert total1 >= min_total_frames, (
                    f"{mode}: expected >= {min_total_frames} frames, got {total1}"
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
    ovmf = find_ovmf()
    print(f"[uefi_boot_test] OVMF={ovmf}", flush=True)
    if not ISO.exists() or ISO.stat().st_size < 65536:
        raise SystemExit(f"missing or invalid ISO: {ISO} (run python c/build_c.py first)")
    if not ESP_IMG.exists():
        raise SystemExit(f"missing ESP image: {ESP_IMG} (run python c/build_c.py first)")

    # 1. UEFI CD-ROM (El Torito Platform 0xEF inside MiniOS-C.iso)
    run_uefi_mode(
        "UEFI-CDROM",
        ovmf,
        ["-cdrom", str(ISO)],
        ram_mb=256,
        run_cc=True,
    )

    # 2. UEFI USB-HDD (MBR Partition Type 0xEF inside MiniOS-C.iso)
    run_uefi_mode(
        "UEFI-USB-HDD",
        ovmf,
        ["-drive", f"file={ISO},if=ide,format=raw,snapshot=on"],
        ram_mb=256,
        run_cc=True,
    )

    # 3. Direct FAT16 ESP raw volume (proves plain FAT copy-to-USB works)
    run_uefi_mode(
        "UEFI-RAW-ESP",
        ovmf,
        ["-drive", f"file={ESP_IMG},if=ide,format=raw,snapshot=on"],
        ram_mb=256,
        run_cc=False,
    )

    # 4. Modern q35 PCIe + >4 GiB PAE HIGHMEM under pure 64-bit UEFI
    run_uefi_mode(
        "UEFI-Q35-PAE",
        ovmf,
        ["-cdrom", str(ISO)],
        ram_mb=4608,
        run_cc=False,
        extra_args=["-machine", "q35"],
        min_total_frames=1_048_576,
    )

    print("\n[uefi_boot_test] ALL UEFI 64-BIT BOOT MODES PASSED!", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
