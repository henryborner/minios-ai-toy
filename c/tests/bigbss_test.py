#!/usr/bin/env python3
"""Build a 10 MiB-BSS UMP1 probe, inject it into a private MiniFS, and boot it.

The probe image is 3 MiB (mostly zeroes, compressed to a few KiB); all 10 MiB
is .bss.  This catches the old failure mode where image+bss had to fit a
contiguous physical staging block.  It verifies the first and last BSS bytes
are mapped, zero, writable, then prints BIGBSS10 PASS over COM1 and exits.
The same image also runs HEAP96.BIN, which grows the brk heap by 96 MiB and
touches its last byte before exiting.
"""
from __future__ import annotations

import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CDIR = ROOT / "c"
sys.path.insert(0, str(CDIR))
sys.path.insert(0, str(ROOT / "tools"))

from minios_layout import (  # noqa: E402
    FS_LBA, FS_OFFSET, FS_MAX_BYTES, SAVEFS_LBA,
)
import smoke_test as s  # noqa: E402

NASM = ROOT / "tools" / "nasm-2.16.03" / "nasm.exe"
ASM = CDIR / "tests" / "bigbss_probe.asm"
HEAP_ASM = CDIR / "tests" / "heap96_probe.asm"
IMAGE = ROOT / "MiniOS-C.img"
MINIFS = CDIR / "build" / "minifs.bin"


def build_minifs(files: list[tuple[str, bytes]]) -> bytes:
    dir_bytes = 8 + len(files) * 24
    dir_sectors = (dir_bytes + 511) // 512
    header = bytearray(b"MFS1") + struct.pack("<HH", len(files), 0)
    entries = bytearray()
    data = bytearray()
    next_lba = FS_LBA + dir_sectors
    for name, payload in files:
        raw = name.upper().encode("ascii")
        if len(raw) > 15:
            raise SystemExit(f"MiniFS name too long: {name}")
        entries += raw.ljust(16, b"\0")
        entries += struct.pack("<II", next_lba, len(payload))
        sectors = (len(payload) + 511) // 512
        data += payload
        data += bytes(sectors * 512 - len(payload))
        next_lba += sectors
    fs = header + entries
    fs += bytes(dir_sectors * 512 - len(fs))
    fs += data
    if len(fs) > FS_MAX_BYTES:
        raise SystemExit(f"MiniFS too large: {len(fs)}")
    return bytes(fs)


def main() -> int:
    if not IMAGE.exists() or not MINIFS.exists() or not ASM.exists():
        raise SystemExit("build MiniOS-C.img and c/build/minifs.bin first")

    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        raw = td / "bigbss.bin"
        subprocess.run([str(NASM), "-f", "bin", "-o", str(raw), str(ASM)],
                       check=True)
        heap_raw = td / "heap96.bin"
        subprocess.run([str(NASM), "-f", "bin", "-o", str(heap_raw),
                        str(HEAP_ASM)], check=True)
        probe = bytearray(raw.read_bytes())
        if len(probe) != 0x300000:
            raise SystemExit(f"probe image is {len(probe)} bytes, expected 3 MiB")
        struct.pack_into("<4sIIIII", probe, 0, b"UMP1", 24,
                         0x300000, 0x00A00000, 0, 0)
        comp = zlib.compressobj(level=9, wbits=-15)
        payload = comp.compress(probe) + comp.flush()
        umpz = (b"UMPZ" + struct.pack("<III", len(probe), len(payload),
                                      zlib.adler32(probe) & 0xFFFFFFFF) +
                payload)

        fs = MINIFS.read_bytes()
        count = struct.unpack_from("<H", fs, 4)[0]
        files: list[tuple[str, bytes]] = []
        for i in range(count):
            base = 8 + i * 24
            name = fs[base:base + 16].split(b"\0", 1)[0].decode("ascii")
            lba, size = struct.unpack_from("<II", fs, base + 16)
            off = (lba - FS_LBA) * 512
            files.append((name, fs[off:off + size]))
        files.append(("BIGBSS10.BIN", umpz))
        files.append(("HEAP96.BIN", heap_raw.read_bytes()))

        newfs = build_minifs(files)
        img = bytearray(IMAGE.read_bytes())
        if len(img) != 1_474_560:
            raise SystemExit("bad MiniOS-C.img size")
        img[FS_OFFSET:FS_OFFSET + len(newfs)] = newfs
        img[FS_OFFSET + len(newfs):SAVEFS_LBA * 512] = bytes(
            SAVEFS_LBA * 512 - (FS_OFFSET + len(newfs)))
        test_img = td / "MiniOS-BIGBSS.img"
        test_img.write_bytes(img)

        serial = td / "serial.log"
        p, h = s.boot(test_img, serial, "MiniOS-bigbss")
        try:
            time.sleep(2.0)
            h.type("metrics\n")
            time.sleep(0.5)
            before = s.parse_metrics(serial)
            if before is None:
                raise AssertionError("baseline metrics missing")
            h.type("BIGBSS10.BIN\n")
            deadline = time.time() + 20.0
            data = b""
            while time.time() < deadline:
                data = serial.read_bytes() if serial.exists() else b""
                if b"BIGBSS10 PASS" in data or b"BIGBSS10 FAIL" in data:
                    break
                time.sleep(0.25)
            if b"BIGBSS10 PASS" not in data:
                raise AssertionError(f"10 MiB BSS probe failed: {data[-500:]!r}")

            time.sleep(0.8)
            h.type("HEAP96.BIN\n")
            deadline = time.time() + 60.0
            while time.time() < deadline:
                data = serial.read_bytes() if serial.exists() else b""
                if b"HEAP96 PASS" in data or b"HEAP96 FAIL" in data:
                    break
                time.sleep(0.25)
            if b"HEAP96 PASS" not in data:
                raise AssertionError(f"96 MiB heap probe failed: {data[-500:]!r}")

            time.sleep(1.0)
            h.type("metrics\n")
            time.sleep(0.5)
            after = s.parse_metrics(serial)
            if after is None:
                raise AssertionError("probe exit did not return to the shell")
            if before[0] != after[0]:
                raise AssertionError(
                    f"frame leak after probes: {before[0]} -> {after[0]}")
        finally:
            h.cmd("quit")
            try:
                p.wait(timeout=5)
            except Exception:
                p.kill()
        print("BIGBSS10 PASS: 10 MiB .bss mapped, zeroed, writable and freed")
        print("HEAP96 PASS: 96 MiB brk heap mapped, written and freed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
