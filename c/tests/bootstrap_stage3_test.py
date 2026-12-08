#!/usr/bin/env python3
"""M13c: true in-guest stage-2 -> stage-3 fixed-point bootstrap inside MiniOS.

Proof outline
-------------
1. A flat, 15-character-safe copy of the MiniCC sources is prepared in a
   private temp directory (`td/src/S01.C` .. `td/src/S13.C`, one file per
   `c/minicc/src/*.c`, plus `MINICC.H`, `CODEGEN_X86.H`, `CG_INTERNAL.H`,
   a compact `RT_EMBED.H` that embeds `RT_BLOB.BIN` through MiniCC's own
   ISO C23 `#embed`, and a standalone `SHA256.C`).
2. The host stage-1 compiler (`minicc_host.exe`) compiles those exact files
   with the exact command line the guest will use, producing `CC2.BIN`.
   `SHA-256(CC2.BIN)` is recorded.
3. One dedicated 1.44 MB bootstrap floppy is assembled (boot sector + kernel
   + pack + stage2 + a MiniFS holding ONLY the bootstrap inputs) and booted
   read-only in QEMU on a dynamically allocated monitor port.
4. INSIDE MiniOS:
       cc -DMINICC_GUEST S01.C .. S13.C -o CC3.BIN     (stage-2 compiles itself)
       exec CC3.BIN HELLO.C -o H3.BIN ; exec H3.BIN   (stage-3 runs)
       exec CC3.BIN SHA256.C -o SHA256.BIN            (stage-3 compiles SHA-256)
       exec SHA256.BIN CC3.BIN                        (stage-3 hashes itself)
   and `SHA-256(CC3.BIN)` must equal `SHA-256(CC2.BIN)` bit for bit.

Every QEMU process here is spawned on a free TCP port and reaped through its
own HMP `quit`; no other QEMU instance is ever touched and the production
`MiniOS-C.img` is never modified.
"""
from __future__ import annotations

import argparse
import hashlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(ROOT / "c"))

import minicc_test as mt  # noqa: E402
import build_c as bc  # noqa: E402

MINICC = ROOT / "c" / "minicc"
SRC_DIR = MINICC / "src"
GEN_DIR = MINICC / "gen"
BUILD_DIR = MINICC / "build"
EXAMPLES = MINICC / "examples"
UMPZ_LOAD_MAX = 0x00380000
# M15: the compressed payload is staged in MODULE_HEAP (1 MiB) when it cannot
# share the 3.5 MiB BIG_CODE_PHYS window (0x400000..0x780000) with the inflated
# image.
UMPZ_SCRATCH_MAX = 0x00100000

# Flat, uppercase, <= 15-character MiniFS names (AGENTS.md hard invariant).
HEADER_MAP = {
    "minicc.h": "MINICC.H",
    "codegen_x86.h": "CODEGEN_X86.H",
    "codegen_internal.h": "CG_INTERNAL.H",
    "rt_embed.h": "RT_EMBED.H",
}

SHELL_CMD_LIMIT = 127          # gui.c: char cmd_buf[128] / char command[128]
# M19c: collect every MiniCC source dynamically.  The stage-3 fixed point must
# keep compiling the complete compiler, including new backends such as
# asm_x86.c, so a hardcoded range(1, 13) would silently drop the 13th file.
STAGE3_SRC_NAMES = [f"S{i:02d}.C" for i in range(
    1, len(sorted(SRC_DIR.glob("*.c"))) + 1)]
STAGE3_CMD = ("cc -DMINICC_GUEST "
              + " ".join(STAGE3_SRC_NAMES)
              + " -o CC3.BIN")

# M19c: the bootstrap now exercises the optimized compiler by default; the
# `--opt -O0` switch still restores the exact unoptimized bootstrap.
OPT_FLAGS = ["-O1"]


