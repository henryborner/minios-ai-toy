#!/usr/bin/env python3
"""MiniCC assignment/compound-assignment symmetry matrix.

Phase 0 of docs/minicc-assignment-refactor.zh-CN.md.

This harness generates one deterministic C file containing ``(LHS lvalue kind,
LHS type, RHS type, operator)`` cases, compiles it with MiniCC and with a
32-bit ISO C23 GCC oracle, and compares the two outputs line by line.

It is deliberately *fail-closed*:

  * a missing compiler/linker is an error, not a skip;
  * a non-zero compiler/runtime exit is an error;
  * stderr must be empty;
  * the number of lines and the first/last case IDs are asserted;
  * any difference produces ``diff -u`` output and exits non-zero.

The committed ``symm_matrix.golden`` is the GCC oracle output.  CI without a
GCC 16 toolchain can run ``--host --golden-only``; the server runs
``--oracle gcc-16 --update-golden`` only when the golden is intentionally
changed and reviewed.

100% original MIT code.
"""
from __future__ import annotations

import argparse
import difflib
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

try:
    ROOT = Path(__file__).resolve().parents[2]
except IndexError:
    ROOT = Path.cwd()
DEFAULT_GOLDEN = Path(__file__).resolve().parent / "symm_matrix.golden"
DEFAULT_WORK = Path(tempfile.gettempdir()) / "minicc-symm-matrix"


# ---------------------------------------------------------------------------
# C source generation
# ---------------------------------------------------------------------------

LHSS = [
    ("i32", "int", "v", "10", "printf(\"%s %d\\n\", id, v);"),
    ("u32", "unsigned int", "v", "10", "printf(\"%s %u\\n\", id, v);"),
    ("i64", "long long", "v", "10",
     "printf(\"%s %lld\\n\", id, (long long)v);"),
    ("u64", "unsigned long long", "v", "10",
     "printf(\"%s %llu\\n\", id, (unsigned long long)v);"),
    ("bi40", "_BitInt(40)", "v", "10",
     "printf(\"%s %lld\\n\", id, (long long)v);"),
    ("bi65", "_BitInt(65)", "v", "10",
     "printf(\"%s %lld\\n\", id, (long long)v);"),
    ("f32", "float", "v", "10.0f",
     "printf(\"%s %.9g\\n\", id, (double)v);"),
    ("f64", "double", "v", "10.0",
     "printf(\"%s %.17g\\n\", id, v);"),
    ("cx", "double _Complex", "v", "10.0",
     "printf(\"%s %.17g %.17g\\n\", id, creal(v), cimag(v));"),
    ("g32", "int", "gv", "10", "printf(\"%s %d\\n\", id, gv);"),
    ("p32", "int", "*p", "10", "printf(\"%s %d\\n\", id, *p);"),
    ("a32", "int", "a[0]", "10", "printf(\"%s %d\\n\", id, a[0]);"),
    ("bf32s", "struct B32S", "b.f", "10", "printf(\"%s %d\\n\", id, b.f);"),
    ("bf32u", "struct B32U", "b.f", "10", "printf(\"%s %u\\n\", id, b.f);"),
    ("bf64s", "struct B64S", "q.f", "10",
     "printf(\"%s %lld\\n\", id, (long long)q.f);"),
    ("bf64u", "struct B64U", "q.f", "10",
     "printf(\"%s %llu\\n\", id, (unsigned long long)q.f);"),
]

RHS = [
    ("i", "3"),
    ("u", "3u"),
    ("ll", "3LL"),
    ("ull", "3ULL"),
    ("b40", "((_BitInt(40))3wb)"),
    ("b65", "((_BitInt(65))3wb)"),
    ("b128", "((_BitInt(128))3wb)"),
    ("f", "2.5f"),
    ("d", "2.5"),
    ("cx", "MC_CMPLX(1.5, 2.0)"),
    ("cxf", "MC_CMPLXF(1.5f, 2.0f)"),
]

