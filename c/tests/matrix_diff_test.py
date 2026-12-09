#!/usr/bin/env python3
"""MiniCC M14b-1 combinatorial boundary-matrix differential harness.

Clean-room 100% MIT Python that generates five compact ISO C23 batch sources
covering the five required boundary-matrix families:

  1. integer arithmetic / bitwise / shift / compare / compound
  2. cross-type casts and integer promotions
  3. IEEE-754 float / double edge values
  4. ISO C23 _BitInt
  5. ISO C23 <stdckdint.h> + <stdbit.h>

Every batch is compiled twice:

  * golden reference - host Clang `-std=c23 -O0 -w`
  * system under test - `c/minicc/build/minicc_host.exe` emitting a UMP1
    binary that is injected into ONE private temporary floppy copy and run in
    ONE QEMU boot.

Each batch prints exactly one deterministic line::

    MATRIX <group> <op_count>: <64-bit-fnv1a-hex>

Inputs live in `volatile` tables so neither compiler can constant-fold the
operations away.  Every generated operation is UB-free ISO C23: divisors are
guarded against zero and signed MIN/-1, signed overflow is avoided through
unsigned or compound-safe tables, every shift count lies in [0, width-1],
signed left shifts go through the corresponding unsigned type, and every
floating-to-integer cast is in range.

Only QEMU processes spawned by this script are managed, each boot uses a
dynamically allocated monitor port and a private temporary floppy copy.
"""
from __future__ import annotations

import argparse
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from minicc_test import (  # noqa: E402
    FLOPPY_SIZE,
    IMAGE,
    GuestSession,
    inject,
    log_bytes,
    log_size,
)

ROOT = Path(__file__).resolve().parents[2]
HOST_EXE = ROOT / "c" / "minicc" / "build" / "minicc_host.exe"
BUILD_SCRIPT = ROOT / "c" / "minicc" / "build_minicc.py"
CLANG = Path(r"C:/msys64/ucrt64/bin/clang.exe")

# The matrix compiles its batches on the host and only `exec`s them in the
# guest, so the image only needs the boot path: the kernel spawns SHELL.MEX at
# boot (kernel_spawn_shell) and `exec` is a shell builtin.  MPY.BIN/CC.MEX are
# not used by this path.  The other ~632 KiB (673,328 - 26,690 B: demo
# programs, FILES/EDIT, the unused MPY/CC binaries) would push the
# 1,011,712-byte MiniFS region over the limit once the batch binaries are
# injected.
WARM_KEEP = {"SHELL.MEX"}

# M18: optimisation flag handed to every MiniCC invocation (`-O0` keeps the
# exact unoptimized output; `--opt -O1` exercises the optimizer).
OPT_FLAGS = []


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

FNV_OFFSET = 14695981039346656037
FNV_PRIME = 1099511628211

MIN_OPS = 40000

TYPES = [
    ("int8_t", "i8", 8, True),
    ("uint8_t", "u8", 8, False),
    ("int16_t", "i16", 16, True),
    ("uint16_t", "u16", 16, False),
    ("int32_t", "i32", 32, True),
    ("uint32_t", "u32", 32, False),
    ("int64_t", "i64", 64, True),
    ("uint64_t", "u64", 64, False),
]

TYPE_INFO = {name: (tag, bits, signed) for name, tag, bits, signed in TYPES}
TAG_INFO = {tag: (bits, signed) for name, tag, bits, signed in TYPES}

LINE_RE = re.compile(rb"(?m)^MATRIX (\S+) (\d+): ([0-9a-f]{16})$")
DONE_RE = re.compile(rb"(?m)^MDONE (\d+)$")


class MatrixFailure(RuntimeError):
    pass


# ---------------------------------------------------------------------------
# C literal and value-table helpers
# ---------------------------------------------------------------------------

def c_lit(value: int, bits: int, signed: bool) -> str:
    """Render `value` as a C integer literal legal for a `bits`-wide type."""
    mod = 1 << bits
    value %= mod
    if signed and value >= (1 << (bits - 1)):
        value -= mod
    if bits == 64:
        if signed:
            if value == -(1 << 63):
                return "(-9223372036854775807LL - 1LL)"
            return f"{value}LL"
        return f"{value}ULL"
    if signed and bits < 64:
        return str(value)
    return str(value)


def make_vals(bits: int, signed: bool, n: int = 17) -> list[int]:
    mod = 1 << bits
    half = mod >> 1
    if signed:
        cand = [0, 1, -1, 2, -2, 3, 7, 15, 31, 63,
                -half, half - 1, -half + 1, half - 2,
                85, -86, -64, 4, -4, 5, -5, 6, -6, 8, -8]
    else:
        cand = [0, 1, 2, 3, 7, 15, 31, 63,
                mod - 1, mod - 2, half, half - 1, half + 1,
                85, 170, mod >> 2, (mod >> 2) - 1,
                5, 6, 8, 4]
    out: list[int] = []
    for v in cand:
        v %= mod
        if signed and v >= half:
            v -= mod
        if v not in out:
            out.append(v)
        if len(out) == n:
            return out
    v = 9
    while len(out) < n:
        w = v % mod
        if signed and w >= half:
            w -= mod
        if w not in out:
            out.append(w)
        v += 1
    return out


def arr_init(vals: list[int], bits: int, signed: bool,
             per_line: int = 6) -> str:
    lits = [c_lit(v, bits, signed) for v in vals]
    lines = []
    for i in range(0, len(lits), per_line):
        lines.append("    " + ", ".join(lits[i:i + per_line]) + ",")
    return "\n".join(lines)


def c_float_lit(v: float) -> str:
    text = repr(float(v))
    if "e" in text or "E" in text or "." in text:
        return text
    return text + ".0"


def umin(bits: int) -> int:
    return 0


def smin(bits: int) -> int:
    return -(1 << (bits - 1))


def smax(bits: int) -> int:
    return (1 << (bits - 1)) - 1


# ---------------------------------------------------------------------------
# Shared C prelude
# ---------------------------------------------------------------------------

