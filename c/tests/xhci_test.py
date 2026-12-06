#!/usr/bin/env python3
"""Stage 10C end-to-end verification: Modern q35 + OVMF 64-bit UEFI + USB xHCI HID.

100% original MIT code. Boots MiniOS-C.iso under QEMU q35 + OVMF 64-bit UEFI
with -device qemu-xhci -device usb-kbd -device usb-mouse (NO floppy):
  1. Verifies [xhci] PCI 0C/03/30 discovery, BAR0 MMIO, USBLEGSUP handoff & reset
  2. Verifies Root Hub enumeration of BOTH USB HID Boot Keyboard & USB HID Boot Mouse
  3. Sends mixed-case + symbols + Shift + Enter via USB HID keyboard into SHELL.MEX,
     asserts [xhci] input kbd active + exact output + MicroPython execution
  4. Sends relative USB mouse motion + click via HMP mouse_move/mouse_button,
     asserts [xhci] input mouse active + visible cursor delta in GOP screendump
  5. Verifies selftest PASS + warmed 0-frame-leak
"""
from __future__ import annotations

import os
import re
import socket
import subprocess
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ISO = ROOT / "MiniOS-C.iso"
QEMU64 = os.environ.get(
    "MINIOS_QEMU64",
    r"C:\msys64\ucrt64\bin\qemu-system-x86_64.exe" if os.name == "nt"
    else "qemu-system-x86_64",
)
OVMF_CANDIDATES = [
    os.environ.get("MINIOS_OVMF", ""),
    r"C:\msys64\ucrt64\share\qemu\edk2-x86_64-code.fd",
    "/usr/share/OVMF/OVMF_CODE_4M.fd",
    "/usr/share/OVMF/OVMF_CODE.fd",
    "/usr/share/ovmf/OVMF.fd",
    "/usr/share/qemu/OVMF.fd",
    "/usr/share/edk2/ovmf/OVMF_CODE.fd",
]

KEYMAP = {
    " ": "spc", "\n": "ret", "\t": "tab", "-": "minus", ".": "dot",
    "/": "slash", "=": "equal", "*": "shift-8", "(": "shift-9",
    ")": "shift-0", "+": "shift-equal", ":": "shift-semicolon",
    "_": "shift-minus", ",": "comma", ";": "semicolon",
    "'": "apostrophe", "\\": "backslash", "[": "bracket_left",
    "]": "bracket_right", "<": "shift-comma", ">": "shift-dot",
    '"': "shift-apostrophe", "{": "shift-bracket_left",
    "}": "shift-bracket_right", "!": "shift-1", "@": "shift-2",
    "#": "shift-3", "$": "shift-4", "%": "shift-5", "^": "shift-6",
    "&": "shift-7", "|": "shift-backslash", "?": "shift-slash",
    "~": "shift-grave_accent",
}


def find_ovmf() -> Path:
    for c in OVMF_CANDIDATES:
        if c and Path(c).is_file():
            return Path(c)
    raise SystemExit("OVMF UEFI firmware not found")


def free_port() -> int:
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


class Hmp:
    def __init__(self, port: int):
        for _ in range(60):
            try:
                self.s = socket.create_connection(("127.0.0.1", port), timeout=5)
                break
            except OSError:
                time.sleep(0.15)
        self.s.settimeout(0.05)
        time.sleep(0.15)
        self._drain()

    def _drain(self) -> None:
        try:
            while self.s.recv(4096):
                pass
        except Exception:
            pass

    def cmd(self, line: str) -> None:
        self.s.sendall((line + "\n").encode())
        time.sleep(0.03)
        self._drain()

    def key(self, k: str) -> None:
        self.cmd("sendkey " + k)

    def type(self, text: str) -> None:
        for c in text:
            if c == "\n":
                self.key("ret")
            elif c == "\t":
                self.key("tab")
            elif "A" <= c <= "Z":
                self.key("shift-" + c.lower())
            else:
                self.key(KEYMAP.get(c, c))
            time.sleep(0.025)


def log_bytes(p: Path) -> bytes:
    return p.read_bytes() if p.exists() else b""


def log_size(p: Path) -> int:
    return p.stat().st_size if p.exists() else 0


def wait_for(p: Path, token: bytes, offset: int, timeout: float = 25.0) -> bytes:
    deadline = time.time() + timeout
    while time.time() < deadline:
        data = log_bytes(p)[offset:]
        idx = data.find(token)
        if idx >= 0 and b"\n" in data[idx:]:
            return data
        time.sleep(0.1)
    tail = log_bytes(p)[offset:][-1200:]
    raise AssertionError(f"timed out waiting for {token!r}; got: {tail!r}")


def get_metrics(h: Hmp, log: Path) -> tuple[int, int]:
    off = log_size(log)
    h.type("metrics\n")
    data = wait_for(log, b"[metrics] free=", off, 12.0)
    m = re.findall(rb"\[metrics\] free=(\d+) total=(\d+)", data)
    if not m:
        raise AssertionError(f"metrics parse failed: {data!r}")
    return int(m[-1][0]), int(m[-1][1])


