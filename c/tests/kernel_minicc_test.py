#!/usr/bin/env python3
"""M17c: boot a 100% MiniCC-compiled MiniOS kernel on a private floppy.

Pipeline
--------
1. Compile the four UNMODIFIED kernel translation units
   (``c/umpz.c``, ``c/fdc.c``, ``c/gui.c``, ``c/kernel.c``) with
   ``c/minicc/build/minicc_host.exe -c``.
2. Link them together with the regular NASM entry/interrupt/scheduler
   objects using the unmodified ``c/linker.ld`` and ``ld.lld``, then check
   ``__bss_end`` and every 4096-byte aligned page table in the linked ELF.
3. Compress the resulting kernel with raw RFC 1951 DEFLATE into the 16-byte
   ``UMPZ`` container and build a tiny self-decompressing bootstrap stub at
   physical ``0x10000``.  The stub's C part and its inflater (``c/umpz.c``)
   are *also* compiled by MiniCC, so the entire image that runs at 3 MiB is
   MiniCC-generated code.
4. Write the stub into LBA 1..256 of a private 1,474,560-byte copy of
   ``MiniOS-C.img``.  The boot sector, program pack, stage 2 and MiniFS stay
   byte-for-byte intact.
5. Boot that private floppy in QEMU and verify:
     * VBE desktop, non-blank screendump,
     * ``selftest`` -> ``[selftest] PASS``,
     * MicroPython Ring-3 marker over COM1,
     * Ring-3 ``CC.BIN`` compiles and runs ``HELLO.C`` inside the OS,
     * a warmed compile/exec cycle leaks zero kernel frames,
     * forced 320x200 VGA fallback boots, renders and passes ``selftest``.

Only processes started by this script are ever stopped (never by image name),
every QEMU uses a dynamically allocated monitor port, and the private floppy
images are deleted in ``finally``.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CDIR = ROOT / "c"
IMAGE = ROOT / "MiniOS-C.img"
HOST_EXE = CDIR / "minicc" / "build" / "minicc_host.exe"
MINICC_BUILD = CDIR / "minicc" / "build_minicc.py"

# M18: optimisation level passed to every MiniCC invocation.  `-O0` (the
# default) keeps the exact unoptimized code generator output.
OPT_FLAGS: list[str] = []


def _opt_argv(argv):
    """Allow `--opt -O1`: argparse would read `-O1` as an option."""
    out = []
    i = 0
    while i < len(argv):
        if argv[i] == "--opt" and i + 1 < len(argv):
            out.append("--opt=" + argv[i + 1])
            i += 2
            continue
        out.append(argv[i])
        i += 1
    return out
sys.path.insert(0, str(CDIR))
from minios_layout import (
    FLOPPY_SIZE,
    FS_LBA,
    FS_OFFSET,
    KERNEL_LBA,
    KERNEL_MAX as KERNEL_WINDOW,
    KERNEL_SECTORS,
    STAGE2_LBA,
)

LINKER_LD = CDIR / "linker.ld"
QEMU = Path(os.environ.get(
    "MINIOS_QEMU",
    shutil.which("qemu-system-i386") or (
        r"C:\msys64\ucrt64\bin\qemu-system-i386.exe" if os.name == "nt" else "qemu-system-i386"
    ),
))

PACK_FIRST_LBA = KERNEL_SECTORS + 1
STAGE2_FORCE_VGA_OFF = 0x1FD                   # c/stage2.asm force_vga byte
STUB_DST = 0x00300000
STUB_DST_MAX = 0x000F0000
STUB_SCRATCH = 0x00200000
STUB_SCRATCH_MAX = 0x00100000
ALIGNED_SYMBOLS = (
    "boot_pd0",
    "boot_pt0",
    "page_table1",
    "direct_pt",
    "kmap_pt",
    "task_kernel_pt",
    "sched_safe_pd0",
    "sched_safe_pt",
)

KEYMAP = {
    " ": "spc", "\n": "ret", "-": "minus", ".": "dot", "/": "slash",
    "=": "equal", "*": "shift-8", "(": "shift-9", ")": "shift-0",
    "+": "shift-equal", ":": "shift-semicolon", "_": "shift-minus",
    ",": "comma", ";": "semicolon", "'": "apostrophe", "\\": "backslash",
    "[": "bracket_left", "]": "bracket_right", "<": "shift-comma",
    ">": "shift-dot", "\"": "shift-apostrophe", "{": "shift-bracket_left",
    "}": "shift-bracket_right", "!": "shift-1", "@": "shift-2",
    "#": "shift-3", "$": "shift-4", "%": "shift-5", "^": "shift-6",
    "&": "shift-7", "|": "shift-backslash", "?": "shift-slash",
    "~": "shift-grave_accent",
}

# Guest programs only return to the shell after the child exits; leaving a
# little slack avoids losing the keystrokes of the next command.
GUEST_SETTLE = 0.5
SPAWNED_QEMU: list[subprocess.Popen] = []


# ---------------------------------------------------------------------------
# Small utilities
# ---------------------------------------------------------------------------

def find_tool(names: list[str], extra: list[Path]) -> str:
    for name in names:
        found = shutil.which(name)
        if found:
            return found
    for path in extra:
        if path.exists():
            return str(path)
    raise SystemExit(f"tool not found: {names} / {extra}")


def run(args: list[str], cwd: Path = ROOT) -> None:
    printable = " ".join(str(a) for a in args)
    print(f"$ {printable}", flush=True)
    subprocess.run([str(a) for a in args], cwd=str(cwd), check=True)


def free_port() -> int:
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
    sock.close()
    return port


def log_bytes(path: Path) -> bytes:
    try:
        return path.read_bytes()
    except OSError:
        return b""


def log_size(path: Path) -> int:
    try:
        return path.stat().st_size
    except OSError:
        return 0


def wait_serial(log: Path, token: bytes, offset: int = 0,
                timeout: float = 60.0, label: str = "") -> None:
    deadline = time.time() + timeout
    while time.time() < deadline:
        data = log_bytes(log)[offset:]
        idx = data.find(token)
        if idx >= 0 and b"\n" in data[idx:]:
            return
        time.sleep(0.1)
    what = label or token.decode("ascii", "replace")
    tail = log_bytes(log)[-3000:].decode("ascii", "replace")
    raise AssertionError(
        f"timed out waiting for {what!r}; serial tail:\n{tail}")


def wait_boot(session: "GuestSession", timeout: float = 40.0) -> None:
    """Wait for the real kernel's mouse probe line, then let the UI settle."""
    wait_serial(session.log, b"[mouse]", 0, timeout, "kernel boot marker")
    time.sleep(1.0)


