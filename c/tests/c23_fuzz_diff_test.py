#!/usr/bin/env python3
"""MiniCC C23 grammar-combination randomized differential fuzzer.

100% original clean-room MIT Python.

A deterministic SplitMix64 stream emits `--batches` independent ISO C23
translation units, each holding `--funcs-per-batch` random functions
(default 10 x 250 = **2,500 independent UB-free random C23 functions**).
Every function is a fresh random combination of real C23 grammar:

  * `_BitInt(N)` widths 3, 7, 13, 19, 31, 33, 48, 65, 97, 128, 193, 256:
    unsigned modular arithmetic, guarded signed arithmetic, safe shifts,
    `wb`/`uwb` literals, binary literals, digit separators, casts between
    widths and to int32_t/uint64_t/bool/double, and `_BitInt` members in
    structs copied/passed/returned by value;
  * `float _Complex` / `double _Complex` built from exact dyadic rationals:
    +, -, *, unary -, conj/conjf, CMPLX/CMPLXF, creal/cimag, mixed real +
    complex, float<->double conversion, ternary selection, structs holding
    complex objects passed/returned by value, and exact division by
    power-of-two real / pure-imaginary / Gaussian divisors.  Only IEEE-754
    bit patterns are hashed (with -0.0 normalized to +0.0), so x87 (MiniOS)
    and SSE (x86-64 Linux) agree bit for bit;
  * `typeof`, `typeof_unqual` chains and `auto` inference over integers,
    qualifiers, pointers, `_BitInt`, complex and aggregates;
  * multi-branch `_Generic` over `_BitInt` widths, complex, `bool`,
    `nullptr_t`, int/unsigned/long long and `default`;
  * file/block `constexpr` scalars, `static_assert`, C23 empty initializer
    `{}`, `nullptr`, native `bool`, `[[maybe_unused]]`, `[[fallthrough]]`,
    labels before declarations / at the end of a compound statement, and
    C23 `(static const int[]){...}` / `&(static int){...}` compound literals;
  * `stdc_leading_zeros`, `stdc_trailing_zeros`, `stdc_count_ones`,
    `stdc_bit_width`, `stdc_bit_floor`, `stdc_has_single_bit`,
    `stdc_first_leading_one`, and `ckd_add`/`ckd_sub`/`ckd_mul` (both the
    overflow flag and the wrapped result are folded into the hash).

Each function is hashed independently into its group slot.  Groups hold 25
functions, so a mismatching group is pinpointed immediately; `--isolate
FUNC_ID` dumps and runs one single function against both compilers.

Golden oracle: ONE `wsl -d Ubuntu --exec sh -c` invocation stages all
sources through a tar stdin payload, compiles with
`gcc -std=c23 -O0 -w -D_ISOC23_SOURCE -DC23F_HOST` (plus
`-fsanitize=undefined -fno-sanitize-recover=all` under `--ubsan`), and runs
everything with `===C23F_BEGIN <id>===` / `===C23F_END <id>===` delimiters.

System under test: MiniCC host compiler -> UMP1 -> UMPZ (raw DEFLATE) ->
private temporary floppy -> QEMU MiniOS.  Unused CC.BIN/MPY.BIN/BIG512.BIN
are dropped from the private floppy and the MiniFS budget is recomputed
exactly (sector-rounded) for every boot, so the filesystem can never
overflow.  Only QEMU processes spawned by this script are ever reaped.

The generator is deliberately written so every emitted expression is
UB-free: unsigned `_BitInt` arithmetic is modular; signed `_BitInt`
operations are reset to provably bounded operands before each operation;
shifts are masked below the operand width (signed left shifts only on
non-negative bounded values); divisions/modulos always use a non-zero
divisor and avoid MIN/-1; complex and FP values are exact dyadic rationals;
and every floating <-> integer cast is range-clamped.
"""
from __future__ import annotations

import argparse
import io
import re
import secrets
import shutil
import struct
import subprocess
import sys
import tarfile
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

MASK64 = (1 << 64) - 1
DEFAULT_SEED = 20261128
DEFAULT_BATCHES = 10
DEFAULT_FUNCS = 250
GROUP_SIZE = 25

MAX_UMP1 = 850 * 1024        # requirement: keep every UMP1 below 850 KiB
BOOT_WAIT = 5.0
MAX_PER_BOOT = 12

WSL_DISTRO = "Ubuntu"
WSL_ROOT = "/tmp/minicc-c23f"
WSL_TIMEOUT = 900.0

BITINT_WIDTHS = (3, 7, 13, 19, 31, 33, 48, 65, 97, 128, 193, 256)

LINE_RE = re.compile(rb"(?m)^FUZZ (\d+) (\d+) (\d+): ([0-9a-f]{16})$")
BATCH_BEGIN = "===C23F_BEGIN "
BATCH_END = "===C23F_END "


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

    def getbits(self, bits: int) -> int:
        v = 0
        got = 0
        while got < bits:
            v |= self.next64() << got
            got += 64
        return v & ((1 << bits) - 1)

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


# ---------------------------------------------------------------------------
# C prelude: UB-free runtime shared by every generated translation unit
# ---------------------------------------------------------------------------

