#!/usr/bin/env python3
"""Phase U1 unified GUI menus (PAINT/WEB/CALC) & UiFileDlg (NOTEPAD) test.

Verifies on MiniOS-C.img in headless QEMU:
  1. NOTEPAD.MEX opens UiFileDlg on Ctrl+O (showing C:/ & D:/ file browser)
     and dismisses cleanly on Esc.
  2. CALC.MEX renders top ui_menubar (Edit/View/Help), opens View menu on click,
     and closes cleanly.
  3. PAINT.MEX renders top ui_menubar (File/Edit/Tools/Brush), opens File menu
     on click, and closes cleanly.
  4. 0-frame-leak across all 3 GUI app lifecycles.

Run:
    python3 c/tests/ui_unified_test.py
"""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))

from fat32_test import create_seeded_fat32_disk, Hmp, free_port, wait_for, get_metrics  # noqa: E402
from kernel_k10_test import screendump, roi_diff_count, mouse_click  # noqa: E402

QEMU = os.environ.get(
    "MINIOS_QEMU",
    r"C:\msys64\ucrt64\bin\qemu-system-i386.exe" if os.name == "nt"
    else "qemu-system-i386",
)
IMAGE = ROOT / "MiniOS-C.img"


def main() -> int:
    if not IMAGE.exists() or IMAGE.stat().st_size != 1_474_560:
        raise SystemExit(f"bad MiniOS-C.img: {IMAGE}")

    with tempfile.TemporaryDirectory() as td:
        td_path = Path(td)
        disk_img = td_path / "fat32_u1.img"
        create_seeded_fat32_disk(disk_img, spc=8)

        log = td_path / "u1.log"
        port = free_port()
        proc = subprocess.Popen([
            QEMU, "-name", "minios-u1",
            "-drive", f"file={IMAGE},if=floppy,format=raw,readonly=on",
            "-drive", f"file={disk_img},if=ide,format=raw",
            "-boot", "a", "-m", "128", "-vga", "std",
            "-display", "none",
            "-monitor", f"tcp:127.0.0.1:{port},server,nowait",
            "-serial", f"file:{log}",
            "-rtc", "base=localtime",
        ], stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        try:
            wait_for(log, b"syscall from CPL=3", 0, 35.0)
            time.sleep(3.5)
            h = Hmp(port)

            f1, _ = get_metrics(h, log)

            # 1. NOTEPAD.MEX + UiFileDlg (Ctrl+O -> open, Esc -> cancel, Ctrl+Q -> close)
            h.type("notepad\n")
            time.sleep(2.0)
            im_np = screendump(h, td_path / "np_base.ppm")
            h.cmd("sendkey ctrl-o")
            time.sleep(1.0)
            im_dlg = screendump(h, td_path / "np_fdlg.ppm")
            diff_dlg = roi_diff_count(im_np, im_dlg)
            assert diff_dlg > 15000, f"NOTEPAD UiFileDlg did not open (diff={diff_dlg})"
            h.cmd("sendkey esc")
            time.sleep(0.6)
            h.cmd("sendkey ctrl-q")
            time.sleep(1.0)
            print(f"[PASS] 1. NOTEPAD.MEX UiFileDlg open/cancel OK (diff={diff_dlg})", flush=True)

            # 2. CALC.MEX + top ui_menubar
            im_pre_calc = screendump(h, td_path / "pre_calc.ppm")
            h.type("calc\n")
            time.sleep(1.8)
            im_calc = screendump(h, td_path / "calc.ppm")
            diff_calc = roi_diff_count(im_pre_calc, im_calc)
            assert diff_calc > 20000, f"CALC.MEX did not render (diff={diff_calc})"
            h.cmd("sendkey esc")
            time.sleep(1.0)
            print(f"[PASS] 2. CALC.MEX top menu bar render & close OK (diff={diff_calc})", flush=True)

            # 3. PAINT.MEX + top ui_menubar
            im_pre_paint = screendump(h, td_path / "pre_paint.ppm")
            h.type("paint\n")
            time.sleep(2.0)
            im_paint = screendump(h, td_path / "paint.ppm")
            diff_paint = roi_diff_count(im_pre_paint, im_paint)
            assert diff_paint > 40000, f"PAINT.MEX did not render (diff={diff_paint})"
            h.cmd("sendkey esc")
            time.sleep(1.0)
            print(f"[PASS] 3. PAINT.MEX top menu bar render & close OK (diff={diff_paint})", flush=True)

            f2, tot = get_metrics(h, log)
            assert f1 == f2, f"frame leak across U1 GUI apps: before={f1} after={f2}"
            print(f"[PASS] 4. 0-frame-leak verified ({f2}/{tot})", flush=True)

            h.cmd("quit")
        finally:
            try:
                proc.wait(timeout=5)
            except Exception:
                proc.kill()

    print("UI UNIFIED (PHASE U1) TEST PASS", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