def read_ppm(path: Path) -> tuple[int, int, bytes]:
    data = path.read_bytes()
    if not data.startswith(b"P6"):
        raise AssertionError(f"{path.name}: not a binary PPM (P6)")
    # Parse the header by hand: bytes.split(None, 4) would eat a leading
    # whitespace byte of the raster (the first pixel byte can be 0x09/0x0B
    # and friends), leaving every 1024x768 dump one byte short.
    white = b" \t\r\n\v\f"
    pos = 2
    fields: list[int] = []
    while len(fields) < 3:
        while pos < len(data) and data[pos] in white:
            pos += 1
        start = pos
        while pos < len(data) and data[pos] not in white:
            pos += 1
        if start == pos:
            raise AssertionError(f"{path.name}: truncated PPM header")
        fields.append(int(data[start:pos]))
    pos += 1  # exactly one whitespace byte separates maxval from the raster
    width, height, _maxval = fields
    pixels = data[pos:]
    need = width * height * 3
    if len(pixels) < need:
        raise AssertionError(
            f"{path.name}: {len(pixels)} pixel bytes < {need}")
    return width, height, pixels[:need]


def assert_screendump(path: Path, expected: list[tuple[int, int]],
                      label: str) -> tuple[int, int]:
    width, height, pixels = read_ppm(path)
    if (width, height) not in expected:
        raise AssertionError(
            f"{label}: screendump is {width}x{height}, expected {expected}")
    if len(set(pixels)) <= 2:
        raise AssertionError(f"{label}: screendump is blank")
    return width, height


def elf_symbols(objdump: str, elf: Path) -> dict[str, int]:
    text = subprocess.check_output([objdump, "-t", str(elf)], text=True)
    symbols: dict[str, int] = {}
    for line in text.splitlines():
        parts = line.split()
        if len(parts) < 5:
            continue
        if not re.fullmatch(r"[0-9a-fA-F]+", parts[0]):
            continue
        name = parts[-1]
        if name in ("*UND*", "*ABS*", "ABS", "UND"):
            continue
        try:
            addr = int(parts[0], 16)
        except ValueError:
            continue
        symbols.setdefault(name, addr)
    return symbols


# ---------------------------------------------------------------------------
# Kernel compilation and link
# ---------------------------------------------------------------------------

def ensure_host_compiler() -> None:
    if HOST_EXE.exists():
        return
    print("[kernel-minicc] minicc_host.exe missing; building --host")
    subprocess.run([sys.executable, str(MINICC_BUILD), "--host"],
                   cwd=str(ROOT), check=True)
    if not HOST_EXE.exists():
        raise SystemExit(f"missing host compiler: {HOST_EXE}")


def compile_kernel_objects(td: Path) -> dict[str, Path]:
    """Compile the kernel C files with MiniCC."""
    objects: dict[str, Path] = {}
    for stem in ("umpz", "fdc", "pci", "xhci", "ata", "ahci", "nvme", "blk", "fat32", "e1000", "net", "sb16", "gui", "kernel"):
        src = CDIR / f"{stem}.c"
        if not src.exists():
            raise SystemExit(f"missing kernel source: {src}")
        out = td / f"{stem}.o"
        run([str(HOST_EXE), *OPT_FLAGS, "-c", "-ffreestanding", "-I", "c",
             f"c/{stem}.c", "-o", str(out)])
        if not out.exists() or out.stat().st_size == 0:
            raise AssertionError(f"MiniCC produced no object for {src.name}")
        header = out.read_bytes()[:20]
        if header[:4] != b"\x7fELF":
            raise AssertionError(
                f"{out.name}: MiniCC -c did not emit an ELF object")
        if struct.unpack_from("<H", header, 16)[0] != 1:  # ET_REL
            raise AssertionError(
                f"{out.name}: MiniCC object is not ET_REL")
        print(f"[kernel-minicc] {src.name} -> {out.name} "
              f"({out.stat().st_size:,} B, MiniCC ELF32 relocatable)")
        objects[stem] = out
    return objects


def _assemble_user_blob(td: Path, nasm: str) -> Path:
    """Build user.bin + user_blob.o privately (no writes into c/build)."""
    user_bin = td / "user.bin"
    run([nasm, "-f", "bin", "-o", str(user_bin), "user.asm"], cwd=CDIR)
    blob_asm = td / "user_blob_local.asm"
    blob_asm.write_text(
        "; private M17c copy: embed the freshly assembled user.bin\n"
        "        BITS 32\n"
        "        section .rodata\n"
        "        global user_blob_start\n"
        "        global user_blob_end\n"
        "user_blob_start:\n"
        f'        incbin "{user_bin.as_posix()}"\n'
        "user_blob_end:\n",
        encoding="ascii")
    obj = td / "user_blob.o"
    run([nasm, "-f", "elf32", "-o", str(obj), str(blob_asm)], cwd=td)
    return obj