def stage3_cmd() -> str:
    """The guest `cc` line, with the selected -O level on both stages."""
    cmd = ("cc " + "".join(f"{flag} " for flag in OPT_FLAGS)
           + STAGE3_CMD[len("cc "):])
    assert len(cmd) <= SHELL_CMD_LIMIT, (
        f"stage-3 command is {len(cmd)} bytes, over the {SHELL_CMD_LIMIT}-byte "
        "guest shell buffer")
    return cmd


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

SHA256_C = r'''/* MiniOS stage-3 bootstrap SHA-256 (FIPS 180-4).  100% original MIT code.
 *
 * Compiled by the MiniCC-built stage-3 compiler INSIDE MiniOS:
 *     exec CC3.BIN SHA256.C -o SHA256.BIN
 *     exec SHA256.BIN CC3.BIN
 * Streams argv[1] in 512-byte chunks, so it works on MiniFS and RAMFS files
 * of any size without knowing the length up front.
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <minios.h>

static const uint32_t sha_k[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

struct sha256 {
    uint32_t h[8];
    uint32_t len;
    unsigned char buf[64];
    unsigned int fill;
};

static uint32_t sha_rotr(uint32_t x, int n)
{
    return (x >> n) | (x << (32 - n));
}

static void sha_init(struct sha256 *s)
{
    s->h[0] = 0x6a09e667u; s->h[1] = 0xbb67ae85u;
    s->h[2] = 0x3c6ef372u; s->h[3] = 0xa54ff53au;
    s->h[4] = 0x510e527fu; s->h[5] = 0x9b05688cu;
    s->h[6] = 0x1f83d9abu; s->h[7] = 0x5be0cd19u;
    s->len = 0;
    s->fill = 0;
}

static void sha_block(struct sha256 *s, const unsigned char *p)
{
    uint32_t w[64];
    uint32_t a, b, c, d, e, f, g, h;
    int i;

    for (i = 0; i < 16; i++) {
        w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
               ((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
    }
    for (i = 16; i < 64; i++) {
        uint32_t s0 = sha_rotr(w[i - 15], 7) ^ sha_rotr(w[i - 15], 18) ^
                      (w[i - 15] >> 3);
        uint32_t s1 = sha_rotr(w[i - 2], 17) ^ sha_rotr(w[i - 2], 19) ^
                      (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3];
    e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (i = 0; i < 64; i++) {
        uint32_t t1 = h + (sha_rotr(e, 6) ^ sha_rotr(e, 11) ^ sha_rotr(e, 25)) +
                      ((e & f) ^ (~e & g)) + sha_k[i] + w[i];
        uint32_t t2 = (sha_rotr(a, 2) ^ sha_rotr(a, 13) ^ sha_rotr(a, 22)) +
                      ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d;
    s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void sha_update(struct sha256 *s, const unsigned char *p, unsigned int n)
{
    unsigned int i;

    s->len += n;
    for (i = 0; i < n; i++) {
        s->buf[s->fill++] = p[i];
        if (s->fill == 64) {
            sha_block(s, s->buf);
            s->fill = 0;
        }
    }
}

static void sha_final(struct sha256 *s, unsigned char out[32])
{
    unsigned char pad[72];
    unsigned int padlen;
    uint32_t hi = s->len >> 29;          /* total length in bits, high word */
    uint32_t lo = s->len << 3;
    unsigned int i;

    padlen = (s->fill < 56) ? (56 - s->fill) : (120 - s->fill);
    for (i = 0; i < padlen; i++)
        pad[i] = 0;
    pad[0] = 0x80;
    pad[padlen + 0] = (unsigned char)(hi >> 24);
    pad[padlen + 1] = (unsigned char)(hi >> 16);
    pad[padlen + 2] = (unsigned char)(hi >> 8);
    pad[padlen + 3] = (unsigned char)hi;
    pad[padlen + 4] = (unsigned char)(lo >> 24);
    pad[padlen + 5] = (unsigned char)(lo >> 16);
    pad[padlen + 6] = (unsigned char)(lo >> 8);
    pad[padlen + 7] = (unsigned char)lo;
    sha_update(s, pad, padlen + 8);
    for (i = 0; i < 8; i++) {
        out[i * 4 + 0] = (unsigned char)(s->h[i] >> 24);
        out[i * 4 + 1] = (unsigned char)(s->h[i] >> 16);
        out[i * 4 + 2] = (unsigned char)(s->h[i] >> 8);
        out[i * 4 + 3] = (unsigned char)s->h[i];
    }
}

int main(int argc, char **argv)
{
    static const char hex[] = "0123456789abcdef";
    struct sha256 s;
    unsigned char digest[32];
    unsigned char chunk[512];
    char line[192];
    char text[65];
    const char *path;
    FILE *fp;
    unsigned int total = 0;
    unsigned int n;
    int i;
    int k;

    if (argc < 2) {
        const char *usage = "[bootstrap] usage: SHA256.BIN FILE\n";
        minios_serial_write(usage, (unsigned int)strlen(usage));
        return 2;
    }
    path = argv[1];
    fp = fopen(path, "rb");
    if (!fp) {
        k = snprintf(line, sizeof(line), "[bootstrap] OPEN FAIL %s\n", path);
        if (k > 0)
            minios_serial_write(line, (unsigned int)k);
        return 1;
    }
    sha_init(&s);
    while ((n = (unsigned int)fread(chunk, 1, sizeof(chunk), fp)) > 0) {
        sha_update(&s, chunk, n);
        total += n;
    }
    fclose(fp);
    sha_final(&s, digest);
    for (i = 0; i < 32; i++) {
        text[i * 2] = hex[digest[i] >> 4];
        text[i * 2 + 1] = hex[digest[i] & 15];
    }
    text[64] = '\0';
    k = snprintf(line, sizeof(line),
                 "[bootstrap] FILE=%s SIZE=%u SHA256=%s\n", path, total, text);
    if (k > 0)
        minios_serial_write(line, (unsigned int)k);
    return 0;
}
'''


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def flat_include_rewrite(text: str) -> str:
    """Rewrite quoted `#include "..."` lines to flat MiniFS names.

    `builtin_inc.c` includes `"../gen/rt_embed.h"`, so matching the basename is
    what makes the tree truly flat.  Everything outside a quoted include line
    stays byte-for-byte identical.
    """
    out = []
    for line in text.splitlines(keepends=True):
        m = re.match(r'^(\s*#\s*include\s*)"([^"]*)"(.*)$', line, re.S)
        if m:
            base = m.group(2).replace("\\", "/").rsplit("/", 1)[-1].lower()
            if base in HEADER_MAP:
                line = f'{m.group(1)}"{HEADER_MAP[base]}"{m.group(3)}'
        out.append(line)
    return "".join(out)


