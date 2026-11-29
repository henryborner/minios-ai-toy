#!/usr/bin/env python3
"""MiniCC M14b-2 large-scale Csmith-style randomized differential fuzzer.

100% clean-room MIT Python.  A deterministic 64-bit PRNG (SplitMix64) emits
`--batches` independent ISO C23 translation units, each holding
`--funcs-per-batch` randomly generated `static uint64_t fuzz_NNN(uint32_t)`
functions (default 25 x 400 = **10,000 independent random functions**).

Every batch is compiled twice:

  * golden reference  - host Clang `-std=c23 -O0 -w -DFUZZ_HOST`
  * system under test - `c/minicc/build/minicc_host.exe` -> `UMP1` -> `UMPZ`
                        (raw DEFLATE) -> private temporary floppy -> QEMU

and the two runs must print identical `FUZZ <batch> <group> <count>: <hash>`
lines (10 groups of 40 functions per batch) plus `FDONE <batch>`.

Generator guarantees (so a mismatch is always a MiniCC bug, never C UB):

  * signed 32/64-bit add/sub/mul/div/mod only ever run through the guarded
    `s_add32` ... `s_mod64` helpers, or through raw operators on operands
    whose tracked magnitude provably keeps the result representable
    (`INT_MIN / -1` and `x / 0` are mathematically impossible);
  * every shift count is masked into `[0, width-1]` and signed left shifts
    only ever see non-negative operands that fit the result type;
  * narrow signed stores are range-checked (`v = (int8_t)((e) % 128)`), narrow
    unsigned stores are modulo-2^N (`v = (uint8_t)((e) & 0xFF)`);
  * all FP values are exact multiples of 2^-6 with a bounded magnitude and
    every division divides by two, so each intermediate result is exactly
    representable and x87 (MiniCC) and SSE (host) agree bit for bit;
  * float->int casts go through clamping helpers, struct/union/bit-field
    accesses only read the member that was actually written, and every
    side-effecting comma / `&&` / `||` operand is a full sequence point.

When a group hash differs the runner re-runs exactly the 40 candidate
functions with one group each, pinning the exact function ids, and
`--isolate FUNC_ID` dumps and runs one single function against both
compilers.

Only QEMU processes spawned by this script are managed, each boot uses a
dynamically allocated monitor port and a private temporary floppy copy.
"""
from __future__ import annotations

import argparse
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from minicc_test import (  # noqa: E402
    FLOPPY_SIZE,
    FS_MAX_BYTES,
    FS_OFFSET,
    IMAGE,
    GuestSession,
    build_minifs,
    inject,
    log_bytes,
    log_size,
    read_minifs,
)

ROOT = Path(__file__).resolve().parents[2]
HOST_EXE = ROOT / "c" / "minicc" / "build" / "minicc_host.exe"
BUILD_SCRIPT = ROOT / "c" / "minicc" / "build_minicc.py"
CLANG = Path(r"C:/msys64/ucrt64/bin/clang.exe")

MASK64 = (1 << 64) - 1
DEFAULT_SEED = 20261127
DEFAULT_BATCHES = 25
DEFAULT_FUNCS = 400
GROUP_SIZE = 40
MAX_UMP1 = 820 * 1024          # hard ceiling; the code window is 944 KiB
IDEAL_UMP1 = 450 * 1024        # "ideal" size, reported (not enforced)
FS_BUDGET = 850_000            # writable MiniFS room per private floppy
MAX_PER_BOOT = 12
BOOT_WAIT = 5.0

# Code-size tuning (measured: every batch must stay well under MAX_UMP1 and
# pack small enough that ~9 batches share one 1.44 MB floppy boot).
LOCALS_BASE = 4
LOCALS_EXTRA = 2
STMTS_BASE = 3
STMTS_EXTRA = 2
EXPR_DEPTH_EXTRA = 3
ASSIGN_DEPTH_BASE = 2
HASH_GROUP = 6

LINE_RE = re.compile(rb"(?m)^FUZZ (\d+) (\d+) (\d+): ([0-9a-f]{16})$")


class FuzzFailure(RuntimeError):
    pass


# ---------------------------------------------------------------------------
# Deterministic PRNG (SplitMix64)
# ---------------------------------------------------------------------------

class Rng:
    """SplitMix64: tiny, fast and byte-for-byte reproducible."""

    def __init__(self, seed: int):
        self.s = seed & MASK64

    def next64(self) -> int:
        self.s = (self.s + 0x9E3779B97F4A7C15) & MASK64
        z = self.s
        z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & MASK64
        z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & MASK64
        return (z ^ (z >> 31)) & MASK64

    def rnd(self, n: int) -> int:
        return self.next64() % n

    def pick(self, seq):
        return seq[self.rnd(len(seq))]

    def chance(self, pct: int) -> bool:
        return self.rnd(100) < pct

    def shuffle(self, seq) -> None:
        for i in range(len(seq) - 1, 0, -1):
            j = self.rnd(i + 1)
            seq[i], seq[j] = seq[j], seq[i]


def stream_seed(*parts: int) -> int:
    h = 0x243F6A8885A308D3
    for p in parts:
        h = ((h ^ (p & MASK64)) * 0x9E3779B97F4A7C15) & MASK64
        h ^= h >> 29
    return h


def next_pow2(n: int) -> int:
    p = 1
    while p < n:
        p <<= 1
    return p


# ---------------------------------------------------------------------------
# C prelude: UB-free safe-math runtime shared by every batch
# ---------------------------------------------------------------------------

def prelude() -> str:
    return r"""/* MiniCC M14b-2 randomized differential fuzzer - 100% MIT clean-room. */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef FUZZ_HOST
#include <stdio.h>
static void fz_out(const char *buf, unsigned int len)
{
    (void)fwrite(buf, 1, (size_t)len, stdout);
}
#else
#include <minios.h>
static void fz_out(const char *buf, unsigned int len)
{
    (void)minios_serial_write(buf, len);
}
#endif

typedef unsigned long long fu64;

static fu64 fz_mix(fu64 h, fu64 v)
{
    h ^= v;
    h *= 1099511628211ULL;
    return h;
}

/* ---- guarded signed 32/64-bit math: overflow is impossible ---- */
static int32_t s_i32_of_u32(uint32_t r)
{
    if (r & 0x80000000u)
        return -(int32_t)(~r) - 1;
    return (int32_t)r;
}

static int64_t s_i64_of_u64(uint64_t r)
{
    if (r & 0x8000000000000000ULL)
        return -(int64_t)(~r) - 1;
    return (int64_t)r;
}

static int32_t s_add32(int32_t a, int32_t b)
{
    return s_i32_of_u32((uint32_t)a + (uint32_t)b);
}

static int32_t s_sub32(int32_t a, int32_t b)
{
    return s_i32_of_u32((uint32_t)a - (uint32_t)b);
}

static int32_t s_mul32(int32_t a, int32_t b)
{
    return s_i32_of_u32((uint32_t)a * (uint32_t)b);
}

static int32_t s_div32(int32_t a, int32_t b)
{
    if (b == 0)
        b = 1;
    if (a == (-2147483647 - 1) && b == -1)
        return 2147483647;
    return a / b;
}

static int32_t s_mod32(int32_t a, int32_t b)
{
    if (b == 0)
        b = 1;
    if (a == (-2147483647 - 1) && b == -1)
        return 0;
    return a % b;
}

static int64_t s_add64(int64_t a, int64_t b)
{
    return s_i64_of_u64((uint64_t)a + (uint64_t)b);
}

static int64_t s_sub64(int64_t a, int64_t b)
{
    return s_i64_of_u64((uint64_t)a - (uint64_t)b);
}

static int64_t s_mul64(int64_t a, int64_t b)
{
    return s_i64_of_u64((uint64_t)a * (uint64_t)b);
}

static int64_t s_div64(int64_t a, int64_t b)
{
    if (b == 0)
        b = 1;
    if (a == (-9223372036854775807LL - 1) && b == -1)
        return 9223372036854775807LL;
    return a / b;
}

static int64_t s_mod64(int64_t a, int64_t b)
{
    if (b == 0)
        b = 1;
    if (a == (-9223372036854775807LL - 1) && b == -1)
        return 0;
    return a % b;
}

/* ---- guarded shifts: count always masked into [0, width-1] ---- */
static uint32_t s_shl_u32(uint32_t a, unsigned int b)
{
    return a << (b & 31u);
}

static uint32_t s_shr_u32(uint32_t a, unsigned int b)
{
    return a >> (b & 31u);
}

static int32_t s_shr_s32(int32_t a, unsigned int b)
{
    return a >> (b & 31u);
}

static uint64_t s_shl_u64(uint64_t a, unsigned int b)
{
    return a << (b & 63u);
}

static uint64_t s_shr_u64(uint64_t a, unsigned int b)
{
    return a >> (b & 63u);
}

static int64_t s_shr_s64(int64_t a, unsigned int b)
{
    return a >> (b & 63u);
}

/* ---- bounded, exactly-representable IEEE-754 helpers ---- */
static double s_dadd(double a, double b)
{
    if (!(a > -65536.0 && a < 65536.0))
        a = 1.0;
    if (!(b > -65536.0 && b < 65536.0))
        b = 1.0;
    return a + b;
}

static double s_dsub(double a, double b)
{
    if (!(a > -65536.0 && a < 65536.0))
        a = 1.0;
    if (!(b > -65536.0 && b < 65536.0))
        b = 1.0;
    return a - b;
}

static double s_dmul(double a, double b)
{
    if (!(a > -4096.0 && a < 4096.0))
        a = 2.0;
    if (!(b > -4096.0 && b < 4096.0))
        b = 2.0;
    return a * b;
}

static double s_ddiv(double a, double b)
{
    if (!(a > -1048576.0 && a < 1048576.0))
        a = 1.0;
    if (!((b > 0.0009765625 && b < 1048576.0) ||
          (b < -0.0009765625 && b > -1048576.0)))
        b = 2.0;
    return a / b;
}

static float s_fadd(float a, float b)
{
    if (!(a > -4096.0f && a < 4096.0f))
        a = 1.0f;
    if (!(b > -4096.0f && b < 4096.0f))
        b = 1.0f;
    return a + b;
}

static float s_fsub(float a, float b)
{
    if (!(a > -4096.0f && a < 4096.0f))
        a = 1.0f;
    if (!(b > -4096.0f && b < 4096.0f))
        b = 1.0f;
    return a - b;
}

static float s_fmul(float a, float b)
{
    if (!(a > -256.0f && a < 256.0f))
        a = 2.0f;
    if (!(b > -256.0f && b < 256.0f))
        b = 2.0f;
    return a * b;
}

static float s_fdiv(float a, float b)
{
    if (!(a > -8192.0f && a < 8192.0f))
        a = 1.0f;
    if (!((b > 0.5f && b < 8192.0f) || (b < -0.5f && b > -8192.0f)))
        b = 2.0f;
    return a / b;
}

/* ---- deterministic integer-cast range clamping ---- */
static int32_t s_f2i32(double v)
{
    if (!(v > -2147483000.0 && v < 2147483000.0))
        v = 0.0;
    return (int32_t)v;
}

static int64_t s_f2i64(double v)
{
    if (!(v > -9.0e15 && v < 9.0e15))
        v = 0.0;
    return (int64_t)v;
}

static uint32_t s_f2u32(double v)
{
    if (!(v > -1.0 && v < 4294967000.0))
        v = 0.0;
    return (uint32_t)v;
}

/* ---- hashing of exact FP values (multiple of 2^-8, |v| <= 2^24) ---- */
static fu64 fz_fp(double v)
{
    if (v != v)
        return 0x7FF8000000000000ULL;
    if (v > 16777216.0 || v < -16777216.0)
        return 0x1BADF00D5A5A5A5AULL;
    return (fu64)(int64_t)(v * 65536.0);
}

/* ---- COM1 / stdout formatting ---- */
static void fz_str(const char *s)
{
    unsigned int n = 0;
    while (s[n])
        n++;
    fz_out(s, n);
}

static void fz_ch(char c)
{
    fz_out(&c, 1);
}

static void fz_dec(uint32_t v)
{
    char b[12];
    int n = 0;
    if (!v) {
        fz_ch('0');
        return;
    }
    while (v) {
        b[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    while (n)
        fz_ch(b[--n]);
}

static void fz_hex64(uint64_t v)
{
    char b[16];
    int i;
    for (i = 0; i < 16; i++) {
        unsigned int d = (unsigned int)((v >> (60 - 4 * i)) & 15u);
        b[i] = (char)(d < 10u ? '0' + d : 'a' + d - 10u);
    }
    fz_out(b, 16);
}
"""