def prelude() -> str:
    return r"""
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdbool.h>
#include <stdckdint.h>

#ifdef MATRIX_HOST
#include <stdio.h>
static void mser(const char *buf, unsigned int len)
{
    (void)fwrite(buf, 1, (size_t)len, stdout);
}
#else
#include <minios.h>
static void mser(const char *buf, unsigned int len)
{
    (void)minios_serial_write(buf, len);
}
#endif

/* -------- ISO C23 <stdbit.h> host reference (UCRT64 Clang lacks it) ----- */
#ifdef MATRIX_HOST_STDBIT
static unsigned long long hr_mask(unsigned int w)
{
    return w >= 64u ? ~0ULL : (((unsigned long long)1 << w) - 1ULL);
}
static unsigned long long hr_notw(unsigned long long x, unsigned int w)
{
    return (~x) & hr_mask(w);
}
static unsigned int hr_lz(unsigned long long x, unsigned int w)
{
    unsigned int n = 0;
    while (n < w && ((x >> (w - 1u - n)) & 1ULL) == 0)
        n++;
    return n;
}
static unsigned int hr_tz(unsigned long long x, unsigned int w)
{
    unsigned int n = 0;
    if (!x)
        return w;
    while (n < w && ((x >> n) & 1ULL) == 0)
        n++;
    return n;
}
static unsigned int hr_pop(unsigned long long x)
{
    unsigned int n = 0;
    while (x) {
        n += (unsigned int)(x & 1ULL);
        x >>= 1;
    }
    return n;
}
static unsigned int hr_lo(unsigned long long x, unsigned int w)
{
    return hr_lz(hr_notw(x, w), w);
}
static unsigned int hr_to(unsigned long long x, unsigned int w)
{
    return hr_tz(hr_notw(x, w), w);
}
static unsigned int hr_flz(unsigned long long x, unsigned int w)
{
    unsigned int n = hr_lz(hr_notw(x, w), w);
    return n >= w ? 0u : n + 1u;
}
static unsigned int hr_flo(unsigned long long x, unsigned int w)
{
    unsigned int n = hr_lz(x, w);
    return n >= w ? 0u : n + 1u;
}
static unsigned int hr_ftz(unsigned long long x, unsigned int w)
{
    unsigned int n = hr_tz(hr_notw(x, w), w);
    return n >= w ? 0u : n + 1u;
}
static unsigned int hr_fto(unsigned long long x, unsigned int w)
{
    unsigned int n = hr_tz(x, w);
    return n >= w ? 0u : n + 1u;
}
static unsigned int hr_cw(unsigned long long x, unsigned int w)
{
    return w - hr_pop(x);
}
static unsigned int hr_co(unsigned long long x, unsigned int w)
{
    return hr_pop(x);
}
static unsigned int hr_hsb(unsigned long long x, unsigned int w)
{
    (void)w;
    return x != 0 && (x & (x - 1ULL)) == 0;
}
static unsigned int hr_bw(unsigned long long x, unsigned int w)
{
    return x ? w - hr_lz(x, w) : 0u;
}
static unsigned long long hr_floor(unsigned long long x, unsigned int w)
{
    if (!x)
        return 0;
    return (unsigned long long)1 << (hr_bw(x, w) - 1u);
}
static unsigned long long hr_ceil(unsigned long long x, unsigned int w)
{
    unsigned long long h;
    if (x <= 1)
        return 1;
    if (x > ((unsigned long long)1 << (w - 1u)))
        return 0; /* ISO C23 7.18.14: unrepresentable result is zero. */
    h = hr_floor(x, w);
    return h == x ? x : h << 1;
}

#define HR_DEF5(fam, core) \
    static unsigned int hr_##fam##_uc(unsigned char x) \
    { return core((unsigned long long)x, 8u); } \
    static unsigned int hr_##fam##_us(unsigned short x) \
    { return core((unsigned long long)x, 16u); } \
    static unsigned int hr_##fam##_ui(unsigned int x) \
    { return core((unsigned long long)x, 32u); } \
    static unsigned int hr_##fam##_ul(unsigned long x) \
    { return core((unsigned long long)x, 32u); } \
    static unsigned int hr_##fam##_ull(unsigned long long x) \
    { return core(x, 64u); }

HR_DEF5(lz, hr_lz)
HR_DEF5(lo, hr_lo)
HR_DEF5(tz, hr_tz)
HR_DEF5(to, hr_to)
HR_DEF5(flz, hr_flz)
HR_DEF5(flo, hr_flo)
HR_DEF5(ftz, hr_ftz)
HR_DEF5(fto, hr_fto)
HR_DEF5(cw, hr_cw)
HR_DEF5(co, hr_co)
HR_DEF5(hsb, hr_hsb)
HR_DEF5(bw, hr_bw)
#undef HR_DEF5

#define HR_DEF_FLOOR(T, sfx, W) \
    static T hr_bf_##sfx(T x) \
    { return (T)hr_floor((unsigned long long)x, W); } \
    static T hr_bc_##sfx(T x) \
    { return (T)hr_ceil((unsigned long long)x, W); }
HR_DEF_FLOOR(unsigned char, uc, 8u)
HR_DEF_FLOOR(unsigned short, us, 16u)
HR_DEF_FLOOR(unsigned int, ui, 32u)
HR_DEF_FLOOR(unsigned long, ul, 32u)
HR_DEF_FLOOR(unsigned long long, ull, 64u)
#undef HR_DEF_FLOOR

#define HR_GEN(name, fam) \
    _Generic((name), \
        unsigned char: hr_##fam##_uc, \
        unsigned short: hr_##fam##_us, \
        unsigned int: hr_##fam##_ui, \
        unsigned long: hr_##fam##_ul, \
        unsigned long long: hr_##fam##_ull)(name)
#define stdc_leading_zeros(x)     HR_GEN(x, lz)
#define stdc_leading_ones(x)      HR_GEN(x, lo)
#define stdc_trailing_zeros(x)    HR_GEN(x, tz)
#define stdc_trailing_ones(x)     HR_GEN(x, to)
#define stdc_first_leading_zero(x)  HR_GEN(x, flz)
#define stdc_first_leading_one(x)   HR_GEN(x, flo)
#define stdc_first_trailing_zero(x) HR_GEN(x, ftz)
#define stdc_first_trailing_one(x)  HR_GEN(x, fto)
#define stdc_count_zeros(x)       HR_GEN(x, cw)
#define stdc_count_ones(x)        HR_GEN(x, co)
#define stdc_has_single_bit(x)    HR_GEN(x, hsb)
#define stdc_bit_width(x)         HR_GEN(x, bw)
#define stdc_bit_floor(x)         HR_GEN(x, bf)
#define stdc_bit_ceil(x)          HR_GEN(x, bc)
#else
#include <stdbit.h>
#endif

typedef unsigned long long u64;

static u64 g_hash;

static void mx(u64 v)
{
    g_hash ^= v;
    g_hash *= 1099511628211ULL;
}

static void mxd(double v)
{
    union { double d; u64 u; } b;
    if (v != v) {
        mx(0x7FF8000000000000ULL);
        return;
    }
    b.d = v;
    mx(b.u);
}

static void mxf(float v)
{
    union { float f; unsigned int u; } b;
    if (v != v) {
        mx(0x7FC00000ULL);
        return;
    }
    b.f = v;
    mx((u64)b.u);
}

static void sstr(const char *s)
{
    unsigned int n = 0;
    while (s[n])
        n++;
    mser(s, n);
}

static void sch(char c)
{
    mser(&c, 1);
}

static void sdec(u64 v)
{
    char b[24];
    int n = 0;
    if (!v) {
        sch('0');
        return;
    }
    while (v) {
        b[n++] = (char)('0' + (int)(v % 10ULL));
        v /= 10ULL;
    }
    while (n)
        sch(b[--n]);
}

static void shex(u64 v)
{
    char b[16];
    int i;
    for (i = 0; i < 16; i++) {
        unsigned int d = (unsigned int)((v >> (60 - 4 * i)) & 15ULL);
        b[i] = (char)(d < 10u ? '0' + d : 'a' + d - 10u);
    }
    mser(b, 16);
}

static void mline(const char *name, u64 ops)
{
    sstr("MATRIX ");
    sstr(name);
    sch(' ');
    sdec(ops);
    sstr(": ");
    shex(g_hash);
    sch('\n');
}
"""


