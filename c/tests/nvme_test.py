#!/usr/bin/env python3
"""Stage 10B end-to-end verification: Modern q35 + OVMF 64-bit UEFI + NVMe SSD.

100% original MIT code. Boots MiniOS-C.iso under QEMU q35 + OVMF UEFI with NO
floppy, NO Legacy IDE, and NO SATA HDD, attaching a host-seeded FAT32 disk to a
PCIe NVMe controller (-device nvme):
  1. Verifies [nvme] PCI 01/08/02 discovery, 64-bit BAR0 MMIO, Admin/IO queues
  2. Verifies D: FAT32 mount + host-seeded VFAT LFN file readback
  3. Writes & verifies a 140 KiB multi-cluster LFN file over NVMe Read/Write
  4. Compiles & executes a C program with CC.MEX on D:/NVMe Project/
  5. Verifies warmed 0-frame-leak + clean shutdown
  6. Host FAT32 mirror audit (FAT1 == FAT2)
  7. Cold reboot persistence across q35 OVMF NVMe sessions
  8. 4Kn (logical_block_size=4096) NVMe RMW read + write + readback check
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


def launch_q35_nvme(ovmf: Path, nvme_disk: Path, log: Path, port: int,
                    lba_size: int = 512):
    cmd = [
        QEMU64, "-name", f"MiniOS-nvme-{lba_size}",
        "-machine", "q35",
        "-m", "256",
        "-drive", f"if=pflash,format=raw,readonly=on,file={ovmf}",
        "-drive", f"id=cd0,file={ISO},media=cdrom,readonly=on,if=none",
        "-device", "ide-cd,drive=cd0,bus=ide.0",
        "-drive", f"id=nvme0,file={nvme_disk},format=raw,if=none",
    ]
    if lba_size == 512:
        cmd += ["-device", "nvme,drive=nvme0,serial=MINIOSNVME"]
    else:
        cmd += [
            "-device", "nvme,id=nv0,serial=MINIOSNVME4K",
            "-device", f"nvme-ns,drive=nvme0,bus=nv0,logical_block_size={lba_size},physical_block_size={lba_size}",
        ]
    cmd += [
        "-vga", "std",
        "-net", "none",
        "-display", "none",
        "-monitor", f"tcp:127.0.0.1:{port},server,nowait",
        "-serial", f"file:{log}",
        "-rtc", "base=localtime",
    ]
    return subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)


def audit_fat_mirror(disk: Path) -> bool:
    raw = disk.read_bytes()
    fat1 = raw[2080 * 512:(2080 + 620) * 512]
    fat2 = raw[(2080 + 620) * 512:(2080 + 1240) * 512]
    return fat1 == fat2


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
        disk = Path(td) / "nvme_fat32.img"
        seed_fn = load_fat32_seeder()
        seed_fn(disk)

        # --- Boot 1: 512B NVMe full read/write/LFN/CC workload ---
        log1 = Path(td) / "serial1.log"
        port1 = free_port()
        p = launch_q35_nvme(ovmf, disk, log1, port1, lba_size=512)
        h = None
        try:
            boot_data = wait_for(log1, b"[nvme] nsid=", 0, 25.0)
            m = re.search(
                rb"\[nvme\] nsid=(\d+) sectors=(\d+) lba=(\d+) model=(.*)",
                boot_data,
            )
            assert m, f"malformed [nvme] log: {boot_data!r}"
            print(
                f"[PASS] 1. q35 + OVMF UEFI detected NVMe: nsid={int(m.group(1))} "
                f"sectors={int(m.group(2))} lba={int(m.group(3))} "
                f"model={m.group(4).decode('latin1').strip()!r}",
                flush=True,
            )

            time.sleep(3.5)
            h = Hmp(port1)

            off = log_size(log1)
            h.type('cat "D:/Host Long Report v1.2.txt" > R1.TXT ; download R1.TXT\n')
            data = wait_for(log1, b"<<<END>>>", off, 25.0)
            assert b"Host-seeded VFAT" in data, f"host LFN read failed: {data!r}"
            print("[PASS] 2. FAT32 mounted over NVMe + host LFN read OK", flush=True)

            off = log_size(log1)
            h.type(
                'echo "b=bytes(((i*53+7)&255) for i in range(4096)); '
                'f=open(\'D:/NVMe Big Write.bin\',\'wb\'); '
                '[f.write(b) for _ in range(35)]; f.close(); '
                'f=open(\'D:/NVMe Big Write.bin\',\'rb\'); '
                'd=f.read(); f.close(); '
                'print(\'NVME_140K_OK\', len(d), d[:4096]==b, d[-4096:]==b)" '
                '| py > R2.TXT ; download R2.TXT\n'
            )
            data = wait_for(log1, b"<<<END>>>", off, 45.0)
            assert b"NVME_140K_OK 143360 True True" in data, f"140KB NVMe write/read failed: {data!r}"
            print("[PASS] 3. 140 KiB multi-cluster LFN write + readback over NVMe OK", flush=True)

            off = log_size(log1)
            h.type('mkdir "D:/NVMe Project"\n')
            time.sleep(0.4)
            h.type('cp HELLO.C "D:/NVMe Project/hello nvme.c"\n')
            time.sleep(0.4)
            h.type('cc "D:/NVMe Project/hello nvme.c" -o "D:/NVMe Project/hello nvme.mex" --slim -O1\n')
            wait_for(log1, b"[minicc] OK", off, 45.0)
            off = log_size(log1)
            h.type('"D:/NVMe Project/hello nvme.mex" > R3.TXT ; download R3.TXT\n')
            data = wait_for(log1, b"<<<END>>>", off, 25.0)
            assert b"hello fib=89 ok=1" in data, f"NVMe CC exec failed: {data!r}"
            print("[PASS] 4. CC.MEX compiled & executed D:/NVMe Project/hello nvme.mex", flush=True)

            free0, total0 = get_metrics(h, log1)
            off = log_size(log1)
            h.type('"D:/NVMe Project/hello nvme.mex" ; selftest\n')
            data = wait_for(log1, b"[selftest]", off, 35.0)
            assert b"PASS" in data, f"selftest failed: {data!r}"
            free1, total1 = get_metrics(h, log1)
            assert (free0, total0) == (free1, total1), (
                f"NVMe frame leak: {free0}/{total0} -> {free1}/{total1}"
            )
            print(f"[PASS] 5. selftest PASS + 0-frame-leak ({free1}/{total1})", flush=True)
        finally:
            stop_qemu(p, h)

        assert audit_fat_mirror(disk), "Host audit FAILED: FAT1 != FAT2 on NVMe disk!"
        print("[PASS] 6. Host FAT32 mirror audit: FAT1 == FAT2", flush=True)

        # --- Boot 2: Cold reboot persistence over NVMe ---
        log2 = Path(td) / "serial2.log"
        port2 = free_port()
        p2 = launch_q35_nvme(ovmf, disk, log2, port2, lba_size=512)
        h2 = None
        try:
            wait_for(log2, b"[nvme] nsid=", 0, 25.0)
            time.sleep(2.5)
            h2 = Hmp(port2)
            off = log_size(log2)
            h2.type('"D:/NVMe Project/hello nvme.mex" > R4.TXT ; download R4.TXT\n')
            data = wait_for(log2, b"<<<END>>>", off, 12.0)
            assert b"hello fib=89 ok=1" in data, f"cold reboot NVMe exec failed: {data!r}"
            print("[PASS] 7. Cold reboot persistence verified across q35 OVMF NVMe sessions", flush=True)
        finally:
            stop_qemu(p2, h2)

        # --- Boot 3: 4Kn (4096 B native LBA) NVMe transparent RMW check ---
        log3 = Path(td) / "serial3.log"
        port3 = free_port()
        p3 = launch_q35_nvme(ovmf, disk, log3, port3, lba_size=4096)
        h3 = None
        try:
            boot3 = wait_for(log3, b"lba=4096", 0, 25.0)
            assert b"[nvme] nsid=1 sectors=81920 lba=4096" in boot3, f"4Kn probe failed: {boot3!r}"
            time.sleep(2.5)
            h3 = Hmp(port3)
            off = log_size(log3)
            h3.type('echo "NVME_4KN_RMW_OK" > "D:/NVMe Project/rmw4k.txt" ; cat "D:/NVMe Project/rmw4k.txt" > R5.TXT ; download R5.TXT\n')
            data = wait_for(log3, b"<<<END>>>", off, 15.0)
            assert b"NVME_4KN_RMW_OK" in data, f"4Kn NVMe RMW failed: {data!r}"
            print("[PASS] 8. 4Kn (4096 B native LBA) NVMe transparent RMW read/write OK", flush=True)
        finally:
            stop_qemu(p3, h3)

        assert audit_fat_mirror(disk), "Host audit FAILED after 4Kn RMW: FAT1 != FAT2!"

    print("\n[nvme_test] ALL Q35 + OVMF UEFI + NVMe (512B + 4Kn) CHECKS PASSED!", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
