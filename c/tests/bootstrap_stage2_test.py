#!/usr/bin/env python3
"""M13b: verify a REAL stage-2 MiniCC (cc2.bin) inside MiniOS.

The stage-1 compiler on the host (`minicc_host.exe`) compiles all twelve
`c/minicc/src/*.c` translation units with `-DMINICC_GUEST` and emits
`c/minicc/build/cc2.bin`.  That image is then UMPZ-compressed, injected into a
private temporary floppy as `CC.BIN`, and booted under QEMU.  Everything the
guest compiles from that point on is produced by the MiniCC-compiled compiler
itself, not by clang and not by the host binary:

    HELLO.C DRAW.C M6.C M7.C M8.C M9.C M10.C M11.C C23.C
    cc -run RUNME.C alpha 42 -flag

Every QEMU process is spawned here on a dynamically allocated monitor port and
is reaped through the HMP `quit` command (or this process object only).  No
other QEMU instance is ever touched.
"""
from __future__ import annotations

import argparse
import hashlib
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import minicc_test as mt  # noqa: E402

ROOT = mt.ROOT
MINICC = ROOT / "c" / "minicc"
SRC_DIR = MINICC / "src"
GEN_DIR = MINICC / "gen"
CC2 = MINICC / "build" / "cc2.bin"
UMPZ_LOAD_MAX = 0x00380000
# M15: the compressed payload is staged in MODULE_HEAP (1 MiB) when it cannot
# share the 3.5 MiB BIG_CODE_PHYS window (0x400000..0x780000) with the inflated
# image.
UMPZ_SCRATCH_MAX = 0x00100000

STAGE2_SOURCES = sorted(SRC_DIR.glob("*.c"))

INJECTED_SOURCES = [
    ("M6.C", mt.GUEST_M6_C),
    ("M7.C", mt.GUEST_M7_C),
    ("M8.C", mt.GUEST_M8_C),
    ("M9.C", mt.GUEST_M9_C),
    ("M10.C", mt.GUEST_M10_C),
    ("M11.C", mt.GUEST_M11_C),
    ("C23.C", mt.GUEST_C23_C),
    ("RUNME.C", mt.GUEST_RUNME_C),
]


def compress_umpz(raw: bytes) -> tuple[bytes, int]:
    compressor = zlib.compressobj(level=9, wbits=-15)
    payload = compressor.compress(raw) + compressor.flush()
    header = b"UMPZ" + struct.pack("<III", len(raw), len(payload),
                                   zlib.adler32(raw) & 0xFFFFFFFF)
    return header + payload, len(payload)


def build_stage2() -> bytes:
    if not mt.HOST_EXE.exists():
        raise SystemExit(f"missing stage-1 compiler {mt.HOST_EXE}; "
                         "run: python c/minicc/build_minicc.py --host")
    if len(STAGE2_SOURCES) != 13:
        raise SystemExit(
            f"expected 13 c/minicc/src/*.c files, found {len(STAGE2_SOURCES)}")
    cmd = [
        str(mt.HOST_EXE),
        "-DMINICC_GUEST",
        "-O1",
        f"-I{SRC_DIR}",
        f"-I{GEN_DIR}",
        "-o", str(CC2),
        *map(str, STAGE2_SOURCES),
    ]
    print("[m13b] stage-1 (host) compiles stage-2: "
          f"{len(STAGE2_SOURCES)} translation units")
    result = subprocess.run(cmd, capture_output=True, text=True)
    sys.stdout.write(result.stdout)
    sys.stderr.write(result.stderr)
    if result.returncode != 0:
        raise SystemExit(f"stage-2 compilation failed (exit "
                         f"{result.returncode})")
    raw = CC2.read_bytes()
    if raw[:4] != b"UMP1":
        raise SystemExit("cc2.bin has no UMP1 header")
    entry, image, bss, _heap, ro = struct.unpack_from("<IIIII", raw, 4)
    if ro != 0 or entry >= image or len(raw) != image:
        raise SystemExit(f"bad cc2.bin header: entry={entry} image={image} "
                         f"file={len(raw)} ro={ro}")
    if image + bss > UMPZ_LOAD_MAX:
        raise SystemExit(f"cc2.bin image+bss {image + bss} exceeds "
                         f"0x{UMPZ_LOAD_MAX:x}")
    stats = parse_stats(result.stdout)
    print(f"[m13b] cc2.bin: file={len(raw):,} B image_size={image:,} "
          f"bss_size={bss:,} entry_offset={entry}")
    print(f"[m13b] cc2.bin sections: text={stats['text']:,} "
          f"rodata={stats['rodata']:,} data={stats['data']:,}")
    print(f"[m13b] cc2.bin SHA-256: {hashlib.sha256(raw).hexdigest()}")
    return raw


def parse_stats(text: str) -> dict[str, int]:
    out: dict[str, int] = {}
    for token in ("text", "rodata", "data"):
        marker = f"{token}="
        pos = text.rfind(marker)
        if pos < 0:
            raise SystemExit(f"cannot find {token}= in stage-1 output")
        pos += len(marker)
        end = pos
        while end < len(text) and text[end].isdigit():
            end += 1
        out[token] = int(text[pos:end])
    return out


