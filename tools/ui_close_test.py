#!/usr/bin/env python3
"""Manual/CI regression: real WM [x] click on a v2.1 canvas window.

Boots MiniOS, starts CLOSETEST.MEX, moves the PS/2 pointer from its initial
screen-center position to the first canvas window's title-bar [x], clicks, and
expects the guest to print [closetest] PASS.

The coordinates are for the 1024x768 desktop layout (window cascade at
208,96, title close button around 493,112).  Re-run with a screenshot first if
the window layout changes.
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
    log = td / "closetest.log"
    app = ROOT / "c" / "build" / "closetest.mex"
    if not app.is_file():
        raise SystemExit(f"missing {app}; run python c/build_c.py first")
    # FAT32 test disks use flat 8.3 names; the MEX app_name inside stays
    # CLOSETEST.
    disk = test_disk.build(td / "TESTDISK.IMG", {"CLOSET.MEX": app})
    p, h = s.boot(str(ROOT / "MiniOS-C.img"), log, "MiniOS-closetest",
                  extra_drives=[disk])
    try:
        if not test_disk.wait_mount(log, "D", 20.0):
            raise AssertionError("CLOSETEST test disk was not mounted as D:")
        h.type("D:/CLOSET.MEX\n")
        time.sleep(0.6)
        # Pointer starts at screen center (512,384); move to (493,112).
        h.cmd("mouse_move -19 -272")
        time.sleep(0.25)
        h.cmd("mouse_button 1")
        time.sleep(0.08)
        h.cmd("mouse_button 0")
        time.sleep(5.0)
        data = log.read_bytes() if log.exists() else b""
        ok = b"[closetest] PASS" in data
        print("ui_close_test:", "PASS" if ok else "FAIL")
        return 0 if ok else 1
    finally:
        p.terminate()
        try:
            p.wait(timeout=5)
        except Exception:
            p.kill()


if __name__ == "__main__":
    raise SystemExit(main())
