#!/usr/bin/env python3
"""MiniCC M14c official public-domain SQLite differential verification.

Level A
    Compile the real, unmodified 250k-line SQLite 3.54.1 amalgamation with
    ``minicc_host.exe``: preprocessor, parser, type checker, full x86 code
    generation and all relocations.  ``--allow-large-image`` is a host-only
    verification switch; normal MiniOS executables keep the strict 944 KiB
    UMP1 limit.

Level B
    Aggressively strip SQLite (first measuring 3.54.1, then falling back to
    3.7.17 if the modern core cannot fit the Ring-3 window), compile the
    same :memory: SQL workload with MiniCC and with host Clang, execute it
    natively inside one MiniOS QEMU boot, and require byte-for-byte output
    equality.

The SQLite archives are downloaded/cached ONLY under
``%TEMP%/minicc-ext-cache/sqlite`` -- never inside the git working tree.
Only QEMU processes spawned here are managed (dynamic monitor port, private
temporary floppy copy).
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
import zipfile
import zlib
from pathlib import Path
from urllib.request import Request, urlopen

sys.path.insert(0, str(Path(__file__).resolve().parent))

from minicc_test import (  # noqa: E402
    FLOPPY_SIZE,
    FS_MAX_BYTES,
    FS_OFFSET,
    IMAGE,
    GuestSession,
    build_minifs,
    log_bytes,
    read_minifs,
)

ROOT = Path(__file__).resolve().parents[2]
HOST_EXE = ROOT / "c" / "minicc" / "build" / "minicc_host.exe"
BUILD_SCRIPT = ROOT / "c" / "minicc" / "build_minicc.py"
CLANG = Path(r"C:/msys64/ucrt64/bin/clang.exe")
DRIVER = ROOT / "c" / "tests" / "sqlite_minios_driver.c"
CACHE = Path(__import__("os").environ.get("TEMP", tempfile.gettempdir())) / \
    "minicc-ext-cache" / "sqlite"

UMP1_LIMIT = 0xEC000
MARK_BEGIN = b"__MINICC_BEGIN__\n"
MARK_END = b"__MINICC_END__\n"

SQLITE_A_URL = "https://sqlite.org/2026/sqlite-amalgamation-3540100.zip"
SQLITE_B_URL = "https://sqlite.org/2013/sqlite-amalgamation-3071700.zip"
SQLITE_B2_URL = "https://sqlite.org/sqlite-2.8.17.tar.gz"

# Full modern amalgamation: standard embedded configuration.
DEFS_LEVEL_A = [
    "-DSQLITE_THREADSAFE=0",
    "-DSQLITE_OS_OTHER=1",
    "-DSQLITE_OMIT_LOAD_EXTENSION=1",
    "-DSQLITE_DISABLE_LFS=1",
]

# Safe aggressive strip used to measure the modern core.  The SQLite parser
# emits unconditional calls for features removed by OMIT_VIRTUALTABLE /
# OMIT_VIEW / OMIT_ALTERTABLE / OMIT_PRAGMA / ... so those switches are not
# usable in a linkable parser build.
DEFS_STRIP54 = [
    "-DSQLITE_THREADSAFE=0",
    "-DSQLITE_OS_OTHER=1",
    "-DSQLITE_OMIT_LOAD_EXTENSION",
    "-DSQLITE_OMIT_WAL",
    "-DSQLITE_OMIT_UTF16",
    "-DSQLITE_OMIT_DEPRECATED",
    "-DSQLITE_OMIT_JSON",
    "-DSQLITE_OMIT_DATETIME_FUNCS",
    "-DSQLITE_OMIT_LOOKASIDE",
    "-DSQLITE_OMIT_BUILTIN_TEST",
    "-DSQLITE_DEFAULT_MEMSTATUS=0",
    "-DSQLITE_DISABLE_LFS=1",
    "-DSQLITE_OMIT_AUTOINCREMENT",
    "-DSQLITE_OMIT_AUTOVACUUM",
    "-DSQLITE_OMIT_BTREECOUNT",
    "-DSQLITE_OMIT_COMPLETE",
    "-DSQLITE_OMIT_DECLTYPE",
    "-DSQLITE_OMIT_EXPLAIN",
    "-DSQLITE_OMIT_FOREIGN_KEY",
    "-DSQLITE_OMIT_GET_TABLE",
    "-DSQLITE_OMIT_PROGRESS_CALLBACK",
    "-DSQLITE_OMIT_SCHEMA_PRAGMAS",
    "-DSQLITE_OMIT_SCHEMA_VERSION_PRAGMAS",
    "-DSQLITE_OMIT_SHARED_CACHE",
    "-DSQLITE_OMIT_TCL_VARIABLE",
    "-DSQLITE_OMIT_TEMPDB",
    "-DSQLITE_OMIT_TRACE",
    "-DSQLITE_OMIT_TRUNCATE_OPTIMIZATION",
]

# Old core: also remove the statement families whose generated parser switch
# arms still reference them.  The driver supplies unreachable link stubs and
# SQLITE_PRIVATE is opened up so those stubs bind.
#
# The M15 ISO C23 headers (<complex.h>, <fenv.h>, ...) grew rt_blob.bin by
# ~19 KiB, so 3.7.17 now needs ~971 KB and overruns the 944 KiB (0xEC000)
# Ring-3 code window by ~4.5 KiB.  These official 3.7.17 SQLITE_OMIT_*
# switches drop query-planner short-cuts (LIKE/BETWEEN/OR/XFER/automatic
# index), the integrity-check and pager/flag pragma bodies, the quickbalance
# btree writer and the authorizer callback.  They change only *how* SQLite
# reaches an answer, never the answer itself, so all 64 statements still run
# and stay byte-identical to host Clang.
DEFS_LEVEL_B_317 = DEFS_STRIP54 + [
    "-DSQLITE_PRIVATE=",
    "-DSQLITE_OMIT_ALTERTABLE",
    "-DSQLITE_OMIT_VIEW",
    "-DSQLITE_OMIT_ATTACH",
    "-DSQLITE_OMIT_ANALYZE",
    "-DSQLITE_OMIT_REINDEX",
    "-DSQLITE_OMIT_VACUUM",
    "-DSQLITE_OMIT_PRAGMA",
    "-DSQLITE_OMIT_VIRTUALTABLE",
    "-DSQLITE_OMIT_LIKE_OPTIMIZATION",
    "-DSQLITE_OMIT_AUTOMATIC_INDEX",
    "-DSQLITE_OMIT_BETWEEN_OPTIMIZATION",
    "-DSQLITE_OMIT_XFER_OPT",
    "-DSQLITE_OMIT_OR_OPTIMIZATION",
    "-DSQLITE_OMIT_QUICKBALANCE",
    "-DSQLITE_OMIT_INTEGRITY_CHECK",
    "-DSQLITE_OMIT_PAGER_PRAGMAS",
    "-DSQLITE_OMIT_FLAG_PRAGMAS",
    "-DSQLITE_OMIT_AUTHORIZATION",
    "-DSQLITE_MINIOS_STUBS=1",
]


class SqliteFailure(RuntimeError):
    pass


# ---------------------------------------------------------------------------
# Cache (outside the repository)
# ---------------------------------------------------------------------------

def ensure_zip(archive: str, url: str, subdir: str) -> Path:
    target = CACHE / subdir
    if (target / "sqlite3.c").is_file():
        return target
    CACHE.mkdir(parents=True, exist_ok=True)
    zpath = CACHE / archive
    if not zpath.is_file():
        print(f"[sqlite] downloading {url}")
        req = Request(url, headers={"User-Agent": "MiniCC-M14c/1.0"})
        with urlopen(req, timeout=90) as r, open(zpath, "wb") as f:
            shutil.copyfileobj(r, f)
    print(f"[sqlite] extracting {zpath} -> {target}")
    with zipfile.ZipFile(zpath) as zf:
        zf.extractall(CACHE)
    if not (target / "sqlite3.c").is_file():
        # Some archives nest one directory with a different name.
        found = list(CACHE.glob("*/sqlite3.c"))
        if not found:
            raise SqliteFailure(f"sqlite3.c not found after extracting {zpath}")
        target = found[0].parent
    return target


def run(cmd: list[str], cwd: Path, timeout: float = 900.0
        ) -> subprocess.CompletedProcess:
    return subprocess.run([str(c) for c in cmd], cwd=str(cwd),
                          capture_output=True, timeout=timeout)


def ensure_host_build() -> None:
    if not HOST_EXE.exists():
        print("[sqlite] minicc_host.exe missing; running --host build")
        subprocess.run([sys.executable, str(BUILD_SCRIPT), "--host"],
                       cwd=str(ROOT), check=True)


MINICC_LINE = re.compile(
    rb"\[minicc\] .*?: image_size=(\d+) bss_size=(-?\d+) text=(-?\d+) "
    rb"rodata=(-?\d+) data=(-?\d+)")


def parse_minicc_line(stdout: bytes) -> dict[str, int]:
    m = MINICC_LINE.search(stdout)
    if not m:
        raise SqliteFailure("could not parse MiniCC size report:\n"
                            + stdout.decode("utf-8", "replace")[-2000:])
    return {
        "image": int(m.group(1)),
        "bss": int(m.group(2)),
        "text": int(m.group(3)),
        "rodata": int(m.group(4)),
        "data": int(m.group(5)),
    }


def compress_umpz(raw: bytes) -> bytes:
    co = zlib.compressobj(9, zlib.DEFLATED, -15)
    payload = co.compress(raw) + co.flush()
    return (b"UMPZ" + struct.pack("<III", len(raw), len(payload),
                                  zlib.adler32(raw) & 0xFFFFFFFF) + payload)


# ---------------------------------------------------------------------------
# Level A
# ---------------------------------------------------------------------------

def level_a(td: Path, sdir: Path) -> dict[str, int]:
    src = sdir / "sqlite3.c"
    lines = len(src.read_text(encoding="utf-8", errors="replace").splitlines())
    if lines < 250000:
        raise SqliteFailure(f"modern sqlite3.c has only {lines} lines")
    drv = td / "level_a_driver.c"
    drv.write_text(
        '#include <stdio.h>\n'
        '#include "sqlite3.h"\n'
        'int sqlite3_os_init(void){return SQLITE_OK;}\n'
        'int sqlite3_os_end(void){return SQLITE_OK;}\n'
        'int main(void){printf("%s\\n", sqlite3_libversion());return 0;}\n',
        encoding="ascii")
    out = td / "sqlite_full.bin"
    cmd = [HOST_EXE, "--allow-large-image", "-o", out,
           *DEFS_LEVEL_A, "-I", sdir, src, drv]
    t0 = time.time()
    cp = run(cmd, td)
    elapsed = time.time() - t0
    text = (cp.stdout + cp.stderr).decode("utf-8", "replace")
    if cp.returncode != 0 or "error:" in text:
        raise SqliteFailure("Level A full modern SQLite compile failed:\n"
                            + text[-6000:])
    info = parse_minicc_line(cp.stdout)
    if not out.is_file():
        raise SqliteFailure("Level A produced no binary")
    info["seconds"] = int(elapsed * 1000)
    info["lines"] = lines
    info["raw"] = out.stat().st_size
    print(f"[sqlite] Level A: SQLite 3.54.1 {lines:,} lines compiled in "
          f"{elapsed:.1f}s -> image={info['image']:,} text={info['text']:,} "
          f"rodata={info['rodata']:,} data={info['data']:,} "
          f"bss={info['bss']:,}")
    return info


# ---------------------------------------------------------------------------
# Level B
# ---------------------------------------------------------------------------

def measure_stripped_54(td: Path, sdir: Path) -> dict[str, int] | None:
    drv = td / "level_b_measure.c"
    drv.write_text(
        '#include <stdio.h>\n'
        '#include "sqlite3.h"\n'
        'int sqlite3_os_init(void){return SQLITE_OK;}\n'
        'int sqlite3_os_end(void){return SQLITE_OK;}\n'
        'int main(void){printf("%s\\n", sqlite3_libversion());return 0;}\n',
        encoding="ascii")
    out = td / "sqlite_stripped54.bin"
    cmd = [HOST_EXE, "--allow-large-image", "-o", out,
           *DEFS_STRIP54, "-I", sdir, sdir / "sqlite3.c", drv]
    t0 = time.time()
    cp = run(cmd, td)
    text = (cp.stdout + cp.stderr).decode("utf-8", "replace")
    if cp.returncode != 0 or "error:" in text:
        print("[sqlite] stripped 3.54.1 measurement failed to compile; "
              "continuing to the compact fallback")
        return None
    info = parse_minicc_line(cp.stdout)
    info["raw"] = out.stat().st_size
    print(f"[sqlite] stripped 3.54.1: image={info['image']:,} "
          f"bss={info['bss']:,} total={info['image'] + info['bss']:,} "
          f"({time.time() - t0:.1f}s)")
    return info


def select_level_b(td: Path) -> tuple[Path, list[str], str]:
    sdir54 = ensure_zip("sqlite-amalgamation-3540100.zip", SQLITE_A_URL,
                        "sqlite-amalgamation-3540100")
    m54 = measure_stripped_54(td, sdir54)
    if m54 and m54["image"] + m54["bss"] <= UMP1_LIMIT:
        return sdir54, DEFS_STRIP54, "3.54.1"
    sdir317 = ensure_zip("sqlite-amalgamation-3071700.zip", SQLITE_B_URL,
                         "sqlite-amalgamation-3071700")
    return sdir317, DEFS_LEVEL_B_317, "3.7.17"


def build_host_level_b(td: Path, sdir: Path, defs: list[str]) -> bytes:
    exe = td / "sqlite_host.exe"
    cmd = [CLANG, "-std=c23", "-O0", "-w", *defs, "-I", sdir,
           "-I", ROOT / "c" / "tests", sdir / "sqlite3.c", DRIVER,
           "-o", exe]
    cp = run(cmd, td, timeout=600.0)
    if cp.returncode != 0:
        raise SqliteFailure("host Clang SQLite build failed:\n"
                            + cp.stderr.decode("utf-8", "replace")[-4000:])
    cp = run([exe], td, timeout=120.0)
    if cp.returncode != 0:
        raise SqliteFailure(f"host SQLite workload exited {cp.returncode}")
    return cp.stdout.replace(b"\r\n", b"\n")


def build_guest_level_b(td: Path, sdir: Path, defs: list[str]
                        ) -> tuple[Path, dict[str, int], float]:
    out = td / "SQLITE.BIN"
    cmd = [HOST_EXE, "-o", out, "-DMINICC_GUEST=1", *defs,
           "-I", sdir, "-I", ROOT / "c" / "tests",
           sdir / "sqlite3.c", DRIVER]
    t0 = time.time()
    cp = run(cmd, td, timeout=900.0)
    elapsed = time.time() - t0
    text = (cp.stdout + cp.stderr).decode("utf-8", "replace")
    if cp.returncode != 0 or "error:" in text:
        raise SqliteFailure("MiniCC Level B compile failed:\n"
                            + text[-6000:])
    info = parse_minicc_line(cp.stdout)
    if info["image"] + info["bss"] > UMP1_LIMIT:
        raise SqliteFailure(
            f"Level B image does not fit the UMP1 window: "
            f"{info['image'] + info['bss']:,} > {UMP1_LIMIT:,}")
    info["raw"] = out.stat().st_size
    return out, info, elapsed


def run_guest(td: Path, binary: Path) -> bytes:
    files = read_minifs(IMAGE)
    for name in list(files):
        if name != "SHELL.MEX":
            files.pop(name, None)
    files["SQLITE.BIN"] = binary.read_bytes()
    fs = build_minifs(files)
    data = bytearray(IMAGE.read_bytes())
    data[FS_OFFSET:FS_OFFSET + FS_MAX_BYTES] = bytes(FS_MAX_BYTES)
    data[FS_OFFSET:FS_OFFSET + len(fs)] = fs
    if len(data) != FLOPPY_SIZE:
        raise SqliteFailure("private floppy changed size")
    image = td / "sqlite-minios.img"
    image.write_bytes(data)
    log = td / "sqlite-serial.log"
    try:
        with GuestSession(image, log, readonly=True, boot_wait=6.0) as s:
            time.sleep(1.0)
            before = len(log_bytes(log))
            print("[sqlite] guest: exec SQLITE.BIN")
            s.hmp.type("exec SQLITE.BIN\n")
            deadline = time.time() + 180.0
            blob = b""
            while time.time() < deadline:
                blob = log_bytes(log)[before:]
                if MARK_END in blob:
                    break
                time.sleep(0.25)
            else:
                tail = log_bytes(log)[-2000:].decode("ascii", "replace")
                raise SqliteFailure("timeout waiting for the guest SQL "
                                    "workload; serial tail:\n" + tail)
            start = blob.find(MARK_BEGIN)
            end = blob.find(MARK_END, start if start >= 0 else 0)
            if start < 0 or end < 0:
                raise SqliteFailure("guest transcript has no markers; tail:\n"
                                    + blob[-2000:].decode("ascii", "replace"))
            out = blob[start:end + len(MARK_END)]
            try:
                s.hmp.cmd("quit")
            except Exception:
                pass
            return out.replace(b"\r\n", b"\n")
    finally:
        try:
            image.unlink()
        except OSError:
            pass


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--skip-guest", action="store_true")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    ensure_host_build()
    if not IMAGE.exists() or IMAGE.stat().st_size != FLOPPY_SIZE:
        raise SqliteFailure("MiniOS-C.img is missing or was modified")
    td = Path(tempfile.mkdtemp(prefix="minicc-sqlite-"))
    try:
        # Level A ---------------------------------------------------------
        sdir54 = ensure_zip("sqlite-amalgamation-3540100.zip", SQLITE_A_URL,
                            "sqlite-amalgamation-3540100")
        a = level_a(td, sdir54)

        # Level B ---------------------------------------------------------
        sdir_b, defs_b, version = select_level_b(td)
        print(f"[sqlite] Level B engine: SQLite {version}")
        host = build_host_level_b(td, sdir_b, defs_b)
        binary, b, elapsed = build_guest_level_b(td, sdir_b, defs_b)
        raw = binary.read_bytes()
        packed = compress_umpz(raw)
        print(f"[sqlite] Level B: raw={len(raw):,} image={b['image']:,} "
              f"bss={b['bss']:,} total={b['image'] + b['bss']:,} "
              f"UMPZ={len(packed):,} compile={elapsed:.1f}s")
        if args.skip_guest:
            print("[sqlite] --skip-guest: compile phase passed")
            return 0
        guest = run_guest(td, binary)
        (td / "sqlite-host.txt").write_bytes(host)
        (td / "sqlite-guest.txt").write_bytes(guest)
        queries = sum(1 for line in host.splitlines()
                      if line.startswith(b"OK ") or line.startswith(b"ERR "))
        for token in (b"COUNT1|16\n", b"AFTER-ROLLBACK1|0\n",
                      b"AFTER-COMMIT2|15\n", b"DONE\n"):
            if token not in host:
                raise SqliteFailure(f"SQL workload self-check missing {token!r}")
        if host != guest:
            hl = host.split(b"\n")
            gl = guest.split(b"\n")
            detail = "line counts differ"
            for i in range(max(len(hl), len(gl))):
                h = hl[i] if i < len(hl) else b"<missing>"
                g = gl[i] if i < len(gl) else b"<missing>"
                if h != g:
                    detail = (f"first diff line {i}: "
                              f"clang={h[:200]!r} minicc={g[:200]!r}")
                    break
            raise SqliteFailure(f"SQLite output MISMATCH ({detail})")
        print(f"\nSQLITE DIFF PASS: Level A SQLite 3.54.1 "
              f"({a['lines']:,} lines) full compile; Level B SQLite {version} "
              f"in-guest :memory: SQL ({queries} statements, "
              f"{len(host)} output bytes) matches host Clang verbatim")
        return 0
    finally:
        if args.keep:
            print(f"[sqlite] kept temporary directory {td}")
        else:
            shutil.rmtree(td, ignore_errors=True)


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except SqliteFailure as exc:
        print(f"[sqlite] FAIL: {exc}", file=sys.stderr)
        raise SystemExit(1)