def prelude() -> str:
    return r"""/* MiniCC C23 randomized differential fuzzer - 100% original MIT code. */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
#include <stdbit.h>
#include <stdckdint.h>
#include <complex.h>

#ifdef C23F_HOST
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

/* Hash the exact IEEE-754 payload.  `+ 0.0` folds -0.0 into +0.0 so signed
 * zero differences from `+` / `-` edge cases never cause false positives. */
static fu64 fz_dbits(double d)
{
    uint64_t u = 0;
    double t = d + 0.0;
    memcpy(&u, &t, sizeof u);
    return (fu64)u;
}

static fu64 fz_fbits(float f)
{
    uint32_t u = 0;
    float t = f + 0.0f;
    memcpy(&u, &t, sizeof u);
    return (fu64)u;
}

/* Hash both components of one complex value in a single helper call; keeps
 * the generated call sites small enough for the 850 KiB UMP1 ceiling. */
static fu64 fz_zh(fu64 h, double _Complex z)
{
    h = fz_mix(h, fz_dbits(creal(z)));
    h = fz_mix(h, fz_dbits(cimag(z)));
    return h;
}

static fu64 fz_fh(fu64 h, float _Complex z)
{
    h = fz_mix(h, fz_fbits(crealf(z)));
    h = fz_mix(h, fz_fbits(cimagf(z)));
    return h;
}

/* Fold every 64-bit limb of a wide _BitInt into the hash.  Hash coverage of
 * bits 64..255 is essential: a low-limb-only hash would hide wide bugs. */
static fu64 fz_bh(fu64 h, unsigned _BitInt(256) v, unsigned int bits)
{
    unsigned int n = 0;
    while (n < bits) {
        h = fz_mix(h, (fu64)(unsigned long long)v);
        v = v >> 64;
        n += 64;
    }
    return h;
}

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


def _wb(v: int) -> str:
    return ("-%dwb" % abs(v)) if v < 0 else ("%dwb" % v)


def _signed_bound(width: int) -> int:
    if width <= 3:
        return 1
    return min((1 << (width - 2)) - 1, 1_000_000)


def _bin_literal(value: int, bits: int) -> str:
    s = format(value, "0%db" % bits)
    groups = [s[i:i + 4] for i in range(0, bits, 4)]
    return "0b" + "'".join(groups)


# ---------------------------------------------------------------------------
# Random function generator
# ---------------------------------------------------------------------------

class FuncGen:
    """Builds one independent `static fu64 fuzz_NNN(uint32_t sd)` function."""

    def __init__(self, rng: Rng, idx: int):
        self.r = rng
        self.idx = idx
        self.tag = "%03d" % idx
        self.file: list[str] = []
        self.lines: list[str] = []

    # -- small helpers -----------------------------------------------------
    def emit(self, text: str = "") -> None:
        self.lines.append("    " + text if text else "")

    def hash_u64(self, expr: str) -> None:
        self.emit("h = fz_mix(h, (fu64)(%s));" % expr)

    # -- category: signed/unsigned _BitInt --------------------------------
    def bitint_unsigned(self) -> None:
        W = self.r.pick(BITINT_WIDTHS)
        W2 = self.r.pick(tuple(x for x in BITINT_WIDTHS if x != W))
        self.emit("unsigned _BitInt(%d) u = 0x%Xuwb;"
                  % (W, self.r.getbits(W)))
        op = self.r.pick(("+", "-", "*", "/", "%", "&", "|", "^",
                          "~", "<<", ">>"))
        if op in ("+", "-", "*", "/", "%"):
            self.emit("u = u %s %duwb;" % (op, 1 + self.r.rnd(31)))
        elif op in ("&", "|", "^"):
            self.emit("u = u %s 0x%Xuwb;" % (op, self.r.getbits(min(W, 64))))
        elif op == "~":
            self.emit("u = ~u;")
        elif op == "<<":
            self.emit("u = u << (unsigned int)(sd %% %du);" % W)
        else:
            self.emit("u = u >> (unsigned int)(sd %% %du);" % W)
        if W > 64:
            self.emit("h = fz_bh(h, (unsigned _BitInt(256))u, %du);" % W)
        else:
            self.hash_u64("(unsigned long long)u")
        self.emit("unsigned _BitInt(%d) uc = (unsigned _BitInt(%d))u + 1uwb;"
                  % (W2, W2))
        self.hash_u64("(unsigned long long)uc")
        if self.r.chance(50):
            bv = self.r.getbits(16)
            self.emit("unsigned _BitInt(16) ul = %suwb;"
                      % _bin_literal(bv, 16))
        else:
            dv = 1_000_000 + self.r.rnd(9_000_000)
            self.emit("unsigned _BitInt(24) ul = %suwb;"
                      % format(dv, ",").replace(",", "'"))
        self.hash_u64("(unsigned long long)ul")
        self.emit("h = fz_mix(h, (fu64)(u < ul));")

    def bitint_signed(self) -> None:
        W = self.r.pick(BITINT_WIDTHS)
        B = _signed_bound(W)
        s0 = self.r.rnd(2 * B + 1) - B
        t0 = self.r.rnd(2 * B + 1) - B
        self.emit("_BitInt(%d) s = %s;" % (W, _wb(s0)))
        self.emit("_BitInt(%d) t = %s;" % (W, _wb(t0)))
        self.emit("h = fz_mix(h, (fu64)(long long)s ^ "
                  "((fu64)(long long)t << 32));")
        variant = self.r.rnd(6)
        if variant == 0:
            self.emit("s = s + t;")
        elif variant == 1:
            self.emit("s = s - t;")
        elif variant == 2:
            self.emit("s = s * %dwb;" % (2 if W > 3 else 1))
        elif variant == 3:
            self.emit("t = (t == 0wb) ? 1wb : t;")
            self.emit("s = s / t;")
        elif variant == 4:
            self.emit("t = (t == 0wb) ? 1wb : t;")
            self.emit("s = s % t;")
        else:
            self.emit("s = s ^ t;")
        if W > 64:
            self.emit("h = fz_bh(h, (unsigned _BitInt(256))"
                      "((unsigned _BitInt(%d))s), %du);" % (W, W))
        else:
            self.hash_u64("(long long)s")
        self.emit("_BitInt(%d) p = 1wb;" % W)
        self.emit("p = p << (unsigned int)(sd %% %du);" % (W - 1))
        self.hash_u64("(long long)p")
        self.emit("h = fz_mix(h, fz_dbits((double)(int32_t)s) ^ "
                  "(fu64)(bool)s);")

    def bitint_struct(self) -> None:
        Wa = self.r.pick(BITINT_WIDTHS)
        Wb = self.r.pick(BITINT_WIDTHS)
        B = _signed_bound(Wb)
        tag = "B" + self.tag
        self.file.append(
            "struct S%s {\n"
            "    unsigned _BitInt(%d) a;\n"
            "    _BitInt(%d) b;\n"
            "    int t;\n"
            "};" % (tag, Wa, Wb))
        self.file.append(
            "static struct S%s mk_%s(unsigned _BitInt(%d) a, int v)\n"
            "{\n"
            "    struct S%s q = {};\n"
            "    q.a = a;\n"
            "    q.b = (_BitInt(%d))(v %% %d);\n"
            "    q.t = v;\n"
            "    return q;\n"
            "}" % (tag, tag, Wa, tag, Wb, B + 1))
        self.file.append(
            "static unsigned _BitInt(%d) geta_%s(struct S%s q)\n"
            "{\n"
            "    return q.a + 1uwb;\n"
            "}" % (Wa, tag, tag))
        self.emit("struct S%s q = mk_%s((unsigned _BitInt(%d))sd, "
                  "(int)(sd & 0xFFu));" % (tag, tag, Wa))
        self.emit("struct S%s q2 = q;" % tag)
        self.emit("unsigned _BitInt(%d) ga = geta_%s(q2);" % (Wa, tag))
        if Wa > 64:
            self.emit("h = fz_bh(h, (unsigned _BitInt(256))ga, %du);" % Wa)
            self.emit("h = fz_mix(h, ((fu64)(long long)q2.b << 32) ^ "
                      "(fu64)(uint32_t)q2.t);")
        else:
            self.emit("h = fz_mix(h, (fu64)(unsigned long long)ga ^ "
                      "((fu64)(long long)q2.b << 32) ^ "
                      "(fu64)(uint32_t)q2.t);")

    # -- category: _Complex -----------------------------------------------
    def _frac(self) -> int:
        return self.r.rnd(31) - 15

    def _cfmt(self, v: int) -> str:
        return "%d.0 / 16.0" % v

    def complex_double(self) -> None:
        a, b, c, d = self._frac(), self._frac(), self._frac(), self._frac()
        self.emit("double _Complex z1 = CMPLX(%s, %s);"
                  % (self._cfmt(a), self._cfmt(b)))
        self.emit("double _Complex z2 = CMPLX(%s, %s);"
                  % (self._cfmt(c), self._cfmt(d)))
        ops = ("z1 + z2", "z1 - z2", "z1 * z2", "-z1", "conj(z1)",
               "(%s) + z1" % self._cfmt(self._frac()),
               "(sd & 1u) ? z1 : z2",
               "z1 / CMPLX(2.0, 0.0)",
               "z2 / CMPLX(0.0, 4.0)",
               "z1 / CMPLX(2.0, 2.0)")
        first = self.r.pick(ops)
        self.emit("auto r1 = %s;" % first)
        self.emit("h = fz_zh(h, r1);")

    def complex_float(self) -> None:
        a, b, c, d = self._frac(), self._frac(), self._frac(), self._frac()
        self.emit("float _Complex f1 = CMPLXF(%d.0f / 16.0f, "
                  "%d.0f / 16.0f);" % (a, b))
        self.emit("float _Complex f2 = CMPLXF(%d.0f / 16.0f, "
                  "%d.0f / 16.0f);" % (c, d))
        op = self.r.pick((
            "f1 + f2", "f1 - f2", "f1 * f2", "-f1", "conjf(f1)",
            "f1 / CMPLXF(2.0f, 0.0f)",
            "f2 / CMPLXF(0.0f, 4.0f)",
            "f1 / CMPLXF(2.0f, 2.0f)"))
        self.emit("float _Complex fr = %s;" % op)
        self.emit("double _Complex fd = f1;")
        self.emit("float _Complex fe = (float _Complex)CMPLX(%s, %s);"
                  % (self._cfmt(self._frac()), self._cfmt(self._frac())))
        self.emit("h = fz_fh(h, fr);")
        self.emit("h = fz_zh(h, fd);")
        self.emit("h = fz_fh(h, fe);")

    def complex_struct(self) -> None:
        tag = "Z" + self.tag
        self.file.append(
            "struct %s {\n"
            "    int tag;\n"
            "    double _Complex z;\n"
            "};" % tag)
        self.file.append(
            "static struct %s mk_%s(int t, double _Complex z)\n"
            "{\n"
            "    struct %s q = {};\n"
            "    q.tag = t;\n"
            "    q.z = z;\n"
            "    return q;\n"
            "}" % (tag, tag, tag))
        self.file.append(
            "static double _Complex getz_%s(struct %s q)\n"
            "{\n"
            "    return q.z;\n"
            "}" % (tag, tag))
        self.emit("double _Complex zs1 = CMPLX(%s, %s);"
                  % (self._cfmt(self._frac()), self._cfmt(self._frac())))
        self.emit("struct %s zq = mk_%s((int)(sd & 7u), "
                  "zs1 * CMPLX(%s, %s));"
                  % (tag, tag, self._cfmt(self._frac()),
                     self._cfmt(self._frac())))
        self.emit("struct %s zq2 = zq;" % tag)
        self.emit("h = fz_zh(h, getz_%s(zq2));" % tag)
        self.emit("h = fz_mix(h, (fu64)(uint32_t)zq2.tag);")

    # -- category: typeof / auto / _Generic --------------------------------
    def typeof_auto(self) -> None:
        variant = self.r.rnd(3)
        if variant == 0:
            W = self.r.pick(BITINT_WIDTHS)
            self.emit("const int civ = (int)(sd & 63u);")
            self.emit("typeof_unqual(civ) tu = 5;")
            self.emit("tu = tu + 1;")
            self.emit("const int * const cp = &civ;")
            self.emit("typeof_unqual(cp) cp2 = &tu;")
            self.emit("auto av = tu + 2;")
            self.emit("const volatile unsigned _BitInt(%d) cw = 0x%Xuwb;"
                      % (W, self.r.getbits(W)))
            self.emit("typeof_unqual(cw) mw = cw;")
            self.emit("mw = mw + 1uwb;")
            self.emit("typeof(cw) cw2 = mw;")
            self.emit("h = fz_mix(h, (fu64)(unsigned int)tu + "
                      "((fu64)(unsigned int)*cp2 << 8) + "
                      "((fu64)(unsigned int)av << 16) + "
                      "(unsigned long long)mw + (unsigned long long)cw2);")
        elif variant == 1:
            self.emit("const volatile double _Complex ccz = CMPLX(%s, %s);"
                      % (self._cfmt(self._frac()), self._cfmt(self._frac())))
            self.emit("typeof_unqual(ccz) mz = ccz;")
            self.emit("mz = mz + CMPLX(%s, %s);"
                      % (self._cfmt(self._frac()), self._cfmt(self._frac())))
            self.emit("typeof(ccz) cz2 = mz;")
            self.emit("auto az = mz * CMPLX(%s, %s);"
                      % (self._cfmt(self._frac()), self._cfmt(self._frac())))
            self.emit("h = fz_zh(h, mz);")
            self.emit("h = fz_zh(h, cz2);")
            self.emit("h = fz_zh(h, az);")
        else:
            tag = "T" + self.tag
            self.file.append(
                "struct %s {\n"
                "    int a;\n"
                "    double _Complex z;\n"
                "};" % tag)
            self.emit("const struct %s ct = { 1, CMPLX(%s, %s) };"
                      % (tag, self._cfmt(self._frac()),
                         self._cfmt(self._frac())))
            self.emit("typeof_unqual(ct) mt = ct;")
            self.emit("mt.a = mt.a + 1;")
            self.emit("typeof(ct) ct2 = mt;")
            self.emit("auto az = mt.z;")
            self.emit("h = fz_mix(h, (fu64)(uint32_t)(mt.a + ct2.a));")
            self.emit("h = fz_zh(h, az);")

    def generic(self) -> None:
        W = self.r.pick(BITINT_WIDTHS)
        Ws = self.r.pick(BITINT_WIDTHS)
        self.emit("unsigned _BitInt(%d) gu = 1uwb;" % W)
        self.emit("_BitInt(%d) gsg = 1wb;" % Ws)
        self.emit("int g1 = _Generic(gu, unsigned _BitInt(%d): 11, "
                  "_BitInt(%d): 12, default: 13);" % (W, W))
        self.emit("int g2 = _Generic(gsg, _BitInt(%d): 21, "
                  "unsigned _BitInt(%d): 22, default: 23);" % (Ws, Ws))
        self.emit("int g3 = _Generic(CMPLX(0.0, 0.0), "
                  "double _Complex: 31, float _Complex: 32, default: 33);")
        self.emit("int g4 = _Generic(CMPLXF(0.0f, 0.0f), "
                  "float _Complex: 41, double _Complex: 42, default: 43);")
        self.emit("int g5 = _Generic(nullptr, nullptr_t: 51, default: 52);")
        self.emit("int g6 = _Generic(true, bool: 61, int: 62, default: 63);")
        self.emit("int g7 = _Generic((long long)0, long long: 71, "
                  "int: 72, default: 73);")
        self.emit("int g8 = _Generic((unsigned)0, unsigned: 81, "
                  "int: 82, default: 83);")
        self.emit("h = fz_mix(h, (fu64)(unsigned int)(g1 + g2 * 2u + "
                  "g3 * 4u + g4 * 8u + g5 * 16u + g6 * 32u + "
                  "g7 * 64u + g8 * 128u));")

    # -- category: constexpr / static_assert ------------------------------
    def constexpr_track(self) -> None:
        k = 1 + self.r.rnd(7)
        tag = "C" + self.tag
        self.file.append("constexpr int %s = %d;" % (tag, k))
        self.file.append('static_assert(%s == %d, "%s");' % (tag, k, tag))
        self.emit("constexpr int lk = %d;" % k)
        self.emit('static_assert(lk >= 1, "lk%s");' % self.tag)
        self.emit("unsigned char abuf[%d];" % k)
        self.emit("int zi = {};")
        self.emit("abuf[0] = (unsigned char)sd;")
        self.emit("abuf[%d] = 0xA5u;" % (k - 1))
        self.emit("h = fz_mix(h, (fu64)(unsigned int)(sizeof(abuf) + zi + "
                  "abuf[0] + abuf[%d] + %s));" % (k - 1, tag))

    # -- category: <stdbit.h> / <stdckdint.h> -----------------------------
    def stdbit_track(self) -> None:
        self.emit("uint32_t sv = (uint32_t)sd ^ 0x%08Xu;"
                  % self.r.getbits(32))
        self.emit("uint64_t wv = ((uint64_t)sd << 32) ^ 0x%016XULL;"
                  % self.r.getbits(64))
        self.emit("unsigned char c8 = (unsigned char)(sd & 0xFFu);")
        fams = [
            ("stdc_leading_zeros(sv)", 8),
            ("stdc_trailing_zeros(sv)", 8),
            ("stdc_count_ones(sv)", 8),
            ("stdc_bit_width(wv)", 8),
            ("stdc_bit_floor(wv)", 8),
            ("stdc_has_single_bit(sv)", 4),
            ("stdc_first_leading_one(wv)", 8),
            ("stdc_count_ones(c8)", 4),
        ]
        self.r.shuffle(fams)
        chosen = fams[:4]
        expr = " | ".join("((fu64)%s << %d)" % (f, sh)
                          for f, sh in chosen)
        self.emit("h = fz_mix(h, %s);" % expr)

    def ckdint_track(self) -> None:
        self.emit("int32_t a32 = (int32_t)((sd & 0xFFFFu) - 0x8000u);")
        self.emit("int32_t b32 = (int32_t)(((sd >> 8) & 0xFFFFu) - "
                  "0x8000u);")
        self.emit("int32_t r32 = 0;")
        self.emit("uint64_t r64 = 0;")
        self.emit("bool ov;")
        kinds = ["add", "sub", "mul"]
        self.r.shuffle(kinds)
        for kind in kinds[:2]:
            if kind == "add":
                self.emit("ov = ckd_add(&r32, a32, b32);")
                self.emit("h = fz_mix(h, (fu64)(uint32_t)r32 ^ "
                          "((fu64)ov << 32));")
            elif kind == "sub":
                self.emit("ov = ckd_sub(&r64, (uint64_t)sd << 32, "
                          "(uint64_t)sd + 1ULL);")
                self.emit("h = fz_mix(h, r64 ^ ((fu64)ov << 33));")
            else:
                self.emit("ov = ckd_mul(&r32, a32, b32);")
                self.emit("h = fz_mix(h, (fu64)(uint32_t)r32 ^ "
                          "((fu64)ov << 34));")

    # -- category: nullptr / bool / attributes / labels / {} --------------
    def misc_track(self) -> None:
        tag = self.tag
        self.emit("nullptr_t np = nullptr;")
        self.emit("bool bb = (np == nullptr);")
        self.emit("[[maybe_unused]] int mu = (int)(sd & 7u);")
        self.emit("int lv;")
        self.emit("goto L%s;" % tag)
        self.emit("L%s: int lv2 = (int)(sd & 15u);" % tag)
        self.emit("lv = lv2;")
        self.emit("switch ((int)(sd & 3u)) {")
        self.emit("case 0:")
        self.emit("    h = fz_mix(h, 0x11ULL);")
        self.emit("    [[fallthrough]];")
        self.emit("case 1:")
        self.emit("    h = fz_mix(h, 0x22ULL);")
        self.emit("    break;")
        self.emit("default:")
        self.emit("    h = fz_mix(h, 0x33ULL);")
        self.emit("    break;")
        self.emit("}")
        self.emit("h = fz_mix(h, (fu64)(unsigned int)(lv + mu + bb));")
        self.emit("{")
        self.emit("    if (bb)")
        self.emit("        goto end%s;" % tag)
        self.emit("    h = fz_mix(h, 0x44ULL);")
        self.emit("end%s:" % tag)
        self.emit("}")

    def compound_track(self) -> None:
        self.emit("const int *clit = (static const int[]){ 10, 20, 30 };")
        self.emit("h = fz_mix(h, (fu64)(unsigned int)clit[1]);")
        self.emit("int *cip = &(static int){ 77 };")
        self.emit("h = fz_mix(h, (fu64)(unsigned int)*cip);")

    # -- assemble ---------------------------------------------------------
    def build(self) -> None:
        self.emit("fu64 h = 14695981039346656037ULL;")
        self.emit("h = fz_mix(h, (fu64)sd);")
        used: set[str] = set()

        def use(name: str, method) -> None:
            used.add(name)
            method()

        roll = self.r.rnd(100)
        if roll < 50:
            use("bu", self.bitint_unsigned)
        elif roll < 85:
            use("bs", self.bitint_signed)
        else:
            use("bst", self.bitint_struct)

        roll = self.r.rnd(100)
        if roll < 45:
            use("cd", self.complex_double)
        elif roll < 80:
            use("cf", self.complex_float)
        else:
            use("cs", self.complex_struct)

        if self.r.chance(25):
            use("ta", self.typeof_auto)
        else:
            use("gen", self.generic)

        extra = {
            "bu": self.bitint_unsigned, "bs": self.bitint_signed,
            "bst": self.bitint_struct, "cd": self.complex_double,
            "cf": self.complex_float, "cs": self.complex_struct,
            "ce": self.constexpr_track, "sb": self.stdbit_track,
            "ck": self.ckdint_track, "misc": self.misc_track,
            "cl": self.compound_track,
        }
        names = sorted(set(extra) - used)
        self.r.shuffle(names)
        if names:
            use(names[0], extra[names[0]])
        names = sorted(set(extra) - used)
        self.r.shuffle(names)
        if names and self.r.chance(3):
            use(names[0], extra[names[0]])
        self.emit("return h;")

    def code(self) -> str:
        body = "\n".join(self.lines)
        return ("static fu64 fuzz_%s(uint32_t sd)\n"
                "{\n%s\n}" % (self.tag, body))


class Batch:
    def __init__(self, number: int, text: str, funcs: list[str],
                 globals_: list[str], count: int, groups: int):
        self.number = number
        self.text = text
        self.funcs = funcs
        self.globals = globals_
        self.count = count
        self.groups = groups


def assemble_batch(batch_no: int, seed: int, funcs_per_batch: int,
                   indices: list[int] | None = None,
                   group_size: int = GROUP_SIZE) -> Batch:
    """Generate one complete translation unit (optionally a subset)."""
    if indices is None:
        indices = list(range(funcs_per_batch))
    count = len(indices)
    ngroups = max(1, (count + group_size - 1) // group_size)
    last = count - (ngroups - 1) * group_size

    funcs: list[str] = []
    globals_: list[str] = []
    for idx in indices:
        frng = Rng(stream_seed(seed, batch_no, 0x23000 + idx))
        gen = FuncGen(frng, idx)
        gen.build()
        globals_.append("\n".join(gen.file))
        funcs.append(gen.code())

    out: list[str] = [prelude(), ""]
    for g in globals_:
        if g:
            out.append(g)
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

    return Batch(batch_no, "\n".join(out), funcs, globals_, count, ngroups)


# ---------------------------------------------------------------------------
# UMPZ packing (identical container to c/build_c.py)
# ---------------------------------------------------------------------------

def compress_umpz(src: Path) -> bytes:
    raw = src.read_bytes()
    comp = zlib.compressobj(level=9, wbits=-15)
    payload = comp.compress(raw) + comp.flush()
    return (b"UMPZ" + struct.pack("<III", len(raw), len(payload),
                                  zlib.adler32(raw) & 0xFFFFFFFF) + payload)


def parse_lines(data: bytes) -> dict[tuple[int, int], tuple[int, str]]:
    found: dict[tuple[int, int], tuple[int, str]] = {}
    for raw_b, raw_g, raw_n, raw_h in LINE_RE.findall(data):
        key = (int(raw_b), int(raw_g))
        if key in found:
            raise FuzzFailure(f"duplicate FUZZ line {key}")
        found[key] = (int(raw_n), raw_h.decode())
    return found


# ---------------------------------------------------------------------------
# WSL Ubuntu GCC 15.2.0 + GLIBC oracle
# ---------------------------------------------------------------------------

def _stderr_text(cp: subprocess.CompletedProcess) -> str:
    """Decode WSL's mixed UTF-16LE proxy notice + UTF-8 compiler stderr."""
    raw = cp.stderr or b""
    if not raw:
        return ""
    lines: list[str] = []
    for index, chunk in enumerate(raw.split(b"\n")):
        if index and chunk[:1] == b"\x00":
            chunk = chunk[1:]
        if b"\x00" in chunk:
            lines.append(chunk.decode("utf-16-le", "replace"))
        else:
            lines.append(chunk.decode("utf-8", "replace"))
    return "\n".join(lines).replace("\x00", "")