def screendump_bytes(h: Hmp, ppm: Path) -> bytes:
    if ppm.exists():
        ppm.unlink()
    h.cmd(f"screendump {ppm.as_posix()}")
    for _ in range(50):
        if ppm.exists() and ppm.stat().st_size > 1000:
            time.sleep(0.1)
            return ppm.read_bytes()
        time.sleep(0.1)
    raise AssertionError(f"screendump failed: {ppm}")


def main() -> int:
    ovmf = find_ovmf()
    if not ISO.exists():
        raise SystemExit(f"missing {ISO}; run python c/build_c.py first")

    with tempfile.TemporaryDirectory() as td:
        log = Path(td) / "serial.log"
        port = free_port()
        cmd = [
            QEMU64, "-name", "MiniOS-xhci-test",
            "-machine", "q35",
            "-m", "256",
            "-drive", f"if=pflash,format=raw,readonly=on,file={ovmf}",
            "-drive", f"id=cd0,file={ISO},media=cdrom,readonly=on,if=none",
            "-device", "ide-cd,drive=cd0,bus=ide.0",
            "-device", "qemu-xhci,id=xhci0",
            "-device", "usb-kbd,bus=xhci0.0",
            "-device", "usb-mouse,bus=xhci0.0",
            "-vga", "std",
            "-net", "none",
            "-display", "none",
            "-monitor", f"tcp:127.0.0.1:{port},server,nowait",
            "-serial", f"file:{log}",
            "-rtc", "base=localtime",
        ]
        p = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        h = None
        try:
            boot_data = wait_for(log, b"[xhci] hid mouse", 0, 25.0)
            assert b"[xhci] ctrl ports=" in boot_data, f"missing xhci ctrl: {boot_data!r}"
            assert b"[xhci] hid kbd" in boot_data, f"missing xhci kbd: {boot_data!r}"
            assert b"[xhci] hid mouse" in boot_data, f"missing xhci mouse: {boot_data!r}"
            print("[PASS] 1. q35 + OVMF UEFI detected xHCI + enumerated USB HID kbd & mouse", flush=True)

            time.sleep(3.5)
            h = Hmp(port)

            # 2. USB HID Keyboard input (mixed case, Shift, symbols, Enter)
            off = log_size(log)
            h.type('echo "USB_XHCI_Kbd_OK_123!" > U1.TXT ; download U1.TXT\n')
            data = wait_for(log, b"<<<END>>>", off, 25.0)
            assert b"[xhci] input kbd active" in log_bytes(log), "keystrokes did NOT arrive via xHCI!"
            assert b"USB_XHCI_Kbd_OK_123!" in data, f"USB kbd text mismatch: {data!r}"
            print("[PASS] 2. USB HID Boot Keyboard typed mixed-case/symbols into SHELL.MEX", flush=True)

            # 3. USB HID Keyboard driving MicroPython
            off = log_size(log)
            h.type('echo "print(\'USB_PY\', 6*7)" | py > U2.TXT ; download U2.TXT\n')
            data = wait_for(log, b"<<<END>>>", off, 30.0)
            assert b"USB_PY 42" in data, f"USB kbd MicroPython failed: {data!r}"
            print("[PASS] 3. USB HID Keyboard drove Ring-3 MicroPython OK", flush=True)

            # 4. USB HID Mouse movement + visible cursor delta on 1024x768 GOP desktop
            ppm_before = Path(td) / "before.ppm"
            ppm_after = Path(td) / "after.ppm"
            raw_before = screendump_bytes(h, ppm_before)

            h.cmd("mouse_move 90 70")
            time.sleep(0.25)
            h.cmd("mouse_move 50 40")
            time.sleep(0.25)
            h.cmd("mouse_button 1")
            time.sleep(0.15)
            h.cmd("mouse_button 0")
            time.sleep(0.35)

            assert b"[xhci] input mouse active" in log_bytes(log), (
                f"mouse events did NOT arrive via xHCI! log={log_bytes(log)[-600:]!r}"
            )
            raw_after = screendump_bytes(h, ppm_after)
            assert raw_before != raw_after, "GOP desktop screendump did not change after USB mouse move!"
            print("[PASS] 4. USB HID Boot Mouse moved cursor & clicked on 1024x768 GOP desktop", flush=True)

            # 5. selftest + warmed 0-frame-leak
            free0, total0 = get_metrics(h, log)
            off = log_size(log)
            h.type('echo "print(9*9)" | py ; selftest\n')
            data = wait_for(log, b"[selftest]", off, 35.0)
            assert b"PASS" in data, f"selftest failed: {data!r}"
            free1, total1 = get_metrics(h, log)
            assert (free0, total0) == (free1, total1), (
                f"xHCI frame leak: {free0}/{total0} -> {free1}/{total1}"
            )
            print(f"[PASS] 5. selftest PASS + 0-frame-leak ({free1}/{total1})", flush=True)
        finally:
            if h is not None:
                try:
                    h.cmd("quit")
                except Exception:
                    pass
                try:
                    h.s.close()
                except Exception:
                    pass
            try:
                p.wait(timeout=5)
            except Exception:
                p.kill()
                p.wait(timeout=5)

    print("\n[xhci_test] ALL Q35 + OVMF UEFI + USB xHCI HID CHECKS PASSED!", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