def stage_nasm_objects(td: Path) -> list[Path]:
    """Use the existing build objects, refreshing them privately if stale."""
    nasm = find_tool(["nasm"], [ROOT / "tools" / "nasm-2.16.03" / "nasm.exe"])
    objects: list[Path] = []
    for stem in ("entry", "interrupts", "usermode", "sched", "user_blob"):
        src = CDIR / f"{stem}.asm"
        prebuilt = CDIR / "build" / f"{stem}.o"
        fresh_enough = (
            prebuilt.exists()
            and src.exists()
            and prebuilt.stat().st_mtime >= src.stat().st_mtime
        )
        if fresh_enough:
            print(f"[kernel-minicc] using existing {prebuilt.relative_to(ROOT)}")
            objects.append(prebuilt)
            continue
        if stem == "user_blob":
            objects.append(_assemble_user_blob(td, nasm))
            continue
        if not src.exists():
            raise SystemExit(f"missing NASM source: {src}")
        obj = td / f"{stem}.o"
        run([nasm, "-f", "elf32", "-o", str(obj), src.name], cwd=CDIR)
        print(f"[kernel-minicc] assembled fresh {src.name} -> {obj.name}")
        objects.append(obj)
    return objects


# MiniCC lowers 64-bit variable shifts to the same `__ashldi3` /
# `__lshrdi3` / `__ashrdi3` helpers clang does, and the real kernel links
# those from its own runtime.  This boot harness links the kernel with
# bare `ld.lld`, so it supplies equivalent i386 cdecl helpers: the caller
# pushes the low/high value pair followed by the shift count, and the
# result comes back in EDX:EAX.
SHIFT_HELPERS_ASM = r"""; M17c test-only 64-bit shift helpers (i386 cdecl).
        BITS 32
        section .text

; [esp] = ret, [esp+4] = value.lo, [esp+8] = value.hi, [esp+12] = count
%macro LOAD64 0
        mov     ecx, [esp+12]
        mov     eax, [esp+4]
        mov     edx, [esp+8]
%endmacro

        global __ashldi3
__ashldi3:
        LOAD64
        test    ecx, ecx
        jle     .done
        cmp     ecx, 64
        jge     .zero
        cmp     ecx, 32
        jb      .small
        mov     edx, eax
        xor     eax, eax
        sub     ecx, 32
        shl     edx, cl
.done:
        ret
.zero:
        xor     eax, eax
        xor     edx, edx
        ret
.small:
        shld    edx, eax, cl
        shl     eax, cl
        ret

        global __lshrdi3
__lshrdi3:
        LOAD64
        test    ecx, ecx
        jle     .done
        cmp     ecx, 64
        jge     .zero
        cmp     ecx, 32
        jb      .small
        mov     eax, edx
        xor     edx, edx
        sub     ecx, 32
        shr     eax, cl
.done:
        ret
.zero:
        xor     eax, eax
        xor     edx, edx
        ret
.small:
        shrd    eax, edx, cl
        shr     edx, cl
        ret

        global __ashrdi3
__ashrdi3:
        LOAD64
        test    ecx, ecx
        jle     .done
        cmp     ecx, 64
        jge     .sat
        cmp     ecx, 32
        jb      .small
        mov     eax, edx
        sar     edx, 31
        sub     ecx, 32
        sar     eax, cl
.done:
        ret
.sat:
        sar     edx, 31
        mov     eax, edx
        ret
.small:
        shrd    eax, edx, cl
        sar     edx, cl
        ret
"""


def link_minicc_kernel(td: Path, objects: dict[str, Path],
                       nasm_objects: list[Path]) -> tuple[Path, Path]:
    ld = find_tool(["ld.lld", "ld.lld.exe"],
                   [Path(r"C:\msys64\ucrt64\bin\ld.lld.exe")])
    objcopy = find_tool(["objcopy"],
                        [Path(r"C:\msys64\ucrt64\bin\objcopy.exe")])
    nasm = find_tool(["nasm"], [ROOT / "tools" / "nasm-2.16.03" / "nasm.exe"])
    helpers = td / "i64_helpers.o"
    asm = td / "i64_helpers.asm"
    asm.write_text(SHIFT_HELPERS_ASM, encoding="ascii")
    run([nasm, "-f", "elf32", "-o", str(helpers), str(asm)])
    elf = td / "kernel_minicc.elf"
    bin_path = td / "kernel_minicc.bin"
    run([ld, "-m", "elf_i386", "-T", str(LINKER_LD), "--gc-sections",
         "-o", str(elf), *map(str, nasm_objects),
         str(objects["kernel"]), str(objects["umpz"]),
         str(objects["gui"]), str(objects["fdc"]),
         str(objects["pci"]), str(objects["xhci"]), str(objects["ata"]),
         str(objects["ahci"]), str(objects["nvme"]), str(objects["blk"]),
         str(objects["fat32"]), str(objects["e1000"]), str(objects["net"]),
         str(objects["sb16"]), str(helpers)])
    run([objcopy, "-O", "binary", str(elf), str(bin_path)])
    return elf, bin_path


def verify_kernel_elf(elf: Path, bin_path: Path) -> int:
    objdump = find_tool(["objdump"],
                        [Path(r"C:\msys64\ucrt64\bin\objdump.exe")])
    syms = elf_symbols(objdump, elf)
    if "__bss_end" not in syms:
        raise AssertionError("linked kernel has no __bss_end symbol")
    bss_end = syms["__bss_end"]
    if bss_end >= 0x400000:
        raise AssertionError(
            f"__bss_end 0x{bss_end:x} must stay below 0x400000")
    for name in ALIGNED_SYMBOLS:
        if name not in syms:
            raise AssertionError(f"linked kernel has no {name} symbol")
        addr = syms[name]
        if addr % 4096 != 0:
            raise AssertionError(
                f"{name} at 0x{addr:x} is not 4096-byte aligned")
        print(f"[kernel-minicc] {name:<16} 0x{addr:08x} (4 KiB aligned)")
    raw = bin_path.read_bytes()
    if not raw:
        raise AssertionError("objcopy produced an empty kernel image")
    if len(raw) > STUB_DST_MAX:
        raise AssertionError(
            f"kernel image {len(raw):,} B exceeds the stub destination "
            f"window 0x{STUB_DST_MAX:x}")
    print(f"[kernel-minicc] kernel_minicc.bin: {len(raw):,} B, "
          f"__bss_end=0x{bss_end:x}, headroom to 0x400000 "
          f"{0x400000 - bss_end:,} B")
    return len(raw)


