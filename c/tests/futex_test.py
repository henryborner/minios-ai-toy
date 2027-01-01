#!/usr/bin/env python3
"""MiniOS futex + user mutex/condvar end-to-end test.

Runs FUTEX.MEX (sdk_fixtures/futex_test.c) from a separate FAT32 test disk
(D:) while booting the production image read-only.  The fixture covers the
F1-F25 matrix from
docs/futex-sync-design.zh-CN.md; its F17/F17b checks block on a mutex/condvar
and are interrupted with Ctrl-C injected through the QEMU monitor.

Run: python c/tests/futex_test.py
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

FIXTURE = HERE / "sdk_fixtures" / "futex_test.c"
GUEST_TIMEOUT = 480

EXPECTED = (
    "f01_again",
    "f02_basic_wake",
    "f03_timeout",
    "f04_multi_wake_count",
    "f05_address_isolation",
    "f06_cross_vm",
    "f07_invalid_args",
    "f08_consecutive",
    "f09_huge_timeout",
    "f10_tiny_timeout",
    "f11_race",
    "f12_kill_waiter",
    "f13_leader_exit",
    "f14_slot_reuse",
    "f15_table_grow",
    "f16_stop_cont",
    "f26_cont_before_deadline",
    "f27_cont_infinite_wake",
    "f28_wake_while_stopped",
    "f17_sigint_mutex",
    "f17b_sigint_cond",
    "f17c_sigint_beats_timeout",
    "f18_expired_not_woken",
    "f19_mutex_exclusion",
    "f20_trylock_contention",
    "f21_cond_signal",
    "f22_lost_wake",
    "f23_bounded_queue",
    "f24_broadcast_64",
    "f25_lifecycle",
)


def _run_fixture(session, log: Path) -> tuple[bytes, bool, bool, bool]:
    """Run D:/FUTEX.MEX, inject Ctrl-C for F17/F17b/F17c, collect output."""
    offset = base.log_size(log)
    print("[futex-test] guest> D:/FUTEX.MEX", flush=True)
    session.hmp.type("D:/FUTEX.MEX\n")
    sent1 = False
    sent2 = False
    sent3 = False
    deadline = time.monotonic() + GUEST_TIMEOUT
    while True:
        data = base.log_bytes(log)[offset:]
        # The fixture prints READY 1 / READY 2 immediately before it enters
        # the respective blocking syscall.  Let it reach the wait first so
        # SIGINT arrives while the task is actually blocked in futex_wait.
        if not sent1 and b"[futex] SIGINT READY 1" in data:
            time.sleep(0.25)
            session.hmp.key("ctrl-c")
            sent1 = True
            print("[futex-test] injected Ctrl-C for mutex wait (F17)",
                  flush=True)
        if not sent2 and b"[futex] SIGINT READY 2" in data:
            time.sleep(0.25)
            session.hmp.key("ctrl-c")
            sent2 = True
            print("[futex-test] injected Ctrl-C for cond wait (F17b)",
                  flush=True)
        if not sent3 and b"[futex] SIGINT READY 3" in data:
            time.sleep(0.05)
            session.hmp.key("ctrl-c")
            sent3 = True
            print("[futex-test] injected Ctrl-C while stopped (F17c)",
                  flush=True)
        if (b"[futex] ALL PASS" in data or
                b"[futex] ALL FAIL" in data):
            time.sleep(0.3)
            data = base.log_bytes(log)[offset:]
            return data, sent1, sent2, sent3
        if not session.alive():
            raise AssertionError("QEMU died during the futex test")
        if time.monotonic() > deadline:
            tail = data[-2000:].decode("ascii", "replace")
            raise AssertionError(
                f"futex fixture timed out after {GUEST_TIMEOUT}s; "
                f"last serial tail:\n{tail}")
        time.sleep(0.05)


def main() -> int:
    image = base.IMAGE
    if not image.exists():
        raise SystemExit(f"missing {image}; run python c/build_c.py first")
    if image.stat().st_size != base.FLOPPY_SIZE:
        raise SystemExit(f"{image.name} is {image.stat().st_size} B, "
                         f"expected {base.FLOPPY_SIZE} B")
    before_hash = base.sha256(image)
    td = Path(tempfile.mkdtemp(prefix="minios-futex-"))
    print(f"[futex-test] private work dir: {td}", flush=True)
    try:
        out = td / "FUTEX.MEX"
        base.must_run([sys.executable, base.SDK, "build", FIXTURE,
                       "-o", out, "--slim", "-O1", "--name", "FUTEX"])
        print(f"[futex-test] FUTEX.MEX: {out.stat().st_size:,} B", flush=True)
        testdisk = test_disk.build(td / "TESTDISK.IMG",
                                   {"FUTEX.MEX": out})
        print(f"[futex-test] FAT32 test disk: {testdisk.stat().st_size:,} B",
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
            data, sent1, sent2, sent3 = _run_fixture(session, log)
            text = data.decode("ascii", "replace")
            print(text, flush=True)
            if not session.alive():
                raise AssertionError("QEMU died during the futex test")
            if not sent1 or not sent2 or not sent3:
                raise AssertionError(
                    "did not observe all SIGINT READY markers "
                    f"(sent1={sent1}, sent2={sent2}, sent3={sent3})")
            missing = []
            for name in EXPECTED:
                if not re.search(
                        rb"\[futex\] " + re.escape(name.encode()) + rb"\s+PASS",
                        data):
                    missing.append(name)
            if missing:
                raise AssertionError(
                    "fixture did not report PASS for: " + ", ".join(missing))
            for line in data.splitlines():
                if line.startswith(b"[futex]") and b"FAIL" in line:
                    raise AssertionError(
                        "fixture reported a failure: "
                        + line.decode("ascii", "replace"))
            if b"[futex] ALL PASS" not in data:
                raise AssertionError("fixture did not reach ALL PASS")

        if base.sha256(image) != before_hash:
            raise AssertionError("the production MiniOS-C.img was modified!")
        print("\n[futex-test] ALL PASS: futex + mutex/cond checks "
              f"({len(EXPECTED)} cases)")
        return 0
    except Exception:
        for log in td.glob("serial*.log"):
            tail = base.log_bytes(log)[-8000:].decode("ascii", "replace")
            if tail:
                print(f"\n[futex-test] {log.name} tail:\n{tail}")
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
        print(f"\n[futex-test] FAIL: {exc}", file=sys.stderr)
        sys.exit(1)