def _tar_bytes(files: dict[str, bytes]) -> bytes:
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w") as tar:
        for name, data in files.items():
            info = tarfile.TarInfo(name)
            info.size = len(data)
            info.mtime = 0
            info.mode = 0o644
            tar.addfile(info, io.BytesIO(data))
    return buf.getvalue()


def wsl_available() -> bool:
    exe = shutil.which("wsl")
    if not exe:
        return False
    try:
        cp = subprocess.run(
            ["wsl", "-d", WSL_DISTRO, "--exec", "gcc", "-dumpfullversion",
             "-dumpversion"],
            capture_output=True, timeout=120.0)
    except (OSError, subprocess.SubprocessError):
        return False
    return cp.returncode == 0


class WslOracle:
    """Stage, compile and run every batch in one single WSL invocation."""

    def __init__(self, ubsan: bool):
        self.dir = f"{WSL_ROOT}-{secrets.token_hex(6)}"
        self.ubsan = ubsan
        self.version = ""

    def _script(self, src_names: list[str]) -> str:
        lines = [
            f"d={self.dir}",
            "trap 'rm -rf \"$d\"' EXIT HUP INT TERM",
            'rm -rf "$d"',
            'mkdir -p "$d" || exit 90',
            'tar -x -C "$d" || exit 91',
            'cd "$d" || exit 92',
        ]
        for src_name in src_names:
            exe = src_name.rsplit(".", 1)[0] + ".wsl.exe"
            lines.append(f"echo '{BATCH_BEGIN}{src_name}==='")
            cmd = (f'gcc -std=c23 -O0 -w -D_ISOC23_SOURCE -DC23F_HOST '
                   f'-I"$d" {src_name} -o {exe}')
            if self.ubsan:
                cmd += (" -fsanitize=undefined -fno-sanitize-recover=all")
            cmd += " -lm"
            lines.append(cmd + " || exit 93")
            lines.append(f"./{exe} || exit 94")
            lines.append(f"echo '{BATCH_END}{src_name}==='")
        return "\n".join(lines) + "\n"

    def run(self, sources: dict[str, str]) -> tuple[dict[str, bytes], str]:
        payload = _tar_bytes({n: s.encode("ascii") for n, s in sources.items()})
        cp = subprocess.run(
            ["wsl", "-d", WSL_DISTRO, "--exec", "sh", "-c",
             self._script(list(sources))],
            input=payload, capture_output=True, timeout=WSL_TIMEOUT)
        err = _stderr_text(cp)
        sections, ended = _split_sections(cp.stdout)
        if cp.returncode != 0:
            raise FuzzFailure(
                "WSL gcc oracle failed (rc=%d):\n%s\nstdout tail:\n%s"
                % (cp.returncode, err,
                   cp.stdout[-4000:].decode("ascii", "replace")))
        missing = [n for n in sources if n not in ended]
        if missing:
            raise FuzzFailure(
                "WSL oracle did not finish %s\nstderr:\n%s\nstdout tail:\n%s"
                % (missing, err, cp.stdout[-4000:].decode("ascii", "replace")))
        return sections, err