# ---------------------------------------------------------------------------
# UMPZ payload and MiniCC-compiled bootstrap stub
# ---------------------------------------------------------------------------

def compress_umpz(raw: bytes) -> bytes:
    compressor = zlib.compressobj(level=9, wbits=-15)
    payload = compressor.compress(raw) + compressor.flush()
    container = (b"UMPZ"
                 + struct.pack("<III", len(raw), len(payload),
                               zlib.adler32(raw) & 0xFFFFFFFF)
                 + payload)
    if len(container) > STUB_DST_MAX:
        raise AssertionError(
            f"UMPZ container {len(container):,} B does not fit the stub "
            f"copy window 0x{STUB_DST_MAX:x}")
    if len(payload) > STUB_SCRATCH_MAX:
        raise AssertionError(
            f"UMPZ payload {len(payload):,} B exceeds the stub scratch "
            f"window 0x{STUB_SCRATCH_MAX:x}")
    print(f"[kernel-minicc] UMPZ: raw {len(raw):,} B -> "
          f"{len(container):,} B (payload {len(payload):,} B)")
    return container


STUB_ENTRY_ASM = r"""; M17c self-decompressing UMPZ kernel loader entry.
        BITS 32
        global _start
        extern stub_main
        extern __stub_bss_start
        extern __stub_bss_end

        section .text.start
_start:
        cli
        mov     esp, 0x90000

        ; Zero the stub's own .bss at 0x40000.
        mov     edi, __stub_bss_start
        mov     ecx, __stub_bss_end
        sub     ecx, edi
        xor     eax, eax
        cld
        rep     stosb

        call    stub_main

.hang:
        cli
        hlt
        jmp     .hang
"""

STUB_MAIN_C = r"""/* M17c: 100% MiniCC-compiled UMPZ bootstrap decompressor.
 * The kernel payload is copied to 0x300000 and inflated there in place; the
 * inflater is the unmodified c/umpz.c built by MiniCC as well.
 */
#include "umpz.h"

extern const unsigned char __umpz_start[];
extern const unsigned char __umpz_end[];

#define STUB_DST        ((unsigned char *)0x00300000u)
#define STUB_DST_MAX    0x000F0000u
#define STUB_SCRATCH    ((unsigned char *)0x00200000u)
#define STUB_SCRATCHMAX 0x00100000u
#ifndef STUB_RAW_LEN
#error STUB_RAW_LEN must be provided by the build
#endif

static void stub_com1(char c)
{
    volatile unsigned char *lsr = (volatile unsigned char *)0x3FDu;
    volatile unsigned char *thr = (volatile unsigned char *)0x3F8u;
    unsigned int guard = 0;

    while ((*lsr & 0x20u) == 0u && guard++ < 1000000u)
        ;
    *thr = (unsigned char)c;
}

static void stub_msg(const char *s)
{
    while (*s)
        stub_com1(*s++);
}

int stub_main(void)
{
    unsigned int len = (unsigned int)(__umpz_end - __umpz_start);
    unsigned int io = len;
    unsigned int i;

    for (i = 0; i < len; i++)
        STUB_DST[i] = __umpz_start[i];

    stub_msg("STUB:START\n");
    if (!umpz_maybe_inflate_scratch(STUB_DST, STUB_DST_MAX,
                                    STUB_SCRATCH, STUB_SCRATCHMAX, &io)) {
        stub_msg("STUB:INFLATE-FAIL\n");
        return 1;
    }
    if (io != (unsigned int)STUB_RAW_LEN) {
        stub_msg("STUB:LEN-MISMATCH\n");
        return 1;
    }
    stub_msg("STUB:OK\n");

    ((void (*)(void))0x00300000u)();
    return 0;
}
"""

STUB_PAYLOAD_ASM = r"""; M17c: embedded UMPZ kernel payload.
        BITS 32
        section .payload
        incbin "kernel_minicc.umpz"
"""

STUB_LD = r"""OUTPUT_FORMAT(elf32-i386)
ENTRY(_start)

SECTIONS
{
    . = 0x10000;

    .text : {
        KEEP(*(.text.start))
        *(.text*)
    }

    .rodata : {
        *(.rodata*)
    }

    .data : {
        *(.data*)
    }

    .payload : {
        __umpz_start = .;
        KEEP(*(.payload))
        __umpz_end = .;
    }

    . = 0x40000;
    __stub_bss_start = .;
    .bss (NOLOAD) : {
        *(.bss*)
        *(COMMON)
    }
    __stub_bss_end = .;
}
"""


