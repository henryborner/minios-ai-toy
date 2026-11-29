#!/usr/bin/env python3
"""MiniCC M14b-1 external third-party `c-testsuite` differential runner.

The upstream corpus is cloned ONCE into a cache outside this repository
(default `%TEMP%/minicc-ext-cache/c-testsuite`) and is never copied into the
git working tree.

Pipeline for every `tests/single-exec/*.c` file:

  Step A  Host Clang `-std=c23 -O0 -w` golden filter.  Tests that Clang
          rejects (pre-C99 implicit int, K&R definitions removed in C23,
          missing POSIX headers on Windows, ...) are recorded as
          SKIP_NON_C23 with the exact diagnostic.  The golden reference is
          `(exit_code, stdout_bytes)`; `.c.expected` is also checked.

  Step B  `c/minicc/build/minicc_host.exe` compiles every applicable test
          into a UMP1 binary wrapped by a tiny transparent driver.  The
          driver only redirects stdout/stderr writes to COM1 and prints
          `CS_BEGIN <id>` / `CS_DONE <id> RC=<rc>` markers, so the test's
          own semantics (including file I/O via real FILE* streams) are
          untouched.  UMPZ (raw DEFLATE, same container as c/build_c.py)
          compresses 25-30 binaries per private temporary floppy, so the
          whole corpus runs in a handful of QEMU boots.

Only QEMU processes spawned by this script are managed, each boot uses a
dynamically allocated monitor port and a private temporary floppy copy.
"""
from __future__ import annotations

import argparse
import os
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
CACHE = Path(os.environ.get("TEMP", tempfile.gettempdir())) / \
    "minicc-ext-cache" / "c-testsuite"
REPO_URL = "https://github.com/c-testsuite/c-testsuite.git"

BATCH_SIZE = 35

NON_PORTABLE_INCLUDES = [
    "unistd.h", "sys/", "pthread.h", "windows.h", "process.h", "fork(",
    "execv", "waitpid", "getpid", "mmap(",
]

# Deliberate non-ISO extensions used by a handful of upstream tests.  These
# are skipped with an exact reason; every valid ISO C23 test still runs.
NON_ISO_PATTERNS = [
    (r"\(\s*\{", "GNU statement expression ({ ... })"),
    (r"\[\s*[^\]]*\.\.\.[^\]]*\]", "GNU range designator [a ... b]"),
    (r"struct\s+[A-Za-z_]\w*\s*\{\s*\}", "GNU empty struct"),
    (r"(?m)^\s*enum\s+[A-Za-z_]\w*\s*;",
     "non-ISO forward enum declaration"),
]


def first_diagnostic(data: bytes) -> str:
    text = data.decode("utf-8", "replace")
    for line in text.splitlines():
        if "error:" in line:
            return line.split("error:", 1)[1].strip()
    return text.strip().splitlines()[0] if text.strip() else "compile failed"

BEGIN_RE = re.compile(rb"CS_BEGIN (\d+)\n")
DONE_RE = re.compile(rb"CS_DONE (\d+) RC=(-?\d+)\n")


class SuiteFailure(RuntimeError):
    pass


# ---------------------------------------------------------------------------
# Cache
# ---------------------------------------------------------------------------

def ensure_cache(cache: Path) -> Path:
    tests = cache / "tests" / "single-exec"
    if tests.is_dir():
        return tests
    cache.parent.mkdir(parents=True, exist_ok=True)
    print(f"[suite] cloning {REPO_URL} -> {cache}")
    cp = subprocess.run(["git", "clone", "--depth", "1", REPO_URL,
                         str(cache)], text=True, capture_output=True)
    if cp.returncode != 0:
        raise SuiteFailure(f"git clone failed:\n{cp.stdout}{cp.stderr}")
    if not tests.is_dir():
        raise SuiteFailure(f"c-testsuite layout unexpected: {cache}")
    return tests


# ---------------------------------------------------------------------------
# Transparent driver
# ---------------------------------------------------------------------------

