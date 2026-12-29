#!/usr/bin/env python3
"""Build the experimental 32-bit C kernel (branch v2-protected-c)."""
from __future__ import annotations

import hashlib
import re
import shutil
import struct
import subprocess
import sys
import zlib
from pathlib import Path

from minios_layout import (
    BOOT_SIZE,
    FLOPPY_SIZE,
    FS_LBA,
    FS_MAX_BYTES,
    FS_OFFSET,
    KERNEL_BSS_LIMIT,
    KERNEL_MAX,
    KERNEL_SECTORS,
    PACK_BYTES,
    PACK_OFFSET,
    PACK_SECTORS,
    SAVEFS_LBA,
    STAGE2_LBA,
    STAGE2_OFFSET,
    STAGE2_SIZE,
)

ROOT = Path(__file__).resolve().parent.parent
CDIR = ROOT / "c"
BUILD = CDIR / "build"
IMAGE = ROOT / "MiniOS-C.img"
# In-place UMPZ expansion happens inside the 1 MiB BIG_CODE_PHYS staging
# window, so orig_size + comp_size must fit below the 944 KiB code cap.
UMPZ_LOAD_MAX = 0x000EC000
# M15: when orig + comp does not fit in place the kernel stages the compressed
# payload in MODULE_HEAP (0x200000..0x300000, 1 MiB) and inflates straight into
# BIG_CODE_PHYS, so the payload only has to fit the scratch window.
UMPZ_SCRATCH_MAX = 0x00100000


# MiniFS headroom policy: generic test harnesses inject their own binaries into
# the shipped image (c/tests/minicc_test.py inject()), so the product must never
# fill the region down to the last sector.  This is a hygiene floor only: it
# cannot cover large injectors (the QEMU matrix prunes the base file set
# instead), it just stops the shipped image from silently consuming all slack.
FS_RESERVE_SECTORS = 128


def build_minifs(files: list[tuple[str, Path]]) -> bytes:
    dir_bytes = 8 + len(files) * 24
    dir_sectors = (dir_bytes + 511) // 512
    header = bytearray(b"MFS1") + struct.pack("<HH", len(files), 0)
    entries = bytearray()
    data = bytearray()
    next_lba = FS_LBA + dir_sectors
    for name, path in files:
        payload = path.read_bytes()
        raw_name = name.upper().encode("ascii")
        if len(raw_name) > 15:
            raise SystemExit(f"fs name too long: {name}")
        entries += raw_name.ljust(16, b"\0")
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

def build_pack(files: list[tuple[str, Path]]) -> bytes:
    data_base = 8 + len(files) * 24
    entries = bytearray()
    data = bytearray()
    for name, path in files:
        payload = path.read_bytes()
        offset = data_base + len(data)
        raw_name = name.upper().encode("ascii")
        if len(raw_name) > 15:
            raise SystemExit(f"pack name too long: {name}")
        entries += raw_name.ljust(16, b"\0")
        entries += struct.pack("<II", offset, len(payload))
        data += payload
        while len(data) & 3:
            data.append(0)
    pack = bytearray(b"MPK1")
    pack += struct.pack("<HH", len(files), 0)
    pack += entries
    pack += data
    if len(pack) > PACK_BYTES:
        raise SystemExit(f"program pack too large: {len(pack)} > {PACK_BYTES}")
    pack += bytes(PACK_BYTES - len(pack))
    return bytes(pack)


def compress_umpz(src_path: Path, dst_path: Path) -> tuple[int, int]:
    """Wrap `src_path` in the MiniOS UMPZ container (raw RFC 1951 deflate)."""
    raw = src_path.read_bytes()
    compressor = zlib.compressobj(level=9, wbits=-15)
    payload = compressor.compress(raw) + compressor.flush()
    header = b"UMPZ" + struct.pack("<III", len(raw), len(payload),
                                   zlib.adler32(raw) & 0xFFFFFFFF)
    dst_path.write_bytes(header + payload)
    return len(raw), len(payload)


