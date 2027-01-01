#!/usr/bin/env python3
"""Regression: clicking the owner while an app-modal is open must be ignored.

Boots MiniOS, starts MODALTEST.MEX, clicks the owner's left content edge
(outside the modal rectangle), and expects [modaltest] PASS.  Coordinates are
for the 1024x768 cascade used by the test app.
"""
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "c" / "tests"))
import smoke_test as s  # noqa: E402
import test_disk  # noqa: E402


def main():
    td = Path(tempfile.mkdtemp())
    log = td / "modaltest.log"
    app = ROOT / "c" / "build" / "modaltest.mex"
    if not app.is_file():
        raise SystemExit(f"missing {app}; run python c/build_c.py first")
    # FAT32 test disks use flat 8.3 names; the MEX app_name inside stays
    # MODALTEST.
    disk = test_disk.build(td / "TESTDISK.IMG", {"MODALT.MEX": app})
    p, h = s.boot(str(ROOT / "MiniOS-C.img"), log, "MiniOS-modaltest",
                  extra_drives=[disk])
    try:
        if not test_disk.wait_mount(log, "D", 20.0):
            raise AssertionError("MODALTEST test disk was not mounted as D:")
        h.type("D:/MODALT.MEX\n")
        time.sleep(0.7)
        # Pointer starts at (512,384); owner left-body point (215,140).
        h.cmd("mouse_move -297 -244")
        time.sleep(0.25)
        h.cmd("mouse_button 1")
        time.sleep(0.08)
        h.cmd("mouse_button 0")
        time.sleep(3.5)
        data = log.read_bytes() if log.exists() else b""
        ok = b"[modaltest] PASS" in data
        print("ui_modal_test:", "PASS" if ok else "FAIL")
        return 0 if ok else 1
    finally:
        p.terminate()
        try:
            p.wait(timeout=5)
        except Exception:
            p.kill()


if __name__ == "__main__":
    raise SystemExit(main())