# ---------------------------------------------------------------------------
# Group 1: integer arithmetic / bitwise / shift / compare / compound
# ---------------------------------------------------------------------------

def gen_group1() -> tuple[str, str, int]:
    out = ["/* Group 1: standard integer boundary matrix. */"]
    total = 0

    for name, tag, bits, signed in TYPES:
        vals = make_vals(bits, signed)
        n = len(vals)
        utag = "u" + tag[1:]
        uname = "uint" + name[3:] if name.startswith("int") else name
        # Build the matching unsigned type name directly.
        uname = "uint%d_t" % bits
        if signed:
            safe = sum(1 for a in vals for b in vals
                       if b != 0 and not (a == smin(bits) and b == -1))
        else:
            safe = sum(1 for a in vals for b in vals if b != 0)

        out.append(f"static volatile {name} g1v_{tag}[{n}] = {{")
        out.append(arr_init(vals, bits, signed))
        out.append("};")
        small = [-3, -2, -1, 0, 1, 2, 3]
        out.append(f"static volatile {name} g1s_{tag}[7] = {{")
        out.append(arr_init(small, bits, signed, per_line=7))
        out.append("};")

        out.append(f"static void g1_{tag}(void)")
        out.append("{")
        out.append("    int i, j;")
        out.append("    g_hash = 14695981039346656037ULL;")
        out.append(f"    for (i = 0; i < {n}; i++)")
        out.append(f"        for (j = 0; j < {n}; j++) {{")
        out.append(f"            {name} a = g1v_{tag}[i];")
        out.append(f"            {name} b = g1v_{tag}[j];")
        out.append(f"            mx((u64)({name})(a + b));")
        out.append(f"            mx((u64)({name})(a - b));")
        out.append(f"            mx((u64)({name})(a * b));")
        out.append(f"            mx((u64)({name})(a & b));")
        out.append(f"            mx((u64)({name})(a | b));")
        out.append(f"            mx((u64)({name})(a ^ b));")
        out.append("            mx((u64)(a == b));")
        out.append("            mx((u64)(a != b));")
        out.append("            mx((u64)(a < b));")
        out.append("            mx((u64)(a <= b));")
        out.append("            mx((u64)(a > b));")
        out.append("            mx((u64)(a >= b));")
        out.append(f"            mx((u64)({name})(({uname})a << (i % {bits})));")
        out.append(f"            mx((u64)({name})(a >> (j % {bits})));")
        if signed:
            out.append(f"            if (b != 0 && !(a == {c_lit(smin(bits), bits, True)} && b == -1)) {{")
        else:
            out.append("            if (b != 0) {")
        out.append(f"                mx((u64)({name})(a / b));")
        out.append(f"                mx((u64)({name})(a % b));")
        out.append("            }")
        out.append("        }")
        out.append(f"    for (i = 0; i < {n}; i++) {{")
        out.append(f"        {name} a = g1v_{tag}[i];")
        out.append(f"        mx((u64)({name})(~a));")
        out.append("        mx((u64)(!a));")
        if signed:
            out.append(f"        if (a != {c_lit(smin(bits), bits, True)})")
            out.append(f"            mx((u64)({name})(-a));")
            out.append("        else")
            out.append(f"            mx((u64)({name})(0 - ({uname})a));")
        else:
            out.append(f"        mx((u64)({name})(-a));")
        out.append("    }")
        out.append("    for (i = 0; i < 7; i++)")
        out.append("        for (j = 0; j < 7; j++) {")
        out.append(f"            {name} x = g1s_{tag}[i];")
        out.append(f"            {name} b = g1s_{tag}[j];")
        out.append("            x += b; mx((u64)x);")
        out.append("            x -= b; mx((u64)x);")
        out.append("            x *= b; mx((u64)x);")
        out.append("            x &= b; mx((u64)x);")
        out.append("            x |= b; mx((u64)x);")
        out.append("            x ^= b; mx((u64)x);")
        out.append("        }")
        out.append("    for (i = 0; i < 7; i++)")
        out.append("        for (j = 0; j < 7; j++) {")
        out.append(f"            {uname} ux = ({uname})g1s_{tag}[i];")
        out.append(f"            {uname} b = ({uname})g1s_{tag}[j];")
        out.append(f"            ux <<= (i % {bits}); mx((u64)({name})ux);")
        out.append(f"            ux >>= (j % {bits}); mx((u64)({name})ux);")
        out.append("            (void)b;")
        out.append("        }")
        out.append("    mline(\"" + f"g1_{tag}" + "\", %dULL);" % 0)
        out.append("}")

        per_type = (12 * n * n + 2 * n * n + 2 * safe + 3 * n
                    + 6 * 49 + 2 * 49)
        total += per_type
        # Patch the placeholder op count now that it is known.
        out[-2] = ('    mline("g1_%s", %dULL);' % (tag, per_type))
    return "\n".join(out), "g1", total