DRIVER_HEAD = r"""/* MiniCC c-testsuite driver - generated, 100% MIT clean-room. */
#include <stddef.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <minios.h>

#define main cs_main
#define printf cs_printf
#define vprintf cs_vprintf
#define fprintf cs_fprintf
#define vfprintf cs_vfprintf
#define puts cs_puts
#define fputs cs_fputs
#define putchar cs_putchar
#define fputc cs_fputc
#define putc cs_putc
#define fwrite cs_fwrite

int cs_printf(const char *, ...);
int cs_vprintf(const char *, va_list);
int cs_fprintf(FILE *, const char *, ...);
int cs_vfprintf(FILE *, const char *, va_list);
int cs_puts(const char *);
int cs_fputs(const char *, FILE *);
int cs_putchar(int);
int cs_fputc(int, FILE *);
int cs_putc(int, FILE *);
size_t cs_fwrite(const void *, size_t, size_t, FILE *);

#ifdef CS_MAIN_ARGS
int cs_main(int argc, char **argv);
#else
int cs_main(void);
#endif
"""

DRIVER_TAIL = r"""
#undef main
#undef printf
#undef vprintf
#undef fprintf
#undef vfprintf
#undef puts
#undef fputs
#undef putchar
#undef fputc
#undef putc
#undef fwrite

static void cs_raw(const void *cs_p, unsigned int cs_cnt)
{
    (void)minios_serial_write(cs_p, cs_cnt);
}

static unsigned int cs_len(const char *cs_s)
{
    unsigned int cs_i = 0;
    while (cs_s[cs_i])
        cs_i++;
    return cs_i;
}

static char cs_buf[16384];

int cs_vprintf(const char *cs_fmt, va_list cs_ap)
{
    int cs_n = vsnprintf(cs_buf, sizeof(cs_buf), cs_fmt, cs_ap);
    if (cs_n > 0) {
        unsigned int cs_k = (unsigned int)cs_n;
        if (cs_k >= (unsigned int)sizeof(cs_buf))
            cs_k = (unsigned int)sizeof(cs_buf) - 1u;
        cs_raw(cs_buf, cs_k);
    }
    return cs_n;
}

int cs_printf(const char *cs_fmt, ...)
{
    va_list cs_ap;
    int cs_n;
    va_start(cs_ap, cs_fmt);
    cs_n = cs_vprintf(cs_fmt, cs_ap);
    va_end(cs_ap);
    return cs_n;
}

int cs_vfprintf(FILE *cs_fp, const char *cs_fmt, va_list cs_ap)
{
    if (cs_fp == stdout || cs_fp == stderr)
        return cs_vprintf(cs_fmt, cs_ap);
    return vfprintf(cs_fp, cs_fmt, cs_ap);
}

int cs_fprintf(FILE *cs_fp, const char *cs_fmt, ...)
{
    va_list cs_ap;
    int cs_n;
    va_start(cs_ap, cs_fmt);
    cs_n = cs_vfprintf(cs_fp, cs_fmt, cs_ap);
    va_end(cs_ap);
    return cs_n;
}

int cs_fputs(const char *cs_s, FILE *cs_fp)
{
    if (cs_fp == stdout || cs_fp == stderr) {
        cs_raw(cs_s, cs_len(cs_s));
        return 0;
    }
    return fputs(cs_s, cs_fp);
}

int cs_fputc(int cs_c, FILE *cs_fp)
{
    if (cs_fp == stdout || cs_fp == stderr) {
        char cs_ch = (char)cs_c;
        cs_raw(&cs_ch, 1);
        return cs_c;
    }
    return fputc(cs_c, cs_fp);
}

int cs_putc(int cs_c, FILE *cs_fp)
{
    return cs_fputc(cs_c, cs_fp);
}

int cs_putchar(int cs_c)
{
    char cs_ch = (char)cs_c;
    cs_raw(&cs_ch, 1);
    return cs_c;
}

int cs_puts(const char *cs_s)
{
    cs_raw(cs_s, cs_len(cs_s));
    cs_raw("\n", 1);
    return 0;
}

size_t cs_fwrite(const void *cs_p, size_t cs_sz, size_t cs_cnt, FILE *cs_fp)
{
    if (cs_fp == stdout || cs_fp == stderr) {
        size_t cs_total = cs_sz * cs_cnt;
        if (cs_total)
            cs_raw(cs_p, (unsigned int)cs_total);
        return cs_cnt;
    }
    return fwrite(cs_p, cs_sz, cs_cnt, cs_fp);
}

static void cs_marker(const char *cs_tag, int cs_rc, int cs_with_rc)
{
    char cs_mbuf[64];
    int cs_mlen;
    if (cs_with_rc)
        cs_mlen = snprintf(cs_mbuf, sizeof(cs_mbuf), "%s %d RC=%d\n",
                           cs_tag, CS_TEST_ID, cs_rc);
    else
        cs_mlen = snprintf(cs_mbuf, sizeof(cs_mbuf), "%s %d\n",
                           cs_tag, CS_TEST_ID);
    if (cs_mlen > 0)
        cs_raw(cs_mbuf, (unsigned int)cs_mlen);
}

#undef main

int main(int argc, char **argv)
{
    int rc;
    cs_marker("CS_BEGIN", 0, 0);
#ifdef CS_MAIN_ARGS
    rc = cs_main(argc, argv);
#else
    (void)argc;
    (void)argv;
    rc = cs_main();
#endif
    cs_marker("CS_DONE", rc, 1);
    return rc;
}
"""


