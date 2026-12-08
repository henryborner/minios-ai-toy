#!/usr/bin/env python3
"""Link a clang++ freestanding UMP1 probe against MiniOS rt objects, boot it,
and verify that a C++ global constructor ran before main().

This exercises __init_array_start/__init_array_end from rt_start.asm and
cc_linker.ld, not just the presence of the linker symbols.
"""
from __future__ import annotations

import shutil
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CDIR = ROOT / "c"
sys.path.insert(0, str(CDIR))
sys.path.insert(0, str(ROOT / "tools"))

from minios_layout import FS_LBA, FS_OFFSET, FS_MAX_BYTES, SAVEFS_LBA  # noqa: E402
import smoke_test as s  # noqa: E402

IMAGE = ROOT / "MiniOS-C.img"
MINIFS = CDIR / "build" / "minifs.bin"
RT = CDIR / "minicc" / "rt"
BUILD = CDIR / "minicc" / "build"


def find_tool(name: str, fallback: str) -> str:
    p = shutil.which(name)
    if p:
        return p
    if Path(fallback).is_file():
        return fallback
    raise SystemExit(f"tool not found: {name}")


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
    clangxx = find_tool("clang++", r"C:\msys64\ucrt64\bin\clang++.exe")
    lld = find_tool("ld.lld", r"C:\msys64\ucrt64\bin\ld.lld.exe")
    objcopy = find_tool("objcopy", r"C:\msys64\ucrt64\bin\objcopy.exe")
    rt_objs = sorted(BUILD.glob("cc_obj_rt_*.o"))
    if not rt_objs or not (BUILD / "cc_rt_start.o").is_file():
        raise SystemExit("build CC runtime objects first: "
                         "python c/minicc/build_minicc.py --cc --stage")

    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        obj = td / "cxx_probe.o"
        elf = td / "cxx_probe.elf"
        raw = td / "cxx_probe.bin"
        subprocess.run([
            clangxx, "--target=i386-unknown-none-elf", "-m32", "-march=i586",
            "-ffreestanding", "-fno-exceptions", "-fno-rtti",
            "-fno-use-cxa-atexit", "-fno-threadsafe-statics",
            "-fno-pic", "-fno-pie", "-fno-stack-protector", "-fno-builtin",
            "-fno-asynchronous-unwind-tables", "-fno-unwind-tables",
            "-O1", "-ffunction-sections", "-fdata-sections",
            "-c", str(CDIR / "tests" / "cxx_probe.cpp"), "-o", str(obj),
        ], check=True)
        link = [
            lld, "-m", "elf_i386", "-T", str(RT / "cc_linker.ld"),
            "--gc-sections", "-o", str(elf),
            str(BUILD / "cc_rt_start.o"), str(BUILD / "cc_rt_setjmp.o"),
        ]
        link += [str(p) for p in rt_objs]
        link.append(str(obj))
        subprocess.run(link, check=True)
        subprocess.run([objcopy, "-O", "binary", str(elf), str(raw)], check=True)
        image = raw.read_bytes()
        if len(image) < 24 or image[:4] != b"UMP1":
            raise SystemExit("C++ probe is not a UMP1 image")
        entry, img_size, bss_size, _heap, _ro = struct.unpack_from(
            "<IIIII", image, 4)
        if entry >= img_size or img_size + bss_size > 0x1400000:
            raise SystemExit("bad C++ UMP1 header")

        fs = MINIFS.read_bytes()
        count = struct.unpack_from("<H", fs, 4)[0]
        files: list[tuple[str, bytes]] = []
        for i in range(count):
            base = 8 + i * 24
            name = fs[base:base + 16].split(b"\0", 1)[0].decode("ascii")
            lba, size = struct.unpack_from("<II", fs, base + 16)
            off = (lba - FS_LBA) * 512
            files.append((name, fs[off:off + size]))
        files.append(("CXXPROBE.BIN", image))
        newfs = build_minifs(files)
        full = bytearray(IMAGE.read_bytes())
        if len(full) != 1_474_560:
            raise SystemExit("bad MiniOS-C.img size")
        full[FS_OFFSET:FS_OFFSET + len(newfs)] = newfs
        full[FS_OFFSET + len(newfs):SAVEFS_LBA * 512] = bytes(
            SAVEFS_LBA * 512 - (FS_OFFSET + len(newfs)))
        test_img = td / "MiniOS-CXX.img"
        test_img.write_bytes(full)

        serial = td / "serial.log"
        p, h = s.boot(test_img, serial, "MiniOS-cxx")
        try:
            time.sleep(2.0)
            h.type("CXXPROBE.BIN\n")
            deadline = time.time() + 20.0
            data = b""
            while time.time() < deadline:
                data = serial.read_bytes() if serial.exists() else b""
                if b"CXX PASS" in data or b"CXX FAIL" in data:
                    break
                time.sleep(0.25)
            if b"CXX PASS" not in data:
                h.cmd("screendump screenshots/cxx-debug.ppm")
                time.sleep(0.3)
                raise AssertionError(
                    f"C++ constructor probe failed (image={img_size}, "
                    f"bss={bss_size}): {data[-500:]!r}")
        finally:
            h.cmd("quit")
            try:
                p.wait(timeout=5)
            except Exception:
                p.kill()
        print(f"CXX PASS: .init_array runner (image={img_size} B, bss={bss_size} B)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