def make_compact_rt_embed() -> str:
    """Shrink gen/rt_embed.h from ~251 KB of hex to ~10 KB via ISO C23 #embed.

    Only the byte array changes; RT_BLOB_SIZE / RT_EXPORT_COUNT / struct
    RtExport / rt_exports[] are copied verbatim, and the array keeps its real
    name `rt_blob` because c/minicc/src/builtin_inc.c references it.
    """
    text = (GEN_DIR / "rt_embed.h").read_text(encoding="ascii")
    pat = re.compile(r"static const unsigned char rt_blob\[\] = \{.*?\n\};",
                     re.S)
    repl = ('static const unsigned char rt_blob[] = {\n'
            '#embed "RT_BLOB.BIN"\n'
            '};')
    new_text, count = pat.subn(repl, text, count=1)
    if count != 1:
        raise SystemExit("cannot locate the rt_blob[] hex array in rt_embed.h")
    # M20: the slim runtime array is shrunk the same way.  Both blobs keep
    # their real names because builtin_inc.c references them.
    pat_slim = re.compile(
        r"static const unsigned char rt_slim_blob\[\] = \{.*?\n\};", re.S)
    repl_slim = ('static const unsigned char rt_slim_blob[] = {\n'
                 '#embed "RT_SLIM.BIN"\n'
                 '};')
    new_text, count_slim = pat_slim.subn(repl_slim, new_text, count=1)
    if count_slim != 1:
        raise SystemExit(
            "cannot locate the rt_slim_blob[] hex array in rt_embed.h")
    if "0x55, 0x4d, 0x50, 0x31" in new_text:
        raise SystemExit("rt_embed.h hex array was not replaced")
    return new_text