def build_stub(td: Path, umpz_o: Path, umpz: bytes, raw_len: int) -> Path:
    nasm = find_tool(["nasm"], [ROOT / "tools" / "nasm-2.16.03" / "nasm.exe"])
    ld = find_tool(["ld.lld", "ld.lld.exe"],
                   [Path(r"C:\msys64\ucrt64\bin\ld.lld.exe")])
    objcopy = find_tool(["objcopy"],
                        [Path(r"C:\msys64\ucrt64\bin\objcopy.exe")])
    objdump = find_tool(["objdump"],
                        [Path(r"C:\msys64\ucrt64\bin\objdump.exe")])

    (td / "stub_entry.asm").write_text(STUB_ENTRY_ASM, encoding="ascii")
    (td / "stub_main.c").write_text(STUB_MAIN_C, encoding="ascii")
    (td / "payload.asm").write_text(STUB_PAYLOAD_ASM, encoding="ascii")
    (td / "stub.ld").write_text(STUB_LD, encoding="ascii")
    (td / "kernel_minicc.umpz").write_bytes(umpz)

    run([nasm, "-f", "elf32", "-o", "stub_entry.o", "stub_entry.asm"], cwd=td)
    run([nasm, "-f", "elf32", "-o", "payload.o", "payload.asm"], cwd=td)

    # The decompressor stub's C code is compiled by MiniCC too.
    stub_main_o = td / "stub_main.o"
    run([str(HOST_EXE), *OPT_FLAGS, "-c", "-ffreestanding", "-I", "c",
         "-D", f"STUB_RAW_LEN={raw_len}",
         str(td / "stub_main.c"), "-o", str(stub_main_o)])

    stub_elf = td / "stub.elf"
    stub_bin = td / "stub.bin"
    run([ld, "-m", "elf_i386", "-T", "stub.ld", "--gc-sections",
         "-o", "stub.elf", "stub_entry.o", "stub_main.o",
         str(umpz_o), "payload.o"], cwd=td)
    run([objcopy, "-O", "binary", "--remove-section=.bss",
         str(stub_elf), str(stub_bin)])

    syms = elf_symbols(objdump, stub_elf)
    if syms.get("_start") != 0x10000:
        raise AssertionError(
            f"stub _start is 0x{syms.get('_start', 0):x}, expected 0x10000")
    payload_len = syms["__umpz_end"] - syms["__umpz_start"]
    if payload_len != len(umpz):
        raise AssertionError(
            f"stub payload is {payload_len} B, expected {len(umpz)}")
    stub = stub_bin.read_bytes()
    if len(stub) > KERNEL_WINDOW:
        raise AssertionError(
            f"stub.bin is {len(stub):,} B > {KERNEL_WINDOW:,} B")
    print(f"[kernel-minicc] stub: {len(stub):,} B <= {KERNEL_WINDOW:,} B, "
          f"payload {payload_len:,} B, _start=0x10000")
    return stub_bin


# ---------------------------------------------------------------------------
# Private floppy construction
# ---------------------------------------------------------------------------

def build_private_floppy(td: Path, stub: Path) -> Path:
    if not IMAGE.exists():
        raise SystemExit(f"missing {IMAGE}")
    base = IMAGE.read_bytes()
    if len(base) != FLOPPY_SIZE:
        raise SystemExit(
            f"{IMAGE.name} is {len(base):,} B, expected {FLOPPY_SIZE:,} B")

    stub_size = stub.stat().st_size
    if stub_size > KERNEL_WINDOW:
        raise AssertionError(
            f"stub is {stub_size:,} B > {KERNEL_WINDOW:,} B")
    stub_data = stub.read_bytes() + bytes(KERNEL_WINDOW - stub_size)
    if len(stub_data) != KERNEL_WINDOW:
        raise AssertionError("padded stub is not exactly one kernel window")

    image = bytearray(base)
    image[KERNEL_LBA * 512:KERNEL_LBA * 512 + KERNEL_WINDOW] = stub_data

    # Everything outside the compressed-kernel window must stay untouched.
    spans = {
        "boot (LBA 0)": (0, 512),
        "program pack (LBA 513..576)":
            (PACK_FIRST_LBA * 512, STAGE2_LBA * 512),
        "stage2 (LBA 577)": (STAGE2_LBA * 512, (STAGE2_LBA + 1) * 512),
        "MiniFS/SaveFS (LBA 584..end)": (FS_OFFSET, FLOPPY_SIZE),
    }
    for name, (start, end) in spans.items():
        if image[start:end] != base[start:end]:
            raise AssertionError(f"private floppy changed {name}")

    out = td / "MiniOS-MiniCC.img"
    out.write_bytes(image)
    if out.stat().st_size != FLOPPY_SIZE:
        raise AssertionError(
            f"{out.name} is {out.stat().st_size:,} B, expected "
            f"{FLOPPY_SIZE:,} B")
    print(f"[kernel-minicc] {out.name}: {out.stat().st_size:,} B "
          f"(boot/pack/stage2/MiniFS intact)")
    return out


def build_vga_floppy(td: Path, image: Path) -> Path:
    data = bytearray(image.read_bytes())
    data[STAGE2_LBA * 512 + STAGE2_FORCE_VGA_OFF] = 1
    out = td / "MiniOS-MiniCC-320.img"
    out.write_bytes(data)
    if out.stat().st_size != FLOPPY_SIZE:
        raise AssertionError("VGA private floppy changed size")
    print("[kernel-minicc] forced 320x200 VGA fallback in a second private "
          "floppy")
    return out


# ---------------------------------------------------------------------------
# QEMU monitor / guest session
# ---------------------------------------------------------------------------

class QemuLost(RuntimeError):
    """QEMU or its monitor disappeared in the middle of a guest step."""