def run_stage2_suite(td: Path, cc2_raw: bytes, scale: float) -> None:
    packed, payload = compress_umpz(cc2_raw)
    if len(cc2_raw) > UMPZ_LOAD_MAX:
        raise SystemExit(
            f"cc2.bin raw image {len(cc2_raw):,} B exceeds the 3.5 MiB code "
            f"window 0x{UMPZ_LOAD_MAX:x}")
    if payload > UMPZ_SCRATCH_MAX:
        raise SystemExit(
            f"UMPZ payload {payload:,} B exceeds the 1 MiB MODULE_HEAP "
            f"scratch window 0x{UMPZ_SCRATCH_MAX:x}")
    print(f"[m13b] cc2.bin -> UMPZ {len(packed):,} B "
          f"(payload {payload:,} B, staging = "
          f"{'in-place' if len(cc2_raw) + payload <= UMPZ_LOAD_MAX else 'MODULE_HEAP'})")

    cc2_umpz = td / "CC2.UMPZ"
    cc2_umpz.write_bytes(packed)

    additions: list[tuple[str, Path]] = [("CC.BIN", cc2_umpz)]
    for name, text in INJECTED_SOURCES:
        path = td / name
        path.write_text(text, encoding="ascii")
        additions.append((name, path))

    image = mt.inject(mt.IMAGE, additions, td)
    log = td / "stage2.log"
    print("[m13b] booting private floppy with CC.BIN = MiniCC-built cc2.bin")

    def timeout(base: float) -> float:
        return base * scale

    with mt.GuestSession(image, log, readonly=True) as s:
        mt.guest_compile(s, "HELLO.C", "HELLO.BIN", timeout(base=300))
        mt.guest_exec(s, "HELLO.BIN", "[minicc-hello] PASS")
        time.sleep(0.4)

        mt.guest_compile(s, "DRAW.C", "DRAW.BIN", timeout(base=300))
        mt.guest_exec(s, "DRAW.BIN", "[minicc-draw] PASS")
        time.sleep(0.4)

        mt.guest_compile(s, "M6.C", "M6.BIN", timeout(base=300))
        mt.guest_exec(s, "M6.BIN", "[minicc-m6] PASS")
        time.sleep(0.4)

        mt.guest_compile(s, "M7.C", "M7.BIN", timeout(base=300))
        mt.guest_exec(s, "M7.BIN", "[minicc-m7] PASS")
        time.sleep(0.4)

        mt.guest_compile(s, "M8.C", "M8.BIN", timeout(base=300))
        mt.guest_exec(s, "M8.BIN", "[minicc-m8] PASS")
        time.sleep(0.4)

        mt.guest_compile(s, "M9.C", "M9.BIN", timeout(base=360))
        mt.guest_exec(s, "M9.BIN", "[minicc-m9] PASS")
        time.sleep(0.4)

        mt.guest_compile(s, "M10.C", "M10.BIN", timeout(base=480))
        mt.guest_exec(s, "M10.BIN", "[minicc-m10] PASS")
        time.sleep(0.4)

        mt.guest_compile(s, "M11.C", "M11.BIN", timeout(base=600))
        mt.guest_exec(s, "M11.BIN", "[minicc-m11] PASS")
        time.sleep(0.4)

        mt.guest_compile(s, "C23.C", "C23.BIN", timeout(base=600))
        mt.guest_exec(s, "C23.BIN", "[minicc-c23] PASS")
        time.sleep(0.4)

        mt.guest_cc_run(s, "RUNME.C", "alpha 42 -flag", timeout(base=600))

    text = mt.log_bytes(log)
    required = (
        b"[minicc-hello] PASS", b"[minicc-draw] PASS",
        b"[minicc-m6] PASS", b"[minicc-m7] PASS", b"[minicc-m8] PASS",
        b"[minicc-m9] PASS", b"[minicc-m10] PASS", b"[minicc-m11] PASS",
        b"[minicc-c23] PASS", b"[minicc-run] PASS", b"[minicc] RUN OK",
    )
    missing = [t.decode() for t in required if t not in text]
    if missing:
        raise AssertionError("stage-2 suite missing: " + ", ".join(missing))
    print("[m13b] STAGE-2 PASS: all 10 in-guest C23 compilations/executions "
          "were produced by the MiniCC-built cc2.bin")


def main() -> int:
    parser = argparse.ArgumentParser(description="M13b stage-2 self-hosting")
    parser.add_argument("--timeout-scale", type=float, default=1.0,
                        help="multiply every guest compile timeout")
    parser.add_argument("--no-build", action="store_true",
                        help="reuse the existing c/minicc/build/cc2.bin")
    args = parser.parse_args()

    if not mt.IMAGE.exists():
        raise SystemExit(f"missing {mt.IMAGE}")
    if mt.IMAGE.stat().st_size != mt.FLOPPY_SIZE:
        raise SystemExit("MiniOS-C.img has an unexpected size")

    t0 = time.time()
    cc2_raw = CC2.read_bytes() if args.no_build else build_stage2()
    if args.no_build:
        print(f"[m13b] reusing cc2.bin: {len(cc2_raw):,} B, SHA-256 "
              f"{hashlib.sha256(cc2_raw).hexdigest()}")

    with tempfile.TemporaryDirectory(prefix="m13b-stage2-") as raw_td:
        td = Path(raw_td)
        try:
            run_stage2_suite(td, cc2_raw, args.timeout_scale)
        finally:
            mt.assert_no_stray_qemu(td)
    print(f"[m13b] done in {time.time() - t0:.1f}s; temporary floppy removed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
