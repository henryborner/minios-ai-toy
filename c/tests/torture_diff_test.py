#!/usr/bin/env python3
"""MiniCC M14a adversarial differential torture harness.

Each `c/tests/torture/torture_NN_*.c` batch contains many independent test
cases in one translation unit.  The file must compile and run under three
independent implementations:

  * golden reference (default) - host Clang `-std=c23` (x86-64 Windows LLP64)
  * golden reference (optional) - WSL Ubuntu GCC 15.2.0 + GLIBC 2.43
                                 `-std=c23` (x86-64 Linux LP64)
  * system under test          - `c/minicc/build/minicc_host.exe` emitting a
                                 UMP1 binary that runs inside MiniOS under QEMU

Every case prints exactly one deterministic line::

    CASE <id>: <hex-or-string>

The harness compares every line emitted by the MiniCC/MiniOS build against the
selected reference build(s), verbatim.  A compile error, a missing case, a
crash or a single differing hex digit fails the run.

`--oracle clang` (the default) reproduces the historical Clang-only behaviour
and never touches WSL.  `--oracle wsl-gcc` uses only the Linux reference, which
implements the complete ISO C23 hosted library (<stdbit.h>, `%b`/`%wN`,
`call_once`, `free_sized`, the const-preserving `_Generic` string macros,
`timespec_getres`, `fegetmode`/`fesetmode`, `mbrtoc8`/`c8rtomb`, `*_WIDTH`,
C23 compound literal storage-class specifiers, ...).  `--oracle both` requires
a 100% three-way match between Clang, WSL GCC and MiniCC.

The corpus avoids pointer-size dependent results so ILP32 (i386) MiniCC,
LLP64 (x86-64 Windows) Clang and LP64 (x86-64 Linux) GCC produce identical
text.  Only QEMU processes spawned by this script are managed, every boot
uses a dynamically allocated monitor port and a private temporary floppy
copy.  The WSL oracle stages its tar payload on stdin and compiles/runs every
selected batch inside one `sh -c` invocation, with an EXIT trap that always
removes the scratch directory (this also keeps the distro from idling out).
"""
from __future__ import annotations

import argparse
import io
import re
import secrets
import shutil
import subprocess
import sys
import tarfile
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from minicc_test import (  # noqa: E402  (reuse the audited test helpers)
    FLOPPY_SIZE,
    FS_MAX_BYTES,
    IMAGE,
    GuestSession,
    build_minifs,
    inject,
    log_bytes,
    log_size,
    read_minifs,
)

ROOT = Path(__file__).resolve().parents[2]
TORTURE_DIR = Path(__file__).resolve().parent / "torture"
HOST_EXE = ROOT / "c" / "minicc" / "build" / "minicc_host.exe"
BUILD_SCRIPT = ROOT / "c" / "minicc" / "build_minicc.py"
CLANG = Path(r"C:\msys64\ucrt64\bin\clang.exe")

# M18: optimisation flag handed to every MiniCC invocation.  The default keeps
# the exact unoptimized `-O0` behaviour; `--opt -O1` exercises the optimizer.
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

WSL_DISTRO = "Ubuntu"
WSL_ROOT = "/tmp/minicc-wsl-torture"

BATCHES = [
    ("torture_01_int.c", "TORT01.BIN", 1),
    ("torture_02_ctrl.c", "TORT02.BIN", 2),
    ("torture_03_ptr.c", "TORT03.BIN", 3),
    ("torture_04_agg.c", "TORT04.BIN", 4),
    ("torture_05_pp.c", "TORT05.BIN", 5),
    ("torture_06_fp_vla.c", "TORT06.BIN", 6),
    ("torture_07_c23.c", "TORT07.BIN", 7),
    ("torture_08_c23_n3220.c", "TORT08.BIN", 8),
    ("torture_09_c23_headers.c", "TORT09.BIN", 9),
    ("torture_10_c23_stdlib.c", "TORT10.BIN", 10),
    ("torture_11_c23_complex.c", "TORT11.BIN", 11),
]

CASE_RE = re.compile(rb"(?m)^CASE (\d+): (.*)$")
DONE_RE = re.compile(rb"(?m)^DONE (\d+)$")

MIN_CASES = 120


class TortureFailure(RuntimeError):
    pass


def parse_cases(data: bytes) -> dict[int, str]:
    found: dict[int, str] = {}
    for raw_id, value in CASE_RE.findall(data):
        cid = int(raw_id)
        text = value.decode("ascii", "replace")
        if cid in found:
            raise TortureFailure(f"duplicate CASE {cid}: "
                                 f"{found[cid]!r} vs {text!r}")
        found[cid] = text
    return found