# ---------------------------------------------------------------------------
# Type descriptors
# ---------------------------------------------------------------------------

SCALAR_CTYPE = {
    "i8": "int8_t", "u8": "uint8_t",
    "i16": "int16_t", "u16": "uint16_t",
    "i32": "int32_t", "u32": "uint32_t",
    "i64": "int64_t", "u64": "uint64_t",
}
SCALAR_BITS = {"i8": 8, "u8": 8, "i16": 16, "u16": 16,
               "i32": 32, "u32": 32, "i64": 64, "u64": 64}
SCALAR_SIGNED = {t: t.startswith("i") for t in SCALAR_CTYPE}
SCALARS = ["i8", "u8", "i16", "u16", "i32", "u32", "i64", "u64"]

INT_OPTS = {
    "i32": dict(bits=32, signed=True, cap=1 << 28),
    "u32": dict(bits=32, signed=False, cap=0xFFFFFFFF),
    "i64": dict(bits=64, signed=True, cap=1 << 60),
    "u64": dict(bits=64, signed=False, cap=0xFFFFFFFFFFFFFFFF),
}
INT_TAGS = {"i8", "u8", "i16", "u16", "i32", "u32", "i64", "u64"}


def uint_suffix(bits: int) -> str:
    return "u" if bits == 32 else "ULL"


def int_suffix(bits: int) -> str:
    return "" if bits == 32 else "LL"


class SType:
    """A generated struct / union / bit-field type."""

    def __init__(self, name: str, kind: str, members: list[dict]):
        self.name = name
        self.kind = kind          # 'struct' | 'union'
        self.members = members

    def decl(self) -> str:
        lines = ["typedef %s %s {" % (self.kind, self.name)]
        for m in self.members:
            lines.append("    " + member_decl(m) + ";")
        lines.append("} %s;" % self.name)
        return "\n".join(lines)


def member_decl(m: dict) -> str:
    if m["bf"] is not None:
        return "%s %s : %d" % (SCALAR_CTYPE[m["scalar"]], m["name"], m["bf"])
    if m["arr"] is not None:
        return "%s %s[%d]" % (SCALAR_CTYPE[m["scalar"]], m["name"], m["arr"])
    if isinstance(m["scalar"], SType):
        return "%s %s" % (m["scalar"].name, m["name"])
    return "%s %s" % (SCALAR_CTYPE[m["scalar"]], m["name"])


def scalar_member(name: str, tag: str) -> dict:
    return {"name": name, "scalar": tag, "arr": None, "bf": None}


def gen_types(rng: Rng) -> list[SType]:
    """4-6 randomized tagged types: flat, bit-field, union, nested, 64-bit."""
    types: list[SType] = []

    # t0: flat struct, 3-4 scalar fields.
    n0 = 3 + rng.rnd(2)
    m0 = [scalar_member("f%d" % i, rng.pick(SCALARS)) for i in range(n0)]
    t0 = SType("T0", "struct", m0)
    types.append(t0)

    # t1: bit-field struct, widths 1..19 + one plain scalar.
    m1 = []
    for i in range(3):
        base = rng.pick(["u32", "i32", "u32", "u64", "u16", "i16"])
        width = 1 + rng.rnd(19)
        width = min(width, SCALAR_BITS[base])
        m1.append({"name": "b%d" % i, "scalar": base,
                   "arr": None, "bf": width})
    m1.append(scalar_member("plain", rng.pick(["u32", "i32", "u64"])))
    types.append(SType("T1", "struct", m1))

    # t2: union of alternate views.
    t2 = SType("U2", "union", [
        scalar_member("u", "u32"),
        scalar_member("i", "i32"),
        {"name": "h", "scalar": "u16", "arr": 2, "bf": None},
        {"name": "c", "scalar": "u8", "arr": 4, "bf": None},
    ])
    types.append(t2)

    # t3: nested sub-struct + small array [4].
    types.append(SType("T3", "struct", [
        {"name": "inner", "scalar": t0, "arr": None, "bf": None},
        scalar_member("extra", rng.pick(["i32", "u32", "i64"])),
        {"name": "bytes", "scalar": "u8", "arr": 4, "bf": None},
    ]))

    # t4: 64-bit friendly struct with two bit-fields.
    types.append(SType("T4", "struct", [
        scalar_member("wide", "u64"),
        {"name": "lo", "scalar": "u32", "arr": None, "bf": 1 + rng.rnd(19)},
        {"name": "hi", "scalar": "i32", "arr": None, "bf": 1 + rng.rnd(19)},
        scalar_member("tail", rng.pick(["i16", "u16"])),
    ]))

    if rng.chance(50):
        n5 = 2 + rng.rnd(3)
        m5 = [scalar_member("g%d" % i,
                            rng.pick(["i64", "u64", "i8", "u16", "u32"]))
              for i in range(n5)]
        types.append(SType("T5", "struct", m5))
    return types


# ---------------------------------------------------------------------------
# Helper functions (6-8 per batch)
# ---------------------------------------------------------------------------

class Helper:
    def __init__(self, name: str, ret: str, params: list[str], code: str,
                 struct_type: SType | None = None):
        self.name = name
        self.ret = ret
        self.params = params
        self.code = code
        self.struct_type = struct_type

    @property
    def self_contained(self) -> bool:
        return all(p in ("u32", "i32", "u64", "i64", "dbl", "flt")
                   for p in self.params)


def gen_helpers(rng: Rng, types: list[SType]) -> list[Helper]:
    n = 6 + rng.rnd(3)              # 6-8
    helpers: list[Helper] = []
    struct_types = [t for t in types if t.kind == "struct"]
    for i in range(n):
        kind = (i + rng.rnd(8)) % 8
        if kind == 0:
            name = "h%d_u64" % i
            code = (
                "static uint64_t %s(uint32_t a, int32_t b)\n"
                "{\n"
                "    uint64_t r = (uint64_t)a * 0x9E3779B97F4A7C15ULL;\n"
                "    r ^= (uint64_t)(uint32_t)s_mul32(b, 31);\n"
                "    r += (uint64_t)(uint32_t)s_shl_u32(a, 7u);\n"
                "    r ^= (uint64_t)(uint32_t)s_div32(b, (int32_t)(a & 15u));\n"
                "    return r;\n"
                "}" % name)
            helpers.append(Helper(name, "u64", ["u32", "i32"], code))
        elif kind == 1:
            name = "h%d_i64" % i
            code = (
                "static int64_t %s(int64_t a, uint64_t b, int16_t c)\n"
                "{\n"
                "    int64_t r = s_add64(a, (int64_t)(b & 1023ULL));\n"
                "    r = s_mul64(r, (int64_t)(c & 31));\n"
                "    r = s_sub64(r, (int64_t)(b >> 17));\n"
                "    return s_mod64(r, (int64_t)(c | 1));\n"
                "}" % name)
            helpers.append(Helper(name, "i64", ["i64", "u64", "i16"], code))
        elif kind == 2:
            name = "h%d_i32" % i
            code = (
                "static int32_t %s(int32_t a, uint32_t b)\n"
                "{\n"
                "    int32_t r = s_add32(a, (int32_t)(b & 2047u));\n"
                "    r = s_mul32(r, (int32_t)((b >> 3) & 63u));\n"
                "    r = s_sub32(r, s_div32((int32_t)(b & 255u), "
                "(int32_t)(a | 1)));\n"
                "    r = s_mod32(r, s_shr_s32((int32_t)(b & 31u), 1u) | 1);\n"
                "    return r;\n"
                "}" % name)
            helpers.append(Helper(name, "i32", ["i32", "u32"], code))
        elif kind == 3:
            name = "h%d_u32" % i
            code = (
                "static uint32_t %s(uint32_t a, uint16_t b)\n"
                "{\n"
                "    uint32_t r = a ^ ((uint32_t)b << 11);\n"
                "    r += s_shr_u32(a, 5u) & 4095u;\n"
                "    r ^= s_shl_u32((uint32_t)b, (unsigned int)(a & 7u));\n"
                "    return r;\n"
                "}" % name)
            helpers.append(Helper(name, "u32", ["u32", "u16"], code))
        elif kind == 4:
            name = "h%d_d" % i
            code = (
                "static double %s(double a, int32_t b)\n"
                "{\n"
                "    double r = s_dadd(a, (double)(b & 255));\n"
                "    r = s_dmul(r, 2.0);\n"
                "    r = s_ddiv(r, 8.0);\n"
                "    return s_dsub(r, (double)((b >> 4) & 63));\n"
                "}" % name)
            helpers.append(Helper(name, "dbl", ["dbl", "i32"], code))
        elif kind == 5:
            name = "h%d_f" % i
            code = (
                "static float %s(float a, int32_t b)\n"
                "{\n"
                "    float r = s_fadd(a, (float)(b & 63));\n"
                "    r = s_fmul(r, 2.0f);\n"
                "    r = s_fdiv(r, 4.0f);\n"
                "    return r;\n"
                "}" % name)
            helpers.append(Helper(name, "flt", ["flt", "i32"], code))
        elif kind == 6:
            st = rng.pick(struct_types)
            cand = [m for m in st.members
                    if m["arr"] is None and not isinstance(m["scalar"], SType)]
            fld = cand[0] if cand else st.members[0]
            name = "h%d_p" % i
            fe = "p->%s" % fld["name"]
            code = (
                "static uint64_t %s(const %s *p, uint32_t k)\n"
                "{\n"
                "    uint64_t r = (uint64_t)(uint32_t)(%s) ^ "
                "((uint64_t)k << 9);\n"
                "    r += (uint64_t)((uint32_t)(%s) ^ (k & 0xFFFFu));\n"
                "    r ^= (uint64_t)k * 3ULL;\n"
                "    return r;\n"
                "}" % (name, st.name, fe, fe))
            helpers.append(Helper(name, "u64", ["ptr", "u32"], code, st))
        else:
            st = rng.pick(struct_types)
            name = "h%d_%s" % (i, st.name.lower())
            fld = st.members[0]
            mod = ""
            if fld["bf"] is not None:
                base, width = fld["scalar"], fld["bf"]
                if SCALAR_SIGNED[base]:
                    mask = (1 << max(1, width - 1)) - 1
                    mod = ("    s.%s = (%s)((int32_t)s.%s ^ "
                           "(int32_t)(k & %du));" %
                           (fld["name"], SCALAR_CTYPE[base], fld["name"], mask))
                else:
                    mask = (1 << width) - 1
                    mod = ("    s.%s = (%s)((uint32_t)s.%s ^ (k & %du));" %
                           (fld["name"], SCALAR_CTYPE[base], fld["name"], mask))
            elif fld["arr"] is None and not isinstance(fld["scalar"], SType):
                base = fld["scalar"]
                bits = SCALAR_BITS[base]
                if SCALAR_SIGNED[base]:
                    mask = (1 << max(1, bits - 2)) - 1
                    mod = ("    s.%s = (%s)((int%d_t)s.%s ^ (int%d_t)(k & "
                           "%du));" % (fld["name"], SCALAR_CTYPE[base], bits,
                                       fld["name"], max(bits, 32), mask))
                else:
                    mod = ("    s.%s = (%s)((uint32_t)s.%s ^ (k & 31u));" %
                           (fld["name"], SCALAR_CTYPE[base], fld["name"]))
            code = (
                "static %s %s(%s s, uint32_t k)\n"
                "{\n"
                "%s\n"
                "    return s;\n"
                "}" % (st.name, name, st.name, mod or "    (void)k;"))
            helpers.append(Helper(name, "struct", ["struct", "u32"], code, st))
    return helpers


