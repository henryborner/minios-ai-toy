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
import smoke_test as s  # noqa: E402


def main():
    log = Path(tempfile.mkdtemp()) / "modaltest.log"
    p, h = s.boot(str(ROOT / "MiniOS-C.img"), log, "MiniOS-modaltest")
    try:
        h.type("modaltest\n")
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