class Hmp:
    def __init__(self, port: int):
        self.port = port
        self.s: socket.socket | None = None
        self._open()

    def _open(self) -> None:
        last: Exception | None = None
        deadline = time.time() + 8
        while time.time() < deadline:
            try:
                self.s = socket.create_connection(
                    ("127.0.0.1", self.port), timeout=1)
                break
            except OSError as exc:
                last = exc
                time.sleep(0.1)
        if self.s is None:
            raise AssertionError(f"cannot connect to QEMU monitor: {last}")
        self.s.settimeout(0.2)
        time.sleep(0.2)
        self._drain()

    def _drain(self) -> None:
        if self.s is None:
            return
        try:
            while self.s.recv(4096):
                pass
        except Exception:
            pass

    def _probe(self) -> bool:
        if self.s is None:
            return False
        try:
            self.s.sendall(b"info status\n")
            time.sleep(0.15)
            data = b""
            deadline = time.time() + 1.0
            while time.time() < deadline:
                try:
                    chunk = self.s.recv(4096)
                except socket.timeout:
                    break
                if not chunk:
                    break
                data += chunk
                if b"VM status" in data:
                    break
            return b"VM status" in data
        except OSError:
            return False

    def reconnect(self) -> bool:
        try:
            self.close()
        except Exception:
            pass
        try:
            self._open()
        except Exception:
            return False
        if not self._probe():
            self.close()
            return False
        self._drain()
        return True

    def _send(self, line: str) -> None:
        if self.s is None:
            raise OSError("QEMU monitor is not connected")
        self.s.sendall((line + "\n").encode())

    def cmd(self, line: str) -> None:
        try:
            self._send(line)
        except OSError as exc:
            if not self.reconnect():
                raise QemuLost(f"HMP connection lost: {exc}") from exc
            try:
                self._send(line)
            except OSError as exc2:
                raise QemuLost(f"HMP connection lost: {exc2}") from exc2
        time.sleep(0.03)
        self._drain()

    def cmd_capture(self, line: str, timeout: float = 2.5) -> bytes:
        """Send one HMP command and return the reply text (up to the prompt)."""
        try:
            self._send(line)
        except OSError as exc:
            if not self.reconnect():
                raise QemuLost(f"HMP connection lost: {exc}") from exc
            try:
                self._send(line)
            except OSError as exc2:
                raise QemuLost(f"HMP connection lost: {exc2}") from exc2
        deadline = time.time() + timeout
        data = b""
        while time.time() < deadline:
            if self.s is None:
                raise QemuLost("HMP connection disappeared")
            try:
                chunk = self.s.recv(8192)
            except socket.timeout:
                continue
            except OSError as exc:
                raise QemuLost(f"HMP connection lost: {exc}") from exc
            if not chunk:
                break
            data += chunk
            if b"(qemu)" in data:
                break
        self._drain()
        return data

    def key(self, name: str) -> None:
        self.cmd("sendkey " + name)

    def _type_once(self, text: str) -> None:
        for ch in text:
            if ch == "\n":
                self.key("ret")
            elif ch.isupper():
                self.key("shift-" + ch.lower())
            else:
                self.key(KEYMAP.get(ch, ch))
            time.sleep(0.025)

    def type(self, text: str) -> None:
        for _ in range(4):
            try:
                # Clear a partial line left by a dropped monitor command so a
                # retry cannot duplicate the command.
                self.cmd("sendkey ctrl-u")
                self._type_once(text)
                return
            except OSError:
                if not self.reconnect():
                    raise
                time.sleep(0.25)
        raise AssertionError("could not type command after monitor reconnects")

    def close(self) -> None:
        try:
            if self.s is not None:
                self.s.close()
        except Exception:
            pass
        self.s = None


class GuestSession:
    """One QEMU boot with a dynamically allocated monitor port."""

    def __init__(self, image: Path, log: Path):
        self.image = image
        self.log = log
        self.port = free_port()
        if log.exists():
            log.unlink()
        cmd = [
            str(QEMU), "-name", "MiniOS-kernel-minicc",
            "-drive", f"file={image},if=floppy,format=raw,readonly=on",
            "-boot", "a", "-m", "128", "-vga", "std",
            "-display", "none",
            "-monitor", f"tcp:127.0.0.1:{self.port},server,nowait",
            "-serial", f"file:{log}",
            "-rtc", "base=localtime",
        ]
        self.err_path = log.with_suffix(".qemu.err")
        self.err_file = open(self.err_path, "wb")
        print(f"[kernel-minicc] QEMU boot on monitor port {self.port} "
              f"({image.name})")
        self.proc = subprocess.Popen(cmd, stdout=self.err_file,
                                     stderr=subprocess.STDOUT)
        SPAWNED_QEMU.append(self.proc)
        self.hmp = Hmp(self.port)
        time.sleep(4.0)

    def close(self) -> None:
        if self.hmp is not None:
            try:
                self.hmp.cmd("quit")
            except Exception:
                pass
            self.hmp.close()
            self.hmp = None
        if self.proc is not None:
            try:
                self.proc.wait(timeout=8)
            except Exception:
                # Only the process this session spawned is stopped.
                self.proc.kill()
                try:
                    self.proc.wait(timeout=4)
                except Exception:
                    pass
            self.proc = None
        try:
            self.err_file.close()
        except Exception:
            pass

    def __enter__(self) -> "GuestSession":
        return self

    def __exit__(self, *_exc) -> None:
        self.close()


def qemu_alive(session: GuestSession, exc: BaseException) -> None:
    if session.proc is not None:
        poll = session.proc.poll()
        if poll is not None:
            raise QemuLost(
                f"QEMU exited during a guest step (code {poll})") from exc


def guest_screendump(session: GuestSession, path: Path) -> None:
    path.unlink(missing_ok=True)
    session.hmp.cmd("screendump " + path.as_posix())
    # HMP returns before QEMU has finished writing a multi-megabyte PPM;
    # wait for the file size to settle so read_ppm never sees a torn image.
    deadline = time.time() + 10.0
    last_size = -1
    stable = 0
    while time.time() < deadline:
        time.sleep(0.15)
        try:
            size = path.stat().st_size
        except OSError:
            size = -1
        if size > 0 and size == last_size:
            stable += 1
            if stable >= 2:
                return
        else:
            stable = 0
        last_size = size
    raise AssertionError(f"timed out waiting for screendump {path.name}")


VBE_HANDOFF_MAGIC = 0x31454256   # "VBE1"
VGA_HANDOFF_MAGIC = 0x31414756   # "VGA1"


