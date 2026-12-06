#!/usr/bin/env python3
"""Milestone C end-to-end verification: q35 + OVMF UEFI + xHCI USB mass storage.

100% original MIT code. Boots MiniOS-C.iso under QEMU q35 + OVMF 64-bit UEFI with
NO floppy, NO NVMe and NO SATA HDD, attaching a host-seeded FAT32 USB stick
together with a USB keyboard and a USB mouse on the SAME xHCI controller:
  1. Verifies [xhci] hid kbd + [xhci] hid mouse + [xhci] msc sectors= coexist
  2. Verifies D: FAT32 mount + host-seeded VFAT LFN readback via USB keyboard
  3. Writes & verifies a 140 KiB multi-cluster LFN file over USB BOT/SCSI
  4. Compiles & executes a C program with CC.MEX on D:/USB Project/
  5. Verifies warmed 0-frame-leak + selftest PASS
  6. Host FAT32 mirror audit (FAT1 == FAT2)
  7. Cold reboot persistence across q35 OVMF xHCI USB sessions
"""
from __future__ import annotations

import importlib.util
import os
import re
import socket
import subprocess
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ISO = ROOT / "MiniOS-C.iso"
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
    raise SystemExit("OVMF UEFI firmware not found")


def load_fat32_seeder():
    spec = importlib.util.spec_from_file_location("fat32_test", ROOT / "c" / "tests" / "fat32_test.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod.create_seeded_fat32_disk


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


def launch_q35_xhci_msc(ovmf: Path, usb_disk: Path, log: Path, port: int):
    cmd = [
        QEMU64, "-name", "MiniOS-xhci-msc",
        "-machine", "q35",
        "-m", "256",
        "-drive", f"if=pflash,format=raw,readonly=on,file={ovmf}",
        "-drive", f"id=cd0,file={ISO},media=cdrom,readonly=on,if=none",
        "-device", "ide-cd,drive=cd0,bus=ide.0",
        # One single xHCI controller carrying keyboard + mouse + USB stick.
        "-device", "qemu-xhci,id=xhci0",
        "-device", "usb-kbd,bus=xhci0.0",
        "-device", "usb-mouse,bus=xhci0.0",
        "-drive", f"id=usb0,file={usb_disk},format=raw,if=none",
        "-device", "usb-storage,bus=xhci0.0,drive=usb0",
        "-vga", "std",
        "-net", "none",
        "-display", "none",
        "-monitor", f"tcp:127.0.0.1:{port},server,nowait",
        "-serial", f"file:{log}",
        "-rtc", "base=localtime",
    ]
    return subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)


def audit_fat_mirror(disk: Path) -> bool:
    """BPB-driven FAT1 == FAT2 audit (works for any seeded geometry)."""
    raw = disk.read_bytes()
    bps = int.from_bytes(raw[11:13], "little")
    rsvd = int.from_bytes(raw[14:16], "little")
    nfats = raw[16]
    fatsz = int.from_bytes(raw[22:24], "little")
    if fatsz == 0:
        fatsz = int.from_bytes(raw[36:40], "little")
    if nfats < 2 or bps == 0 or fatsz == 0:
        return True
    start = rsvd * bps
    span = fatsz * bps
    fat1 = raw[start:start + span]
    fat2 = raw[start + span:start + 2 * span]
    return len(fat1) == span and fat1 == fat2