def _split_sections(out: bytes) -> tuple[dict[str, bytes], set[str]]:
    sections: dict[str, bytes] = {}
    ended: set[str] = set()
    current: str | None = None
    acc = bytearray()
    begin = BATCH_BEGIN.encode()
    end = BATCH_END.encode()
    for line in out.splitlines(keepends=True):
        tag = line.strip()
        if tag.startswith(begin) and tag.endswith(b"==="):
            current = tag[len(begin):-3].decode("ascii", "replace")
            acc = bytearray()
        elif tag.startswith(end) and tag.endswith(b"==="):
            name = tag[len(end):-3].decode("ascii", "replace")
            sections[name] = bytes(acc)
            ended.add(name)
            current = None
        elif current is not None:
            acc.extend(line)
    return sections, ended


def host_reference(oracle: WslOracle, src_name: str, src_text: str,
                   td: Path) -> dict[tuple[int, int], tuple[int, str]]:
    sections, _err = oracle.run({src_name: src_text})
    return parse_lines(sections.get(src_name, b""))


# ---------------------------------------------------------------------------
# MiniCC host compiler + guest batching
# ---------------------------------------------------------------------------

def minicc_build(td: Path, src: Path, out: Path) -> int:
    cp = subprocess.run([str(HOST_EXE), *OPT_FLAGS, "-o", str(out), str(src)],
                        cwd=str(td), text=True, capture_output=True,
                        timeout=600.0)
    if cp.returncode != 0:
        raise FuzzFailure(
            f"MiniCC rejected {src.name} (rc={cp.returncode}):\n"
            f"{cp.stdout}{cp.stderr}")
    if not out.exists() or out.stat().st_size < 32:
        raise FuzzFailure(f"MiniCC produced no image for {src.name}")
    head = out.read_bytes()[:4]
    if head != b"UMP1":
        raise FuzzFailure(f"{out.name} is not a UMP1 image: {head!r}")
    size = out.stat().st_size
    if size > MAX_UMP1:
        raise FuzzFailure(
            f"{src.name}: UMP1 is {size} bytes (> {MAX_UMP1}); the 944 KiB "
            f"code window would be at risk")
    return size