def main_signature(text: str) -> bool:
    """True when the test defines main with argc/argv parameters."""
    m = re.search(r"\bmain\s*\(([^)]*)\)", text)
    if not m:
        return False
    args = m.group(1)
    return "argc" in args or "argv" in args


def make_wrapper(test_id: int, src_name: str, args_main: bool) -> str:
    flags = "#define CS_TEST_ID %d\n" % test_id
    if args_main:
        flags += "#define CS_MAIN_ARGS 1\n"
    return (flags + DRIVER_HEAD + '#include "%s"\n' % src_name + DRIVER_TAIL)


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

def run(cmd: list[str], cwd: Path, timeout: float = 120.0,
        stdin_data: bytes | None = None) -> subprocess.CompletedProcess:
    return subprocess.run(cmd, cwd=str(cwd), text=False, capture_output=True,
                          timeout=timeout, input=stdin_data)


def host_reference(td: Path, src: Path) -> tuple[int, bytes] | None:
    exe = td / (src.stem + ".host.exe")
    cp = run([str(CLANG), "-std=c23", "-O0", "-w", str(src), "-o", str(exe)],
             td)
    if cp.returncode != 0:
        return None
    work = td / ("run_" + src.stem)
    work.mkdir(exist_ok=True)
    cp = run([str(exe)], work, timeout=20.0)
    out = cp.stdout.replace(b"\r\n", b"\n")
    return cp.returncode, out


def expected_bytes(src: Path) -> bytes | None:
    exp = Path(str(src) + ".expected")
    if not exp.exists():
        return None
    return exp.read_bytes().replace(b"\r\n", b"\n")


# ---------------------------------------------------------------------------
# Guest batching
# ---------------------------------------------------------------------------

def prepare_base(td: Path) -> Path:
    """Private temp floppy copy with unused guest binaries dropped.

    The real MiniOS-C.img is never modified.  BIG512.BIN (300 KiB smoke
    fixture), CC.BIN and MPY.BIN are removed because `c-testsuite` only
    `exec`s its own pre-compiled binaries, so this frees MiniFS room for the
    whole external corpus in the promised handful of QEMU boots.
    """
    files = read_minifs(IMAGE)
    files.pop("BIG512.BIN", None)
    files.pop("CC.BIN", None)
    files.pop("CC.MEX", None)
    files.pop("MPY.BIN", None)
    fs = build_minifs(files)
    data = bytearray(IMAGE.read_bytes())
    data[FS_OFFSET:FS_OFFSET + FS_MAX_BYTES] = bytes(FS_MAX_BYTES)
    data[FS_OFFSET:FS_OFFSET + len(fs)] = fs
    if len(data) != FLOPPY_SIZE:
        raise SuiteFailure("private base floppy changed size")
    out = td / "MiniOS-suite-base.img"
    out.write_bytes(data)
    return out