def strip_c_comments(text: str) -> str:
    """Drop C comment bytes, keeping the token stream byte-for-byte equal.

    ISO C23 6.4.9 replaces each comment with a single space; that is exactly
    what this does, and newlines inside block comments are preserved so line
    numbering would even survive `__LINE__`.  The 30/31-header compiler tree
    is ~863 KB of which ~124 KB is prose, and removing it is what keeps the
    bootstrap MiniFS inside FS_MAX_BYTES on a single 1.44 MB floppy.

    Both the host stage-1 and the guest stage-2 compile these stripped bytes,
    so the stage-2 -> stage-3 fixed point is unaffected.  Verified offline:
    the stripped tree produces a byte-identical CC2.BIN.
    """
    out: list[str] = []
    i = 0
    n = len(text)
    while i < n:
        c = text[i]
        nxt = text[i + 1] if i + 1 < n else ""
        if c == "/" and nxt == "*":
            i += 2
            while i < n:
                if text[i] == "*" and i + 1 < n and text[i + 1] == "/":
                    i += 2
                    break
                if text[i] == "\n":
                    out.append("\n")
                i += 1
            out.append(" ")
            continue
        if c == "/" and nxt == "/":
            i += 2
            while i < n and text[i] != "\n":
                i += 1
            out.append(" ")
            continue
        if c in "\"'":
            quote = c
            out.append(c)
            i += 1
            while i < n:
                ch = text[i]
                out.append(ch)
                i += 1
                if ch == "\\" and i < n:
                    out.append(text[i])
                    i += 1
                    continue
                if ch == quote or ch == "\n":
                    break
            continue
        out.append(c)
        i += 1
    return "".join(out)


def minify_flat_source(data: bytes) -> bytes:
    """Drop indentation/blank lines outside string and character literals.

    The token stream is unchanged; only inter-token whitespace disappears.
    M19c: this keeps the 13-file compiler (including asm_x86.c) plus its
    compressed stage-2 image inside one 1.44 MB boot floppy.
    """
    text = data.decode("latin-1")
    out: list[str] = []
    in_str = in_chr = False
    esc = False
    for line in text.splitlines():
        starts_inside = in_str or in_chr
        if not starts_inside:
            line = line.lstrip(" \t")
            if not line.strip():
                continue
            line = line.rstrip()
        out.append(line)
        for c in line:
            if esc:
                esc = False
            elif c == "\\":
                esc = True
            elif in_str:
                if c == '"':
                    in_str = False
            elif in_chr:
                if c == "'":
                    in_chr = False
            else:
                if c == '"':
                    in_str = True
                elif c == "'":
                    in_chr = True
        if not (in_str or in_chr):
            esc = False
    return ("\n".join(out) + "\n").encode("latin-1")


def stage_flat_source(path: Path) -> bytes:
    """Read one host source file and produce the bytes the floppy will hold."""
    text = path.read_bytes().decode("latin-1")
    return minify_flat_source(
        strip_c_comments(flat_include_rewrite(text)).encode("latin-1"))