# ---------------------------------------------------------------------------
# Group 2: cross-type casts and promotions
# ---------------------------------------------------------------------------

FP_INT_VALUES = {
    8: [-128.0, -127.9, -1.9, -0.5, 0.0, 1.9, 100.75, 127.0],
    16: [-32768.0, -30000.5, -1.9, -0.0, 1.9, 30000.5, 32767.0, 0.5],
    32: [-2147483648.0, -2147483000.5, -1.9, 0.0, 1.9,
         2147483000.5, 2147483647.0, 0.5],
    64: [-1e15, -9.1e18, -1.9, 0.0, 1.9, 1e15, 4e18, 0.5],
}


def gen_group2() -> tuple[str, str, int]:
    out = ["/* Group 2: cross-type cast and promotion matrix. */"]
    total = 0

    # 8 x 8 pairs.
    for sname, stag, sbits, ssigned in TYPES:
        vals = make_vals(sbits, ssigned)
        n = len(vals)
        uname = "uint%d_t" % sbits
        out.append(f"static volatile {sname} g2s_{stag}[{n}] = {{")
        out.append(arr_init(vals, sbits, ssigned))
        out.append("};")
    for dname, dtag, dbits, dsigned in TYPES:
        out.append(f"static void g2_{dtag}(void)")
        out.append("{")
        out.append("    int i, j;")
        out.append("    g_hash = 14695981039346656037ULL;")
        for sname, stag, sbits, ssigned in TYPES:
            n = 17
            uname = "uint%d_t" % sbits
            out.append(f"    for (i = 0; i < {n}; i++)")
            out.append(f"        for (j = 0; j < {n}; j++)")
            out.append(f"            mx((u64)({dname})(({uname})g2s_{stag}[i] + "
                       f"({uname})g2s_{stag}[j]));")
            total += n * n
        out.append('    mline("g2_%s", %dULL);' % (dtag, 0))
        out.append("}")

    # float/double <-> integer conversions.
    for name, tag, bits, signed in TYPES:
        vals = FP_INT_VALUES[bits]
        if not signed:
            if bits == 8:
                vals = [0.0, 1.9, 100.75, 127.5, 200.5, 255.0, 0.5, 2.9]
            elif bits == 16:
                vals = [0.0, 1.9, 100.75, 32767.5, 40000.5, 65535.0,
                        0.5, 2.9]
            elif bits == 32:
                vals = [0.0, 1.9, 100.75, 2147483648.5,
                        4294967295.0, 4000000000.5, 0.5, 2.0]
            else:
                vals = [0.0, 1.9, 1e15, 1e18, 1.8e19, 0.5, 2.0, 4e18]
        uvals = make_vals(bits, signed)
        n = len(uvals)
        tvals = "g2v_" + tag
        out.append(f"static volatile double g2d_{tag}[{len(vals)}] = {{")
        out.append("    " + ", ".join(c_float_lit(v) for v in vals) + ",")
        out.append("};")
        out.append(f"static volatile float g2f_{tag}[{len(vals)}] = {{")
        out.append("    " + ", ".join(c_float_lit(v) for v in vals) + ",")
        out.append("};")
        out.append(f"static void g2fp_{tag}(void)")
        out.append("{")
        out.append("    int i;")
        out.append("    g_hash = 14695981039346656037ULL;")
        out.append(f"    for (i = 0; i < {len(vals)}; i++) {{")
        out.append(f"        mx((u64)({name})g2d_{tag}[i]);")
        out.append(f"        mx((u64)({name})g2f_{tag}[i]);")
        out.append("    }")
        out.append(f"    for (i = 0; i < {n}; i++) {{")
        out.append(f"        mxd((double)({name})g2s_{tag}[i]);")
        out.append(f"        mxf((float)({name})g2s_{tag}[i]);")
        out.append("    }")
        out.append('    mline("g2fp_%s", %dULL);' % (tag, 0))
        out.append("}")
        total += len(vals) * 2 + n * 2
        out[-2] = ('    mline("g2fp_%s", %dULL);'
                   % (tag, len(vals) * 2 + n * 2))

    # Patch the g2_* counts.
    for dname, dtag, dbits, dsigned in TYPES:
        marker = '    mline("g2_%s", %dULL);' % (dtag, 0)
        newline = '    mline("g2_%s", %dULL);' % (dtag, 8 * 17 * 17)
        out = [newline if line == marker else line for line in out]
    return "\n".join(out), "g2", total


# ---------------------------------------------------------------------------
# Group 3: IEEE-754 float / double
# ---------------------------------------------------------------------------