OPS = ["=", "+=", "-=", "*=", "/=", "%="]

INTEGER_LHS = {
    "i32", "u32", "i64", "u64", "bi40", "bi65", "g32", "p32", "a32",
    "bf32s", "bf32u", "bf64s", "bf64u",
}
INTEGER_RHS = {"i", "u", "ll", "ull", "b40", "b65", "b128"}


def case_count() -> int:
    n = 0
    for lid, _decl, _lv, _reset, _pr in LHSS:
        for rid, _r in RHS:
            for op in OPS:
                if op == "%=" and (lid not in INTEGER_LHS or rid not in INTEGER_RHS):
                    continue
                n += 1
    return n


def gen_source() -> tuple[str, list[str]]:
    out = [
        "#include <stdio.h>",
        "#include <string.h>",
        "#include <stdint.h>",
        "#include <complex.h>",
        "#define MC_CMPLX(x, y) __builtin_complex((double)(x), (double)(y))",
        "#define MC_CMPLXF(x, y) __builtin_complex((float)(x), (float)(y))",
        "#ifdef MINICC_GUEST_MATRIX",
        "#include <stdarg.h>",
        "#include <string.h>",
        "#include <minios.h>",
        "static void mprintf(const char *fmt, ...)",
        "{",
        "    char buf[160];",
        "    va_list ap;",
        "    va_start(ap, fmt);",
        "    vsnprintf(buf, sizeof buf, fmt, ap);",
        "    va_end(ap);",
        "    minios_serial_write(buf, (unsigned int)strlen(buf));",
        "}",
        "#define printf mprintf",
        "#endif",
        "struct B32S { int f : 8; };",
        "struct B32U { unsigned int f : 8; };",
        "struct B64S { long long f : 40; };",
        "struct B64U { unsigned long long f : 40; };",
        "static int gv;",
        "int main(void)",
        "{",
        "    const char *id;",
        "    (void)id;",
    ]
    ids: list[str] = []
    n = 0
    for lid, decl, lv, reset, pr in LHSS:
        for rid, rexpr in RHS:
            for op in OPS:
                if op == "%=" and (lid not in INTEGER_LHS or rid not in INTEGER_RHS):
                    continue
                n += 1
                cid = "c%04d" % n
                ids.append(cid)
                out.append("    { /* %s %s %s */" % (lid, op, rid))
                out.append('        const char *id = "%s";' % cid)
                if lid.startswith("bf32"):
                    out.append("        %s b;" % decl)
                    out.append("        memset(&b, 0, sizeof b);")
                    out.append("        b.f = %s;" % reset)
                    out.append("        b.f %s (%s);" % (op, rexpr))
                elif lid.startswith("bf64"):
                    out.append("        %s q;" % decl)
                    out.append("        memset(&q, 0, sizeof q);")
                    out.append("        q.f = %s;" % reset)
                    out.append("        q.f %s (%s);" % (op, rexpr))
                elif lid == "g32":
                    out.append("        gv = %s;" % reset)
                    out.append("        gv %s (%s);" % (op, rexpr))
                elif lid == "p32":
                    out.append("        int a[1]; int *p = &a[0];")
                    out.append("        a[0] = %s;" % reset)
                    out.append("        *p %s (%s);" % (op, rexpr))
                elif lid == "a32":
                    out.append("        int a[1];")
                    out.append("        a[0] = %s;" % reset)
                    out.append("        a[0] %s (%s);" % (op, rexpr))
                else:
                    out.append("        %s %s = %s;" % (decl, lv, reset))
                    out.append("        %s %s (%s);" % (lv, op, rexpr))
                out.append("        " + pr)
                out.append("    }")
    out.append('    printf("MATRIX-COUNT %d\\n", %d);' % (n, n))
    out.append("    return 0;")
    out.append("}")
    return "\n".join(out) + "\n", ids