def prepare_source_tree(td: Path) -> list[str]:
    src = td / "src"
    src.mkdir()

    sources = sorted(SRC_DIR.glob("*.c"))
    if not sources:
        raise SystemExit("no c/minicc/src/*.c sources found")
    if len(sources) != len(STAGE3_SRC_NAMES):
        raise SystemExit(
            f"source count changed during the run: {len(sources)} files, "
            f"{len(STAGE3_SRC_NAMES)} command operands")
    names: list[str] = []
    raw_total = 0
    flat_total = 0
    for i, path in enumerate(sources, 1):
        name = f"S{i:02d}.C"
        # latin-1 round-trips every byte, so CRLF/LF and 8-bit comments are
        # read exactly; the floppy copy is the commented-stripped form that
        # both the host stage-1 and the guest stage-2 compile.
        data = stage_flat_source(path)
        (src / name).write_bytes(data)
        names.append(name)
        raw_total += path.stat().st_size
        flat_total += len(data)

    for old, new in (("minicc.h", "MINICC.H"),
                     ("codegen_x86.h", "CODEGEN_X86.H"),
                     ("codegen_internal.h", "CG_INTERNAL.H")):
        data = stage_flat_source(SRC_DIR / old)
        (src / new).write_bytes(data)
        raw_total += (SRC_DIR / old).stat().st_size
        flat_total += len(data)
    print(f"[m13c] comment-stripped sources: {raw_total:,} B -> "
          f"{flat_total:,} B (saved {raw_total - flat_total:,} B; token "
          f"stream unchanged)")

    shutil.copyfile(BUILD_DIR / "rt_blob.bin", src / "RT_BLOB.BIN")
    shutil.copyfile(BUILD_DIR / "rt_slim_blob.bin", src / "RT_SLIM.BIN")
    (src / "RT_EMBED.H").write_bytes(make_compact_rt_embed().encode("ascii"))
    (src / "SHA256.C").write_bytes(SHA256_C.encode("ascii"))
    shutil.copyfile(EXAMPLES / "HELLO.C", src / "HELLO.C")

    blob = (src / "RT_BLOB.BIN").stat().st_size
    embed_h = (src / "RT_EMBED.H").read_text(encoding="ascii")
    m = re.search(r"#define\s+RT_BLOB_SIZE\s+\((\d+)u\)", embed_h)
    if m:
        expected_blob_size = int(m.group(1))
    elif re.search(r"#define\s+RT_BLOB_SIZE\s+\(\(unsigned int\)"
                   r"sizeof\(rt_blob\)\)", embed_h):
        # The generator still uses sizeof(rt_blob); the compiler derives the
        # size from the embedded array, so the file itself is authoritative.
        expected_blob_size = blob
    else:
        raise SystemExit("RT_EMBED.H has no usable RT_BLOB_SIZE define")
    if blob != expected_blob_size:
        raise SystemExit(f"RT_BLOB.BIN is {blob} bytes, RT_EMBED.H says "
                         f"{expected_blob_size}")
    if not 0 < blob <= 65536:
        raise SystemExit(f"RT_BLOB.BIN is {blob} bytes, outside 1..65,536")
    print(f"[m13c] flat source tree: {len(names)} S*.C + 3 headers, "
          f"RT_BLOB.BIN {blob:,} B, RT_EMBED.H "
          f"{(src / 'RT_EMBED.H').stat().st_size:,} B "
          f"(was {(GEN_DIR / 'rt_embed.h').stat().st_size:,} B)")
    return names


def build_stage2(td: Path, names: list[str]) -> tuple[bytes, dict[str, int]]:
    """Host stage-1 compiles stage-2 with the guest's exact command line."""
    if not mt.HOST_EXE.exists():
        raise SystemExit(f"missing {mt.HOST_EXE}; run: "
                         "python c/minicc/build_minicc.py --host")
    src = td / "src"
    cmd = [str(mt.HOST_EXE), *OPT_FLAGS, "-DMINICC_GUEST", *names,
           "-o", "CC2.BIN"]
    print("[m13c] stage-1 (host) compiles stage-2: "
          f"{len(names)} translation units (cwd={src.name}/)")
    result = subprocess.run(cmd, cwd=str(src), capture_output=True, text=True)
    sys.stdout.write(result.stdout)
    sys.stderr.write(result.stderr)
    if result.returncode != 0:
        raise SystemExit(f"stage-2 compilation failed (exit "
                         f"{result.returncode})")

    raw = (src / "CC2.BIN").read_bytes()
    if raw[:4] != b"UMP1":
        raise SystemExit("CC2.BIN has no UMP1 header")
    entry, image, bss, _heap, ro = struct.unpack_from("<IIIII", raw, 4)
    if ro != 0 or entry >= image or len(raw) != image:
        raise SystemExit(f"bad CC2.BIN header: entry={entry} image={image} "
                         f"file={len(raw)} ro={ro}")
    if image + bss > UMPZ_LOAD_MAX:
        raise SystemExit(f"CC2.BIN image+bss {image + bss:,} exceeds "
                         f"0x{UMPZ_LOAD_MAX:x}")
    stats = {"image": image, "bss": bss, "entry": entry}
    m = re.search(r"text=(\d+) rodata=(\d+) data=(\d+)", result.stdout)
    if m:
        stats["text"], stats["rodata"], stats["data"] = map(int, m.groups())
    return raw, stats