def run(cmd: list[str], cwd: Path, timeout: float = 180.0) -> subprocess.CompletedProcess:
    return subprocess.run(cmd, cwd=str(cwd), text=True, capture_output=True,
                          timeout=timeout)


def host_reference(td: Path, src: Path) -> dict[int, str]:
    exe = td / (src.stem + ".host.exe")
    cp = run([str(CLANG), "-std=c23", "-O0", "-w", str(src), "-o", str(exe)],
             td)
    if cp.returncode != 0:
        raise TortureFailure(
            f"host Clang rejected {src.name}:\n{cp.stdout}{cp.stderr}")
    cp = run([str(exe)], td, timeout=120.0)
    if cp.returncode != 0:
        raise TortureFailure(
            f"host reference for {src.name} exited {cp.returncode}:\n"
            f"{cp.stdout}{cp.stderr}")
    return parse_cases(cp.stdout.encode("ascii", "replace"))


# ---------------------------------------------------------------------------
# WSL Ubuntu GCC 15.2.0 + GLIBC 2.43 oracle
# ---------------------------------------------------------------------------

def wsl_call(script: str, payload: bytes | None = None,
             timeout: float = 240.0) -> subprocess.CompletedProcess:
    """Run one `sh -c` script inside the WSL distro.

    `--exec` is required: without it wsl.exe joins the trailing argv with
    spaces and hands the result to the distro's shell, which re-parses (and
    therefore expands and destroys) `$d`, quotes and `||` in our script.
    `--exec` passes argv through verbatim.

    WSL prints a harmless UTF-16LE proxy notice on stderr on this machine, so
    callers must key off the exit status and stdout only; stderr bytes are
    diagnostic material and are never parsed (see `_stderr_text`).
    """
    return subprocess.run(["wsl", "-d", WSL_DISTRO, "--exec", "sh", "-c", script],
                          input=payload, capture_output=True, timeout=timeout)


def wsl_available() -> bool:
    exe = shutil.which("wsl")
    if not exe:
        return False
    try:
        cp = wsl_call("gcc -dumpfullversion -dumpversion", timeout=120.0)
    except (OSError, subprocess.SubprocessError):
        return False
    return cp.returncode == 0


def _stderr_text(cp: subprocess.CompletedProcess) -> str:
    """Decode WSL's mixed UTF-16LE + UTF-8 stderr stream.

    WSL prints its proxy notice as UTF-16LE before handing the pipe to `sh`,
    which (like `gcc`) writes ordinary UTF-8.  Lines are therefore split on
    the single `0x0A` byte that both encodings share and each piece is decoded
    according to its own encoding.  A UTF-16LE newline is the pair `0A 00`, so
    the split leaves a dangling NUL at the head of the following line; that
    byte is dropped before the (UTF-8) remainder is decoded.  Decoding the
    mixed stream as one encoding used to turn `sh` errors into CJK mojibake.
    """
    raw = cp.stderr or b""
    if not raw:
        return ""
    lines: list[str] = []
    for index, chunk in enumerate(raw.split(b"\n")):
        if index and chunk[:1] == b"\x00":
            # High byte of the UTF-16LE "\n\x00" that was just consumed.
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


BATCH_BEGIN = "===WSL_BATCH_BEGIN "
BATCH_END = "===WSL_BATCH_END "


def _split_batch_stdout(out: bytes) -> tuple[dict[str, bytearray], set[str]]:
    """Split one WSL stdout stream into per-batch sections and finished names.

    Each batch is bounded by `===WSL_BATCH_BEGIN <name>===` and
    `===WSL_BATCH_END <name>===` lines emitted by the WSL shell, so the CASE
    lines of one binary can never be confused with those of another.  A batch
    whose END marker is absent either failed to compile, failed to run, or
    never started at all.
    """
    sections: dict[str, bytearray] = {}
    ended: set[str] = set()
    current: str | None = None
    begin = BATCH_BEGIN.encode()
    end = BATCH_END.encode()
    for line in out.splitlines(keepends=True):
        tag = line.strip()
        if tag.startswith(begin) and tag.endswith(b"==="):
            current = tag[len(begin):-3].decode("ascii", "replace")
            sections[current] = bytearray()
        elif tag.startswith(end) and tag.endswith(b"==="):
            ended.add(tag[len(end):-3].decode("ascii", "replace"))
            current = None
        elif current is not None:
            sections[current].extend(line)
    return sections, ended