def prepare_base(td: Path) -> tuple[Path, dict[str, bytes]]:
    """Private temp floppy with CC.BIN/MPY.BIN/BIG512.BIN dropped."""
    files = read_minifs(IMAGE)
    for name in ("CC.BIN", "CC.MEX", "MPY.BIN", "BIG512.BIN"):
        files.pop(name, None)
    fs = build_minifs(files)
    data = bytearray(IMAGE.read_bytes())
    data[FS_OFFSET:FS_OFFSET + FS_MAX_BYTES] = bytes(FS_MAX_BYTES)
    data[FS_OFFSET:FS_OFFSET + len(fs)] = fs
    if len(data) != FLOPPY_SIZE:
        raise FuzzFailure("private base floppy changed size")
    out = td / "MiniOS-c23f-base.img"
    out.write_bytes(data)
    return out, files


def _mini_fs_size(base_files: dict[str, bytes],
                  additions: list[tuple[str, bytes]]) -> int:
    merged = dict(base_files)
    for name, payload in additions:
        merged[name] = payload
    try:
        return len(build_minifs(merged))
    except AssertionError:
        return FS_MAX_BYTES + 1


def _pack_boots(entries: list[tuple[int, str, bytes]],
                base_files: dict[str, bytes]) -> list[list[tuple[int, str, bytes]]]:
    """Best-fit-decreasing into exact sector-rounded MiniFS capacity bins."""
    groups: list[list[tuple[int, str, bytes]]] = []
    for entry in sorted(entries, key=lambda e: -len(e[2])):
        best = None
        best_used = -1
        for grp in groups:
            if len(grp) >= MAX_PER_BOOT:
                continue
            cand = grp + [entry]
            if _mini_fs_size(base_files,
                             [(n, p) for _num, n, p in cand]) <= FS_MAX_BYTES:
                used = sum(len(e[2]) for e in grp)
                if used > best_used:
                    best_used = used
                    best = grp
        if best is None:
            if _mini_fs_size(base_files, [(entry[1], entry[2])]) > FS_MAX_BYTES:
                raise FuzzFailure(
                    f"batch {entry[0]}: UMPZ payload does not fit MiniFS")
            groups.append([entry])
        else:
            best.append(entry)
    return groups