# ---------------------------------------------------------------------------
# Process helpers
# ---------------------------------------------------------------------------

class MatrixError(RuntimeError):
    pass


def run(cmd: list[str], cwd: Path | None = None, timeout: int = 120) -> subprocess.CompletedProcess:
    try:
        proc = subprocess.run(
            cmd, cwd=str(cwd) if cwd else None, text=True,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=timeout,
        )
    except FileNotFoundError as exc:
        raise MatrixError("missing executable: %s" % cmd[0]) from exc
    except subprocess.TimeoutExpired as exc:
        raise MatrixError("timed out: %s" % " ".join(cmd)) from exc
    return proc


def must_run(cmd: list[str], what: str, cwd: Path | None = None,
             timeout: int = 120) -> subprocess.CompletedProcess:
    proc = run(cmd, cwd, timeout)
    if proc.returncode != 0:
        raise MatrixError(
            "%s failed (exit %d)\n$ %s\n%s"
            % (what, proc.returncode, " ".join(cmd),
               (proc.stdout + proc.stderr)[-4000:]))
    return proc


def find_default_minicc() -> Path | None:
    for cand in (
        ROOT / "c" / "minicc" / "build" / "minicc_host.exe",
        ROOT / "c" / "minicc" / "build" / "minicc_host",
        ROOT / "build" / "minicc_host.exe",
        ROOT / "build" / "minicc_host",
    ):
        if cand.is_file():
            return cand
    return None


def find_rt_dir() -> Path | None:
    for cand in (ROOT / "c" / "minicc" / "rt", ROOT / "rt"):
        if (cand / "rt_bitint.c").is_file():
            return cand
    return None


def build_rt_objects(work: Path, rt_dir: Path, clang: str) -> list[Path]:
    objs: list[Path] = []
    for name in ("rt_bitint.c", "rt_complex.c"):
        src = rt_dir / name
        obj = work / (Path(name).stem + ".o")
        must_run([clang, "-m32", "-O2", "-w", "-c", str(src), "-o", str(obj)],
                 "clang %s" % name)
        objs.append(obj)
    pred_c = work / "rt_math_pred.c"
    pred_c.write_text(
        "int __rt_isnan(double x){return __builtin_isnan(x);}\n"
        "int __rt_isinf(double x){return __builtin_isinf(x);}\n"
        "int __rt_isfinite(double x){return __builtin_isfinite(x);}\n"
        "int __rt_signbit(double x){return __builtin_signbit(x);}\n",
        encoding="ascii",
    )
    pred_o = work / "rt_math_pred.o"
    must_run([clang, "-m32", "-O2", "-w", "-c", str(pred_c), "-o", str(pred_o)],
             "clang rt_math_pred.c")
    objs.append(pred_o)
    return objs


def check_output(name: str, text: str, expected_count: int,
                 first_id: str, last_id: str) -> None:
    lines = text.splitlines()
    if len(lines) != expected_count + 1:
        raise MatrixError(
            "%s: expected %d case lines + count line, got %d"
            % (name, expected_count, len(lines)))
    if not lines[0].startswith(first_id + " "):
        raise MatrixError("%s: first case ID mismatch: %r" % (name, lines[0]))
    if not lines[-2].startswith(last_id + " "):
        raise MatrixError("%s: last case ID mismatch: %r" % (name, lines[-2]))
    want = "MATRIX-COUNT %d" % expected_count
    if lines[-1] != want:
        raise MatrixError("%s: count line mismatch: %r != %r"
                          % (name, lines[-1], want))


def compare(name: str, got: str, golden: str, expected_count: int,
            first_id: str, last_id: str) -> bool:
    check_output(name, got, expected_count, first_id, last_id)
    if got == golden:
        return True
    diff = list(difflib.unified_diff(
        golden.splitlines(), got.splitlines(),
        fromfile="golden", tofile=name, lineterm=""))
    print("\n".join(diff[:300]), file=sys.stderr)
    if len(diff) > 300:
        print("... diff truncated ...", file=sys.stderr)
    return False