def wrap_mex1_umpz(src_ump1: Path, dst_mex: Path, app_name: str,
                   flags: int = 1) -> tuple[int, int]:
    """Wrap a validated UMP1 image in a 64-byte MEX1 header + UMPZ container."""
    raw = src_ump1.read_bytes()
    if len(raw) < 24 or raw[:4] != b"UMP1":
        raise SystemExit(f"[mex1] {src_ump1} has no valid UMP1 header")
    entry_off, image_size, bss_size, heap_size, ro_size = struct.unpack_from(
        "<IIIII", raw, 4)
    if image_size == 0 or image_size > len(raw) or entry_off >= image_size:
        raise SystemExit(
            f"[mex1] {src_ump1} invalid UMP1 dims: image={image_size} "
            f"entry={entry_off} file={len(raw)}")
    payload = raw[:image_size]
    name_bytes = app_name.encode("ascii")[:15].ljust(16, b"\0")
    crc = zlib.adler32(payload) & 0xFFFFFFFF
    mex_hdr = (
        b"MEX1"
        + struct.pack("<HHIIIIII", 1, 64, flags, entry_off, image_size,
                      bss_size, heap_size, ro_size)
        + name_bytes
        + struct.pack("<IIII", crc, 0, 0, 0)
    )
    assert len(mex_hdr) == 64
    mex_raw = mex_hdr + payload
    compressor = zlib.compressobj(level=9, wbits=-15)
    comp = compressor.compress(mex_raw) + compressor.flush()
    umpz_hdr = b"UMPZ" + struct.pack("<III", len(mex_raw), len(comp),
                                     zlib.adler32(mex_raw) & 0xFFFFFFFF)
    dst_mex.write_bytes(umpz_hdr + comp)
    return len(mex_raw), len(comp)


def print_umpz(label: str, raw_size: int, comp_size: int) -> None:
    packed = 16 + comp_size
    # M15: the inflated image lives in the 944 KiB BIG_CODE_PHYS window while
    # the compressed payload is staged in MODULE_HEAP (1 MiB), so the two are
    # no longer forced to share a single buffer.
    if raw_size > UMPZ_LOAD_MAX:
        raise SystemExit(
            f"[umpz] {label}: raw {raw_size:,} exceeds the 944 KiB code "
            f"window 0x{UMPZ_LOAD_MAX:x}")
    if comp_size > UMPZ_SCRATCH_MAX:
        raise SystemExit(
            f"[umpz] {label}: compressed payload {comp_size:,} exceeds the "
            f"1 MiB scratch window 0x{UMPZ_SCRATCH_MAX:x}")
    saved = raw_size - packed
    pct = 100.0 * saved / raw_size
    print(f"[umpz] {label}: raw {raw_size:,} B -> UMPZ {packed:,} B "
          f"(payload {comp_size:,} B, saved {saved:,} B, {pct:.1f}%)")


def find_tool(names: list[str], extra: list[Path]) -> str:
    for name in names:
        found = shutil.which(name)
        if found:
            return found
    for path in extra:
        if path.exists():
            return str(path)
    raise SystemExit(f"tool not found: {names} / {extra}")


def run(args: list[str], cwd: Path = CDIR) -> None:
    print("$", " ".join(str(a) for a in args))
    subprocess.run(args, cwd=cwd, check=True)