def guest_run(td: Path, base_image: Path, base_files: dict[str, bytes],
              entries: list[tuple[int, str, bytes]]) -> dict[int, bytes]:
    """Boot MiniOS once per packed group; return batch -> serial output."""
    if not IMAGE.exists():
        raise FuzzFailure(f"missing {IMAGE}")
    if IMAGE.stat().st_size != FLOPPY_SIZE:
        raise FuzzFailure("MiniOS-C.img has an unexpected size")

    groups = _pack_boots(entries, base_files)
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
        log = td / ("c23f-serial-%02d.log" % bi)
        print(f"[c23f] boot {bi + 1}/{total}: {len(group)} batches "
              f"({sum(len(e[2]) for e in group) // 1024} KiB packed, "
              f"MiniFS {_mini_fs_size(base_files, [(n, p.read_bytes()) for n, p in additions]) // 1024} KiB)")
        try:
            with GuestSession(image, log, readonly=True,
                              boot_wait=BOOT_WAIT) as session:
                for num, name, _payload in group:
                    offset = log_size(log)
                    session.hmp.type(f"exec {name}\n")
                    deadline = time.time() + 300.0
                    while time.time() < deadline:
                        chunk = log_bytes(log)[offset:]
                        if re.search(rb"FDONE %d\n" % num, chunk):
                            break
                        time.sleep(0.1)
                    else:
                        tail = log_bytes(log)[-2500:].decode(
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
    batch = assemble_batch(batch_no, seed, funcs_per_batch, indices=[idx],
                           group_size=1)
    src = td / ("ISO_%05d.c" % func_id)
    src.write_text(batch.text, encoding="ascii")
    print(f"[c23f] isolate function id {func_id} "
          f"(batch {batch_no}, index {idx}) -> {src}")
    print("----- generated function -----")
    if batch.globals[0]:
        print(batch.globals[0])
    print(batch.funcs[0])
    print("------------------------------")

    oracle = WslOracle(ubsan)
    host = host_reference(oracle, src.name, batch.text, td)
    img = td / ("ISO_%05d.BIN" % func_id)
    minicc_build(td, src, img)
    packed = compress_umpz(img)
    base_image, base_files = prepare_base(td)
    guest = guest_run(td, base_image, base_files,
                      [(batch_no, "ISO.BIN", packed)])
    gline = parse_lines(guest.get(batch_no, b""))
    hkey = (batch_no, 0)
    if hkey not in host or hkey not in gline:
        raise FuzzFailure(f"isolate produced no FUZZ line: "
                          f"host={host} guest={gline}")
    ok = host[hkey] == gline[hkey]
    print(f"[c23f] gcc    = {host[hkey][1]}")
    print(f"[c23f] minicc = {gline[hkey][1]}")
    print("[c23f] ISOLATE " + ("MATCH" if ok else "MISMATCH"))
    return 0 if ok else 1


def bisect_group(td: Path, batch_no: int, group: int, seed: int,
                 funcs_per_batch: int, ubsan: bool) -> list[int]:
    """Re-run the 25 candidates with one group each to find failing ids."""
    lo = group * GROUP_SIZE
    hi = min(lo + GROUP_SIZE, funcs_per_batch)
    indices = list(range(lo, hi))
    if not indices:
        return []
    sub = assemble_batch(batch_no, seed, funcs_per_batch, indices=indices,
                         group_size=1)
    src = td / ("BIS_%02d_%03d.c" % (batch_no, group))
    src.write_text(sub.text, encoding="ascii")
    oracle = WslOracle(ubsan)
    host = host_reference(oracle, src.name, sub.text, td)
    img = td / ("BIS_%02d_%03d.BIN" % (batch_no, group))
    minicc_build(td, src, img)
    packed = compress_umpz(img)
    base_image, base_files = prepare_base(td)
    guest = guest_run(td, base_image, base_files,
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
    global OPT_FLAGS

    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--seed", type=int, default=DEFAULT_SEED)
    ap.add_argument("--batches", type=int, default=DEFAULT_BATCHES)
    ap.add_argument("--funcs-per-batch", type=int, default=DEFAULT_FUNCS)
    ap.add_argument("--only", default="",
                    help="comma separated batch numbers, e.g. 1,3")
    ap.add_argument("--skip-guest", action="store_true",
                    help="only build + run the WSL GCC oracle")
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--verbose", action="store_true")
    ap.add_argument("--ubsan", action="store_true",
                    help="run the WSL gcc oracle under UBSan "
                         "(trap on the first UB)")
    ap.add_argument("--isolate", type=int, default=-1,
                    help="dump and run one single function id")
    ap.add_argument("--opt", default="-O0", metavar="FLAG",
                    help="MiniCC optimisation flag, e.g. -O1 (default: -O0)")
    args = ap.parse_args(_opt_argv(sys.argv[1:]))
    OPT_FLAGS = [args.opt] if args.opt else []

    if args.funcs_per_batch < 1 or args.batches < 1:
        raise SystemExit("--batches and --funcs-per-batch must be positive")

    if not HOST_EXE.exists():
        print("[c23f] minicc_host.exe missing; running --host build")
        subprocess.run([sys.executable, str(BUILD_SCRIPT), "--host"],
                       cwd=str(ROOT), check=True)

    if not wsl_available():
        raise SystemExit(
            f"WSL distro {WSL_DISTRO!r} with gcc is required as the golden "
            f"oracle")

    td = Path(tempfile.mkdtemp(prefix="minicc-c23f-"))
    failures: list[str] = []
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

        oracle = WslOracle(args.ubsan)
        sources: dict[str, str] = {}
        prepared: dict[int, Batch] = {}
        for bno in batches:
            batch = assemble_batch(bno, args.seed, args.funcs_per_batch)
            src_name = "C23F%02d.c" % bno
            sources[src_name] = batch.text
            prepared[bno] = batch
            print(f"[c23f] batch {bno:02d}: {batch.count} functions, "
                  f"{len(batch.text) // 1024} KiB of C")

        t0 = time.time()
        sections, _err = oracle.run(sources)
        print(f"[c23f] WSL gcc -std=c23{' + UBSan' if args.ubsan else ''}: "
              f"{len(sources)} TUs in {time.time() - t0:.2f}s")
        host: dict[int, dict[tuple[int, int], tuple[int, str]]] = {}
        for bno in batches:
            src_name = "C23F%02d.c" % bno
            host[bno] = parse_lines(sections.get(src_name, b""))
            if len(host[bno]) != prepared[bno].groups:
                failures.append(
                    f"batch {bno}: host printed {len(host[bno])} groups, "
                    f"generator says {prepared[bno].groups}")

        built: list[tuple[Batch, str, Path, int]] = []
        for bno in batches:
            src = td / ("C23F%02d.c" % bno)
            src.write_text(prepared[bno].text, encoding="ascii")
            img = td / ("C23F%02d.BIN" % bno)
            t1 = time.time()
            size = minicc_build(td, src, img)
            built.append((prepared[bno], "FZ%02d.BIN" % bno, img, size))
            if args.verbose:
                print(f"[c23f]   minicc={time.time() - t1:.2f}s "
                      f"ump1={size} bytes umpz={len(compress_umpz(img))}")

        if args.skip_guest:
            print(f"[c23f] WSL oracle: {total_funcs} functions, "
                  f"{len(batches)} batches compiled by MiniCC")
            return 0 if not failures else 1

        entries = [(b.number, name, compress_umpz(img))
                   for b, name, img, _size in built]
        packed_total = sum(len(e[2]) for e in entries)
        base_image, base_files = prepare_base(td)
        groups = _pack_boots(entries, base_files)
        print(f"[c23f] {len(entries)} UMPZ batches "
              f"({packed_total // 1024} KiB) -> {len(groups)} boot(s)")
        guest = guest_run(td, base_image, base_files, entries)

        for batch, _name, _img, size in built:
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
                    f"batch {bno} group {key[1]}: gcc={h[key][1]} "
                    f"minicc={g[key][1]}")
            stats.append(f"batch {bno:02d}: {batch.count} funcs, "
                         f"ump1={size // 1024} KiB, "
                         f"{len(h) - len(bad)}/{batch.groups} groups match")
            if bad:
                print("[c23f] " + stats[-1])
            if bad:
                for key in bad:
                    ids = bisect_group(td, bno, key[1], args.seed,
                                       args.funcs_per_batch, args.ubsan)
                    for fid in ids:
                        failures.append(
                            f"batch {bno}: failing function id {fid} "
                            f"(use --isolate {fid})")
    finally:
        if args.keep:
            print(f"[c23f] kept temporary directory {td}")
        else:
            shutil.rmtree(td, ignore_errors=True)

    for s in stats:
        print("[c23f] " + s)
    if failures:
        print("\n[c23f] FAIL")
        for f in failures:
            print("  " + f)
        return 1
    print(f"\nC23 FUZZ DIFF PASS: {total_funcs}/{total_funcs} RANDOM C23 "
          f"FUNCTIONS MATCH WSL GCC 15.2.0 -std=c23")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except FuzzFailure as exc:
        print(f"[c23f] FAIL: {exc}", file=sys.stderr)
        raise SystemExit(1)