def stop_qemu(p: subprocess.Popen, h: Hmp | None) -> None:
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
    if not ISO.exists():
        raise SystemExit(f"missing {ISO}; run python c/build_c.py first")

    with tempfile.TemporaryDirectory() as td:
        disk = Path(td) / "usb_fat32.img"
        seed_fn = load_fat32_seeder()
        seed_fn(disk)

        # --- Boot 1: full HID + USB MSC read/write/LFN/CC workload ---
        log1 = Path(td) / "serial1.log"
        port1 = free_port()
        p = launch_q35_xhci_msc(ovmf, disk, log1, port1)
        h = None
        try:
            wait_for(log1, b"[xhci] msc sectors=", 0, 25.0)
            wait_for(log1, b"[xhci] hid kbd", 0, 25.0)
            wait_for(log1, b"[xhci] hid mouse", 0, 25.0)
            boot_data = log_bytes(log1)
            m = re.search(rb"\[xhci\] msc sectors=(\d+) model=(.*)", boot_data)
            assert m, f"malformed [xhci] msc log: {boot_data!r}"
            sectors = int(m.group(1))
            assert sectors >= 2048, f"implausible MSD sector count: {sectors}"
            assert b"[xhci] hid kbd" in boot_data, f"USB kbd missing: {boot_data!r}"
            assert b"[xhci] hid mouse" in boot_data, f"USB mouse missing: {boot_data!r}"
            assert boot_data.count(b"[xhci] ctrl ports=") == 1, (
                f"expected exactly one xHCI controller: {boot_data!r}"
            )
            print(
                f"[PASS] 1. q35 + OVMF UEFI xHCI: kbd + mouse + MSD coexist, "
                f"sectors={sectors} model={m.group(2).decode('latin1').strip()!r}",
                flush=True,
            )

            time.sleep(3.5)
            h = Hmp(port1)

            off = log_size(log1)
            h.type('cat "D:/Host Long Report v1.2.txt" > R1.TXT ; download R1.TXT\n')
            data = wait_for(log1, b"<<<END>>>", off, 45.0)
            assert b"Host-seeded VFAT" in data, f"host LFN read failed: {data!r}"
            assert b"[xhci] input kbd active" in data, (
                f"USB keyboard never reported a key: {data!r}"
            )
            print("[PASS] 2. D: FAT32 over USB BOT mounted + host LFN read (USB kbd typed)", flush=True)

            off = log_size(log1)
            h.type(
                'echo "b=bytes(((i*53+7)&255) for i in range(4096)); '
                'f=open(\'D:/USB Big Write.bin\',\'wb\'); '
                '[f.write(b) for _ in range(35)]; f.close(); '
                'f=open(\'D:/USB Big Write.bin\',\'rb\'); '
                'd=f.read(); f.close(); '
                'print(\'USB_140K_OK\', len(d), d[:4096]==b, d[-4096:]==b)" '
                '| py > R2.TXT ; download R2.TXT\n'
            )
            data = wait_for(log1, b"<<<END>>>", off, 45.0)
            assert b"USB_140K_OK 143360 True True" in data, f"140KB USB write/read failed: {data!r}"
            print("[PASS] 3. 140 KiB multi-cluster LFN write + readback over USB MSC OK", flush=True)

            off = log_size(log1)
            h.type('mkdir "D:/USB Project"\n')
            time.sleep(0.4)
            h.type('cp HELLO.C "D:/USB Project/hello usb.c"\n')
            time.sleep(0.4)
            h.type('cc "D:/USB Project/hello usb.c" -o "D:/USB Project/hello usb.mex" --slim -O1\n')
            wait_for(log1, b"[minicc] OK", off, 45.0)
            off = log_size(log1)
            h.type('"D:/USB Project/hello usb.mex" > R3.TXT ; download R3.TXT\n')
            data = wait_for(log1, b"<<<END>>>", off, 45.0)
            assert b"hello fib=89 ok=1" in data, f"USB CC exec failed: {data!r}"
            print("[PASS] 4. CC.MEX compiled & executed D:/USB Project/hello usb.mex", flush=True)

            free0, total0 = get_metrics(h, log1)
            off = log_size(log1)
            h.type('"D:/USB Project/hello usb.mex" ; selftest\n')
            data = wait_for(log1, b"[selftest]", off, 45.0)
            assert b"PASS" in data, f"selftest failed: {data!r}"
            free1, total1 = get_metrics(h, log1)
            assert (free0, total0) == (free1, total1), (
                f"USB MSC frame leak: {free0}/{total0} -> {free1}/{total1}"
            )
            print(f"[PASS] 5. selftest PASS + 0-frame-leak ({free1}/{total1})", flush=True)
        finally:
            stop_qemu(p, h)

        assert audit_fat_mirror(disk), "Host audit FAILED: FAT1 != FAT2 on USB disk!"
        print("[PASS] 6. Host FAT32 mirror audit: FAT1 == FAT2", flush=True)

        # --- Boot 2: Cold reboot persistence over the same USB stick ---
        log2 = Path(td) / "serial2.log"
        port2 = free_port()
        p2 = launch_q35_xhci_msc(ovmf, disk, log2, port2)
        h2 = None
        try:
            wait_for(log2, b"[xhci] msc sectors=", 0, 25.0)
            time.sleep(3.5)
            h2 = Hmp(port2)
            off = log_size(log2)
            h2.type('"D:/USB Project/hello usb.mex" > R4.TXT ; download R4.TXT\n')
            data = wait_for(log2, b"<<<END>>>", off, 25.0)
            assert b"hello fib=89 ok=1" in data, f"cold reboot USB exec failed: {data!r}"
            print("[PASS] 7. Cold reboot persistence verified across q35 OVMF xHCI USB sessions", flush=True)
        finally:
            stop_qemu(p2, h2)

        assert audit_fat_mirror(disk), "Host audit FAILED after cold reboot: FAT1 != FAT2!"

    print("\n[xhci_msc_test] ALL Q35 + OVMF UEFI + xHCI USB MSC CHECKS PASSED!", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