def assemble_floppy(td: Path, names: list[str]) -> tuple[Path, bytes, int]:
    boot = (ROOT / "c" / "build" / "boot.bin").read_bytes()
    kernel = (ROOT / "c" / "build" / "kernel.bin").read_bytes()
    stage2 = (ROOT / "c" / "build" / "stage2.bin").read_bytes()
    if len(boot) != bc.BOOT_SIZE:
        raise SystemExit(f"boot.bin is {len(boot)} bytes, expected 512")
    if len(stage2) != bc.STAGE2_SIZE:
        raise SystemExit(f"stage2.bin is {len(stage2)} bytes, expected 512")
    if len(kernel) > bc.KERNEL_MAX:
        raise SystemExit(f"kernel.bin is {len(kernel)} bytes, over "
                         f"{bc.KERNEL_MAX}")

    # `pack` is never used by this test (the shell `run` command is not used),
    # so an empty MPK1 pack keeps the layout byte-for-byte compatible with
    # c/build_c.py without shipping any program binaries on the floppy.
    pack = bc.build_pack([])

    src = td / "src"
    files: list[tuple[str, Path]] = [
        ("SHELL.MEX", ROOT / "c" / "build" / "shell.mex"),
        ("CC.BIN", td / "CC2.UMPZ"),
        ("RT_BLOB.BIN", src / "RT_BLOB.BIN"),
        ("RT_SLIM.BIN", src / "RT_SLIM.BIN"),
        ("RT_EMBED.H", src / "RT_EMBED.H"),
        ("MINICC.H", src / "MINICC.H"),
        ("CODEGEN_X86.H", src / "CODEGEN_X86.H"),
        ("CG_INTERNAL.H", src / "CG_INTERNAL.H"),
    ]
    files += [(name, src / name) for name in names]
    files += [("HELLO.C", src / "HELLO.C"), ("SHA256.C", src / "SHA256.C")]

    fs = bc.build_minifs(files)
    if len(fs) > bc.FS_MAX_BYTES:
        raise SystemExit(f"MiniFS {len(fs):,} B exceeds FS_MAX_BYTES "
                         f"{bc.FS_MAX_BYTES:,} B")
    if bc.FS_OFFSET + len(fs) > bc.SAVEFS_LBA * 512:
        raise SystemExit(f"MiniFS {len(fs):,} B does not fit before "
                         f"SAVEFS_LBA {bc.SAVEFS_LBA}")

    image = bytearray(bc.FLOPPY_SIZE)
    image[0:bc.BOOT_SIZE] = boot
    image[bc.BOOT_SIZE:bc.BOOT_SIZE + len(kernel)] = kernel
    image[bc.PACK_OFFSET:bc.PACK_OFFSET + len(pack)] = pack
    image[bc.STAGE2_OFFSET:bc.STAGE2_OFFSET + bc.STAGE2_SIZE] = stage2
    image[bc.FS_OFFSET:bc.FS_OFFSET + len(fs)] = fs
    if len(image) != bc.FLOPPY_SIZE:
        raise SystemExit(f"bootstrap image is {len(image)} bytes, expected "
                         f"{bc.FLOPPY_SIZE:,}")

    out = td / "MiniOS-bootstrap.img"
    out.write_bytes(image)
    if out.stat().st_size != bc.FLOPPY_SIZE:
        raise SystemExit("bootstrap floppy has the wrong size on disk")
    free = bc.SAVEFS_LBA * 512 - (bc.FS_OFFSET + len(fs))
    print(f"[m13c] floppy: boot 512 B + kernel {len(kernel):,} B + pack "
          f"{len(pack):,} B + stage2 512 B + MiniFS {len(fs):,} B "
          f"({free:,} B free before SAVEFS_LBA) = {len(image):,} B "
          f"(MiniFS {len(fs):,} / {bc.FS_MAX_BYTES:,} B, "
          f"{bc.FS_MAX_BYTES - len(fs):,} B free)")
    return out, fs, len(kernel)