class WslOracle:
    """Stage, compile and run every batch inside a single WSL invocation.

    WSL2 powers an idle distro -- and its `/tmp` tmpfs -- down after roughly
    eight seconds without processes.  Staging the payload first and then
    spending >8s on eleven host Clang references left the scratch directory
    unguarded, so by the time the WSL compile ran the VM had already shut down,
    /tmp had been wiped, and `sh` reported `cd: can't cd to
    /tmp/minicc-wsl-torture-...`.  Everything runs in one `sh -c` here: one
    startup instead of thirteen (about 10x faster) and a live process from the
    tar extraction until the last binary exits, which makes the oracle immune
    to the idle timeout.  An EXIT trap always removes the scratch directory,
    even when a compile or a run fails.
    """

    def __init__(self) -> None:
        self.dir = f"{WSL_ROOT}-{secrets.token_hex(6)}"
        self._invoked = False

    def _script(self, src_names: list[str]) -> str:
        """Build the single `sh -c` script that does the whole run."""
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
            lines.extend([
                f"echo '{BATCH_BEGIN}{src_name}==='",
                f'gcc -std=c23 -O0 -w -D_ISOC23_SOURCE -I"$d" {src_name} '
                f"-o {exe} -lm || exit 93",
                f"./{exe} || exit 94",
                f"echo '{BATCH_END}{src_name}==='",
            ])
        return "\n".join(lines)

    def run(self, files: dict[str, bytes],
            src_names: list[str]) -> dict[str, dict[int, str]]:
        cp = wsl_call(self._script(src_names), _tar_bytes(files),
                      timeout=240.0 + 120.0 * len(src_names))
        # The EXIT trap has fired by now (success, failure or signal), so the
        # best-effort cleanup in close() is no longer needed.
        self._invoked = True
        out = cp.stdout or b""
        sections, ended = _split_batch_stdout(out)
        cases: dict[str, dict[int, str]] = {}
        for src_name in src_names:
            if src_name not in ended:
                if src_name not in sections:
                    raise TortureFailure(
                        f"WSL staging failed before {src_name} "
                        f"(rc={cp.returncode}):\n{_stderr_text(cp)}")
                block = bytes(sections[src_name])
                kind = "run" if b"CASE " in block else "compile"
                raise TortureFailure(
                    f"WSL gcc {kind} failure for {src_name} "
                    f"(rc={cp.returncode}):\n"
                    f"{block.decode('utf-8', 'replace')}{_stderr_text(cp)}")
            cases[src_name] = parse_cases(bytes(sections[src_name]))
        if cp.returncode != 0:
            raise TortureFailure(
                f"WSL oracle exited {cp.returncode} after every batch:\n"
                f"{_stderr_text(cp)}")
        return cases

    def close(self) -> None:
        if self._invoked:
            return
        try:
            wsl_call(f"rm -rf {self.dir}", timeout=120.0)
        except (OSError, subprocess.SubprocessError):
            pass


def minicc_build(td: Path, src: Path, out: Path) -> None:
    cp = run([str(HOST_EXE), *OPT_FLAGS, "-o", str(out), str(src)], td)
    if cp.returncode != 0:
        raise TortureFailure(
            f"MiniCC rejected {src.name} (rc={cp.returncode}):\n"
            f"{cp.stdout}{cp.stderr}")
    if not out.exists() or out.stat().st_size < 32:
        raise TortureFailure(f"MiniCC produced no image for {src.name}")
    head = out.read_bytes()[:4]
    if head != b"UMP1":
        raise TortureFailure(f"{out.name} is not a UMP1 image: {head!r}")


def guest_run(td: Path, images: list[tuple[str, int]]) -> dict[str, dict[int, str]]:
    """Boot one private floppy image, exec every binary, collect CASE lines."""
    if not IMAGE.exists():
        raise TortureFailure(f"missing {IMAGE}")
    if IMAGE.stat().st_size != FLOPPY_SIZE:
        raise TortureFailure("MiniOS-C.img has an unexpected size")

    additions = [(name, td / name) for name, _ in images]
    image = inject(IMAGE, additions, td)
    log = td / "torture-serial.log"
    per_batch: dict[str, dict[int, str]] = {}
    try:
        with GuestSession(image, log, readonly=True, boot_wait=5.0) as session:
            for name, done_id in images:
                offset = log_size(log)
                print(f"[torture] guest: exec {name}")
                session.hmp.type(f"exec {name}\n")
                token = f"DONE {done_id}".encode()
                deadline = time.time() + 60.0
                while time.time() < deadline:
                    chunk = log_bytes(log)[offset:]
                    if token in chunk:
                        break
                    time.sleep(0.15)
                else:
                    tail = log_bytes(log)[-1500:].decode("ascii", "replace")
                    raise TortureFailure(
                        f"{name} did not finish (missing {token!r}); "
                        f"serial tail:\n{tail}")
                per_batch[name] = parse_cases(log_bytes(log)[offset:])
                time.sleep(0.45)
            session.hmp.cmd("quit")
    finally:
        try:
            image.unlink()
        except OSError:
            pass
    return per_batch


