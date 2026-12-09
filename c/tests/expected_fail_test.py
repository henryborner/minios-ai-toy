#!/usr/bin/env python3
"""MiniCC expected-fail gate (Phase 0 of the assignment refactor).

These are combinations that must be rejected *today* by the current compiler
(parser or codegen).  A successful compile is a regression.  Known-wrong but
currently accepted cases belong in ``c/tests/xfail.md`` and must not be added
here until the corresponding phase turns them into hard errors.

100% original MIT code.
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

CASES = [
    (
        "atomic_mul",
        "_Atomic int a = 1;\nvoid f(void) { a *= 2; }\n",
        "unsupported atomic compound assignment",
    ),
    (
        "atomic_div",
        "_Atomic int a = 1;\nvoid f(void) { a /= 2; }\n",
        "unsupported atomic compound assignment",
    ),
    (
        "atomic_mod",
        "_Atomic int a = 1;\nvoid f(void) { a %= 2; }\n",
        "unsupported atomic compound assignment",
    ),
    (
        "atomic_shl",
        "_Atomic int a = 1;\nvoid f(void) { a <<= 1; }\n",
        "unsupported atomic compound assignment",
    ),
    (
        "atomic_shr",
        "_Atomic int a = 1;\nvoid f(void) { a >>= 1; }\n",
        "unsupported atomic compound assignment",
    ),
    (
        "aggregate_add",
        "struct S { int x; };\n"
        "void f(struct S *a, struct S b) { *a += b; }\n",
        "invalid operands to compound assignment",
    ),
    (
        "pointer_mul",
        "void f(int *p) { p *= 2; }\n",
        "invalid pointer compound assignment",
    ),
    (
        "fp_mod",
        "void f(double d) { d %= 2.0; }\n",
        "compound assignment requires integer operands, not floating-point",
    ),
    (
        "atomic_complex",
        "_Atomic(double _Complex) az;\n"
        "void f(double _Complex z) { az = z; }\n",
        "unsupported atomic complex/wide assignment",
    ),
    (
        "atomic_wide",
        "_Atomic(_BitInt(65)) aw;\n"
        "void f(void) { aw = 1; }\n",
        "unsupported atomic complex/wide assignment",
    ),
    (
        "atomic_fp_add",
        "_Atomic float af = 1.0f;\n"
        "void f(void) { af += 1.0f; }\n",
        "unsupported atomic floating-point compound assignment",
    ),
    (
        # XF-ASSIGN-001: the bit-field contract only understands 32/64-bit
        # storage units; accepting a wider _BitInt silently copied the whole
        # object and ignored the bit position.
        "wide_bitfield",
        "struct S { _BitInt(65) b : 8; };\n"
        "struct S g;\n"
        "void f(void) { g.b = 3; }\n",
        "bit-field of _BitInt wider than 64 bits is not supported",
    ),
    (
        "atomic_bitint128",
        "_Atomic(_BitInt(128)) a;\n"
        "void f(void) { a = 1; }\n",
        "unsupported atomic complex/wide assignment",
    ),
]


def find_minicc() -> Path | None:
    for cand in (
        ROOT / "c" / "minicc" / "build" / "minicc_host.exe",
        ROOT / "c" / "minicc" / "build" / "minicc_host",
        ROOT / "build" / "minicc_host.exe",
        ROOT / "build" / "minicc_host",
    ):
        if cand.is_file():
            return cand
    return None


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="MiniCC expected-fail gate")
    ap.add_argument("--minicc", default=None)
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args(argv)

    minicc = Path(args.minicc) if args.minicc else find_minicc()
    if not minicc or not minicc.is_file():
        raise SystemExit("expected_fail: cannot find minicc_host; pass --minicc")

    failures = 0
    with tempfile.TemporaryDirectory(prefix="minicc-efail-") as td_raw:
        td = Path(td_raw)
        for name, src, want in CASES:
            cfile = td / (name + ".c")
            ofile = td / (name + ".o")
            cfile.write_text(src, encoding="ascii")
            proc = subprocess.run(
                [str(minicc), "-c", "-o", str(ofile), str(cfile)],
                cwd=str(td), text=True, stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
            )
            text = (proc.stdout or "") + (proc.stderr or "")
            if proc.returncode == 0:
                print("FAIL %-16s compiled successfully (expected rejection)" % name)
                failures += 1
            elif want not in text:
                print("FAIL %-16s wrong diagnostic\n  want: %s\n  got: %s"
                      % (name, want, text.strip()[-800:]))
                failures += 1
            else:
                print("ok   %-16s %s" % (name, want))
            if ofile.exists():
                print("FAIL %-16s produced output despite rejection" % name)
                failures += 1
    if failures:
        print("expected_fail: FAIL (%d)" % failures, file=sys.stderr)
        return 1
    print("expected_fail: PASS (%d cases)" % len(CASES))
    return 0


if __name__ == "__main__":
    sys.exit(main())
