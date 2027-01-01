#!/usr/bin/env python3
"""Kernel pipe endpoint reference counting, dup and multi reader/writer test.

Runs PIREF.MEX (sdk_fixtures/pipe_ref_test.c) from a separate FAT32 test disk
(D:) while booting the production image read-only, and checks the
`[piperef] <name> PASS` lines printed by the fixture (T1-T19 of
docs/pipe-refcount-design.zh-CN.md).

Run: python c/tests/pipe_refcount_test.py
"""
from __future__ import annotations

import re
import shutil
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))
import sdk_mex_test as base  # noqa: E402
import test_disk  # noqa: E402

FIXTURE = HERE / "sdk_fixtures" / "pipe_ref_test.c"

EXPECTED = (
    "t1_multi_writer",
    "t2_multi_reader",
    "t3_dup_write",
    "t4_dup_read_exit",
    "t5_dup_limit",
    "t6_non_holder_close",
    "t7_permission",
    "t8_reset_invalidates",
    "t9_writer_epipe",
    "t10_no_leak",
    "t12_reset_wakes_waiter",
    "t13_owner_close_unheld",
    "t14a_owner_exit_plain",
    "t14b_owner_exit_holder",
    "t15_kill_holder",
    "t16_stdio_other_pipe",
    "t17_stdio_close",
    "t18_dup_closed_end",
    "t19a_same_task_both",
    "t19b_pipe_in_eq_out",
)


def main() -> int:
    image = base.IMAGE
    if not image.exists():
        raise SystemExit(f"missing {image}; run python c/build_c.py first")
    if image.stat().st_size != base.FLOPPY_SIZE:
        raise SystemExit(f"{image.name} is {image.stat().st_size} B, "
                         f"expected {base.FLOPPY_SIZE} B")
    before_hash = base.sha256(image)
    td = Path(tempfile.mkdtemp(prefix="minios-piperef-"))
    print(f"[piperef-test] private work dir: {td}", flush=True)
    try:
        out = td / "PIREF.MEX"
        base.must_run([sys.executable, base.SDK, "build", FIXTURE,
                       "-o", out, "--slim", "-O1", "--name", "PIREF"])
        size = out.stat().st_size
        print(f"[piperef-test] PIREF.MEX: {size:,} B", flush=True)
        testdisk = test_disk.build(td / "TESTDISK.IMG",
                                   {"PIREF.MEX": out})
        print(f"[piperef-test] FAT32 test disk: "
              f"{testdisk.stat().st_size:,} B", flush=True)
        if base.sha256(image) != before_hash:
            raise AssertionError("the production MiniOS-C.img was modified!")

        log = td / "serial.log"
        with base.GuestSession(image, log,
                               extra_drives=[testdisk]) as session:
            base.wait_serial(log, b"[mouse]", 0, 45, "kernel boot marker")
            if not test_disk.wait_mount(log, "D", 20.0):
                raise AssertionError("the FAT32 test disk was not mounted as D:")
            time.sleep(1.5)
            _offset, data = base.guest_cmd(
                session, "D:/PIREF.MEX", b"[piperef] ALL", 360,
                "D:/PIREF.MEX")
            text = data.decode("ascii", "replace")
            print(text, flush=True)
            if not session.alive():
                raise AssertionError("QEMU died during the pipe test")
            missing = []
            for name in EXPECTED:
                if not re.search(
                        rb"\[piperef\] " + name.encode() + rb"\s+PASS", data):
                    missing.append(name)
            if missing:
                raise AssertionError(
                    "fixture did not report PASS for: " + ", ".join(missing))
            if b"FAIL" in data or b"[piperef] ALL PASS" not in data:
                raise AssertionError("fixture reported a failure")
        if base.sha256(image) != before_hash:
            raise AssertionError("the production MiniOS-C.img was modified!")
        print("\n[piperef-test] ALL PASS: pipe reference counting, dup and "
              "multi reader/writer checks")
        return 0
    except Exception:
        for log in td.glob("serial*.log"):
            tail = base.log_bytes(log)[-6000:].decode("ascii", "replace")
            if tail:
                print(f"\n[piperef-test] {log.name} tail:\n{tail}")
        raise
    finally:
        for proc in base.SPAWNED_QEMU:
            if proc.poll() is None:
                try:
                    proc.kill()
                    proc.wait(timeout=5)
                except Exception:
                    pass
        shutil.rmtree(td, ignore_errors=True)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except AssertionError as exc:
        print(f"\n[piperef-test] FAIL: {exc}", file=sys.stderr)
        sys.exit(1)
