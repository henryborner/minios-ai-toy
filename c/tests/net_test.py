#!/usr/bin/env python3
"""Milestone D end-to-end verification: q35 + OVMF 64-bit UEFI + PCI Intel e1000.

100% original MIT code. Boots MiniOS-C.iso under QEMU q35 + OVMF 64-bit UEFI
with -netdev user,id=n0 -device e1000,netdev=n0 (NO floppy):
  1. Verifies serial [e1000] mac=XX:.. link=1 discovery
  2. NET info -> MAC/IP/Mask/GW/Link: UP
  3. NET ping 10.0.2.2 2 (real ARP + ICMP Echo over SLIRP)
  4. NET udp 10.0.2.2 <host_udp_port> HELLO_MINIOS (real host UDP echo round trip)
  5. selftest PASS + warmed 0-frame-leak
"""
from __future__ import annotations

import os
import re
import socket
import subprocess
import tempfile
import threading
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


def free_tcp_port() -> int:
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


class UdpEcho:
    """Host-side UDP echo daemon: replies b'ECHO:' + data."""

    def __init__(self) -> None:
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.settimeout(0.5)
        self.port = self.sock.getsockname()[1]
        self.hits = 0
        self.stop = False
        self.thread = threading.Thread(target=self._run, daemon=True)

    def start(self) -> "UdpEcho":
        self.thread.start()
        return self

    def _run(self) -> None:
        while not self.stop:
            try:
                data, addr = self.sock.recvfrom(2048)
            except socket.timeout:
                continue
            except OSError:
                break
            self.hits += 1
            try:
                self.sock.sendto(b"ECHO:" + data, addr)
            except OSError:
                pass

    def close(self) -> None:
        self.stop = True
        try:
            self.thread.join(timeout=2)
        except Exception:
            pass
        try:
            self.sock.close()
        except Exception:
            pass


# Both PCI IDs the driver claims to support, so the allow-list in c/e1000.c
# cannot drift away from what actually works.
#   0x100E = 82540EM, QEMU -device e1000   (classic emulated NIC)
#   0x10D3 = 82574L,  QEMU -device e1000e  (PCIe e1000e, needs its own entry)
CASES = [
    ("e1000", "Intel e1000 (82540EM, 0x100E)"),
    ("e1000e", "Intel e1000e (82574L, 0x10D3)"),
]


def main(nic: str = "e1000", human: str = "Intel e1000") -> int:
    ovmf = find_ovmf()
    if not ISO.exists():
        raise SystemExit(f"missing {ISO}; run python c/build_c.py first")

    echo = UdpEcho().start()
    udp_port = echo.port
    print(f"[net_test] host UDP echo on 127.0.0.1:{udp_port}", flush=True)

    with tempfile.TemporaryDirectory() as td:
        log = Path(td) / "serial.log"
        port = free_tcp_port()
        cmd = [
            QEMU64, "-name", "MiniOS-net-test",
            "-machine", "q35",
            "-m", "256",
            "-drive", f"if=pflash,format=raw,readonly=on,file={ovmf}",
            "-drive", f"id=cd0,file={ISO},media=cdrom,readonly=on,if=none",
            "-device", "ide-cd,drive=cd0,bus=ide.0",
            "-netdev", "user,id=n0",
            "-device", f"{nic},netdev=n0",
            "-vga", "std",
            "-display", "none",
            "-monitor", f"tcp:127.0.0.1:{port},server,nowait",
            "-serial", f"file:{log}",
            "-rtc", "base=localtime",
        ]
        p = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        h = None
        try:
            boot_data = wait_for(log, b"[e1000] mac=", 0, 30.0)
            m = re.search(rb"\[e1000\] mac=([0-9A-Fa-f:]{17}) link=1", boot_data)
            assert m, f"missing e1000 mac/link line ({nic}): {boot_data[-800:]!r}"
            print(f"[PASS] 1. q35 + OVMF UEFI detected {human}, MAC {m.group(1).decode()}", flush=True)

            time.sleep(3.5)
            h = Hmp(port)

            # 2. NET info
            off = log_size(log)
            h.type("NET info > N1.TXT ; download N1.TXT\n")
            data = wait_for(log, b"<<<END>>>", off, 30.0)
            for token in (b"MAC:", b"10.0.2.15", b"10.0.2.2", b"Link: UP"):
                assert token in data, f"NET info missing {token!r}: {data!r}"
            print("[PASS] 2. NET info -> MAC / 10.0.2.15 / GW 10.0.2.2 / Link: UP", flush=True)

            # 3. NET ping 10.0.2.2 2 (real ARP + ICMP over SLIRP)
            off = log_size(log)
            h.type("NET ping 10.0.2.2 2 > N2.TXT ; download N2.TXT\n")
            data = wait_for(log, b"<<<END>>>", off, 40.0)
            assert b"Reply from 10.0.2.2" in data, f"ping failed: {data!r}"
            assert b"Received = 0" not in data, f"no ICMP replies: {data!r}"
            print("[PASS] 3. NET ping 10.0.2.2 -> real ARP + ICMP Echo replies", flush=True)

            # 4. NET udp -> host echo daemon
            off = log_size(log)
            h.type(f"NET udp 10.0.2.2 {udp_port} HELLO_MINIOS > N3.TXT ; download N3.TXT\n")
            data = wait_for(log, b"<<<END>>>", off, 40.0)
            assert b"ECHO:HELLO_MINIOS" in data, f"UDP echo failed: {data!r}"
            assert echo.hits >= 1, "host UDP echo daemon never received a datagram"
            print(f"[PASS] 4. NET udp 10.0.2.2:{udp_port} -> {echo.hits} host echo round trip(s)", flush=True)

            # 5. selftest + warmed 0-frame-leak
            free0, total0 = get_metrics(h, log)
            off = log_size(log)
            h.type("selftest\n")
            data = wait_for(log, b"[selftest]", off, 35.0)
            assert b"PASS" in data, f"selftest failed: {data!r}"
            free1, total1 = get_metrics(h, log)
            assert (free0, total0) == (free1, total1), (
                f"e1000 frame leak: {free0}/{total0} -> {free1}/{total1}"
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
            echo.close()

    print(f"\n[net_test] ALL Q35 + OVMF UEFI + PCI {nic} ARP/ICMP/UDP CHECKS PASSED!", flush=True)
    return 0


def run_all() -> int:
    for nic, human in CASES:
        print(f"\n[net_test] === {nic} ===", flush=True)
        rc = main(nic, human)
        if rc != 0:
            return rc
    print(f"\n[net_test] ALL {len(CASES)} NIC VARIANTS PASSED", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(run_all())