def guest_cmd(session: "mt.GuestSession", cmdline: str, token: bytes,
              timeout: float, label: str) -> float:
    """Type one shell command and wait for its COM1 marker."""
    offset = mt.log_size(session.log)
    print(f"[m13c] guest: {cmdline}")
    start = time.time()
    session.hmp.type(cmdline + "\n")
    try:
        mt.wait_serial(session.log, token, offset, timeout)
    except AssertionError as exc:
        mt.qemu_died(session, exc)
        raise
    elapsed = time.time() - start
    print(f"[m13c] guest: {label} in {elapsed:.1f}s")
    time.sleep(mt.GUEST_SETTLE)
    return elapsed


def run_bootstrap(td: Path, img: Path, scale: float) -> tuple[int, str, float]:
    log = td / "bootstrap.log"
    print("[m13c] booting private bootstrap floppy (read-only) with "
          "CC.BIN = MiniCC-built stage-2 compiler")

    def timeout(base: float) -> float:
        return base * scale

    with mt.GuestSession(img, log, readonly=True) as s:
        cmd3 = stage3_cmd()
        if len(cmd3) > SHELL_CMD_LIMIT:
            raise SystemExit(f"guest command is {len(cmd3)} chars, over "
                             f"the {SHELL_CMD_LIMIT}-byte shell buffer")

        # (a) Stage-2 CC2.BIN compiles its own sources into CC3.BIN.
        cc3_seconds = guest_cmd(s, cmd3, b"[minicc] OK CC3.BIN",
                                timeout(base=420.0), label="stage-2 built CC3.BIN")

        # (b) Stage-3 CC3.BIN compiles and runs the HELLO.C smoke program.
        guest_cmd(s, "exec CC3.BIN HELLO.C -o H3.BIN", b"[minicc] OK H3.BIN",
                  timeout(base=300.0), label="stage-3 built H3.BIN")
        guest_cmd(s, "exec H3.BIN", b"[minicc-hello] PASS",
                  timeout(base=120.0), label="stage-3 H3.BIN ran")

        # (c) Stage-3 CC3.BIN compiles SHA256.C, which hashes CC3.BIN itself.
        guest_cmd(s, "exec CC3.BIN SHA256.C -o SHA256.BIN",
                  b"[minicc] OK SHA256.BIN", timeout(base=300.0),
                  label="stage-3 built SHA256.BIN")
        guest_cmd(s, "exec SHA256.BIN CC3.BIN", b"[bootstrap] FILE=CC3.BIN",
                  timeout(base=180.0), label="stage-3 hashed CC3.BIN")

    text = mt.log_bytes(log).decode("ascii", "replace")
    m = re.search(r"\[bootstrap\] FILE=CC3\.BIN SIZE=(\d+) "
                  r"SHA256=([0-9a-f]{64})", text)
    if not m:
        tail = text[-2500:]
        raise AssertionError("[bootstrap] summary line missing; serial tail:\n"
                             + tail)
    return int(m.group(1)), m.group(2), cc3_seconds