def _opt_argv(argv: list[str]) -> list[str]:
    """Allow ``--opt -O1`` (argparse would treat -O1 as an option)."""
    out: list[str] = []
    i = 0
    while i < len(argv):
        if argv[i] == "--opt" and i + 1 < len(argv):
            out.append("--opt=" + argv[i + 1])
            i += 2
            continue
        out.append(argv[i])
        i += 1
    return out


def run_qemu_matrix(src: Path, minicc: Path, work: Path,
                    golden: str, expected: int, first_id: str,
                    last_id: str) -> None:
    """Compile the matrix to UMP1, boot MiniOS once and compare COM1 output."""
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from minicc_test import IMAGE, inject, run_qemu  # noqa: E402

    if not IMAGE.is_file():
        raise MatrixError("missing MiniOS image: %s" % IMAGE)
    bin_path = work / "T_MATRIX.BIN"
    must_run([str(minicc), "-DMINICC_GUEST_MATRIX", "-o", str(bin_path), str(src)],
             "MiniCC UMP1 matrix", cwd=work, timeout=180)
    image = inject(IMAGE, [("T_MATRIX.BIN", bin_path)], work)
    log = work / "matrix-serial.log"
    run_qemu(image, work, log,
             [("T_MATRIX.BIN", "MATRIX-COUNT %d" % expected)])
    text = log.read_text(encoding="ascii", errors="replace")
    lines = [ln for ln in text.splitlines()
             if re.match(r"^(c\d{4} |MATRIX-COUNT )", ln)]
    got = "\n".join(lines) + "\n"
    if not compare("QEMU", got, golden, expected, first_id, last_id):
        raise MatrixError("QEMU matrix output differs from golden")


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="MiniCC assignment symmetry matrix")
    ap.add_argument("--minicc", default=None,
                    help="path to minicc_host(.exe)")
    ap.add_argument("--rt-dir", default=None,
                    help="MiniCC rt/ directory (default: auto-detect)")
    ap.add_argument("--clang", default=os.environ.get("CLANG", "clang"))
    ap.add_argument("--gcc", default=os.environ.get("MINICC_M32_GCC", "gcc"),
                    help="32-bit-capable GCC used to link MiniCC objects")
    ap.add_argument("--oracle", default=os.environ.get("MINICC_C23_GCC"),
                    help="32-bit ISO C23 GCC oracle (e.g. gcc-16)")
    ap.add_argument("--golden", default=str(DEFAULT_GOLDEN))
    ap.add_argument("--workdir", default=str(DEFAULT_WORK))
    ap.add_argument("--opt", action="append", default=[],
                    help="MiniCC optimization flag, repeatable (e.g. -O0 -O1)")
    ap.add_argument("--update-golden", action="store_true",
                    help="rewrite the golden from the GCC oracle output")
    ap.add_argument("--qemu", action="store_true",
                    help="compile to UMP1 and run the matrix in MiniOS/QEMU")
    ap.add_argument("--keep", action="store_true", help="keep the work directory")
    args = ap.parse_args(_opt_argv(sys.argv[1:] if argv is None else argv))

    minicc = Path(args.minicc) if args.minicc else find_default_minicc()
    rt_dir = Path(args.rt_dir) if args.rt_dir else find_rt_dir()
    golden_path = Path(args.golden)
    work = Path(args.workdir)
    if not minicc or not minicc.is_file():
        raise SystemExit("symm_matrix: cannot find minicc_host; pass --minicc")
    if not rt_dir or not (rt_dir / "rt_bitint.c").is_file():
        raise SystemExit("symm_matrix: cannot find rt/; pass --rt-dir")
    if shutil.which(args.clang) is None and not Path(args.clang).is_file():
        raise SystemExit("symm_matrix: clang not found: %s" % args.clang)
    if shutil.which(args.gcc) is None and not Path(args.gcc).is_file():
        raise SystemExit("symm_matrix: 32-bit gcc not found: %s" % args.gcc)
    if args.update_golden and not args.oracle:
        raise SystemExit("--update-golden requires --oracle")

    if work.exists() and not args.keep:
        shutil.rmtree(work)
    work.mkdir(parents=True, exist_ok=True)
    src = work / "matrix.c"
    text, ids = gen_source()
    src.write_text(text, encoding="ascii")
    expected = len(ids)
    first_id, last_id = ids[0], ids[-1]
    print("[symm] %d cases, %s..%s" % (expected, first_id, last_id))

    if args.qemu:
        if args.update_golden:
            raise SystemExit("--qemu cannot update the golden")
        if not golden_path.is_file():
            raise SystemExit("symm_matrix: missing golden %s" % golden_path)
        golden = golden_path.read_text(encoding="ascii")
        run_qemu_matrix(src, minicc, work, golden, expected, first_id, last_id)
        print("[symm] PASS (%d cases, QEMU)" % expected)
        if not args.keep:
            shutil.rmtree(work, ignore_errors=True)
        return 0

    rt_objs = build_rt_objects(work, rt_dir, args.clang)

    opts = args.opt or ["-O0"]
    mini_outputs: list[tuple[str, str]] = []
    for opt in opts:
        obj = work / ("matrix%s.o" % opt.replace("-", ""))
        exe = work / ("matrix%s" % opt.replace("-", ""))
        must_run([str(minicc), opt, "-c", str(src), "-o", str(obj)],
                 "MiniCC %s" % opt, cwd=work)
        must_run([args.gcc, "-m32", "-no-pie", "-w", str(obj),
                  *[str(o) for o in rt_objs], "-lm", "-o", str(exe)],
                 "gcc link %s" % opt, cwd=work)
        proc = must_run([str(exe)], "matrix run %s" % opt, cwd=work, timeout=120)
        if proc.stderr.strip():
            raise MatrixError("MiniCC %s wrote stderr:\n%s" % (opt, proc.stderr[-4000:]))
        mini_outputs.append((opt, proc.stdout))

    oracle_output: str | None = None
    if args.oracle:
        ref = work / "matrix_ref"
        must_run([args.oracle, "-m32", "-std=c23", "-O0", "-w",
                  "-fsanitize=undefined", "-fno-sanitize-recover=all",
                  str(src), "-lm", "-o", str(ref)],
                 "GCC oracle compile", cwd=work)
        proc = must_run([str(ref)], "GCC oracle run", cwd=work, timeout=120)
        if proc.stderr.strip():
            raise MatrixError("GCC oracle wrote stderr/UBSan:\n%s" % proc.stderr[-4000:])
        oracle_output = proc.stdout
        if args.update_golden:
            golden_path.write_text(oracle_output, encoding="ascii")
            print("[symm] golden updated: %s (%d bytes)"
                  % (golden_path, golden_path.stat().st_size))

    if not golden_path.is_file():
        raise SystemExit("symm_matrix: missing golden %s; run --oracle ... "
                         "--update-golden once and review the file" % golden_path)
    golden = golden_path.read_text(encoding="ascii")

    ok = True
    for opt, out in mini_outputs:
        ok = compare("MiniCC%s" % opt, out, golden, expected,
                     first_id, last_id) and ok
    if oracle_output is not None:
        ok = compare("GCC-oracle", oracle_output, golden, expected,
                     first_id, last_id) and ok

    if not ok:
        raise SystemExit("symm_matrix: FAIL")
    print("[symm] PASS (%d cases, %s)" % (expected, " ".join(opts)))
    if not args.keep and not args.update_golden:
        shutil.rmtree(work, ignore_errors=True)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except MatrixError as exc:
        print("symm_matrix: %s" % exc, file=sys.stderr)
        sys.exit(2)
