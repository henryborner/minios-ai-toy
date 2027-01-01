#!/usr/bin/env python3
"""Separate FAT32 test disk (D:) for MiniOS test fixtures.

Test binaries and test data must not live inside the 1.44 MB system floppy.
The production ``MiniOS-C.img`` is attached read-only; tests build a temporary
40 MB MBR/FAT32 image with ``fat32_image.py`` and attach it as drive D:.

The builder accepts flat 8.3 names in the root directory, matching the
existing ``fat32_image.Fat32Image`` constraints.  Example::

    import test_disk
    test_disk.build(td / "TESTDISK.IMG",
                    {"FUTEX.MEX": td / "FUTEX.MEX"})
    with base.GuestSession(base.IMAGE, log,
                           extra_drives=[td / "TESTDISK.IMG"]) as s:
        base.wait_serial(log, b"[mouse]", 0, 45, "kernel boot marker")
        assert test_disk.wait_mount(log, "D", 20.0)
        base.guest_cmd(s, "D:/FUTEX.MEX", b"[futex] ALL", 300)

``fat32_image.py`` is deliberately minimal and has no LFN support; use short
ASCII fixture names.  Images are disposable temporary files.

100% original MIT code.
"""
from __future__ import annotations

import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import fat32_image  # noqa: E402

LEGACY_BUILD_NAMES = {
    "DISK.BIN": "disk_task.bin",
    "MODTEST.BIN": "modtest.bin",
    "UMTEST.BIN": "umtest.bin",
    "PARENT.BIN": "parent.bin",
    "PARENT2.BIN": "parent_block.bin",
    "FD.BIN": "fd_test.bin",
    "CHILD5.BIN": "child5.bin",
    "STATUS.BIN": "parent_status.bin",
    "RAMFS.BIN": "ramfs_test.bin",
    "ARG.BIN": "arg_child.bin",
    "ARGS.BIN": "parent_args.bin",
    "HEAP.BIN": "heap_test.bin",
    "TERM.BIN": "term_test.bin",
    "BIGARG.BIN": "bigarg.bin",
    "BIGWRITE.BIN": "bigwrite.bin",
    "DIR.BIN": "dir_test.bin",
    "SPIN.BIN": "spin_test.bin",
    "BIG512.BIN": "big512.bin",
    "BRK.BIN": "brk_test.bin",
    "CRASH.BIN": "crash_test.bin",
    "DIV0.BIN": "div0_test.bin",
}


def build(out: Path, files: dict[str, bytes | bytearray | str | Path]) -> Path:
    """Build a FAT32 test disk at *out* containing *files* in insertion order.

    Values may be bytes, bytearray, a string (UTF-8 encoded), or a Path whose
    bytes are read from disk.  Names are upper-cased because the root uses
    short 8.3 entries.
    """
    out = Path(out)
    out.parent.mkdir(parents=True, exist_ok=True)
    payload: dict[str, bytes] = {}
    for name, source in files.items():
        key = name.upper()
        if key in payload:
            raise ValueError(f"duplicate test-disk file: {key}")
        if isinstance(source, Path):
            data = source.read_bytes()
        elif isinstance(source, str):
            data = source.encode("utf-8")
        elif isinstance(source, (bytes, bytearray)):
            data = bytes(source)
        else:
            raise TypeError(f"unsupported test-disk payload for {name}: "
                            f"{type(source).__name__}")
        payload[key] = data
    if not payload:
        raise ValueError("test disk has no files")
    fat32_image.build_image(out, payload)
    return out


def legacy_payloads(build_dir: Path) -> dict[str, Path]:
    """Return the legacy debug/test payload map from a c/build directory.

    These files are intentionally no longer packed into the product image.
    Developers who want the old ``modtest``/``big512``/``utest``/``uargs``
    built-in commands to work can build this set on a test disk::

        files = test_disk.legacy_payloads(ROOT / "c" / "build")
        test_disk.build(out, files)

    Missing build products are silently skipped; ``build_c.py`` normally
    produces all of them.  ``TEST.TXT`` is also included from ``c/test.txt``
    when present.
    """
    build_dir = Path(build_dir)
    files: dict[str, Path] = {}
    for disk_name, build_name in LEGACY_BUILD_NAMES.items():
        source = build_dir / build_name
        if source.is_file():
            files[disk_name] = source
    test_txt = build_dir.parent / "test.txt"
    if test_txt.is_file():
        files["TEST.TXT"] = test_txt
    return files


def wait_mount(log: Path, letter: str = "D", timeout: float = 20.0) -> bool:
    """Wait for the kernel's ``[blk] mounted <letter>:`` boot marker."""
    token = f"[blk] mounted {letter}:".encode("ascii")
    deadline = time.time() + timeout
    while time.time() < deadline:
        if log.exists() and token in log.read_bytes():
            return True
        time.sleep(0.1)
    return False


if __name__ == "__main__":
    import tempfile

    with tempfile.TemporaryDirectory(prefix="minios-testdisk-") as raw:
        td = Path(raw)
        img = build(td / "TESTDISK.IMG", {"TEST.TXT": "hello test disk\n"})
        if img.stat().st_size <= 33_000_000:
            raise SystemExit("test disk image unexpectedly small")
        print(f"[test-disk] built {img.name}: {img.stat().st_size:,} B")