def main() -> int:
    global OPT_FLAGS

    parser = argparse.ArgumentParser(description="M13c stage-3 bootstrap")
    parser.add_argument("--timeout-scale", type=float, default=1.0,
                        help="multiply every guest compile timeout")
    parser.add_argument("--keep", metavar="DIR", default=None,
                        help="copy the prepared tree/floppy here for debugging")
    parser.add_argument("--opt", default="-O1", metavar="FLAG",
                        help="MiniCC optimisation flag, e.g. -O1 (default: -O1)")
    args = parser.parse_args(_opt_argv(sys.argv[1:]))
    OPT_FLAGS = [args.opt] if args.opt else []

    for name in ("boot.bin", "kernel.bin", "stage2.bin"):
        path = ROOT / "c" / "build" / name
        if not path.exists():
            raise SystemExit(f"missing {path}; run: python c/build_c.py")
    if not (BUILD_DIR / "rt_blob.bin").exists():
        raise SystemExit("missing c/minicc/build/rt_blob.bin; run: "
                         "python c/minicc/build_minicc.py --rt-only")

    t0 = time.time()
    with tempfile.TemporaryDirectory(prefix="m13c-stage3-") as raw_td:
        td = Path(raw_td)
        try:
            names = prepare_source_tree(td)
            cc2, stats = build_stage2(td, names)
            cc2_size = len(cc2)
            cc2_sha = hashlib.sha256(cc2).hexdigest()
            print(f"[m13c] CC2.BIN: {cc2_size:,} B, image={stats['image']:,} "
                  f"bss={stats['bss']:,} text={stats.get('text', 0):,} "
                  f"rodata={stats.get('rodata', 0):,} "
                  f"data={stats.get('data', 0):,}")
            print(f"[m13c] SHA-256(CC2.BIN) = {cc2_sha}")

            raw_size, payload = bc.compress_umpz(td / "src" / "CC2.BIN",
                                                td / "CC2.UMPZ")
            packed = (td / "CC2.UMPZ").stat().st_size
            if raw_size > UMPZ_LOAD_MAX:
                raise SystemExit(f"CC2.BIN raw image {raw_size:,} B exceeds "
                                 f"the 3.5 MiB code window 0x{UMPZ_LOAD_MAX:x}")
            if payload > UMPZ_SCRATCH_MAX:
                raise SystemExit(f"UMPZ payload {payload:,} B exceeds the "
                                 f"1 MiB MODULE_HEAP scratch window "
                                 f"0x{UMPZ_SCRATCH_MAX:x}")
            staging = ("in-place" if raw_size + payload <= UMPZ_LOAD_MAX
                       else "MODULE_HEAP")
            print(f"[m13c] CC.BIN = UMPZ {packed:,} B (payload {payload:,} B, "
                  f"raw+payload {raw_size + payload:,} B, staging {staging})")

            img, _fs, _kernel = assemble_floppy(td, names)
            cc3_size, cc3_sha, seconds = run_bootstrap(td, img,
                                                       args.timeout_scale)

            print(f"[m13c] CC3.BIN: {cc3_size:,} B, "
                  f"SHA-256 = {cc3_sha}")
            print(f"[m13c] in-guest stage-2 -> stage-3 compile: "
                  f"{seconds:.1f}s")

            if cc3_size != cc2_size or cc3_sha != cc2_sha:
                raise AssertionError(
                    "stage-3 fixed point broken: "
                    f"CC2 {cc2_size:,} B {cc2_sha} vs "
                    f"CC3 {cc3_size:,} B {cc3_sha}")

            print(f"BOOTSTRAP STAGE-3 FIXED-POINT PASS: "
                  f"SHA-256(CC2.BIN) == SHA-256(CC3.BIN) == {cc3_sha} "
                  f"({cc3_size:,} bytes)")

            if args.keep:
                keep = Path(args.keep)
                keep.mkdir(parents=True, exist_ok=True)
                shutil.copytree(td / "src", keep / "src", dirs_exist_ok=True)
                shutil.copyfile(img, keep / img.name)
                shutil.copyfile(td / "bootstrap.log", keep / "bootstrap.log")
                print(f"[m13c] artifacts copied to {keep}")
        finally:
            mt.assert_no_stray_qemu(td)

    print(f"[m13c] done in {time.time() - t0:.1f}s; temporary floppy removed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