def guest_batches(td: Path, base_image: Path,
                  entries: list[tuple[int, str, Path, bytes]]
                  ) -> dict[int, tuple[int, bytes, str]]:
    """Boot one private floppy per batch; return id -> (rc, stdout, diag)."""
    if not IMAGE.exists():
        raise SuiteFailure(f"missing {IMAGE}")
    if IMAGE.stat().st_size != FLOPPY_SIZE:
        raise SuiteFailure("MiniOS-C.img has an unexpected size")

    results: dict[int, tuple[int, bytes, str]] = {}
    log = td / "suite-serial.log"
    # Partition by the sector-rounded payload size that the MiniFS actually
    # consumes.  The budget comes from the real base image, so no batch can
    # ever overflow the writable MiniFS window; the 16 KiB reserve covers the
    # growing directory sectors (<= 24 bytes per file plus sector rounding).
    base_fs = build_minifs(read_minifs(base_image))
    FS_BUDGET = FS_MAX_BYTES - len(base_fs) - 16384
    if FS_BUDGET <= 0:
        raise SuiteFailure("private base floppy leaves no MiniFS room")
    batches: list[list[tuple[int, str, Path, bytes]]] = []
    cur: list[tuple[int, str, Path, bytes]] = []
    cur_size = 0
    for entry in entries:
        size = ((len(entry[3]) + 511) // 512) * 512
        if size > FS_BUDGET:
            raise SuiteFailure(
                f"{entry[1]}: {size} bytes cannot fit the MiniFS budget "
                f"of {FS_BUDGET} bytes")
        if cur and (cur_size + size > FS_BUDGET or len(cur) >= BATCH_SIZE):
            batches.append(cur)
            cur = []
            cur_size = 0
        cur.append(entry)
        cur_size += size
    if cur:
        batches.append(cur)
    for bi, batch in enumerate(batches):
        additions = []
        for tid, name, img, _payload in batch:
            additions.append((name, img))
        image = inject(base_image, additions, td)
        offset = log_size(log)
        print(f"[suite] boot {bi + 1}/{len(batches)}: {len(batch)} tests")
        try:
            with GuestSession(image, log, readonly=True, boot_wait=5.0) as session:
                for tid, name, _img, _payload in batch:
                    before = log_size(log)
                    session.hmp.type(f"exec {name}\n")
                    done = re.compile(rb"CS_DONE %d RC=(-?\d+)\n" % tid)
                    begin = re.compile(rb"CS_BEGIN %d\n" % tid)
                    deadline = time.time() + 25.0
                    while time.time() < deadline:
                        blob = log_bytes(log)[before:]
                        m = done.search(blob)
                        if m:
                            b = begin.search(blob)
                            start = b.end() if b else 0
                            out = blob[start:m.start()]
                            results[tid] = (int(m.group(1)), out, "")
                            break
                        time.sleep(0.1)
                    else:
                        tail = log_bytes(log)[-1500:].decode(
                            "ascii", "replace")
                        results[tid] = (
                            -999, b"", f"timeout waiting for CS_DONE "
                                       f"after exec {name}; tail:\n{tail}")
                    time.sleep(0.35)
                session.hmp.cmd("quit")
        finally:
            try:
                image.unlink()
            except OSError:
                pass
    return results


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--cache-dir", default=str(CACHE))
    ap.add_argument("--only", default="",
                    help="comma separated test numbers, e.g. 1,3,174")
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--skip-guest", action="store_true")
    ap.add_argument("--verbose", action="store_true")
    args = ap.parse_args()

    tests_dir = ensure_cache(Path(args.cache_dir))
    sources = sorted(tests_dir.glob("*.c"))
    wanted = {int(x) for x in args.only.split(",") if x.strip()}
    if wanted:
        sources = [p for p in sources if int(p.stem) in wanted]
    if not sources:
        raise SystemExit("no tests selected")

    if not HOST_EXE.exists():
        print("[suite] minicc_host.exe missing; running --host build")
        subprocess.run([sys.executable, str(BUILD_SCRIPT), "--host"],
                       cwd=str(ROOT), check=True)

    td = Path(tempfile.mkdtemp(prefix="minicc-suite-"))
    passed: list[tuple[int, int, bytes]] = []
    failures: list[str] = []
    skips: list[str] = []
    guest_entries: list[tuple[int, str, Path, bytes]] = []
    host: dict[int, tuple[int, bytes]] = {}
    try:
        for src in sources:
            tid = int(src.stem)
            text = src.read_text(encoding="utf-8", errors="replace")
            host_res = host_reference(td, src)
            if host_res is None:
                cp = run([str(CLANG), "-std=c23", "-O0", "-w", str(src),
                          "-o", str(td / "probe.exe")], td)
                detail = first_diagnostic(cp.stderr or cp.stdout)
                skips.append(f"{src.name}: SKIP_NON_C23 ({detail})")
                continue
            rc, out = host_res
            exp = expected_bytes(src)
            if exp is not None and out != exp:
                if "long double" in text:
                    why = ("platform long double ABI: Windows host long "
                           "double is 64-bit, .expected assumes x87 80-bit")
                elif "__ILP32__" in text or "__LP64__" in text:
                    why = ("host Clang on Windows defines neither __LP64__ "
                           "nor __ILP32__")
                else:
                    why = "host Clang stdout differs from .expected"
                skips.append(f"{src.name}: SKIP_PLATFORM_EXPECTED ({why})")
                continue
            skip_iso = None
            for pat, why in NON_ISO_PATTERNS:
                if re.search(pat, text):
                    skip_iso = why
                    break
            if skip_iso:
                skips.append(f"{src.name}: SKIP_NON_ISO ({skip_iso})")
                continue
            for marker in NON_PORTABLE_INCLUDES:
                if marker in text:
                    skips.append(
                        f"{src.name}: SKIP_NON_PORTABLE ({marker})")
                    break
            else:
                host[tid] = (rc, out)
                if args.skip_guest:
                    continue
                wrap_name = "W%05d.C" % tid
                bin_name = "C%04d.BIN" % tid
                (td / src.name).write_bytes(src.read_bytes())
                wrap = make_wrapper(tid, src.name, main_signature(text))
                wrap_path = td / wrap_name
                wrap_path.write_text(wrap, encoding="ascii")
                img = td / bin_name
                cp = run([str(HOST_EXE), "-o", str(img), str(wrap_path)], td)
                if cp.returncode != 0:
                    reason = (cp.stderr + cp.stdout).decode(
                        "utf-8", "replace").strip()
                    failures.append(
                        f"{src.name}: MiniCC compile FAILED:\n{reason}")
                    continue
                packed = compress_umpz(img)
                guest_entries.append((tid, bin_name, img, packed))

        if args.skip_guest:
            print(f"[suite] host-applicable: {len(host)}; "
                  f"skipped: {len(skips)}")
            for s in skips:
                print("  " + s)
            if failures:
                print("[suite] MiniCC compile failures:")
                for f in failures:
                    print("  " + f)
            return 0 if not failures else 1

        # Inject the UMPZ-compressed binaries (never the raw images) by
        # writing them next to the floppy injection step.
        packed_entries = []
        for tid, name, img, payload in guest_entries:
            p = td / ("Z" + name)
            p.write_bytes(payload)
            packed_entries.append((tid, name, p, payload))
        print(f"[suite] {len(packed_entries)} MiniCC binaries to run")
        guest = guest_batches(td, prepare_base(td), packed_entries)

        for tid in sorted(host):
            hrc, hout = host[tid]
            if tid not in guest:
                # MiniCC compile failure was already recorded.
                continue
            grc, gout, gdiag = guest[tid]
            if gdiag:
                failures.append(f"{tid:05d}.c: {gdiag}")
                continue
            if grc != hrc:
                failures.append(
                    f"{tid:05d}.c: exit code clang={hrc} minicc={grc}")
            if gout != hout:
                failures.append(
                    f"{tid:05d}.c: stdout clang={hout!r} minicc={gout!r}")
            if grc == hrc and gout == hout:
                passed.append((tid, hrc, hout))
                if args.verbose:
                    print(f"[suite] {tid:05d}.c: PASS rc={grc}")
    finally:
        if args.keep:
            print(f"[suite] kept temporary directory {td}")
        else:
            shutil.rmtree(td, ignore_errors=True)

    for s in skips:
        print("  " + s)
    if failures:
        print("\n[suite] FAIL")
        for f in failures:
            print("  " + f)
        return 1
    print(f"\nC-TESTSUITE DIFF PASS: {len(passed)}/{len(passed)} APPLICABLE "
          f"TESTS MATCH CLANG -std=c23 ({len(skips)} skipped)")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except SuiteFailure as exc:
        print(f"[suite] FAIL: {exc}", file=sys.stderr)
        raise SystemExit(1)