def gen_group3() -> tuple[str, str, int]:
    doubles = [
        "0.0", "-0.0", "1.0", "-1.0", "0.5", "-0.5", "1.5", "-1.5",
        "3.141592653589793", "1e-10", "1e10", "1e100", "-1e100",
        "2.5", "-2.25", "0.125", "1024.0", "-65536.0",
    ]
    floats = [
        "0.0", "-0.0", "1.0", "-1.0", "0.5", "-0.5", "1.5", "-1.5",
        "3.14159265f", "1e-10f", "1e10f", "1e30f", "-1e30f",
        "2.5", "-2.25", "0.125", "1024.0", "-65536.0",
    ]
    n = len(doubles)
    out = ["/* Group 3: IEEE-754 float/double edge matrix. */"]
    out.append(f"static volatile double g3d[{n}];")
    out.append(f"static volatile float g3f[{n}];")
    out.append("static double d_inf(void)")
    out.append("{")
    out.append("    union { u64 u; double d; } x;")
    out.append("    x.u = 0x7FF0000000000000ULL;")
    out.append("    return x.d;")
    out.append("}")
    out.append("static double d_nan(void)")
    out.append("{")
    out.append("    union { u64 u; double d; } x;")
    out.append("    x.u = 0x7FF8000000000000ULL;")
    out.append("    return x.d;")
    out.append("}")
    out.append("static float f_inf(void)")
    out.append("{")
    out.append("    union { unsigned int u; float f; } x;")
    out.append("    x.u = 0x7F800000U;")
    out.append("    return x.f;")
    out.append("}")
    out.append("static float f_nan(void)")
    out.append("{")
    out.append("    union { unsigned int u; float f; } x;")
    out.append("    x.u = 0x7FC00000U;")
    out.append("    return x.f;")
    out.append("}")
    out.append("static void g3_init(void)")
    out.append("{")
    for i, lit in enumerate(doubles):
        out.append(f"    g3d[{i}] = {lit};")
    out.append(f"    g3d[{n - 3}] = d_inf();")
    out.append(f"    g3d[{n - 2}] = -d_inf();")
    out.append(f"    g3d[{n - 1}] = d_nan();")
    for i, lit in enumerate(floats):
        out.append(f"    g3f[{i}] = {lit};")
    out.append(f"    g3f[{n - 3}] = f_inf();")
    out.append(f"    g3f[{n - 2}] = -f_inf();")
    out.append(f"    g3f[{n - 1}] = f_nan();")
    out.append("}")
    ops = ["+", "-", "*", "/"]
    cmps = ["==", "!=", "<", "<=", ">", ">="]
    out.append("static void g3_run(void)")
    out.append("{")
    out.append("    int i, j;")
    out.append("    g_hash = 14695981039346656037ULL;")
    out.append(f"    for (i = 0; i < {n}; i++)")
    out.append(f"        for (j = 0; j < {n}; j++) {{")
    out.append("            double a = g3d[i];")
    out.append("            double b = g3d[j];")
    for op in ops:
        out.append(f"            mxd(a {op} b);")
    for op in cmps:
        out.append(f"            mx((u64)(a {op} b));")
    out.append("        }")
    out.append(f"    for (i = 0; i < {n}; i++)")
    out.append("        mxd(-g3d[i]);")
    out.append(f"    for (i = 0; i < {n}; i++)")
    out.append("        mxf(-g3f[i]);")
    out.append(f"    for (i = 0; i < {n}; i++)")
    out.append(f"        for (j = 0; j < {n}; j++) {{")
    out.append("            float a = g3f[i];")
    out.append("            float b = g3f[j];")
    for op in ops:
        out.append(f"            mxf(a {op} b);")
    for op in cmps:
        out.append(f"            mx((u64)(a {op} b));")
    out.append("        }")
    # float <-> double on the safe (finite, in-range) prefix.
    safe = 11
    out.append(f"    for (i = 0; i < {safe}; i++)")
    out.append("        mxd((double)g3f[i]);")
    out.append(f"    for (i = 0; i < {safe}; i++)")
    out.append("        mxf((float)g3d[i]);")
    out.append('    mline("g3_fp", %dULL);' % 0)
    out.append("}")
    total = 2 * (n * n * (len(ops) + len(cmps)) + 2 * n + safe * 2)
    out[-2] = '    mline("g3_fp", %dULL);' % total
    return "\n".join(out), "g3", total


# ---------------------------------------------------------------------------
# Group 4: ISO C23 _BitInt
# ---------------------------------------------------------------------------

BITINT_TYPES = [
    ("g4_i3_t", "i3", 3, True),
    ("g4_u3_t", "u3", 3, False),
    ("g4_i7_t", "i7", 7, True),
    ("g4_i13_t", "i13", 13, True),
    ("g4_u13_t", "u13", 13, False),
    ("g4_i37_t", "i37", 37, True),
    ("g4_u37_t", "u37", 37, False),
    ("g4_u65_t", "u65", 65, False),
    ("g4_i128_t", "i128", 128, True),
    ("g4_u128_t", "u128", 128, False),
]


def bitint_lit(v: int, bits: int, signed: bool) -> str:
    mod = 1 << bits
    v %= mod
    if signed and v >= (1 << (bits - 1)):
        v -= mod
    if bits > 63:
        if signed:
            if v < 0:
                return "(-%dwb - 1wb)" % (-v - 1)
            return "%dwb" % v
        return "%duwb" % v
    if bits >= 37:
        return "%dLL" % v
    return str(v)