def guest_video_handoff(session: GuestSession) -> dict[str, int]:
    """Read stage2's 16-byte video handoff block at physical 0x500.

    The block survives boot, so this proves which mode stage2 actually
    selected independently of how QEMU scales the PPM screendump.
    """
    reply = session.hmp.cmd_capture("xp /4wx 0x500")
    words = [int(x, 16) for x in re.findall(rb"0x([0-9a-fA-F]{8})", reply)]
    if len(words) < 4:
        raise AssertionError(
            "could not read the video handoff block at 0x500: "
            + reply.decode("ascii", "replace")[-400:])
    magic, wh, pitch_bpp, lfb = words[:4]
    return {
        "magic": magic,
        "width": wh & 0xFFFF,
        "height": (wh >> 16) & 0xFFFF,
        "pitch": pitch_bpp & 0xFFFF,
        "bpp": (pitch_bpp >> 16) & 0xFF,
        "vbe_active": (pitch_bpp >> 24) & 0xFF,
        "lfb": lfb,
    }


def guest_selftest(session: GuestSession, timeout: float = 60.0) -> None:
    offset = log_size(session.log)
    print("[kernel-minicc] guest: selftest")
    session.hmp.type("selftest\n")
    try:
        wait_serial(session.log, b"[selftest] PASS", offset, timeout,
                    "[selftest] PASS")
    except AssertionError as exc:
        qemu_alive(session, exc)
        raise


def guest_compile(session: GuestSession, src: str, out: str,
                  timeout: float = 300.0) -> None:
    offset = log_size(session.log)
    print(f"[kernel-minicc] guest: cc {src} -o {out}")
    session.hmp.type(f"cc {src} -o {out}\n")
    try:
        wait_serial(session.log, f"[minicc] OK {out}".encode(), offset,
                    timeout, f"[minicc] OK {out}")
    except AssertionError as exc:
        qemu_alive(session, exc)
        raise
    time.sleep(GUEST_SETTLE)


def guest_exec(session: GuestSession, name: str, token: bytes,
               timeout: float = 60.0) -> None:
    offset = log_size(session.log)
    print(f"[kernel-minicc] guest: exec {name}")
    session.hmp.type(f"exec {name}\n")
    try:
        wait_serial(session.log, token, offset, timeout, token.decode(
            "ascii", "replace"))
    except AssertionError as exc:
        qemu_alive(session, exc)
        raise
    time.sleep(GUEST_SETTLE)


def guest_metrics(session: GuestSession, timeout: float = 20.0) -> tuple[int, int]:
    offset = log_size(session.log)
    print("[kernel-minicc] guest: metrics")
    session.hmp.type("metrics\n")
    deadline = time.time() + timeout
    pattern = re.compile(rb"\[metrics\] free=(\d+) total=(\d+)")
    while time.time() < deadline:
        found = pattern.findall(log_bytes(session.log)[offset:])
        if found:
            free, total = found[-1]
            return int(free), int(total)
        time.sleep(0.1)
    exc = AssertionError("guest metrics did not appear on COM1")
    qemu_alive(session, exc)
    raise exc


def guest_py_marker(session: GuestSession, timeout: float = 120.0) -> None:
    """Run Ring-3 MicroPython and prove it computed 6*7 on COM1."""
    code = ('import minios;minios.serial_write('
            '("MPY_ON_MINICC_OS:%d\\n"%(6*7)).encode())')
    if len(code) > 121:
        raise AssertionError(f"guest py -c source too long: {len(code)}")
    offset = log_size(session.log)
    print(f"[kernel-minicc] guest: py -c <MicroPython marker> ({len(code)} B)")
    session.hmp.type("py -c '" + code + "'\n")
    try:
        wait_serial(session.log, b"MPY_ON_MINICC_OS:42", offset, timeout,
                    "MPY_ON_MINICC_OS:42")
    except AssertionError as exc:
        qemu_alive(session, exc)
        raise
    time.sleep(GUEST_SETTLE)


# ---------------------------------------------------------------------------
# Boot scenarios
# ---------------------------------------------------------------------------

def boot_vbe_and_verify(image: Path, td: Path) -> None:
    log = td / "serial-vbe.log"
    shot = td / "screendump-vbe.ppm"
    with GuestSession(image, log) as session:
        wait_boot(session)
        video = guest_video_handoff(session)
        if (video["magic"] != VBE_HANDOFF_MAGIC
                or video["width"] < 640 or video["height"] < 480
                or video["bpp"] not in (8, 32) or video["vbe_active"] != 1):
            raise AssertionError(f"unexpected VBE handoff: {video}")
        print(f"[kernel-minicc] stage2 handoff: VBE1 {video['width']}x"
              f"{video['height']}x{video['bpp']} LFB=0x{video['lfb']:08x}")

        guest_screendump(session, shot)
        expected_vbe = (video["width"], video["height"])
        width, height = assert_screendump(
            shot, [expected_vbe], f"{expected_vbe[0]}x{expected_vbe[1]} VBE")
        print(f"[kernel-minicc] VBE desktop: {width}x{height}, non-blank")

        guest_selftest(session)
        print("[kernel-minicc] selftest PASS on the MiniCC kernel")

        guest_py_marker(session)
        print("[kernel-minicc] Ring-3 MicroPython marker PASS")

        # Ring-3 CC.BIN built into MiniFS compiles HELLO.C live.
        guest_compile(session, "HELLO.C", "H.BIN")
        guest_exec(session, "H.BIN", b"[minicc-hello] PASS")
        session.hmp.type("rm H.BIN\n")
        time.sleep(1.5)

        before = guest_metrics(session)
        print(f"[kernel-minicc] warmed metrics before: free={before[0]} "
              f"total={before[1]}")

        guest_compile(session, "HELLO.C", "H2.BIN")
        guest_exec(session, "H2.BIN", b"[minicc-hello] PASS")
        session.hmp.type("rm H2.BIN\n")
        time.sleep(1.5)

        after = guest_metrics(session)
        print(f"[kernel-minicc] warmed metrics after:  free={after[0]} "
              f"total={after[1]}")
        if before != after:
            raise AssertionError(
                f"kernel frame leak after warmed compile cycle: "
                f"{before} -> {after}")
        print("[kernel-minicc] warmed compile/exec cycle leaked 0 frames")

        # A final non-blank shot proves the desktop survived everything.
        final = td / "screendump-vbe-final.ppm"
        guest_screendump(session, final)
        assert_screendump(
            final, [expected_vbe], f"{expected_vbe[0]}x{expected_vbe[1]} VBE (final)")


