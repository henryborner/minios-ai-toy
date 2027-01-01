#!/usr/bin/env python3
"""MiniOS shared-address-space user-thread end-to-end test.

Runs THREAD.MEX (sdk_fixtures/thread_test.c) from a separate FAT32 test disk
(D:) while booting the production image read-only, and checks the
`[thread] <name> PASS` lines.

Run: python c/tests/thread_test.py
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

FIXTURE = HERE / "sdk_fixtures" / "thread_test.c"
GUEST_TIMEOUT = 360

EXPECTED = (
    "t1_create_join",
    "t2_arg_passing",
    "t3_atomic_40000",
    "t4_join_blocks",
    "t5_spinlock_yield",
    "t6_stack_isolation",
    "t7_invalid_create",
    "t8_invalid_join",
    "t9_cycles_no_leak",
    "t10_shared_memory",
    "t11_per_thread_fds",
    "t12_leader_exit_kills",
    "t13_kill_leader_group",
    "t14_kill_worker_only",
    "t15_worker_output",
    "t17_pid_vs_tid",
    "t18_thread_exit",
    "t20_worker_kill_leader",
    "t21_bad_status_out",
    "t22_zombie_retention",
    "t24_leader_exit_joiner",
    "t25_task_table_grow",
    "t26_worker_sys_exit",
    "t27_leader_exit_zombie",
)


def main() -> int:
    image = base.IMAGE
    if not image.exists():
        raise SystemExit(f"missing {image}; run python c/build_c.py first")
    if image.stat().st_size != base.FLOPPY_SIZE:
        raise SystemExit(f"{image.name} is {image.stat().st_size} B, "
                         f"expected {base.FLOPPY_SIZE} B")
    before_hash = base.sha256(image)
    td = Path(tempfile.mkdtemp(prefix="minios-thread-"))
    print(f"[thread-test] private work dir: {td}", flush=True)
    try:
        out = td / "THREAD.MEX"
        base.must_run([sys.executable, base.SDK, "build", FIXTURE,
                       "-o", out, "--slim", "-O1", "--name", "THREAD"])
        print(f"[thread-test] THREAD.MEX: {out.stat().st_size:,} B", flush=True)
        testdisk = test_disk.build(td / "TESTDISK.IMG",
                                   {"THREAD.MEX": out})
        print(f"[thread-test] FAT32 test disk: {testdisk.stat().st_size:,} B",
              flush=True)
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
                session, "D:/THREAD.MEX", b"[thread] ALL", GUEST_TIMEOUT,
                "D:/THREAD.MEX")
            text = data.decode("ascii", "replace")
            print(text, flush=True)
            if not session.alive():
                raise AssertionError("QEMU died during the thread test")
            missing = []
            for name in EXPECTED:
                if not re.search(
                        rb"\[thread\] " + name.encode() + rb"\s+PASS", data):
                    missing.append(name)
            if missing:
                raise AssertionError(
                    "fixture did not report PASS for: " + ", ".join(missing))
            if b"[thread]" in data and b"FAIL" in data:
                raise AssertionError("fixture reported a failure")
            if b"[thread] from-worker" not in data:
                raise AssertionError("worker serial output was not observed")
            if b"[thread] ALL PASS" not in data:
                raise AssertionError("fixture did not reach ALL PASS")
        if base.sha256(image) != before_hash:
            raise AssertionError("the production MiniOS-C.img was modified!")
        print("\n[thread-test] ALL PASS: user threads (stage B/C) checks")
        return 0
    except Exception:
        for log in td.glob("serial*.log"):
            tail = base.log_bytes(log)[-8000:].decode("ascii", "replace")
            if tail:
                print(f"\n[thread-test] {log.name} tail:\n{tail}")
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
        print(f"\n[thread-test] FAIL: {exc}", file=sys.stderr)
        sys.exit(1)