def main() -> int:
    BUILD.mkdir(parents=True, exist_ok=True)

    nasm = find_tool(["nasm"], [ROOT / "tools" / "nasm-2.16.03" / "nasm.exe"])
    clang = find_tool(["clang"], [
        Path("C:/msys64/ucrt64/bin/clang.exe"),
        Path("C:/msys64/usr/bin/clang.exe"),
    ])
    ld = find_tool(["ld.lld", "ld.lld.exe"], [
        Path("C:/msys64/ucrt64/bin/ld.lld.exe"),
    ])
    lld_link = find_tool(["lld-link", "lld-link.exe"], [
        Path("C:/msys64/ucrt64/bin/lld-link.exe"),
    ])
    objdump = find_tool(["objdump"], [
        Path("C:/msys64/ucrt64/bin/objdump.exe"),
        Path("C:/msys64/usr/bin/objdump.exe"),
    ])
    objcopy = find_tool(["objcopy"], [
        Path("C:/msys64/ucrt64/bin/objcopy.exe"),
        Path("C:/msys64/usr/bin/objcopy.exe"),
    ])

    boot = BUILD / "boot.bin"
    boot_mbr = BUILD / "boot_mbr.bin"
    boot_hybrid15 = BUILD / "boot_hybrid15.bin"
    stage2 = BUILD / "stage2.bin"
    entry = BUILD / "entry.o"
    interrupts_o = BUILD / "interrupts.o"
    user_bin = BUILD / "user.bin"
    user_blob_o = BUILD / "user_blob.o"
    usermode_o = BUILD / "usermode.o"
    task_a_bin = BUILD / "task_a.bin"
    task_b_bin = BUILD / "task_b.bin"
    task_c_bin = BUILD / "task_c.bin"
    disk_task_bin = BUILD / "disk_task.bin"
    modtest_bin = BUILD / "modtest.bin"
    umtest_bin = BUILD / "umtest.bin"
    parent_bin = BUILD / "parent.bin"
    parent_block_bin = BUILD / "parent_block.bin"
    fd_test_bin = BUILD / "fd_test.bin"
    child5_bin = BUILD / "child5.bin"
    parent_status_bin = BUILD / "parent_status.bin"
    ramfs_test_bin = BUILD / "ramfs_test.bin"
    arg_child_bin = BUILD / "arg_child.bin"
    parent_args_bin = BUILD / "parent_args.bin"
    heap_test_bin = BUILD / "heap_test.bin"
    term_test_bin = BUILD / "term_test.bin"
    bigarg_bin = BUILD / "bigarg.bin"
    bigwrite_bin = BUILD / "bigwrite.bin"
    dir_test_bin = BUILD / "dir_test.bin"
    spin_test_bin = BUILD / "spin_test.bin"
    big512_bin = BUILD / "big512.bin"
    brk_bin = BUILD / "brk_test.bin"
    crash_test_bin = BUILD / "crash_test.bin"
    div0_test_bin = BUILD / "div0_test.bin"
    sched_o = BUILD / "sched.o"
    gui_o = BUILD / "gui.o"
    fdc_o = BUILD / "fdc.o"
    pci_o = BUILD / "pci.o"
    xhci_o = BUILD / "xhci.o"
    ata_o = BUILD / "ata.o"
    ahci_o = BUILD / "ahci.o"
    nvme_o = BUILD / "nvme.o"
    blk_o = BUILD / "blk.o"
    fat32_o = BUILD / "fat32.o"
    e1000_o = BUILD / "e1000.o"
    net_o = BUILD / "net.o"
    sb16_o = BUILD / "sb16.o"
    kernel_o = BUILD / "kernel.o"
    umpz_o = BUILD / "umpz.o"
    kernel_elf = BUILD / "kernel.elf"
    kernel_bin = BUILD / "kernel.bin"

    run([nasm, "-f", "bin", "-o", str(boot), "boot.asm"])
    run([nasm, "-f", "bin", "-o", str(boot_mbr), "boot_mbr.asm"])
    run([nasm, "-f", "bin", "-o", str(boot_hybrid15), "boot_hybrid15.asm"])
    run([nasm, "-f", "bin", "-o", str(stage2), "stage2.asm"])
    run([nasm, "-f", "elf32", "-o", str(entry), "entry.asm"])
    run([nasm, "-f", "elf32", "-o", str(interrupts_o), "interrupts.asm"])
    run([nasm, "-f", "bin", "-o", str(user_bin), "user.asm"])
    run([nasm, "-f", "elf32", "-o", str(user_blob_o), "user_blob.asm"])
    run([nasm, "-f", "elf32", "-o", str(usermode_o), "usermode.asm"])
    run([nasm, "-f", "bin", "-o", str(task_a_bin), "task_a.asm"])
    run([nasm, "-f", "bin", "-o", str(task_b_bin), "task_b.asm"])
    run([nasm, "-f", "bin", "-o", str(task_c_bin), "task_c.asm"])
    run([nasm, "-f", "bin", "-o", str(disk_task_bin), "disk_task.asm"])
    run([nasm, "-f", "bin", "-o", str(modtest_bin), "modtest.asm"])
    run([nasm, "-f", "bin", "-o", str(umtest_bin), "umtest.asm"])
    run([nasm, "-f", "bin", "-o", str(parent_bin), "parent_test.asm"])
    run([nasm, "-f", "bin", "-o", str(parent_block_bin), "parent_block.asm"])
    run([nasm, "-f", "bin", "-o", str(fd_test_bin), "fd_test.asm"])
    run([nasm, "-f", "bin", "-o", str(child5_bin), "child5.asm"])
    run([nasm, "-f", "bin", "-o", str(parent_status_bin), "parent_status.asm"])
    run([nasm, "-f", "bin", "-o", str(ramfs_test_bin), "ramfs_test.asm"])
    run([nasm, "-f", "bin", "-o", str(arg_child_bin), "arg_child.asm"])
    run([nasm, "-f", "bin", "-o", str(parent_args_bin), "parent_args.asm"])
    run([nasm, "-f", "bin", "-o", str(heap_test_bin), "heap_test.asm"])
    run([nasm, "-f", "bin", "-o", str(term_test_bin), "term_test.asm"])
    run([nasm, "-f", "bin", "-o", str(bigarg_bin), "bigarg.asm"])
    run([nasm, "-f", "bin", "-o", str(bigwrite_bin), "bigwrite.asm"])
    run([nasm, "-f", "bin", "-o", str(dir_test_bin), "dir_test.asm"])
    run([nasm, "-f", "bin", "-o", str(spin_test_bin), "spin_test.asm"])
    run([nasm, "-f", "bin", "-o", str(big512_bin), "big512.asm"])
    run([nasm, "-f", "bin", "-o", str(brk_bin), "brk_test.asm"])
    run([nasm, "-f", "bin", "-o", str(crash_test_bin), "crash_test.asm"])
    run([nasm, "-f", "bin", "-o", str(div0_test_bin), "div0_test.asm"])
    run([nasm, "-f", "elf32", "-o", str(sched_o), "sched.asm"])
    kernel_cflags = [
        "--target=i386-unknown-none-elf", "-m32", "-march=i586",
        "-ffreestanding", "-fno-pic", "-fno-pie", "-fno-stack-protector",
        "-fno-builtin", "-fno-asynchronous-unwind-tables", "-fno-unwind-tables",
        "-mno-sse", "-mno-mmx", "-mno-80387", "-msoft-float",
        "-Oz", "-flto", "-fmerge-all-constants", "-ffunction-sections",
        "-fdata-sections", "-fno-omit-frame-pointer", "-fno-unroll-loops",
        "-Wall", "-Wextra", "-Werror",
    ]
    for src_name, obj_path in [
        ("kernel.c", kernel_o),
        ("umpz.c", umpz_o),
        ("gui.c", gui_o),
        ("fdc.c", fdc_o),
        ("pci.c", pci_o),
        ("xhci.c", xhci_o),
        ("ata.c", ata_o),
        ("ahci.c", ahci_o),
        ("nvme.c", nvme_o),
        ("blk.c", blk_o),
        ("fat32.c", fat32_o),
        ("e1000.c", e1000_o),
        ("net.c", net_o),
        ("sb16.c", sb16_o),
    ]:
        run([clang, *kernel_cflags, "-c", src_name, "-o", str(obj_path)])
    run([
        ld, "-m", "elf_i386", "-T", "linker.ld",
        "--gc-sections", "--icf=all", "-Map", str(BUILD / "kernel.map"), "-o", str(kernel_elf), str(entry), str(interrupts_o),
        str(usermode_o), str(sched_o), str(user_blob_o),
        str(kernel_o), str(umpz_o), str(gui_o), str(fdc_o),
        str(pci_o), str(xhci_o), str(ata_o), str(ahci_o), str(nvme_o), str(blk_o), str(fat32_o),
        str(e1000_o), str(net_o), str(sb16_o),
    ])
    run([objcopy, "-O", "binary", str(kernel_elf), str(kernel_bin)])
    kernel_data = kernel_bin.read_bytes()
    syms = subprocess.check_output([objdump, "-t", str(kernel_elf)], text=True)
    m = re.search(r"^([0-9a-fA-F]+)\s+g\s+.*__bss_end$", syms, re.MULTILINE)
    if not m:
        raise SystemExit("[kernel] __bss_end symbol missing from kernel.elf")
    bss_end = int(m.group(1), 16)
    code_left = KERNEL_MAX - len(kernel_data)
    bss_left = KERNEL_BSS_LIMIT - bss_end
    print(f"[kernel] code {len(kernel_data):,} B / {KERNEL_MAX:,} B, BSS end 0x{bss_end:x}, "
          f"headroom code {code_left:,} B / BSS {bss_left:,} B")
    if bss_end >= KERNEL_BSS_LIMIT:
        raise SystemExit(f"[kernel] BSS overflow: 0x{bss_end:x} >= 0x{KERNEL_BSS_LIMIT:x}")
    if len(kernel_data) > KERNEL_MAX:
        raise SystemExit(f"[kernel] binary too large: {len(kernel_data):,} > {KERNEL_MAX:,} bytes")

    boot_data = boot.read_bytes()
    stage2_data = stage2.read_bytes()
    if len(boot_data) != BOOT_SIZE:
        raise SystemExit(f"boot sector is {len(boot_data)} bytes, expected 512")
    if len(stage2_data) != STAGE2_SIZE:
        raise SystemExit(f"stage2 sector is {len(stage2_data)} bytes, expected 512")

    from build_mpy import build_mpy
    mpy_bin = build_mpy(stage_to_c_build=True)

    # Milestone M5: cross-compile the in-guest self-hosted MiniCC compiler.
    sys.path.insert(0, str(CDIR / "minicc"))
    from build_minicc import build_cc, build_host
    cc_bin = build_cc(stage_to_c_build=True)
    print(f"[minicc] CC.BIN size {cc_bin.stat().st_size:,} bytes "
          f"(staged at {(CDIR / 'build' / 'cc.bin').relative_to(ROOT)})")

    # Phase 2B: the official SDK demo application.  The host MiniCC emits a
    # 64-byte `MEX1` header plus the shared MiniCC runtime payload; the SDK
    # then wraps it in the same `UMPZ` (raw DEFLATE) container as MPY/CC so a
    # polished GUI app costs only ~7 KB of the 1.44 MB floppy.
    host_cc = build_host()
    demo_mex = BUILD / "demo.mex"
    run([
        sys.executable, str(ROOT / "sdk" / "minios-sdk.py"), "build",
        str(ROOT / "sdk" / "templates" / "gui_bounce" / "main.c"),
        "-o", str(demo_mex), "--gui", "--slim", "-O1",
        "--name", "Bounce Demo", "--cc", str(host_cc),
    ])
    print(f"[demo]  DEMO.MEX {demo_mex.stat().st_size:,} bytes "
          f"(MEX1 payload inside UMPZ)")

    # Phase 3: Ring-3 interactive shell built with MiniOS SDK v1.
    shell_mex = BUILD / "shell.mex"
    run([
        sys.executable, str(ROOT / "sdk" / "minios-sdk.py"), "build",
        str(ROOT / "sdk" / "apps" / "shell" / "main.c"),
        "-o", str(shell_mex), "--slim", "-O1",
        "--name", "MiniOS Shell", "--cc", str(host_cc),
    ])
    print(f"[shell] SHELL.MEX {shell_mex.stat().st_size:,} bytes "
          f"(MEX1 payload inside UMPZ)")

    # Phase 4A/4B: Native C Ring-3 system utilities & GUI apps replacing Python pylib tools.
    edit_mex = BUILD / "edit.mex"
    xxd_mex = BUILD / "xxd.mex"
    top_mex = BUILD / "top.mex"
    paint_mex = BUILD / "paint.mex"
    games_mex = BUILD / "games.mex"
    bench_mex = BUILD / "bench.mex"
    files_mex = BUILD / "files.mex"
    settings_mex = BUILD / "settings.mex"
    uikit_mex = BUILD / "uikit.mex"
    notepad_mex = BUILD / "notepad.mex"
    calc_mex = BUILD / "calc.mex"
    clock_mex = BUILD / "clock.mex"
    net_mex = BUILD / "net.mex"
    web_mex = BUILD / "web.mex"
    play_mex = BUILD / "play.mex"
    multiwin_mex = BUILD / "multiwin.mex"
    uidemo_mex = BUILD / "uidemo.mex"
    fdemo_mex = BUILD / "fdemo.mex"
    wdemo_mex = BUILD / "wdemo.mex"
    closetest_mex = BUILD / "closetest.mex"
    modaltest_mex = BUILD / "modaltest.mex"
    threadlab_mex = BUILD / "threads.mex"
    for src_rel, out_path, app_name, extra in [
        ("sdk/apps/edit/main.c", edit_mex, "MiniOS Edit", []),
        ("sdk/apps/xxd/main.c", xxd_mex, "MiniOS Hex", []),
        ("sdk/apps/top/main.c", top_mex, "MiniOS Top", []),
        ("sdk/apps/paint/main.c", paint_mex, "MiniOS Paint", ["--gui"]),
        ("sdk/apps/games/main.c", games_mex, "MiniOS Games", ["--gui"]),
        ("sdk/apps/bench/main.c", bench_mex, "MiniOS Bench", []),
        ("sdk/apps/files/main.c", files_mex, "MiniOS Files", ["--gui"]),
        ("sdk/apps/settings/main.c", settings_mex, "MiniOS Settings", ["--gui"]),
        ("sdk/apps/uikit/main.c", uikit_mex, "MiniOS UIKit", ["--gui"]),
        ("sdk/apps/notepad/main.c", notepad_mex, "MiniOS Notepad", ["--gui"]),
        ("sdk/apps/calc/main.c", calc_mex, "MiniOS Calc", ["--gui"]),
        ("sdk/apps/clock/main.c", clock_mex, "MiniOS Clock", ["--gui"]),
        ("sdk/apps/net/main.c", net_mex, "MiniOS Net", []),
        ("sdk/apps/web/main.c", web_mex, "MiniOS Web", ["--gui"]),
        ("sdk/apps/play/main.c", play_mex, "MiniOS Play", ["--gui"]),
        ("sdk/apps/multiwin/main.c", multiwin_mex, "MiniOS MultiWin", ["--gui"]),
        ("sdk/apps/uidemo/main.c", uidemo_mex, "MiniOS UiApp", ["--gui"]),
        ("sdk/apps/fdemo/main.c", fdemo_mex, "MiniOS FileDialog", ["--gui"]),
        ("sdk/apps/wdemo/main.c", wdemo_mex, "MiniOS Widgets", ["--gui"]),
        ("sdk/apps/closetest/main.c", closetest_mex, "MiniOS CloseTest", ["--gui"]),
        ("sdk/apps/modaltest/main.c", modaltest_mex, "MiniOS ModalTest", ["--gui"]),
        ("sdk/apps/threads/main.c", threadlab_mex, "MiniOS Threads", ["--gui"]),
    ]:
        run([
            sys.executable, str(ROOT / "sdk" / "minios-sdk.py"), "build",
            str(ROOT / src_rel), "-o", str(out_path), "--slim", "-O1",
            "--name", app_name, "--cc", str(host_cc), *extra,
        ])
        print(f"[mex]   {out_path.name.upper()} {out_path.stat().st_size:,} bytes (MEX1+UMPZ)")

    # M12a / Phase 4C: pack compressed MPY.BIN + CC.MEX (MEX1+UMPZ) into MiniFS.
    # The kernel inflates them transparently on cold load; warm cache hits stay
    # uncompressed.
    mpy_umpz = BUILD / "mpy.umpz"
    cc_mex = BUILD / "cc.mex"
    big512_umpz = BUILD / "big512.umpz"
    umtest_umpz = BUILD / "umtest.umpz"
    print_umpz("MPY.BIN", *compress_umpz(CDIR / "build" / "mpy.bin", mpy_umpz))
    print_umpz("CC.MEX", *wrap_mex1_umpz(CDIR / "build" / "cc.bin", cc_mex,
                                         "MiniCC", flags=1))
    # M20 slimming: the two large plain MiniFS test payloads compress so well
    # that storing them as UMPZ frees ~300 KB of the 1.44 MB floppy.  The
    # kernel inflates them transparently in fs_load_file_to(), exactly like
    # MPY.BIN / CC.BIN above, so the guest command names stay unchanged.
    print_umpz("BIG512.BIN", *compress_umpz(big512_bin, big512_umpz))
    print_umpz("UMTEST.BIN", *compress_umpz(umtest_bin, umtest_umpz))

    pack = build_pack([
        ("A.BIN", task_a_bin),
        ("B.BIN", task_b_bin),
        ("C.BIN", task_c_bin),
        ("HELLO.BIN", user_bin),
    ])

    image = bytearray(FLOPPY_SIZE)
    image[0:BOOT_SIZE] = boot_data
    image[BOOT_SIZE:BOOT_SIZE + len(kernel_data)] = kernel_data
    fs = build_minifs([
        ("DISK.BIN", disk_task_bin),
        ("HELLO.BIN", user_bin),
        ("MODTEST.BIN", modtest_bin),
        ("UMTEST.BIN", umtest_umpz),
        ("MPY.BIN", mpy_umpz),
        ("PARENT.BIN", parent_bin),
        ("PARENT2.BIN", parent_block_bin),
        ("FD.BIN", fd_test_bin),
        ("CHILD5.BIN", child5_bin),
        ("STATUS.BIN", parent_status_bin),
        ("RAMFS.BIN", ramfs_test_bin),
        ("ARG.BIN", arg_child_bin),
        ("ARGS.BIN", parent_args_bin),
        ("HEAP.BIN", heap_test_bin),
        ("TERM.BIN", term_test_bin),
        ("BIGARG.BIN", bigarg_bin),
        ("BIGWRITE.BIN", bigwrite_bin),
        ("DIR.BIN", dir_test_bin),
        ("SPIN.BIN", spin_test_bin),
        ("BIG512.BIN", big512_umpz),
        ("BRK.BIN", brk_bin),
        ("CRASH.BIN", crash_test_bin),
        ("DIV0.BIN", div0_test_bin),
        ("TEST.TXT", CDIR / "test.txt"),
        ("DEMO.MEX", demo_mex),
        ("SHELL.MEX", shell_mex),
        ("EDIT.MEX", edit_mex),
        ("XXD.MEX", xxd_mex),
        ("TOP.MEX", top_mex),
        ("PAINT.MEX", paint_mex),
        ("GAMES.MEX", games_mex),
        ("BENCH.MEX", bench_mex),
        ("FILES.MEX", files_mex),
        ("SETTINGS.MEX", settings_mex),
        ("UIKIT.MEX", uikit_mex),
        ("NOTEPAD.MEX", notepad_mex),
        ("CALC.MEX", calc_mex),
        ("CLOCK.MEX", clock_mex),
        ("NET.MEX", net_mex),
        ("WEB.MEX", web_mex),
        ("PLAY.MEX", play_mex),
        ("MULTIWIN.MEX", multiwin_mex),
        ("UIDEMO.MEX", uidemo_mex),
        ("FDEMO.MEX", fdemo_mex),
        ("WDEMO.MEX", wdemo_mex),
        ("CLOSETEST.MEX", closetest_mex),
        ("MODALTEST.MEX", modaltest_mex),
        ("THREADS.MEX", threadlab_mex),
        ("CC.MEX", cc_mex),
        ("HELLO.C", CDIR / "minicc" / "examples" / "HELLO.C"),
        ("DRAW.C", CDIR / "minicc" / "examples" / "DRAW.C"),
    ])
    # Enforce the MiniFS headroom before anything is written to disk: a failed
    # build must not leave a budget-breaking MiniOS-C.img behind.
    fs_sectors_total = SAVEFS_LBA - FS_LBA
    fs_sectors_free = fs_sectors_total - len(fs) // 512
    if fs_sectors_free < FS_RESERVE_SECTORS:
        raise SystemExit(
            f"[minifs] free {fs_sectors_free} sectors "
            f"({fs_sectors_free * 512:,} bytes) < reserve "
            f"{FS_RESERVE_SECTORS} sectors ({FS_RESERVE_SECTORS * 512:,} bytes)")

    pack_bin = BUILD / "pack.bin"
    minifs_bin = BUILD / "minifs.bin"
    pack_bin.write_bytes(pack)
    minifs_bin.write_bytes(fs)

    image[PACK_OFFSET:PACK_OFFSET + len(pack)] = pack
    image[STAGE2_OFFSET:STAGE2_OFFSET + STAGE2_SIZE] = stage2_data
    image[FS_OFFSET:FS_OFFSET + len(fs)] = fs
    if len(image) != FLOPPY_SIZE:
        raise SystemExit(
            f"[image] internal image buffer is {len(image)} bytes, "
            f"expected {FLOPPY_SIZE}")
    IMAGE.write_bytes(image)
    if IMAGE.stat().st_size != FLOPPY_SIZE:
        raise SystemExit(
            f"[image] {IMAGE.name} is {IMAGE.stat().st_size} bytes, "
            f"expected {FLOPPY_SIZE}")

    # Build standalone 64-bit UEFI bootloader (BOOTX64.EFI) + FAT16 ESP image
    uefi_dir = CDIR / "uefi"
    tramp_bin = BUILD / "trampoline.bin"
    tramp_inc = BUILD / "trampoline_inc.h"
    bootx64_o = BUILD / "bootx64.o"
    bootx64_efi = BUILD / "BOOTX64.EFI"
    efiboot_img = BUILD / "efiboot.img"
    esp_tree = BUILD / "esp"

    run([nasm, "-f", "bin", "-o", str(tramp_bin), str(uefi_dir / "trampoline.asm")])
    tramp_bytes = tramp_bin.read_bytes()
    if len(tramp_bytes) == 0 or len(tramp_bytes) > 512:
        raise SystemExit(f"[uefi] unexpected trampoline.bin size: {len(tramp_bytes)}")
    tramp_hex = ", ".join(f"0x{b:02X}u" for b in tramp_bytes)
    tramp_inc.write_text(
        f"static const u8 uefi_trampoline_bin[{len(tramp_bytes)}] = {{ {tramp_hex} }};\n",
        encoding="ascii",
    )
    run([
        clang,
        "--target=x86_64-unknown-windows",
        "-ffreestanding",
        "-fno-stack-protector",
        "-mno-stack-arg-probe",
        "-mno-red-zone",
        "-fno-builtin",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-I", str(BUILD),
        "-c", str(uefi_dir / "bootx64.c"),
        "-o", str(bootx64_o),
    ])
    run([
        lld_link,
        "/subsystem:efi_application",
        "/entry:efi_main",
        "/nodefaultlib",
        f"/out:{bootx64_efi}",
        str(bootx64_o),
    ])
    print(f"[uefi]   BOOTX64.EFI: {bootx64_efi.stat().st_size:,} bytes "
          f"(trampoline {len(tramp_bytes)} bytes)")

    run([
        sys.executable, str(ROOT / "tools" / "mkesp.py"),
        "--bootx64", str(bootx64_efi),
        "--kernel", str(kernel_bin),
        "--pack", str(pack_bin),
        "--minifs", str(minifs_bin),
        "--tree-dir", str(esp_tree),
        "-o", str(efiboot_img),
    ], cwd=ROOT)

    iso_path = ROOT / "MiniOS-C.iso"
    run([
        sys.executable, str(ROOT / "tools" / "mkiso.py"),
        "--mbr", str(boot_mbr),
        "--stage15", str(boot_hybrid15),
        "--kernel", str(kernel_bin),
        "--pack", str(pack_bin),
        "--stage2", str(stage2),
        "--minifs", str(minifs_bin),
        "--esp", str(efiboot_img),
        "--base-lba", str(FS_LBA),
        "-o", str(iso_path),
    ], cwd=ROOT)

    digest = hashlib.sha256(image).hexdigest()
    print(f"[boot]   {len(boot_data):>6} bytes (LBA 0)")
    print(f"[kernel] {len(kernel_data):>6} bytes (LBA 1..{KERNEL_SECTORS}, max {KERNEL_MAX})")
    print(f"[pack]   {len(pack):>6} bytes at offset {PACK_OFFSET} (LBA {1+KERNEL_SECTORS}..{KERNEL_SECTORS+PACK_SECTORS})")
    print(f"[stage2] {len(stage2_data):>6} bytes at offset {STAGE2_OFFSET} (LBA {STAGE2_LBA})")
    print(f"[minifs] {len(fs):>6} bytes at offset {FS_OFFSET} (LBA {FS_LBA}..{FS_LBA + len(fs)//512 - 1})")
    print(f"[minifs] used {len(fs) // 512} sectors, free {fs_sectors_free} sectors "
          f"({fs_sectors_free * 512:,} bytes, reserve >= {FS_RESERVE_SECTORS * 512:,}) "
          f"before SAVEFS_LBA {SAVEFS_LBA}")
    print(f"[savefs] {260*512:>6} bytes reserved at LBA {SAVEFS_LBA}..2819")
    print(f"[image]  {IMAGE.name}: {len(image):,} bytes")
    print(f"[sha256] {digest}")
    return 0


if __name__ == "__main__":
    sys.exit(main())






