# ---------------------------------------------------------------------------
# Arithmetic expression generator (typed + range tracked)
# ---------------------------------------------------------------------------

class Node:
    __slots__ = ("code", "mag")

    def __init__(self, code: str, mag: int):
        self.code = code
        self.mag = mag


class FuncGen:
    """Generates the body of one random `fuzz_NNN(uint32_t seed)` function."""

    def __init__(self, rng: Rng, types: list[SType], helpers: list[Helper]):
        self.r = rng
        self.types = types
        self.helpers = helpers
        self.locals: list[dict] = []
        self.int_names: list[str] = []
        self.structs: list[dict] = []
        self.arrays: list[str] = []
        self.ptrs: list[str] = []
        self.bitints: list[tuple[str, str, int]] = []
        self.fp: list[dict] = []
        self.lines: list[str] = []
        self.tmp = 0

    def add_local(self, name: str, tag: str, bound: int) -> None:
        self.locals.append({"name": name, "tag": tag, "bound": bound})
        if tag in INT_TAGS or tag == "bool":
            self.int_names.append(name)
        if tag in ("dbl", "flt"):
            self.fp.append({"name": name, "tag": tag, "gran": 0,
                            "mag": bound + 1})

    def pick_int_local(self) -> str:
        return self.r.pick(self.int_names)

    def int_locals(self, tags: set[str]) -> list[dict]:
        return [l for l in self.locals if l["tag"] in tags]

    # -- leaves -----------------------------------------------------------
    def int_leaf(self, tag: str) -> Node:
        r = self.r
        spec = INT_OPTS[tag]
        bits, signed, cap = spec["bits"], spec["signed"], spec["cap"]
        v = self.pick_int_local()
        usfx = uint_suffix(bits)
        if signed:
            kind = r.rnd(6)
            mask = r.pick([0x3FF, 0xFFF, 0xFFFF])
            if kind == 0:
                c = r.rnd(2001) - 1000
                if bits == 64:
                    return Node("%dLL" % c, 1000)
                return Node(str(c), 1000)
            if kind == 1:
                return Node("((int%d_t)((uint%d_t)%s & 0x%x%s))"
                            % (bits, bits, v, mask, usfx), mask)
            if kind == 2:
                return Node("((int%d_t)((uint%d_t)%s & 0x%x%s) - %d)"
                            % (bits, bits, v, mask, usfx, mask // 2),
                            mask // 2 + 1)
            if kind == 3:
                return Node("((int%d_t)(seed & 0xFFFFu))" % bits, 0xFFFF)
            hname = r.pick(["s_add32", "s_sub32", "s_mul32", "s_div32",
                            "s_mod32", "s_shl_u32", "s_shr_u32",
                            "s_shr_s32", "s_add64", "s_sub64", "s_mul64",
                            "s_div64", "s_mod64", "s_shl_u64", "s_shr_u64",
                            "s_shr_s64"])
            if bits == 32:
                return Node("((int32_t)((uint32_t)%s((int32_t)((uint32_t)%s "
                            "& 0x3FFu), (int32_t)((uint32_t)seed & 0x1Fu)) "
                            "& 0xFFFFu))" % (hname, v), 0xFFFF)
            return Node("((int64_t)((uint64_t)%s((int64_t)((uint64_t)%s "
                        "& 0x3FFULL), (int64_t)(seed & 0x1Fu)) & "
                        "0xFFFFFFFFULL))" % (hname, v), 0xFFFFFFFF)
        kind = r.rnd(5)
        mask = r.pick([0xFF, 0x3FF, 0xFFFF])
        if kind == 0:
            c = r.rnd(100000)
            return Node("%d%s" % (c, "u" if bits == 32 else "ULL"), c)
        if kind == 1:
            return Node("((uint%d_t)%s)" % (bits, v), cap)
        if kind == 2:
            return Node("((uint%d_t)%s & 0x%x%s)" % (bits, v, mask, usfx),
                        mask)
        if kind == 3:
            return Node("((uint%d_t)seed)" % bits, 0xFFFFFFFF)
        hname = r.pick(["s_shl_u32", "s_shr_u32", "s_add32", "s_mul32",
                        "s_shl_u64", "s_shr_u64", "s_add64", "s_mul64"])
        if bits == 32:
            return Node("((uint32_t)%s((uint32_t)%s, (unsigned int)"
                        "(seed & 7u)))" % (hname, v), 0xFFFFFFFF)
        return Node("((uint64_t)%s((uint64_t)%s, (unsigned int)"
                    "(seed & 7u)))" % (hname, v), cap)

    # -- main integer expression -----------------------------------------
    def gen_int(self, tag: str, depth: int) -> Node:
        r = self.r
        spec = INT_OPTS[tag]
        bits, signed, cap = spec["bits"], spec["signed"], spec["cap"]
        if depth <= 0 or r.chance(32):
            return self.int_leaf(tag)

        usfx = uint_suffix(bits)
        isfx = int_suffix(bits)
        a = self.gen_int(tag, depth - 1)
        b = self.gen_int(tag, depth - 1)
        ops: list[str] = []

        if signed:
            if a.mag + b.mag <= cap:
                ops += ["add", "sub"]
            if a.mag * b.mag <= cap:
                ops.append("mul")
            ops += ["div", "mod", "and", "or", "xor", "shr"]
            if a.mag < (1 << (bits // 2 - 1)):
                ops.append("shl")
            ops += ["neg", "not", "tern"]
            if bits == 32:
                ops.append("cmp")
        else:
            ops += ["add", "sub", "mul", "div", "mod", "and", "or", "xor",
                    "shl", "shr", "tern"]
            if bits == 32:
                ops.append("cmp")
        op = r.pick(ops)

        if op == "add":
            return Node("(%s + %s)" % (a.code, b.code), a.mag + b.mag)
        if op == "sub":
            return Node("(%s - %s)" % (a.code, b.code), a.mag + b.mag)
        if op == "mul":
            return Node("(%s * %s)" % (a.code, b.code), a.mag * b.mag)
        if op == "div":
            return Node("(%s / ((%s) | 1%s))" % (a.code, b.code,
                                                 isfx if signed else usfx),
                        a.mag)
        if op == "mod":
            return Node("(%s %% ((%s) | 1%s))" % (a.code, b.code,
                                                  isfx if signed else usfx),
                        max(1, b.mag - 1 if not signed else b.mag))
        if op in ("and", "or", "xor"):
            sym = {"and": "&", "or": "|", "xor": "^"}[op]
            if op == "and" and not signed:
                mag = min(a.mag, b.mag)
            else:
                mag = 2 * next_pow2(max(a.mag, b.mag) + 1)
            if signed:
                mag = min(mag, 1 << (bits - 2))
            else:
                mag = min(mag, cap)
            return Node("(%s %s %s)" % (a.code, sym, b.code), mag)
        if op == "shl":
            if signed:
                s = r.rnd(9)
                hi = max(1, bits // 2 - s)
                mask = (1 << hi) - 1
                return Node("(((%s) & 0x%x%s) << %d)"
                            % (a.code, mask, usfx, s), mask << s)
            if r.chance(50):
                # variable shift count: unsigned left shifts wrap, so defined
                cnt = ("((uint32_t)seed & 31u)" if bits == 32
                       else "((uint32_t)seed & 63u)")
                return Node("((%s) << (%s))" % (a.code, cnt), cap)
            s = r.rnd(9)
            hi = max(1, bits // 2 - s)
            mask = (1 << hi) - 1
            return Node("(((%s) & 0x%x%s) << %d)"
                        % (a.code, mask, usfx, s), min(mask << s, cap))
        if op == "shr":
            if r.chance(50):
                cnt = ("((uint32_t)seed & 31u)" if bits == 32
                       else "((uint32_t)seed & 63u)")
                return Node("((%s) >> (%s))" % (a.code, cnt), a.mag)
            s = r.rnd(bits)
            if signed:
                return Node("((%s) >> %d)" % (a.code, s), a.mag)
            return Node("((%s) >> %d)" % (a.code, s),
                        a.mag >> s if s else a.mag)
        if op == "neg":
            return Node("(-(%s))" % a.code, a.mag + 1)
        if op == "not":
            if signed:
                return Node("(~(%s))" % a.code,
                            min(2 * next_pow2(a.mag + 1), 1 << (bits - 2)))
            return Node("(~(%s))" % a.code, cap)
        if op == "tern":
            cond = self.gen_bool(max(1, depth - 1))
            return Node("((%s) ? (%s) : (%s))" % (cond, a.code, b.code),
                        max(a.mag, b.mag))
        sym = r.pick(["<", "<=", ">", ">=", "==", "!="])
        if tag == "i32":
            return Node("((%s) %s (%s))" % (a.code, sym, b.code), 1)
        return Node("((int32_t)((%s) %s (%s)))" % (a.code, sym, b.code), 1)

    # -- boolean condition ------------------------------------------------
    def gen_bool(self, depth: int) -> str:
        r = self.r
        kind = r.rnd(6)
        if kind == 0:
            return "((seed & 1u) != 0u)"
        if kind == 1:
            x = self.gen_int("i32", max(0, depth - 1))
            y = self.gen_int("i32", max(0, depth - 1))
            return "((%s) %s (%s))" % (x.code,
                                       r.pick(["<", "<=", ">=", "!="]), y.code)
        if kind == 2:
            x = self.gen_int("u64", max(0, depth - 1))
            y = self.gen_int("u64", max(0, depth - 1))
            return "((%s) %s (%s))" % (x.code, r.pick(["<", ">", "==", "!="]),
                                       y.code)
        if kind == 3:
            return "(!(%s))" % self.gen_bool(max(0, depth - 1))
        if kind == 4:
            return "((%s) && (%s))" % (self.gen_bool(max(0, depth - 1)),
                                       self.gen_bool(max(0, depth - 1)))
        return "(((uint32_t)%s & 1u) != 0u)" % self.pick_int_local()

    # -- statements -------------------------------------------------------
    def emit(self, ind: int, text: str) -> None:
        self.lines.append("    " * ind + text)

    def stmt_assign(self, ind: int) -> None:
        r = self.r
        cands = [l for l in self.locals
                 if l["tag"] in ("i8", "u8", "i16", "u16", "i32", "u32",
                                 "i64", "u64", "bool")]
        if not cands:
            return
        loc = r.pick(cands)
        tag, name = loc["tag"], loc["name"]
        if tag in ("i8", "i16"):
            bits = SCALAR_BITS[tag]
            n = self.gen_int("i32", ASSIGN_DEPTH_BASE + r.rnd(EXPR_DEPTH_EXTRA))
            div = 1 << (bits - 1)
            self.emit(ind, "%s = (int%d_t)((%s) %% %d);"
                      % (name, bits, n.code, div))
            loc["bound"] = div - 1
        elif tag in ("u8", "u16"):
            bits = SCALAR_BITS[tag]
            n = self.gen_int("u32", ASSIGN_DEPTH_BASE + r.rnd(EXPR_DEPTH_EXTRA))
            mask = (1 << bits) - 1
            self.emit(ind, "%s = (uint%d_t)((%s) & %du);"
                      % (name, bits, n.code, mask))
            loc["bound"] = mask
        elif tag == "i32":
            n = self.gen_int("i32", ASSIGN_DEPTH_BASE + r.rnd(EXPR_DEPTH_EXTRA))
            self.emit(ind, "%s = (int32_t)(%s);" % (name, n.code))
            loc["bound"] = n.mag
        elif tag == "u32":
            n = self.gen_int("u32", ASSIGN_DEPTH_BASE + r.rnd(EXPR_DEPTH_EXTRA))
            self.emit(ind, "%s = (uint32_t)(%s);" % (name, n.code))
            loc["bound"] = n.mag
        elif tag == "i64":
            n = self.gen_int("i64", ASSIGN_DEPTH_BASE + r.rnd(EXPR_DEPTH_EXTRA))
            self.emit(ind, "%s = (int64_t)(%s);" % (name, n.code))
            loc["bound"] = n.mag
        elif tag == "u64":
            n = self.gen_int("u64", ASSIGN_DEPTH_BASE + r.rnd(EXPR_DEPTH_EXTRA))
            self.emit(ind, "%s = (uint64_t)(%s);" % (name, n.code))
            loc["bound"] = n.mag
        else:
            self.emit(ind, "%s = (%s);" % (name, self.gen_bool(2)))
            loc["bound"] = 1

    def stmt_compound(self, ind: int) -> None:
        r = self.r
        cands = [l for l in self.locals
                 if l["tag"] in ("i32", "u32", "i64", "u64")]
        if not cands:
            return
        loc = r.pick(cands)
        tag, name = loc["tag"], loc["name"]
        spec = INT_OPTS[tag]
        bits, signed = spec["bits"], spec["signed"]
        usfx = uint_suffix(bits)
        isfx = int_suffix(bits)
        if signed:
            op = r.pick(["+=", "-=", "&=", "|=", "^=", ">>=", "inc", "dec"])
            if op in ("+=", "-="):
                n = self.gen_int(tag, 1 + r.rnd(2))
                self.emit(ind, "%s %s (int%d_t)((%s) & 0xFFFF%s);"
                          % (name, op, bits, n.code, usfx))
                loc["bound"] = min(loc["bound"] + 0xFFFF,
                                   INT_OPTS[tag]["cap"])
            elif op in ("&=", "|=", "^="):
                n = self.gen_int(tag, 1 + r.rnd(2))
                self.emit(ind, "%s %s (int%d_t)((%s) & 0xFFFF%s);"
                          % (name, op, bits, n.code, usfx))
                loc["bound"] = min(2 * next_pow2(loc["bound"] + 0x10000),
                                   1 << (bits - 2))
            elif op == ">>=":
                self.emit(ind, "%s >>= %d;" % (name, r.rnd(bits)))
            elif op == "inc":
                self.emit(ind, "%s++;" % name)
                loc["bound"] = min(loc["bound"] + 1, INT_OPTS[tag]["cap"])
            else:
                self.emit(ind, "%s--;" % name)
                loc["bound"] = min(loc["bound"] + 1, INT_OPTS[tag]["cap"])
        else:
            op = r.pick(["+=", "-=", "*=", "&=", "|=", "^=", "<<=", ">>=",
                         "inc", "dec"])
            if op in ("+=", "-=", "*="):
                n = self.gen_int(tag, 1 + r.rnd(2))
                self.emit(ind, "%s %s (%s);" % (name, op, n.code))
            elif op in ("&=", "|=", "^="):
                n = self.gen_int(tag, 1 + r.rnd(2))
                self.emit(ind, "%s %s (%s);" % (name, op, n.code))
            elif op == "<<=":
                self.emit(ind, "%s <<= %d%s;" % (name, r.rnd(bits), usfx))
            elif op == ">>=":
                self.emit(ind, "%s >>= %d%s;" % (name, r.rnd(bits), usfx))
            elif op == "inc":
                self.emit(ind, "%s++;" % name)
            else:
                self.emit(ind, "%s--;" % name)

    def stmt_fp(self, ind: int) -> None:
        r = self.r
        if not self.fp:
            return
        loc = r.pick(self.fp)
        name, tag = loc["name"], loc["tag"]
        pre = "s_d" if tag == "dbl" else "s_f"
        cap = (1 << 17) if tag == "dbl" else (1 << 14)
        kind = r.rnd(6)
        if kind == 0:
            c = r.rnd(255) - 127
            self.emit(ind, "%s = %sadd(%s, (double)(%d));"
                      % (name, pre, name, c))
            loc["mag"] = min(loc["mag"] + abs(c) + 1, cap)
        elif kind == 1:
            m = r.pick([-4, -3, -2, -1, 2, 3, 4])
            self.emit(ind, "%s = %smul(%s, (double)(%d));"
                      % (name, pre, name, m))
            loc["mag"] = min(loc["mag"] * abs(m) + 1, cap)
        elif kind == 2 and loc["gran"] < 6:
            self.emit(ind, "%s = %sdiv(%s, 2.0);" % (name, pre, name))
            loc["gran"] += 1
        elif kind == 3:
            c = r.rnd(255) - 127
            self.emit(ind, "%s = %ssub(%s, (double)(%d));"
                      % (name, pre, name, c))
            loc["mag"] = min(loc["mag"] + abs(c) + 1, cap)
        elif kind == 4:
            ints = self.int_locals({"i32"})
            uints = self.int_locals({"u32"})
            if ints and self.r.chance(50):
                self.emit(ind, "%s = (int32_t)((uint32_t)s_f2i32(%s) & "
                          "0xFFFFu);" % (ints[0]["name"], name))
            elif uints:
                self.emit(ind, "%s = s_f2u32(%s);" % (uints[0]["name"], name))
        else:
            h = r.pick([x for x in self.helpers
                        if x.self_contained and x.ret ==
                        ("dbl" if tag == "dbl" else "flt")] or [None])
            if h is not None:
                self.emit(ind, "%s = %sadd(%s, %s((%s)((int32_t)(seed & "
                          "0xFFu) - 128), (int32_t)(seed & 0x1Fu)));"
                          % (name, pre, name, h.name,
                             "double" if tag == "dbl" else "float"))
                loc["mag"] = cap
            else:
                self.emit(ind, "%s = -%s;" % (name, name))

    def struct_name(self, st: SType) -> str | None:
        for s in self.structs:
            if s["st"] is st:
                return s["name"]
        return None

    def stmt_struct(self, ind: int) -> None:
        r = self.r
        if not self.structs:
            return
        loc = r.pick(self.structs)
        st = loc["st"]
        name = loc["name"]
        if st.kind == "union":
            v = self.pick_int_local()
            self.emit(ind, "%s.u = (uint32_t)(%s.u ^ ((uint32_t)%s & 0xFFFFu));"
                      % (name, name, v))
            return
        kind = r.rnd(5)
        plain = [m for m in st.members
                 if m["arr"] is None and m["bf"] is None
                 and not isinstance(m["scalar"], SType)]
        arrs = [m for m in st.members if m["arr"] is not None]
        bfs = [m for m in st.members if m["bf"] is not None]
        if kind <= 1 and plain:
            fld = r.pick(plain)
            tag = fld["scalar"]
            bits = SCALAR_BITS[tag]
            mask = (1 << bits) - 1
            v = self.pick_int_local()
            if SCALAR_SIGNED[tag]:
                self.emit(ind, "%s.%s = (%s)((int32_t)%s.%s ^ (int32_t)"
                          "((uint32_t)%s & 0x%xu));"
                          % (name, fld["name"], SCALAR_CTYPE[tag], name,
                             fld["name"], v, (mask >> 2) | 1))
            else:
                self.emit(ind, "%s.%s = (%s)((uint32_t)%s.%s ^ ((uint32_t)%s "
                          "& 0x%xu));"
                          % (name, fld["name"], SCALAR_CTYPE[tag], name,
                             fld["name"], v, mask >> 2))
        elif kind == 2 and arrs:
            fld = r.pick(arrs)
            i = r.rnd(fld["arr"])
            v = self.pick_int_local()
            self.emit(ind, "%s.%s[%d] = (uint8_t)(%s.%s[%d] + ((uint32_t)%s "
                      "& 7u));"
                      % (name, fld["name"], i, name, fld["name"], i, v))
        elif kind == 3 and bfs:
            fld = r.pick(bfs)
            width = fld["bf"]
            v = self.pick_int_local()
            if SCALAR_SIGNED[fld["scalar"]]:
                mask = (1 << max(1, width - 1)) - 1
                self.emit(ind, "%s.%s = (%s)((int32_t)%s.%s ^ (int32_t)"
                          "((uint32_t)%s & 0x%xu));"
                          % (name, fld["name"], SCALAR_CTYPE[fld["scalar"]],
                             name, fld["name"], v, mask))
            else:
                mask = (1 << width) - 1
                if r.chance(50):
                    # compound assignment on an unsigned bit-field: the
                    # narrowing conversion is modulo 2^width, hence defined.
                    self.emit(ind, "%s.%s %s (%s)((uint32_t)%s & 0x%xu);"
                              % (name, fld["name"],
                                 r.pick(["+=", "-=", "^=", "|=", "&="]),
                                 SCALAR_CTYPE[fld["scalar"]], v, mask))
                else:
                    self.emit(ind, "%s.%s = (%s)((uint32_t)%s.%s ^ "
                              "((uint32_t)%s & 0x%xu));"
                              % (name, fld["name"],
                                 SCALAR_CTYPE[fld["scalar"]],
                                 name, fld["name"], v, mask))
        elif plain:
            fld = r.pick(plain)
            tag = fld["scalar"]
            bits = SCALAR_BITS[tag]
            v = self.pick_int_local()
            if SCALAR_SIGNED[tag]:
                # XOR with a mask below the sign bit keeps the value in range
                # (the sign extension above it is untouched) -> no overflow.
                self.emit(ind, "%s.%s = (%s)((int%d_t)%s.%s ^ (int%d_t)"
                          "((uint32_t)%s & 0xFFFFu));"
                          % (name, fld["name"], SCALAR_CTYPE[tag], bits, name,
                             fld["name"], bits, v))
            else:
                self.emit(ind, "%s.%s = (%s)((uint%d_t)%s.%s + ((uint32_t)%s "
                          "& 63u));"
                          % (name, fld["name"], SCALAR_CTYPE[tag], bits, name,
                             fld["name"], v))

    def stmt_array(self, ind: int) -> None:
        r = self.r
        if not self.arrays and not self.ptrs:
            return
        v = self.pick_int_local()
        idx = r.pick(["(seed & 3u)", "((seed >> 2) & 3u)",
                      "((uint32_t)%s & 3u)" % v])
        n = self.gen_int("u32", 1 + self.r.rnd(2))
        forms = []
        if self.arrays:
            forms += ["a", "b", "c"]
        if self.ptrs:
            forms += ["d", "e"]
        if not forms:
            return
        form = r.pick(forms)
        if form == "a":
            self.emit(ind, "%s[%s] = (%s);"
                      % (r.pick(self.arrays), idx, n.code))
        elif form == "b":
            self.emit(ind, "(%s)[%s] = (%s);"
                      % (idx, r.pick(self.arrays), n.code))
        elif form == "c":
            self.emit(ind, "*((%s) + (%s)) = (%s);"
                      % (r.pick(self.arrays), idx, n.code))
        elif form == "d":
            self.emit(ind, "%s[%s] = (%s);"
                      % (r.pick(self.ptrs), idx, n.code))
        else:
            self.emit(ind, "*((%s) + (%s)) = (%s);"
                      % (r.pick(self.ptrs), idx, n.code))

    def stmt_call(self, ind: int) -> None:
        r = self.r
        cands = [h for h in self.helpers if h.self_contained]
        cands += [h for h in self.helpers
                  if h.ret == "struct" and self.struct_name(h.struct_type)]
        cands += [h for h in self.helpers
                  if "ptr" in h.params and self.struct_name(h.struct_type)]
        if not cands:
            return
        h = r.pick(cands)
        if h.ret == "struct":
            sname = self.struct_name(h.struct_type)
            self.emit(ind, "%s = %s(%s, (uint32_t)seed);"
                      % (sname, h.name, sname))
            return
        args = []
        for p in h.params:
            v = self.pick_int_local()
            if p == "u32":
                args.append(r.pick(["(uint32_t)%s" % v, "(uint32_t)seed",
                                    "((uint32_t)%s ^ (uint32_t)seed)" % v]))
            elif p == "i32":
                args.append("(int32_t)((uint32_t)%s & 0x3FFu)" % v)
            elif p == "u64":
                args.append("(uint64_t)%s" % v)
            elif p == "i64":
                args.append("(int64_t)((uint64_t)%s & 0xFFFFFULL)" % v)
            elif p == "i16":
                args.append("(int16_t)((uint32_t)%s & 0x3FFu)" % v)
            elif p == "u16":
                args.append("(uint16_t)((uint32_t)%s & 0x3FFu)" % v)
            elif p == "dbl":
                args.append("(double)((int32_t)(seed & 0xFFu) - 128)")
            elif p == "ptr":
                args.append("&%s" % self.struct_name(h.struct_type))
            else:
                args.append("(float)((int32_t)(seed & 0x7Fu) - 64)")
        call = "%s(%s)" % (h.name, ", ".join(args))
        if h.ret in ("i32", "u32", "i64", "u64"):
            targets = self.int_locals({h.ret})
            if not targets:
                self.emit(ind, "(void)%s;" % call)
                return
            loc = r.pick(targets)
            tgt = loc["name"]
            if h.ret == "i32":
                self.emit(ind, "%s = (int32_t)(%s & 0xFFFF);" % (tgt, call))
                loc["bound"] = 0xFFFF
            elif h.ret == "u32":
                self.emit(ind, "%s = (uint32_t)(%s);" % (tgt, call))
                loc["bound"] = 0xFFFFFFFF
            elif h.ret == "i64":
                self.emit(ind, "%s = (int64_t)((uint64_t)%s & "
                          "0xFFFFFFFFULL);" % (tgt, call))
                loc["bound"] = 0xFFFFFFFF
            else:
                self.emit(ind, "%s = (uint64_t)(%s);" % (tgt, call))
                loc["bound"] = 0xFFFFFFFFFFFFFFFF
        elif h.ret in ("dbl", "flt"):
            fpl = [l for l in self.fp if l["tag"] == h.ret]
            if fpl:
                pre = "s_d" if h.ret == "dbl" else "s_f"
                self.emit(ind, "%s = %sadd(%s, (%s)%s);"
                          % (fpl[0]["name"], pre, fpl[0]["name"],
                             "double" if h.ret == "dbl" else "float", call))
                fpl[0]["mag"] = (1 << 17) if h.ret == "dbl" else (1 << 14)

    def stmt_bitint(self, ind: int) -> None:
        r = self.r
        if not self.bitints:
            return
        name, kind, bits = r.pick(self.bitints)
        if kind == "s":
            c = r.rnd(201) - 100
            self.emit(ind, "%s = %s + (_BitInt(%d))(%d);"
                      % (name, name, bits, c))
        else:
            k = r.rnd(6)
            if k == 0:
                self.emit(ind, "%s = %s + (unsigned _BitInt(%d))(%du);"
                          % (name, name, bits, r.rnd(256)))
            elif k == 1:
                self.emit(ind, "%s = %s * (unsigned _BitInt(%d))(%du);"
                          % (name, name, bits, r.rnd(5)))
            elif k == 2:
                self.emit(ind, "%s = %s ^ (%s >> %d);"
                          % (name, name, name, 1 + r.rnd(bits - 1)))
            elif k == 3:
                # shift across the 64-bit lane boundary (count < width)
                self.emit(ind, "%s = %s << %d;" % (name, name, bits - 1))
            elif k == 4:
                self.emit(ind, "%s = %s >> %d;" % (name, name, bits - 1))
            else:
                self.emit(ind, "%s = %s + ((unsigned _BitInt(%d))(seed & "
                          "0xFFu) << %d);"
                          % (name, name, bits, r.rnd(bits)))

    def stmt_comma(self, ind: int) -> None:
        r = self.r
        cands = self.int_locals({"i32", "u32", "i64", "u64"})
        if len(cands) < 1:
            return
        loc = r.pick(cands)
        tag, name = loc["tag"], loc["name"]
        e1 = self.gen_int(tag, 1 + r.rnd(2))
        e2 = self.gen_int(tag, 1 + r.rnd(2))
        e3 = self.gen_int(tag, 1 + r.rnd(2))
        if tag in ("i32", "i64"):
            self.emit(ind, "%s = ((%s = (int%d_t)(%s)), (%s += "
                      "(int%d_t)(%s)), (%s));"
                      % (name, name, SCALAR_BITS[tag], e1.code, name,
                         SCALAR_BITS[tag], e2.code, e3.code))
        else:
            self.emit(ind, "%s = ((%s = (uint%d_t)(%s)), (%s ^= "
                      "(uint%d_t)(%s)), (%s));"
                      % (name, name, SCALAR_BITS[tag], e1.code, name,
                         SCALAR_BITS[tag], e2.code, e3.code))
        loc["bound"] = min(loc["bound"] + e2.mag + e3.mag,
                           INT_OPTS[tag]["cap"])

    def stmt_if(self, ind: int, depth: int) -> None:
        r = self.r
        cond = self.gen_bool(2)
        unsigned = [l for l in self.locals if l["tag"] in ("u32", "u64")]
        if unsigned and r.chance(35):
            v = r.pick(unsigned)["name"]
            op = r.pick(["&&", "||"])
            cmp = r.pick(["<", ">="])
            self.emit(ind, "if ((((uint32_t)%s++ %s 3u) %s (%s))) {"
                      % (v, cmp, op, cond))
        else:
            self.emit(ind, "if (%s) {" % cond)
        self.sub_stmt(ind + 1, depth - 1)
        if r.chance(55):
            # A non-empty else body; an empty one would only waste code bytes.
            saved = len(self.lines)
            self.sub_stmt(ind + 1, depth - 1)
            body = self.lines[saved:]
            del self.lines[saved:]
            self.emit(ind, "} else {")
            self.lines.extend(body)
        self.emit(ind, "}")

    def stmt_loop(self, ind: int, depth: int) -> None:
        r = self.r
        self.tmp += 1
        iv = "i%d" % self.tmp
        n = 2 + r.rnd(7)
        kind = r.rnd(3)
        self.emit(ind, "int32_t %s = 0;" % iv)
        if kind == 0:
            self.emit(ind, "for (%s = 0; %s < %d; %s++) {" % (iv, iv, n, iv))
        elif kind == 1:
            self.emit(ind, "while (%s < %d) {" % (iv, n))
        else:
            self.emit(ind, "do {")

        if kind == 0 and r.chance(30):
            self.emit(ind + 1, "if ((%s & 1) == 1)" % iv)
            self.emit(ind + 2, "continue;")
        if r.chance(30):
            stop = 1 + r.rnd(max(1, n - 1))
            self.emit(ind + 1, "if (%s == %d)" % (iv, stop))
            self.emit(ind + 2, "break;")

        self.sub_stmt(ind + 1, depth - 1)
        if kind == 2:
            self.emit(ind + 1, "%s++;" % iv)
            self.emit(ind, "} while (%s < %d);" % (iv, n))
        elif kind == 1:
            self.emit(ind + 1, "%s++;" % iv)
            self.emit(ind, "}")
        else:
            self.emit(ind, "}")

    def stmt_switch(self, ind: int, depth: int) -> None:
        r = self.r
        v = self.pick_int_local()
        self.emit(ind, "switch ((int32_t)((uint32_t)%s & 7u)) {" % v)
        for cs in sorted(set(r.rnd(8) for _ in range(3))):
            self.emit(ind, "case %d:" % cs)
            self.sub_stmt(ind + 1, depth - 1)
            if r.chance(60):
                self.emit(ind + 1, "break;")
        self.emit(ind, "default:")
        self.sub_stmt(ind + 1, depth - 1)
        self.emit(ind + 1, "break;")
        self.emit(ind, "}")

    def stmt_control(self, ind: int) -> None:
        r = self.r
        k = r.rnd(5)
        if k == 0:
            self.stmt_if(ind, 1 + r.rnd(2))
        elif k <= 2:
            self.stmt_loop(ind, 1 + r.rnd(2))
        elif k == 3:
            self.stmt_switch(ind, 1)
        else:
            self.stmt_if(ind, 1)

    def stmt_local(self, ind: int) -> None:
        r = self.r
        opts = ["assign", "assign", "compound"]
        if self.fp:
            opts += ["fp", "fp"]
        if self.structs:
            opts += ["struct"]
        if self.arrays or self.ptrs:
            opts += ["array", "array", "array"]
        if self.bitints:
            opts += ["bitint"]
        k = r.pick(opts)
        if k == "assign":
            self.stmt_assign(ind)
        elif k == "compound":
            self.stmt_compound(ind)
        elif k == "fp":
            self.stmt_fp(ind)
        elif k == "struct":
            self.stmt_struct(ind)
        elif k == "array":
            self.stmt_array(ind)
        else:
            self.stmt_bitint(ind)

    def stmt_deep(self, ind: int) -> None:
        """One deliberately deep nested expression tree (depth 3-5)."""
        tag = self.r.pick(["i32", "u32", "i64", "u64"])
        n = self.gen_int(tag, 3 + self.r.rnd(3))
        self.emit(ind, "(void)(%s);" % n.code)

    def stmt_null(self, ind: int) -> None:
        r = self.r
        k = r.rnd(12)
        if k <= 3:
            self.stmt_assign(ind)
        elif k <= 5:
            self.stmt_compound(ind)
        elif k <= 6:
            self.stmt_call(ind)
        elif k <= 7:
            self.stmt_struct(ind)
        elif k <= 8:
            self.stmt_array(ind)
        elif k == 9:
            self.stmt_fp(ind)
        elif k == 10:
            self.stmt_comma(ind)
        else:
            self.stmt_deep(ind)

    def sub_stmt(self, ind: int, depth: int) -> None:
        r = self.r
        if depth <= 0:
            self.stmt_null(ind)
            return
        k = r.rnd(10)
        if k <= 2:
            self.stmt_if(ind, depth)
        elif k <= 4:
            self.stmt_loop(ind, depth)
        elif k == 5:
            self.stmt_switch(ind, depth)
        else:
            self.stmt_null(ind)


# ---------------------------------------------------------------------------
# Batch assembly
# ---------------------------------------------------------------------------

class Batch:
    def __init__(self, number: int, text: str, funcs: list[str],
                 count: int, groups: int):
        self.number = number
        self.text = text
        self.funcs = funcs
        self.count = count
        self.groups = groups


LOCAL_SPECS = [
    ("i8", "int8_t", "(int8_t)((int32_t)(seed % 127u) - 63)", 64),
    ("u8", "uint8_t", "(uint8_t)(seed & 255u)", 255),
    ("i16", "int16_t", "(int16_t)((int32_t)(seed % 1021u) - 510)", 512),
    ("u16", "uint16_t", "(uint16_t)(seed & 65535u)", 65535),
    ("i32", "int32_t", "(int32_t)((int32_t)(seed % 2001u) - 1000)", 1001),
    ("u32", "uint32_t", "(uint32_t)seed", 0xFFFFFFFF),
    ("i64", "int64_t", "(int64_t)((int64_t)(seed % 2001u) - 1000)", 1001),
    ("u64", "uint64_t", "(((uint64_t)seed << 7) ^ 0xA5A5A5A5ULL)",
     0xFFFFFFFFFFFFFFFF),
    ("bool", "bool", "((seed & 1u) != 0u)", 1),
    ("dbl", "double", "(double)((int32_t)(seed % 255u) - 127)", 128),
    ("flt", "float", "(float)((int32_t)(seed % 255u) - 127)", 128),
]


def gen_function(rng: Rng, idx: int, types: list[SType],
                 helpers: list[Helper]) -> str:
    g = FuncGen(rng, types, helpers)
    lines: list[str] = ["static uint64_t fuzz_%03d(uint32_t seed)" % idx, "{"]

    # ---- 4-6 randomly typed locals ----
    nscalar = LOCALS_BASE + rng.rnd(LOCALS_EXTRA)
    pool = list(LOCAL_SPECS)
    rng.shuffle(pool)
    chosen = pool[:nscalar]
    tags = {c[0] for c in chosen}
    if "dbl" not in tags and "flt" not in tags and rng.chance(65):
        want = "dbl" if rng.chance(60) else "flt"
        repl = rng.rnd(len(chosen))
        chosen[repl] = next(s for s in LOCAL_SPECS if s[0] == want)
        tags.add(want)
    for si, (tag, ctype, init, bound) in enumerate(chosen):
        name = "l%d" % si
        lines.append("    %s %s = %s;" % (ctype, name, init))
        g.add_local(name, tag, bound)

    # ---- ~50%: one local struct / union / array ----
    sth = [h for h in helpers if h.ret == "struct"]
    want = sth[0].struct_type if sth else None
    if rng.chance(50):
        pick = rng.rnd(3)
        if pick == 0:
            small = [t for t in types if t.kind == "struct" and t.name != "T3"]
            if want is not None and rng.chance(60):
                st = want
            else:
                st = rng.pick(small)
            lines.append("    %s ls0;" % st.name)
            g.structs.append({"name": "ls0", "st": st})
            emit_struct_init(lines, "ls0", st, rng)
        elif pick == 1:
            st = next(t for t in types if t.kind == "union")
            lines.append("    %s lu0;" % st.name)
            g.structs.append({"name": "lu0", "st": st})
            lines.append("    lu0.u = (uint32_t)seed ^ 0x5A5A5A5Au;")
        else:
            lines.append("    uint32_t la0[4] = { (uint32_t)seed, "
                         "(uint32_t)seed + 1u, 7u, 9u };")
            lines.append("    uint32_t *lp0 = la0;")
            g.arrays.append("la0")
            g.ptrs.append("lp0")

    # a struct-by-value helper needs a matching local: add one only rarely
    if want is not None and not any(s["st"] is want for s in g.structs) \
            and rng.chance(25):
        lines.append("    %s ls1;" % want.name)
        g.structs.append({"name": "ls1", "st": want})
        emit_struct_init(lines, "ls1", want, rng)

    # ---- ~15%: ISO C23 _BitInt locals ----
    if rng.chance(15):
        lines.append("    _BitInt(13) bi0 = (_BitInt(13))((int32_t)"
                     "(seed & 0x3FFu) - 512);")
        lines.append("    unsigned _BitInt(37) bu0 = "
                     "(unsigned _BitInt(37))(seed & 0x7FFFFFFFu);")
        lines.append("    unsigned _BitInt(65) bw0 = "
                     "(unsigned _BitInt(65))seed * 3uwb;")
        g.bitints = [("bi0", "s", 13), ("bu0", "u", 37), ("bw0", "u", 65)]

    # ---- planned top level statements: every function gets control flow, a
    # helper call and at least one mutation of its own locals ----
    nstmt = STMTS_BASE + rng.rnd(STMTS_EXTRA)
    plan = ["ctrl", "call"]
    while len(plan) < nstmt:
        plan.append(rng.pick(["local", "local", "local", "ctrl", "deep"]))
    rng.shuffle(plan)
    for kind in plan:
        if kind == "ctrl":
            g.stmt_control(1)
        elif kind == "call":
            g.stmt_call(1)
        elif kind == "local":
            g.stmt_local(1)
        elif kind == "deep":
            g.stmt_deep(1)
        else:
            g.stmt_comma(1)
    lines.extend(g.lines)

    # ---- final FNV-1a mix of every modified local ----
    w32: list[str] = []
    wide: list[str] = []
    fp: list[str] = []
    for loc in g.locals:
        tag, name = loc["tag"], loc["name"]
        if tag in ("dbl", "flt"):
            fp.append("fz_fp((double)%s)" % name)
        elif tag in ("i64", "u64"):
            wide.append("(fu64)(%s)" % name)
        else:
            w32.append("(uint32_t)(%s)" % name)
    for s in g.structs:
        for expr, is64 in hash_struct_values(s["name"], s["st"]):
            (wide if is64 else w32).append(expr)
    for arr in g.arrays:
        for k in range(4):
            w32.append("(uint32_t)%s[%d]" % (arr, k))
    for name, kind, bits in g.bitints:
        if kind == "s" and bits <= 32:
            w32.append("(uint32_t)(%s)" % name)
        else:
            wide.append("(fu64)(%s)" % name)

    lines.append("    fu64 h = 14695981039346656037ULL;")
    for i in range(0, len(w32), HASH_GROUP):
        chunk = w32[i:i + HASH_GROUP]
        parts = [chunk[0]]
        for k, v in enumerate(chunk[1:], 1):
            parts.append("(%s * %du)" % (v, [16777619, 2654435761, 1000003][
                (k - 1) % 3]))
        lines.append("    h = fz_mix(h, (fu64)(%s));" % " ^ ".join(parts))
    for v in wide:
        lines.append("    h = fz_mix(h, %s);" % v)
    for v in fp:
        lines.append("    h = fz_mix(h, %s);" % v)
    lines.append("    return h;")
    lines.append("}")
    return "\n".join(lines)


def emit_struct_init(lines: list[str], acc: str, st: SType, rng: Rng) -> None:
    if st.kind == "union":
        lines.append("    %s.u = (uint32_t)seed ^ 0x1234u;" % acc)
        return
    for m in st.members:
        path = "%s.%s" % (acc, m["name"])
        if m["arr"] is not None:
            for k in range(m["arr"]):
                lines.append("    %s[%d] = (uint8_t)((seed >> %d) & 255u);"
                             % (path, k, k * 2))
        elif m["bf"] is not None:
            base, width = m["scalar"], m["bf"]
            if SCALAR_SIGNED[base]:
                lim = 1 << max(1, width - 1)
                lines.append("    %s = (%s)((int32_t)(seed %% %du) - %d);"
                             % (path, SCALAR_CTYPE[base], lim, lim // 2))
            else:
                mask = (1 << width) - 1
                lines.append("    %s = (%s)((uint32_t)seed & 0x%xu);"
                             % (path, SCALAR_CTYPE[base], mask))
        elif isinstance(m["scalar"], SType):
            emit_struct_init(lines, path, m["scalar"], rng)
        else:
            tag = m["scalar"]
            bits = SCALAR_BITS[tag]
            half = 1 << (bits - 1)
            if SCALAR_SIGNED[tag]:
                lines.append("    %s = (%s)((int%d_t)((uint32_t)seed & 0x%xu)"
                             " - %d);" % (path, SCALAR_CTYPE[tag], bits,
                                          half - 1, half // 2))
            else:
                lines.append("    %s = (%s)((uint%d_t)seed & 0x%xu);"
                             % (path, SCALAR_CTYPE[tag], bits,
                                half * 2 - 1))


def hash_struct_values(acc: str, st: SType) -> list[tuple[str, bool]]:
    """Return [(expression, is_64bit)] for every member to fold into the hash."""
    out: list[tuple[str, bool]] = []
    if st.kind == "union":
        return [(acc + ".u", False)]
    for m in st.members:
        path = "%s.%s" % (acc, m["name"])
        if m["arr"] is not None:
            for k in range(m["arr"]):
                out.append(("%s[%d]" % (path, k), False))
        elif isinstance(m["scalar"], SType):
            out.extend(hash_struct_values(path, m["scalar"]))
        else:
            out.append((path, SCALAR_BITS[m["scalar"]] > 32))
    return out


def assemble_batch(batch_no: int, seed: int, funcs_per_batch: int,
                   indices: list[int] | None = None,
                   group_size: int = GROUP_SIZE) -> Batch:
    """Generate one complete translation unit (optionally a subset)."""
    trng = Rng(stream_seed(seed, batch_no, 0x7))
    types = gen_types(trng)
    helpers = gen_helpers(trng, types)

    if indices is None:
        indices = list(range(funcs_per_batch))
    count = len(indices)
    ngroups = max(1, (count + group_size - 1) // group_size)
    last = count - (ngroups - 1) * group_size

    funcs: list[str] = []
    for idx in indices:
        frng = Rng(stream_seed(seed, batch_no, 0x10000 + idx))
        funcs.append(gen_function(frng, idx, types, helpers))

    out: list[str] = [prelude(), ""]
    for t in types:
        out.append(t.decl())
        out.append("")
    for h in helpers:
        out.append(h.code)
        out.append("")
    out.extend(funcs)
    out.append("")
    out.append("static void fz_run(void)")
    out.append("{")
    out.append("    volatile uint32_t sd;")
    out.append("    fu64 h[%d];" % ngroups)
    out.append("    int32_t gi;")
    out.append("    for (gi = 0; gi < %d; gi++)" % ngroups)
    out.append("        h[gi] = 14695981039346656037ULL;")
    for pos, idx in enumerate(indices):
        grp = pos // group_size
        seed_val = (0x9E3779B9 + 0x9E3779B9 * idx) & 0xFFFFFFFF
        out.append("    sd = %uu;" % seed_val)
        out.append("    h[%d] = fz_mix(h[%d], fuzz_%03d(sd));"
                   % (grp, grp, idx))
    out.append("    for (gi = 0; gi < %d; gi++) {" % ngroups)
    out.append('        fz_str("FUZZ ");')
    out.append("        fz_dec(%du);" % batch_no)
    out.append("        fz_ch(' ');")
    out.append("        fz_dec((uint32_t)gi);")
    out.append("        fz_ch(' ');")
    out.append("        fz_dec((uint32_t)(gi + 1 == %d ? %d : %d));"
               % (ngroups, last, group_size))
    out.append('        fz_str(": ");')
    out.append("        fz_hex64(h[gi]);")
    out.append("        fz_ch('\\n');")
    out.append("    }")
    out.append('    fz_str("FDONE ");')
    out.append("    fz_dec(%du);" % batch_no)
    out.append("    fz_ch('\\n');")
    out.append("}")
    out.append("")
    out.append("int main(void)")
    out.append("{")
    out.append("    fz_run();")
    out.append("    return 0;")
    out.append("}")
    out.append("")

    return Batch(batch_no, "\n".join(out), funcs, count, ngroups)


# ---------------------------------------------------------------------------
# UMPZ packing (identical container to c/build_c.py)
# ---------------------------------------------------------------------------

def compress_umpz(src: Path) -> bytes:
    raw = src.read_bytes()
    comp = zlib.compressobj(level=9, wbits=-15)
    payload = comp.compress(raw) + comp.flush()
    return (b"UMPZ" + struct.pack("<III", len(raw), len(payload),
                                  zlib.adler32(raw) & 0xFFFFFFFF) + payload)


# ---------------------------------------------------------------------------
# Host Clang golden reference
# ---------------------------------------------------------------------------

def run(cmd: list[str], cwd: Path, timeout: float = 300.0
        ) -> subprocess.CompletedProcess:
    return subprocess.run(cmd, cwd=str(cwd), text=True, capture_output=True,
                          timeout=timeout)


def parse_lines(data: bytes) -> dict[tuple[int, int], tuple[int, str]]:
    found: dict[tuple[int, int], tuple[int, str]] = {}
    for raw_b, raw_g, raw_n, raw_h in LINE_RE.findall(data):
        key = (int(raw_b), int(raw_g))
        if key in found:
            raise FuzzFailure(f"duplicate FUZZ line {key}")
        found[key] = (int(raw_n), raw_h.decode())
    return found


def host_reference(td: Path, src: Path, ubsan: bool = False
                   ) -> tuple[dict[tuple[int, int], tuple[int, str]], bytes]:
    exe = td / (src.stem + ".host.exe")
    cmd = [str(CLANG), "-std=c23", "-O0", "-w", "-DFUZZ_HOST"]
    if ubsan:
        # UCRT64 ships no __ubsan_* runtime, so trap on the first UB instead.
        cmd += ["-fsanitize=undefined",
                "-fsanitize-undefined-trap-on-error"]
        # unsigned wraparound is defined and used on purpose
        cmd += ["-fno-sanitize=unsigned-integer-overflow,implicit-conversion"]
    cmd += [str(src), "-o", str(exe)]
    cp = run(cmd, td)
    if cp.returncode != 0:
        raise FuzzFailure(f"host Clang rejected {src.name}:\n"
                          f"{cp.stdout}{cp.stderr}")
    work = td / ("run_" + src.stem)
    work.mkdir(exist_ok=True)
    cp = run([str(exe)], work, timeout=300.0)
    if cp.returncode != 0:
        raise FuzzFailure(f"host reference for {src.name} exited "
                          f"{cp.returncode}:\n{cp.stdout}{cp.stderr}")
    raw = cp.stdout.encode("ascii", "replace")
    return parse_lines(raw), raw


def minicc_build(td: Path, src: Path, out: Path) -> int:
    cp = run([str(HOST_EXE), "-o", str(out), str(src)], td)
    if cp.returncode != 0:
        raise FuzzFailure(f"MiniCC rejected {src.name} (rc={cp.returncode}):\n"
                          f"{cp.stdout}{cp.stderr}")
    if not out.exists() or out.stat().st_size < 32:
        raise FuzzFailure(f"MiniCC produced no image for {src.name}")
    head = out.read_bytes()[:4]
    if head != b"UMP1":
        raise FuzzFailure(f"{out.name} is not a UMP1 image: {head!r}")
    return out.stat().st_size


# ---------------------------------------------------------------------------
# Guest batching (private floppy copies, dynamic monitor ports only)
# ---------------------------------------------------------------------------

def prepare_base(td: Path) -> Path:
    """Private temp floppy copy with BIG512.BIN dropped (frees ~300 KiB)."""
    files = read_minifs(IMAGE)
    files.pop("BIG512.BIN", None)
    fs = build_minifs(files)
    data = bytearray(IMAGE.read_bytes())
    data[FS_OFFSET:FS_OFFSET + FS_MAX_BYTES] = bytes(FS_MAX_BYTES)
    data[FS_OFFSET:FS_OFFSET + len(fs)] = fs
    if len(data) != FLOPPY_SIZE:
        raise FuzzFailure("private base floppy changed size")
    out = td / "MiniOS-fuzz-base.img"
    out.write_bytes(data)
    return out


def guest_run(td: Path, base_image: Path,
              entries: list[tuple[int, str, bytes]]) -> dict[int, bytes]:
    """Boot MiniOS once per packed group; return batch -> serial output."""
    if not IMAGE.exists():
        raise FuzzFailure(f"missing {IMAGE}")
    if IMAGE.stat().st_size != FLOPPY_SIZE:
        raise FuzzFailure("MiniOS-C.img has an unexpected size")

    groups: list[list[tuple[int, str, bytes]]] = []
    # Best-fit-decreasing: bins of at most FS_BUDGET bytes / MAX_PER_BOOT
    # entries.  Batch sizes vary by ~20%, so first-fit-decreasing packs the
    # 25 batches into the minimum number of 1.44 MB boots.
    for entry in sorted(entries, key=lambda e: -len(e[2])):
        size = len(entry[2])
        best = None
        for grp in groups:
            if len(grp) >= MAX_PER_BOOT:
                continue
            used = sum(len(e[2]) for e in grp)
            if used + size <= FS_BUDGET:
                if best is None or used > sum(len(e[2]) for e in best):
                    best = grp
        if best is None:
            groups.append([entry])
        else:
            best.append(entry)

    log = td / "fuzz-serial.log"
    results: dict[int, bytes] = {}
    total = len(groups)
    for bi, group in enumerate(groups):
        tmp_files: list[Path] = []
        additions: list[tuple[str, Path]] = []
        for num, name, payload in group:
            p = td / ("Z%02d.BIN" % num)
            p.write_bytes(payload)
            tmp_files.append(p)
            additions.append((name, p))
        image = inject(base_image, additions, td)
        print(f"[fuzz] boot {bi + 1}/{total}: {len(group)} batches "
              f"({sum(len(e[2]) for e in group) // 1024} KiB packed)")
        try:
            with GuestSession(image, log, readonly=True,
                              boot_wait=BOOT_WAIT) as session:
                for num, name, _payload in group:
                    offset = log_size(log)
                    session.hmp.type(f"exec {name}\n")
                    deadline = time.time() + 180.0
                    while time.time() < deadline:
                        chunk = log_bytes(log)[offset:]
                        if re.search(rb"FDONE %d\n" % num, chunk):
                            break
                        time.sleep(0.1)
                    else:
                        tail = log_bytes(log)[-1500:].decode(
                            "ascii", "replace")
                        raise FuzzFailure(
                            f"batch {num} did not finish (missing FDONE); "
                            f"serial tail:\n{tail}")
                    results[num] = log_bytes(log)[offset:]
                    time.sleep(0.35)
                session.hmp.cmd("quit")
        finally:
            try:
                image.unlink()
            except OSError:
                pass
            for p in tmp_files:
                try:
                    p.unlink()
                except OSError:
                    pass
    return results


# ---------------------------------------------------------------------------
# Isolation / bisect helpers
# ---------------------------------------------------------------------------

def isolate(td: Path, func_id: int, seed: int, funcs_per_batch: int,
            ubsan: bool) -> int:
    batch_no = func_id // funcs_per_batch + 1
    idx = func_id % funcs_per_batch
    batch = assemble_batch(batch_no, seed, funcs_per_batch, indices=[idx])
    src = td / ("ISO_%05d.c" % func_id)
    src.write_text(batch.text, encoding="ascii")
    print(f"[fuzz] isolate function id {func_id} "
          f"(batch {batch_no}, index {idx}) -> {src}")
    print("----- generated function -----")
    print(batch.funcs[0])
    print("------------------------------")

    host, _raw = host_reference(td, src, ubsan=ubsan)
    img = td / ("ISO_%05d.BIN" % func_id)
    minicc_build(td, src, img)
    packed = compress_umpz(img)
    guest = guest_run(td, prepare_base(td), [(batch_no, "ISO.BIN", packed)])
    gline = parse_lines(guest.get(batch_no, b""))
    hkey = (batch_no, 0)
    if hkey not in host or hkey not in gline:
        raise FuzzFailure(f"isolate produced no FUZZ line: "
                          f"host={host} guest={gline}")
    ok = host[hkey] == gline[hkey]
    print(f"[fuzz] clang = {host[hkey][1]}")
    print(f"[fuzz] minicc= {gline[hkey][1]}")
    print("[fuzz] ISOLATE " + ("MATCH" if ok else "MISMATCH"))
    return 0 if ok else 1


def bisect_group(td: Path, batch_no: int, group: int, seed: int,
                 funcs_per_batch: int,
                 host_group: dict[tuple[int, int], tuple[int, str]],
                 guest_group: dict[tuple[int, int], tuple[int, str]]
                 ) -> list[int]:
    """Re-run the 40 candidates with one group each to find failing ids."""
    lo = group * GROUP_SIZE
    hi = min(lo + GROUP_SIZE, funcs_per_batch)
    indices = list(range(lo, hi))
    if not indices:
        return []
    sub = assemble_batch(batch_no, seed, funcs_per_batch, indices=indices,
                         group_size=1)
    src = td / ("BIS_%02d_%03d.c" % (batch_no, group))
    src.write_text(sub.text, encoding="ascii")
    host, _ = host_reference(td, src)
    img = td / ("BIS_%02d_%03d.BIN" % (batch_no, group))
    minicc_build(td, src, img)
    packed = compress_umpz(img)
    guest = guest_run(td, prepare_base(td),
                      [(batch_no, "BIS.BIN", packed)])
    g = parse_lines(guest.get(batch_no, b""))
    bad: list[int] = []
    for pos, idx in enumerate(indices):
        key = (batch_no, pos)
        if key not in g or host.get(key) != g.get(key):
            bad.append((batch_no - 1) * funcs_per_batch + idx)
    return bad


# ---------------------------------------------------------------------------
# Main driver
# ---------------------------------------------------------------------------

def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--seed", type=int, default=DEFAULT_SEED)
    ap.add_argument("--batches", type=int, default=DEFAULT_BATCHES)
    ap.add_argument("--funcs-per-batch", type=int, default=DEFAULT_FUNCS)
    ap.add_argument("--only", default="",
                    help="comma separated batch numbers, e.g. 1,3")
    ap.add_argument("--skip-guest", action="store_true",
                    help="only build + run the host Clang oracle")
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--verbose", action="store_true")
    ap.add_argument("--ubsan", action="store_true",
                    help="run the host oracle under -fsanitize=undefined")
    ap.add_argument("--isolate", type=int, default=-1,
                    help="dump and run one single function id")
    args = ap.parse_args()

    if args.funcs_per_batch < 1 or args.batches < 1:
        raise SystemExit("--batches and --funcs-per-batch must be positive")

    if not HOST_EXE.exists():
        print("[fuzz] minicc_host.exe missing; running --host build")
        subprocess.run([sys.executable, str(BUILD_SCRIPT), "--host"],
                       cwd=str(ROOT), check=True)

    td = Path(tempfile.mkdtemp(prefix="minicc-fuzz-"))
    failures: list[str] = []
    notes: list[str] = []
    stats: list[str] = []
    total_funcs = 0
    try:
        if args.isolate >= 0:
            return isolate(td, args.isolate, args.seed,
                           args.funcs_per_batch, args.ubsan)

        wanted = {int(x) for x in args.only.split(",") if x.strip()}
        batches = [b for b in range(1, args.batches + 1)
                   if not wanted or b in wanted]
        if not batches:
            raise SystemExit("no batches selected")
        total_funcs = len(batches) * args.funcs_per_batch

        host: dict[int, dict[tuple[int, int], tuple[int, str]]] = {}
        built: list[tuple[Batch, str, Path, int, Path]] = []
        for bno in batches:
            t0 = time.time()
            batch = assemble_batch(bno, args.seed, args.funcs_per_batch)
            src = td / ("FUZZ%02d.c" % bno)
            src.write_text(batch.text, encoding="ascii")
            print(f"[fuzz] batch {bno:02d}: {batch.count} functions, "
                  f"{len(batch.text) // 1024} KiB of C")
            host[bno] = host_reference(td, src, ubsan=args.ubsan)[0]
            if len(host[bno]) != batch.groups:
                failures.append(
                    f"batch {bno}: host printed {len(host[bno])} groups, "
                    f"generator says {batch.groups}")
            img = td / ("FUZZ%02d.BIN" % bno)
            size = minicc_build(td, src, img)
            if size > MAX_UMP1:
                failures.append(
                    f"batch {bno}: UMP1 is {size} bytes (> {MAX_UMP1}); "
                    f"the 944 KiB code window would be at risk")
            elif size > IDEAL_UMP1:
                notes.append(f"batch {bno}: UMP1 {size // 1024} KiB "
                             f"(above the {IDEAL_UMP1 // 1024} KiB ideal)")
            built.append((batch, "FZ%02d.BIN" % bno, img, size, src))
            if args.verbose:
                print(f"[fuzz]   clang={time.time() - t0:.2f}s "
                      f"ump1={size} bytes "
                      f"umpz={len(compress_umpz(img))} bytes")

        if args.skip_guest:
            print(f"[fuzz] host oracle: {total_funcs} functions, "
                  f"{len(batches)} batches, "
                  f"{sum(b.count for b, _n, _i, _s, _c in built)} functions "
                  f"compiled by MiniCC")
            return 0 if not failures else 1

        entries = [(b.number, name, compress_umpz(img))
                   for b, name, img, _size, _src in built]
        packed_total = sum(len(e[2]) for e in entries)
        per_boot = max(1, min(MAX_PER_BOOT,
                              FS_BUDGET // max(1, max(len(e[2])
                                                      for e in entries))))
        print(f"[fuzz] {len(entries)} UMPZ batches "
              f"({packed_total // 1024} KiB) -> ~"
              f"{max(1, (len(entries) + per_boot - 1) // per_boot)} boots")
        guest = guest_run(td, prepare_base(td), entries)

        for batch, _name, _img, size, _src in built:
            bno = batch.number
            h = host[bno]
            g = parse_lines(guest.get(bno, b""))
            missing = sorted(set(h) - set(g))
            extra = sorted(set(g) - set(h))
            bad = sorted(k for k in set(h) & set(g) if h[k] != g[k])
            if missing:
                failures.append(f"batch {bno}: missing groups {missing}")
            if extra:
                failures.append(f"batch {bno}: unexpected groups {extra}")
            for key in bad:
                failures.append(
                    f"batch {bno} group {key[1]}: clang={h[key][1]} "
                    f"minicc={g[key][1]}")
            stats.append(f"batch {bno:02d}: {batch.count} funcs, "
                         f"ump1={size // 1024} KiB, "
                         f"{len(h) - len(bad)}/{batch.groups} groups match")
            if args.verbose or bad:
                print("[fuzz] " + stats[-1])
            if bad:
                for key in bad:
                    ids = bisect_group(td, bno, key[1], args.seed,
                                       args.funcs_per_batch, h, g)
                    for fid in ids:
                        failures.append(
                            f"batch {bno}: failing function id {fid} "
                            f"(use --isolate {fid})")
    finally:
        if args.keep:
            print(f"[fuzz] kept temporary directory {td}")
        else:
            shutil.rmtree(td, ignore_errors=True)

    for n in notes:
        print("[fuzz] note: " + n)
    for s in stats:
        print("[fuzz] " + s)
    if failures:
        print("\n[fuzz] FAIL")
        for f in failures:
            print("  " + f)
        return 1
    print(f"\nFUZZ DIFF PASS: {total_funcs}/{total_funcs} RANDOM FUNCTIONS "
          f"MATCH CLANG -std=c23")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except FuzzFailure as exc:
        print(f"[fuzz] FAIL: {exc}", file=sys.stderr)
        raise SystemExit(1)