def bitint_vals(bits: int, signed: bool, n: int = 9) -> list[int]:
    mod = 1 << bits
    half = mod >> 1
    if signed:
        cand = [0, 1, -1, 2, -2, 3, half - 1, -half, -half + 1,
                half // 2, -(half // 2), 7, -7]
    else:
        cand = [0, 1, 2, 3, 7, mod - 1, half, half - 1, half + 1,
                mod // 2, mod // 4, 8, 15]
    out: list[int] = []
    for v in cand:
        v %= mod
        if signed and v >= half:
            v -= mod
        if v not in out:
            out.append(v)
        if len(out) == n:
            return out
    while len(out) < n:
        for v in range(mod):
            if signed and v >= half:
                v -= mod
            if v not in out:
                out.append(v)
                break
        else:
            break
    return out


def gen_group4() -> tuple[str, str, int]:
    out = ["/* Group 4: ISO C23 _BitInt matrix. */"]
    total = 0
    for tname, tag, bits, signed in BITINT_TYPES:
        if signed:
            out.append(f"typedef _BitInt({bits}) {tname};")
            uname = "g4_u%d_t" % bits
            u2 = [t for t in BITINT_TYPES if t[2] == bits and not t[3]]
            uname = u2[0][0] if u2 else ("unsigned _BitInt(%d)" % bits)
        else:
            out.append(f"typedef unsigned _BitInt({bits}) {tname};")
            uname = tname
        vals = bitint_vals(bits, signed, 9)
        n = len(vals)
        out.append(f"static volatile {tname} g4v_{tag}[{n}] = {{")
        out.append("    " + ", ".join(bitint_lit(v, bits, signed) for v in vals) + ",")
        out.append("};")
    for tname, tag, bits, signed in BITINT_TYPES:
        vals = bitint_vals(bits, signed, 9)
        n = len(vals)
        if signed:
            uname = [t[0] for t in BITINT_TYPES
                     if t[2] == bits and not t[3]]
            uname = uname[0] if uname else ("unsigned _BitInt(%d)" % bits)
            safe = sum(1 for a in vals for b in vals
                       if b != 0 and not (a == smin(bits) and b == -1))
        else:
            uname = tname
            safe = sum(1 for a in vals for b in vals if b != 0)
        out.append(f"static void g4_{tag}(void)")
        out.append("{")
        out.append("    int i, j;")
        out.append("    g_hash = 14695981039346656037ULL;")
        out.append(f"    for (i = 0; i < {n}; i++)")
        out.append(f"        for (j = 0; j < {n}; j++) {{")
        out.append(f"            {tname} a = g4v_{tag}[i];")
        out.append(f"            {tname} b = g4v_{tag}[j];")
        out.append(f"            mx((u64)({tname})(a + b));")
        out.append(f"            mx((u64)({tname})(a - b));")
        out.append(f"            mx((u64)({tname})(a * b));")
        out.append(f"            mx((u64)({tname})(a & b));")
        out.append(f"            mx((u64)({tname})(a | b));")
        out.append(f"            mx((u64)({tname})(a ^ b));")
        out.append("            mx((u64)(a == b));")
        out.append("            mx((u64)(a != b));")
        out.append("            mx((u64)(a < b));")
        out.append("            mx((u64)(a <= b));")
        out.append("            mx((u64)(a > b));")
        out.append("            mx((u64)(a >= b));")
        out.append(f"            mx((u64)({tname})(({uname})a << (i % {bits})));")
        out.append(f"            mx((u64)({tname})(a >> (j % {bits})));")
        if signed:
            out.append(f"            if (b != 0 && !(a == {bitint_lit(smin(bits), bits, True)} && b == -1)) {{")
        else:
            out.append("            if (b != 0) {")
        out.append(f"                mx((u64)({tname})(a / b));")
        out.append(f"                mx((u64)({tname})(a % b));")
        out.append("            }")
        out.append("        }")
        out.append('    mline("g4_%s", %dULL);' % (tag, 0))
        out.append("}")
        per_type = 12 * n * n + 2 * n * n + 2 * safe
        out[-2] = '    mline("g4_%s", %dULL);' % (tag, per_type)
        total += per_type
    return "\n".join(out), "g4", total


# ---------------------------------------------------------------------------
# Group 5: <stdckdint.h> + <stdbit.h>
# ---------------------------------------------------------------------------

STDBIT_WIDTHS = [8, 16, 32, 32, 64]
STDBIT_TYPES = ["unsigned char", "unsigned short", "unsigned int",
                "unsigned long", "unsigned long long"]
STDBIT_FAMS = [
    "stdc_leading_zeros", "stdc_leading_ones",
    "stdc_trailing_zeros", "stdc_trailing_ones",
    "stdc_first_leading_zero", "stdc_first_leading_one",
    "stdc_first_trailing_zero", "stdc_first_trailing_one",
    "stdc_count_zeros", "stdc_count_ones",
    "stdc_has_single_bit", "stdc_bit_width",
    "stdc_bit_floor", "stdc_bit_ceil",
]


def stdbit_patterns(bits: int) -> list[int]:
    mod = 1 << bits
    half = mod >> 1
    pats = [0, 1, 2, 3, 7, 8, half - 1, half, half + 1,
            mod - 1, mod - 2, mod // 2, mod // 3, 0x55 % mod,
            0xAA % mod, 0x0F % mod, 0xF0 % mod, 0x5555 % mod,
            0xAAAA % mod, 0x8000 % mod, (mod - 1) ^ 1,
            (mod - 1) ^ half, 4, 5, 6, 9, 15, 16]
    out = []
    for v in pats:
        v %= mod
        if v not in out:
            out.append(v)
    v = 0
    while len(out) < 28:
        w = v % mod
        if w not in out:
            out.append(w)
        v += 1
    return out


def gen_group5() -> tuple[str, str, int]:
    out = ["/* Group 5: <stdckdint.h> + <stdbit.h> matrix. */"]
    total = 0

    # ---- checked integer arithmetic ----
    ckd_types = [("int32_t", "i32", 32, True),
                 ("uint32_t", "u32", 32, False),
                 ("int64_t", "i64", 64, True),
                 ("uint64_t", "u64", 64, False)]
    for tname, tag, bits, signed in ckd_types:
        vals = make_vals(bits, signed)
        out.append(f"static volatile {tname} g5a_{tag}[{len(vals)}] = {{")
        out.append(arr_init(vals, bits, signed))
        out.append("};")
        out.append(f"static volatile {tname} g5b_{tag}[{len(vals)}] = {{")
        out.append(arr_init(vals[::-1], bits, signed))
        out.append("};")
    for tname, tag, bits, signed in ckd_types:
        n = 17
        out.append(f"static void g5ckd_{tag}(void)")
        out.append("{")
        out.append("    int i, j;")
        out.append(f"    {tname} r;")
        out.append("    bool ov;")
        out.append("    g_hash = 14695981039346656037ULL;")
        out.append(f"    for (i = 0; i < {n}; i++)")
        out.append(f"        for (j = 0; j < {n}; j++) {{")
        for core in ("ckd_add", "ckd_sub", "ckd_mul"):
            out.append(f"            ov = {core}(&r, g5a_{tag}[i], g5b_{tag}[j]);")
            out.append("            mx((u64)r); mx((u64)ov);")
        out.append("        }")
        out.append('    mline("g5ckd_%s", %dULL);' % (tag, 0))
        out.append("}")
        per = n * n * 3 * 2
        out[-2] = '    mline("g5ckd_%s", %dULL);' % (tag, per)
        total += per

    # Mixed signed/unsigned operand combinations.
    mixed = [
        ("int32_t", "i32", "int64_t", "i64", "uint64_t", "u64"),
        ("uint32_t", "u32", "uint64_t", "u64", "int32_t", "i32"),
        ("int64_t", "i64", "uint64_t", "u64", "int32_t", "i32"),
        ("uint64_t", "u64", "int64_t", "i64", "uint32_t", "u32"),
    ]
    for rname, rtag, aname, atag, bname, btag in mixed:
        avals = make_vals(TAG_INFO[atag][0], TAG_INFO[atag][1])
        bvals = make_vals(TAG_INFO[btag][0], TAG_INFO[btag][1])
        out.append(f"static volatile {aname} g5ma_{rtag}_{atag}[9] = {{")
        out.append(arr_init(avals[:9], TAG_INFO[atag][0], TAG_INFO[atag][1]))
        out.append("};")
        out.append(f"static volatile {bname} g5mb_{rtag}_{btag}[9] = {{")
        out.append(arr_init(bvals[:9], TAG_INFO[btag][0], TAG_INFO[btag][1]))
        out.append("};")
        out.append(f"static void g5mix_{rtag}_{atag}_{btag}(void)")
        out.append("{")
        out.append("    int i, j;")
        out.append(f"    {rname} r;")
        out.append("    bool ov;")
        out.append("    g_hash = 14695981039346656037ULL;")
        out.append("    for (i = 0; i < 9; i++)")
        out.append("        for (j = 0; j < 9; j++) {")
        for core in ("ckd_add", "ckd_sub", "ckd_mul"):
            out.append(f"            ov = {core}(&r, g5ma_{rtag}_{atag}[i], "
                       f"g5mb_{rtag}_{btag}[j]);")
            out.append("            mx((u64)r); mx((u64)ov);")
        out.append("        }")
        out.append('    mline("g5mix_%s", %dULL);' % (rtag, 0))
        out.append("}")
        per = 9 * 9 * 3 * 2
        out[-2] = '    mline("g5mix_%s", %dULL);' % (rtag, per)
        total += per

    # ---- <stdbit.h> ----
    for ti, (typename, bits) in enumerate(zip(STDBIT_TYPES, STDBIT_WIDTHS)):
        pats = stdbit_patterns(bits)
        n = len(pats)
        ttag = "s%d" % ti
        out.append(f"static volatile {typename} g5sbv_{ttag}[{n}] = {{")
        out.append("    " + ", ".join("(%s)%dULL" % (typename, p)
                                      for p in pats) + ",")
        out.append("};")
        out.append(f"static void g5sb_{ttag}(void)")
        out.append("{")
        out.append("    int i;")
        out.append("    g_hash = 14695981039346656037ULL;")
        out.append(f"    for (i = 0; i < {n}; i++) {{")
        out.append(f"        {typename} v = g5sbv_{ttag}[i];")
        for fam in STDBIT_FAMS:
            out.append(f"        mx((u64){fam}(v));")
        out.append("    }")
        out.append('    mline("g5sb_%s", %dULL);' % (ttag, 0))
        out.append("}")
        per = n * len(STDBIT_FAMS)
        out[-2] = '    mline("g5sb_%s", %dULL);' % (ttag, per)
        total += per

    return "\n".join(out), "g5", total


# ---------------------------------------------------------------------------
# Batch assembly
# ---------------------------------------------------------------------------

def build_batches() -> list[tuple[str, str, int, str]]:
    g1, g1n, g1c = gen_group1()
    g2, g2n, g2c = gen_group2()
    g3, g3n, g3c = gen_group3()
    g4, g4n, g4c = gen_group4()
    g5, g5n, g5c = gen_group5()
    batches = [
        (g1n, "M01.BIN", g1c, g1,
         "g1_i8(); g1_u8(); g1_i16(); g1_u16(); g1_i32(); g1_u32();"
         " g1_i64(); g1_u64();\n"),
        (g2n, "M02.BIN", g2c, g2,
         "g2_i8(); g2_u8(); g2_i16(); g2_u16(); g2_i32(); g2_u32();"
         " g2_i64(); g2_u64();\n"
         "g2fp_i8(); g2fp_u8(); g2fp_i16(); g2fp_u16(); g2fp_i32();"
         " g2fp_u32(); g2fp_i64(); g2fp_u64();\n"),
        (g3n, "M03.BIN", g3c, g3, "g3_init(); g3_run();\n"),
        (g4n, "M04.BIN", g4c, g4,
         "g4_i3(); g4_u3(); g4_i7(); g4_i13(); g4_u13(); g4_i37();"
         " g4_u37(); g4_u65(); g4_i128(); g4_u128();\n"),
        (g5n, "M05.BIN", g5c, g5,
         "g5ckd_i32(); g5ckd_u32(); g5ckd_i64(); g5ckd_u64();\n"
         "g5mix_i32_i64_u64(); g5mix_u32_u64_i32();"
         " g5mix_i64_u64_i32(); g5mix_u64_i64_u32();\n"
         "g5sb_s0(); g5sb_s1(); g5sb_s2(); g5sb_s3(); g5sb_s4();\n"),
    ]
    out = []
    for group, name, count, body, calls in batches:
        done = int(re.search(r"M(\d+)", name).group(1))
        src = (
            prelude()
            + body
            + "\nint main(void)\n{\n"
            + "".join("    " + line + "\n" for line in calls.splitlines() if line)
            + "    mser(\"MDONE %d\\n\", 8);\n" % done
            + "    return 0;\n}\n"
        )
        out.append((group, name, count, src))
    return out


# ---------------------------------------------------------------------------
# Compilation / execution helpers
# ---------------------------------------------------------------------------

def run(cmd: list[str], cwd: Path, timeout: float = 240.0) -> subprocess.CompletedProcess:
    return subprocess.run(cmd, cwd=str(cwd), text=True, capture_output=True,
                          timeout=timeout)


def parse_lines(data: bytes) -> dict[str, tuple[int, str]]:
    found: dict[str, tuple[int, str]] = {}
    for name, ops, h in LINE_RE.findall(data):
        key = name.decode()
        if key in found:
            raise MatrixFailure(f"duplicate MATRIX group {key}")
        found[key] = (int(ops), h.decode())
    return found


def host_reference(td: Path, src: Path) -> dict[str, tuple[int, str]]:
    exe = td / (src.stem + ".host.exe")
    cp = run([str(CLANG), "-std=c23", "-O0", "-w", "-DMATRIX_HOST",
              "-DMATRIX_HOST_STDBIT", str(src), "-o", str(exe)], td)
    if cp.returncode != 0:
        raise MatrixFailure(
            f"host Clang rejected {src.name}:\n{cp.stdout}{cp.stderr}")
    cp = run([str(exe)], td, timeout=300.0)
    if cp.returncode != 0:
        raise MatrixFailure(
            f"host reference for {src.name} exited {cp.returncode}:\n"
            f"{cp.stdout}{cp.stderr}")
    return parse_lines(cp.stdout.encode("ascii", "replace"))


def minicc_build(td: Path, src: Path, out: Path) -> None:
    cp = run([str(HOST_EXE), *OPT_FLAGS, "-o", str(out), str(src)], td)
    if cp.returncode != 0:
        raise MatrixFailure(
            f"MiniCC rejected {src.name} (rc={cp.returncode}):\n"
            f"{cp.stdout}{cp.stderr}")
    if not out.exists() or out.stat().st_size < 32:
        raise MatrixFailure(f"MiniCC produced no image for {src.name}")
    if out.read_bytes()[:4] != b"UMP1":
        raise MatrixFailure(f"{out.name} is not a UMP1 image")


def guest_run(td: Path, images: list[tuple[str, int]]) -> dict[str, dict[str, tuple[int, str]]]:
    if not IMAGE.exists():
        raise MatrixFailure(f"missing {IMAGE}")
    if IMAGE.stat().st_size != FLOPPY_SIZE:
        raise MatrixFailure("MiniOS-C.img has an unexpected size")

    additions = [(name, td / name) for name, _ in images]
    image = inject(IMAGE, additions, td, keep=WARM_KEEP)
    log = td / "matrix-serial.log"
    per_batch: dict[str, dict[str, tuple[int, str]]] = {}
    try:
        with GuestSession(image, log, readonly=True, boot_wait=5.0) as session:
            for name, done_id in images:
                offset = log_size(log)
                print(f"[matrix] guest: exec {name}")
                session.hmp.type(f"exec {name}\n")
                token = f"MDONE {done_id}".encode()
                deadline = time.time() + 180.0
                while time.time() < deadline:
                    data = log_bytes(log)[offset:]
                    idx = data.find(token)
                    if idx >= 0 and b"\n" in data[idx:]:
                        break
                    time.sleep(0.15)
                else:
                    tail = log_bytes(log)[-2000:].decode("ascii", "replace")
                    raise MatrixFailure(
                        f"{name} did not finish (missing {token!r}); "
                        f"serial tail:\n{tail}")
                per_batch[name] = parse_lines(log_bytes(log)[offset:])
                time.sleep(0.45)
            session.hmp.cmd("quit")
    finally:
        try:
            image.unlink()
        except OSError:
            pass
    return per_batch


def main() -> int:
    global OPT_FLAGS

    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--only", default="",
                    help="comma separated batch numbers, e.g. 1,3")
    ap.add_argument("--skip-guest", action="store_true",
                    help="only build + run the host Clang oracle")
    ap.add_argument("--opt", default="-O0", metavar="FLAG",
                    help="MiniCC optimisation flag, e.g. -O1 (default: -O0)")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args(_opt_argv(sys.argv[1:]))
    OPT_FLAGS = [args.opt] if args.opt else []

    wanted = {int(x) for x in args.only.split(",") if x.strip()}
    batches = [b for b in build_batches()
               if not wanted or int(re.search(r"M(\d+)", b[1]).group(1)) in wanted]
    if not batches:
        raise SystemExit("no batches selected")

    if not HOST_EXE.exists():
        print("[matrix] minicc_host.exe missing; running --host build")
        subprocess.run([sys.executable, str(BUILD_SCRIPT), "--host"],
                       cwd=str(ROOT), check=True)

    td = Path(tempfile.mkdtemp(prefix="minicc-matrix-"))
    failures: list[str] = []
    total = 0
    try:
        host: dict[str, dict[str, tuple[int, str]]] = {}
        for group, name, count, src_text in batches:
            src = td / (name[:-4] + ".c")
            src.write_text(src_text, encoding="ascii")
            print(f"[matrix] host Clang: {src.name} ({count} ops)")
            if count < 1:
                failures.append(f"{src.name}: generated zero operations")
            host[name] = host_reference(td, src)
            total += count

        if total < MIN_OPS and not wanted:
            failures.append(f"matrix only defines {total} operations, "
                            f"need {MIN_OPS}")

        if args.skip_guest:
            print(f"[matrix] host oracle operations: {total}")
            return 0 if not failures else 1

        images: list[tuple[str, int]] = []
        for group, name, count, src_text in batches:
            src = td / (name[:-4] + ".c")
            out = td / name
            print(f"[matrix] MiniCC: {src.name} -> {name}")
            minicc_build(td, src, out)
            images.append((name, int(re.search(r"M(\d+)", name).group(1))))

        print(f"[matrix] booting MiniOS with {len(images)} binaries")
        guest = guest_run(td, images)

        for group, name, count, src_text in batches:
            h = host[name]
            g = guest.get(name, {})
            host_ops = sum(v[0] for v in h.values())
            guest_ops = sum(v[0] for v in g.values())
            if host_ops != count:
                failures.append(
                    f"{name}: host printed {host_ops} ops, generator {count}")
            if set(h) != set(g):
                failures.append(
                    f"{name}: group mismatch host={sorted(h)} guest={sorted(g)}")
            for key in sorted(set(h) & set(g)):
                if h[key] != g[key]:
                    failures.append(
                        f"{name}: {key}: clang={h[key]} minicc={g[key]}")
            if set(h) == set(g) and not any(key in f for f in failures
                                            for key in h):
                print(f"[matrix] {name}: {len(h)} groups, "
                      f"{host_ops} ops match")
    finally:
        if args.keep:
            print(f"[matrix] kept temporary directory {td}")
        else:
            shutil.rmtree(td, ignore_errors=True)

    if failures:
        print("\n[matrix] FAIL")
        for f in failures:
            print("  " + f)
        return 1
    print(f"\nMATRIX DIFF PASS: {total} OPERATIONS MATCH CLANG -std=c23")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except MatrixFailure as exc:
        print(f"[matrix] FAIL: {exc}", file=sys.stderr)
        raise SystemExit(1)