def boot_vga_and_verify(image: Path, td: Path) -> None:
    log = td / "serial-vga.log"
    shot = td / "screendump-vga.ppm"
    with GuestSession(image, log) as session:
        wait_boot(session)
        video = guest_video_handoff(session)
        if (video["magic"] != VGA_HANDOFF_MAGIC
                or video["width"] != 320 or video["height"] != 200
                or video["pitch"] != 320 or video["bpp"] != 8
                or video["vbe_active"] != 0
                or video["lfb"] != 0x000A0000):
            raise AssertionError(f"unexpected VGA handoff: {video}")
        print(f"[kernel-minicc] stage2 handoff: VGA1 {video['width']}x"
              f"{video['height']}x{video['bpp']} "
              f"framebuffer=0x{video['lfb']:08x}")

        guest_screendump(session, shot)
        # QEMU's std-VGA surface doubles mode 13h, so the screendump is
        # captured as 640x400 even though the guest is in 320x200 mode.  The
        # handoff block above is the authoritative 320x200 proof.
        width, height = assert_screendump(
            shot, [(320, 200), (640, 400)], "forced 320x200 VGA")
        print(f"[kernel-minicc] forced VGA desktop: {width}x{height} "
              f"(mode 13h), non-blank")
        guest_selftest(session)
        print("[kernel-minicc] forced VGA selftest PASS")


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

def check_stub_layout() -> None:
    if STUB_DST + STUB_DST_MAX > 0x400000:
        raise SystemExit("UMPZ destination window overlaps 4 MiB")
    if STUB_SCRATCH + STUB_SCRATCH_MAX > STUB_DST:
        raise SystemExit("UMPZ scratch window overlaps the destination")


def main() -> int:
    global OPT_FLAGS

    ap = argparse.ArgumentParser(description="M17c MiniCC kernel boot test")
    ap.add_argument("--opt", default="-O0", metavar="FLAG",
                    help="MiniCC optimisation flag, e.g. -O1 (default: -O0)")
    args = ap.parse_args(_opt_argv(sys.argv[1:]))
    OPT_FLAGS = [args.opt] if args.opt else []

    for path in (IMAGE, HOST_EXE.parent):
        if not path.exists():
            raise SystemExit(f"missing required path: {path}")
    if not QEMU.exists():
        raise SystemExit(f"missing QEMU: {QEMU}")

    check_stub_layout()
    ensure_host_compiler()

    td = Path(tempfile.mkdtemp(prefix="minicc-kernel-"))
    images: list[Path] = []
    print(f"[kernel-minicc] private work dir: {td}")
    try:
        objects = compile_kernel_objects(td)
        nasm_objects = stage_nasm_objects(td)
        elf, kernel_bin = link_minicc_kernel(td, objects, nasm_objects)
        raw_len = verify_kernel_elf(elf, kernel_bin)

        raw = kernel_bin.read_bytes()
        umpz = compress_umpz(raw)
        stub = build_stub(td, objects["umpz"], umpz, raw_len)
        image = build_private_floppy(td, stub)
        images.append(image)
        print(f"[kernel-minicc] kernel SHA-256 "
              f"{hashlib.sha256(raw).hexdigest()}")

        boot_vbe_and_verify(image, td)

        vga_image = build_vga_floppy(td, image)
        images.append(vga_image)
        boot_vga_and_verify(vga_image, td)

        print("\nMINICC M17c PASS: the unmodified MiniOS kernel compiled by "
              "MiniCC booted in QEMU")
        print("  VBE desktop + non-blank screen + selftest PASS")
        print("  Ring-3 MicroPython (MPY.BIN) and self-hosted MiniCC "
              "(CC.BIN) both PASS")
        print("  warmed compile/exec cycle: 0 kernel frame leak")
        print("  forced 320x200 VGA fallback: stage2 VGA1 320x200x8 handoff, "
              "non-blank mode-13h screendump + selftest PASS")
        return 0
    except Exception:
        for session_log in td.glob("serial-*.log"):
            tail = log_bytes(session_log)[-3000:].decode("ascii", "replace")
            if tail:
                print(f"\n[kernel-minicc] {session_log.name} tail:\n{tail}")
        for err in td.glob("*.qemu.err"):
            text = err.read_bytes().decode("ascii", "replace").strip()
            if text:
                print(f"[kernel-minicc] {err.name}:\n{text}")
        raise
    finally:
        # Never kill QEMU by image name: only reap the exact handles this
        # script spawned, and only after their sessions have tried to quit.
        for proc in SPAWNED_QEMU:
            if proc.poll() is None:
                print("[kernel-minicc] reaping a QEMU process spawned by "
                      "this script")
                proc.kill()
                try:
                    proc.wait(timeout=5)
                except Exception:
                    pass
        for path in images:
            try:
                if path.exists():
                    path.unlink()
                    print(f"[kernel-minicc] deleted private floppy "
                          f"{path.name}")
            except OSError as exc:
                print(f"[kernel-minicc] could not delete {path}: {exc}")
        try:
            shutil.rmtree(td, ignore_errors=True)
        except Exception:
            pass


if __name__ == "__main__":
    sys.exit(main())