def diff_cases(label: str, left: dict[int, str],
               right: dict[int, str]) -> list[str]:
    """Compare two CASE maps and return human readable failure lines."""
    problems: list[str] = []
    extra = sorted(cid for cid in right if cid not in left)
    missing = sorted(cid for cid in left if cid not in right)
    bad = sorted(cid for cid in left
                 if cid in right and right[cid] != left[cid])
    if missing:
        problems.append(f"{label}: missing CASE ids {missing}")
    if extra:
        problems.append(f"{label}: unexpected CASE ids {extra}")
    for cid in bad:
        problems.append(f"{label}: CASE {cid}: {left[cid]} != "
                        f"{right[cid]}")
    return problems


def main() -> int:
    global OPT_FLAGS

    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--only", default="",
                    help="comma separated batch numbers, e.g. 1,3")
    ap.add_argument("--oracle", choices=("clang", "wsl-gcc", "both"),
                    default="clang",
                    help="reference implementation(s) to compare against "
                         "(default: clang)")
    ap.add_argument("--skip-guest", action="store_true",
                    help="only build + run the reference oracle(s)")
    ap.add_argument("--opt", default="-O0", metavar="FLAG",
                    help="MiniCC optimisation flag, e.g. -O1 (default: -O0)")
    ap.add_argument("--keep", action="store_true",
                    help="keep the temporary directory")
    ap.add_argument("--verbose", action="store_true")
    args = ap.parse_args(_opt_argv(sys.argv[1:]))
    OPT_FLAGS = [args.opt] if args.opt else []

    wanted = {int(x) for x in args.only.split(",") if x.strip()}
    batches = [b for b in BATCHES if not wanted or b[2] in wanted]
    if not batches:
        raise SystemExit("no batches selected")

    use_clang = args.oracle in ("clang", "both")
    use_wsl = args.oracle in ("wsl-gcc", "both")

    wsl_oracle: WslOracle | None = None
    if use_wsl:
        if not wsl_available():
            raise TortureFailure(
                f"WSL distro {WSL_DISTRO!r} with gcc is not available; "
                f"use --oracle clang")
        wsl_oracle = WslOracle()

    if not HOST_EXE.exists() and not args.skip_guest:
        print("[torture] minicc_host.exe missing; running --host build")
        subprocess.run([sys.executable, str(BUILD_SCRIPT), "--host"],
                       cwd=str(ROOT), check=True)

    raw_td = tempfile.mkdtemp(prefix="minicc-torture-")
    td = Path(raw_td)
    failures: list[str] = []
    total = 0
    ref_names: list[str] = []
    try:
        shutil.copyfile(TORTURE_DIR / "tcommon.h", td / "tcommon.h")
        staged = {"tcommon.h": (TORTURE_DIR / "tcommon.h").read_bytes()}
        for src_name, _bin, _num in batches:
            staged[src_name] = (TORTURE_DIR / src_name).read_bytes()
        wsl_names = [src_name for src_name, _bin, _num in batches]

        refs: dict[str, dict[str, dict[int, str]]] = {}
        if use_clang:
            ref_names.append("clang")
            refs["clang"] = {}
            for src_name, _bin, _num in batches:
                src = TORTURE_DIR / src_name
                print(f"[torture] host Clang: {src_name}")
                refs["clang"][src_name] = host_reference(td, src)
                total += len(refs["clang"][src_name])
        if wsl_oracle is not None:
            ref_names.append("wsl-gcc")
            print(f"[torture] WSL {WSL_DISTRO} gcc -std=c23: staging "
                  f"{len(staged)} files and running {len(wsl_names)} batches "
                  f"in one WSL invocation ({wsl_oracle.dir})")
            refs["wsl-gcc"] = wsl_oracle.run(staged, wsl_names)
            for src_name in wsl_names:
                cases = refs["wsl-gcc"][src_name]
                print(f"[torture] WSL gcc -std=c23: {src_name}: "
                      f"{len(cases)} cases")
                if not use_clang:
                    total += len(cases)

        if args.skip_guest:
            for left, right in (("clang", "wsl-gcc"),):
                if left in refs and right in refs:
                    for src_name, _bin, _num in batches:
                        failures.extend(diff_cases(
                            f"{src_name} [{left} vs {right}]",
                            refs[left][src_name], refs[right][src_name]))
            print(f"[torture] oracle lines: {total}")
            if failures:
                print("\n[torture] FAIL")
                for f in failures:
                    print("  " + f)
                return 1
            return 0

        images: list[tuple[str, int]] = []
        for src_name, bin_name, num in batches:
            src = TORTURE_DIR / src_name
            out = td / bin_name
            print(f"[torture] MiniCC: {src_name} -> {bin_name}")
            minicc_build(td, src, out)
            images.append((bin_name, num))

        # The floppy-sized MiniFS region cannot hold every batch at once now
        # that the corpus has grown to eleven binaries.  Boot once per group
        # of binaries that fits comfortably alongside the base image contents.
        base_fs = len(build_minifs(read_minifs(IMAGE)))
        budget = FS_MAX_BYTES - base_fs - 16384
        if budget <= 0:
            raise TortureFailure("base MiniFS leaves no room for torture images")
        groups: list[list[tuple[str, int]]] = []
        current: list[tuple[str, int]] = []
        current_bytes = 0
        for img in images:
            size = (td / img[0]).stat().st_size
            if current and current_bytes + size > budget:
                groups.append(current)
                current = []
                current_bytes = 0
            current.append(img)
            current_bytes += size
        if current:
            groups.append(current)

        guest: dict[str, dict[int, str]] = {}
        for index, group in enumerate(groups, 1):
            total_bytes = sum((td / n).stat().st_size for n, _ in group)
            print(f"[torture] boot {index}/{len(groups)}: {len(group)} "
                  f"binaries, {total_bytes:,} bytes")
            guest.update(guest_run(td, group))

        # Reference-versus-reference agreement (only meaningful for `both`).
        for i, left in enumerate(ref_names):
            for right in ref_names[i + 1:]:
                for src_name, _bin, _num in batches:
                    failures.extend(diff_cases(
                        f"{src_name} [{left} vs {right}]",
                        refs[left][src_name], refs[right][src_name]))

        for src_name, bin_name, _num in batches:
            g_all = guest.get(bin_name, {})
            clean = True
            for name in ref_names:
                h = refs[name][src_name]
                problems = diff_cases(f"{src_name} [{name} vs minicc]",
                                      h, g_all)
                if problems:
                    clean = False
                    failures.extend(problems)
                if args.verbose and problems:
                    for cid in sorted(h):
                        mark = "  " if h[cid] == g_all.get(cid) else "!!"
                        print(f"  {mark} CASE {cid}: {name}={h[cid]} "
                              f"guest={g_all.get(cid)}")
            if clean and ref_names:
                print(f"[torture] {src_name}: "
                      f"{len(refs[ref_names[0]][src_name])}/"
                      f"{len(refs[ref_names[0]][src_name])} match")

        if not wanted and total < MIN_CASES:
            failures.append(
                f"corpus only defines {total} cases, need {MIN_CASES}")
    finally:
        if wsl_oracle is not None:
            wsl_oracle.close()
        if args.keep:
            print(f"[torture] kept temporary directory {td}")
        else:
            shutil.rmtree(td, ignore_errors=True)

    if failures:
        print("\n[torture] FAIL")
        for f in failures:
            print("  " + f)
        return 1
    if args.oracle == "clang":
        print(f"\nTORTURE DIFF PASS: {total}/{total} CASES MATCH CLANG -std=c23")
    elif args.oracle == "wsl-gcc":
        print(f"\nTORTURE DIFF PASS: {total}/{total} CASES MATCH "
              f"WSL {WSL_DISTRO} GCC -std=c23 (GLIBC)")
    else:
        print(f"\nTORTURE DIFF PASS: {total}/{total} CASES MATCH "
              f"CLANG == WSL {WSL_DISTRO} GCC -std=c23 (GLIBC) == "
              f"MiniOS MiniCC")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except TortureFailure as exc:
        print(f"[torture] FAIL: {exc}", file=sys.stderr)
        raise SystemExit(1)
