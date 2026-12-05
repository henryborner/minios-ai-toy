#!/usr/bin/env python3
"""Phase N1 end-to-end DNS + lean TCP + HTTP/1.1 GET verification.

Boots MiniOS-C.img in headless QEMU with Intel e1000 (-netdev user) and a FAT32 D: volume:
  1. Verifies e1000 NIC init + link up.
  2. Starts a host ThreadingHTTPServer on 127.0.0.1:<http_port> and an RFC 1035 UDP DNS
     server on 127.0.0.1:<dns_port> (guest reaches host via 10.0.2.2).
  3. Runs `net get http://10.0.2.2:<http_port>/hello.txt D:/HELLO.TXT` (small payload).
  4. Runs `net get http://10.0.2.2:<http_port>/page.html D:/PAGE.HTM` (4.9 KB multi-segment TCP RX).
  5. Runs `net dns minios.test 10.0.2.2:<dns_port> > D:/DNS.TXT` (RFC 1035 A-record + 0xC00C ptr).
  6. Verifies exact persisted payloads on D: and 0-frame-leak across repeated TCP/HTTP runs.

Run:
    python3 c/tests/net_tcp_http_test.py
"""

from __future__ import annotations

import http.server
import os
import socket
import socketserver
import struct
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))

from fat32_test import create_seeded_fat32_disk, Hmp, free_port, wait_for, get_metrics  # noqa: E402

QEMU = os.environ.get(
    "MINIOS_QEMU",
    r"C:\msys64\ucrt64\bin\qemu-system-i386.exe" if os.name == "nt"
    else "qemu-system-i386",
)
IMAGE = ROOT / "MiniOS-C.img"

HELLO_BODY = b"HELLO_MINIOS_TCP_HTTP_1_1_OK\n"
PAGE_BODY = (
    b"<!DOCTYPE html><html><head><title>MiniOS Web Test</title></head><body>\n"
    b"<h1>MiniOS 2.0 TCP/HTTP Test Page</h1>\n"
    + b"".join(f"<p>Line {i:03d}: The quick brown fox jumps over the lazy dog 0123456789.</p>\n".encode() for i in range(65))
    + b"<p>END_OF_MINIOS_MULTI_SEGMENT_HTML_OK</p></body></html>\n"
)

# Body for the spanning-header case: long enough that the header cannot
# arrive in one read, short enough to stay well inside the client buffer.
BIGHEADER_BODY = b"BIGHEADER-" + bytes(range(48)) * 40 + b"-END"


class _Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt: str, *args: object) -> None:
        pass

    def do_GET(self) -> None:
        if self.path == "/hello.txt":
            body = HELLO_BODY
            ctype = "text/plain"
        elif self.path == "/page.html":
            body = PAGE_BODY
            ctype = "text/html"
        elif self.path == "/bigheader.bin":
            # Header ~1.6 KiB: it cannot arrive in a single 1400-byte read, so
            # the client must keep the remainder across reads instead of
            # deciding the header is "too large" the moment the two add up.
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            for i in range(28):
                self.send_header(f"X-Pad-{i:02d}", "0123456789abcdef0123456789abcdef0123456789ab")
            self.send_header("Content-Length", str(len(BIGHEADER_BODY)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(BIGHEADER_BODY)
            return
        else:
            self.send_response(404)
            self.send_header("Content-Length", "9")
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(b"NOT FOUND")
            return
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)


class _ThreadedHTTPServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


def _start_dns_server() -> tuple[socket.socket, int, threading.Event]:
    """Minimal RFC 1035 UDP DNS responder returning A=10.0.2.2 for minios.test."""
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("127.0.0.1", 0))
    sock.settimeout(0.2)
    port = sock.getsockname()[1]
    stop = threading.Event()

    def serve() -> None:
        while not stop.is_set():
            try:
                data, addr = sock.recvfrom(512)
            except socket.timeout:
                continue
            except OSError:
                break
            if len(data) < 12:
                continue
            txid = data[:2]
            # Parse question name end
            pos = 12
            labels = []
            while pos < len(data) and data[pos] != 0:
                ln = data[pos]
                pos += 1
                labels.append(data[pos:pos + ln].decode("ascii", errors="ignore").lower())
                pos += ln
            qend = pos + 5  # 0x00 + QTYPE(2) + QCLASS(2)
            if qend > len(data):
                continue
            qname = ".".join(labels)
            if qname == "minios.test":
                # Header: QR=1, RD=1, RA=1 (0x8180), QD=1, AN=1
                hdr = txid + struct.pack("!HHHHH", 0x8180, 1, 1, 0, 0)
                question = data[12:qend]
                # Answer: pointer 0xC00C, TYPE=A(1), CLASS=IN(1), TTL=60, RDLEN=4, 10.0.2.2
                answer = struct.pack("!HHHLH4B", 0xC00C, 1, 1, 60, 4, 10, 0, 2, 2)
                sock.sendto(hdr + question + answer, addr)
            else:
                hdr = txid + struct.pack("!HHHHH", 0x8183, 1, 0, 0, 0)  # NXDOMAIN
                sock.sendto(hdr + data[12:qend], addr)

    t = threading.Thread(target=serve, daemon=True)
    t.start()
    return sock, port, stop


def main() -> int:
    if not IMAGE.exists() or IMAGE.stat().st_size != 1_474_560:
        raise SystemExit(f"bad MiniOS-C.img: {IMAGE}")

    httpd = _ThreadedHTTPServer(("127.0.0.1", 0), _Handler)
    http_port = httpd.server_address[1]
    threading.Thread(target=httpd.serve_forever, daemon=True).start()
    dns_sock, dns_port, dns_stop = _start_dns_server()

    try:
        with tempfile.TemporaryDirectory() as td:
            td_path = Path(td)
            disk_d = td_path / "disk_d.img"
            create_seeded_fat32_disk(disk_d, spc=8)

            log = td_path / "net_tcp.log"
            mon_port = free_port()
            proc = subprocess.Popen([
                QEMU, "-name", "minios-net-tcp",
                "-drive", f"file={IMAGE},if=floppy,format=raw,readonly=on",
                "-drive", f"file={disk_d},if=ide,format=raw",
                "-netdev", "user,id=n0",
                "-device", "e1000,netdev=n0",
                "-boot", "a", "-m", "128", "-vga", "std",
                "-display", "none",
                "-monitor", f"tcp:127.0.0.1:{mon_port},server,nowait",
                "-serial", f"file:{log}",
                "-rtc", "base=localtime",
            ], stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
            try:
                boot_log = wait_for(log, b"syscall from CPL=3", 0, 35.0)
                assert b"[e1000]" in boot_log, f"missing e1000 init in boot log: {boot_log[:800]!r}"
                print("[PASS] 1. Intel e1000 initialized", flush=True)

                time.sleep(3.5)
                h = Hmp(mon_port)

                # 2. Small HTTP GET -> D:/HELLO.TXT
                h.type(f"net get http://10.0.2.2:{http_port}/hello.txt D:/HELLO.TXT\n")
                time.sleep(2.5)

                # 3. Multi-segment (4.9 KB) HTTP GET -> D:/PAGE.HTM + 0-frame-leak
                f1, tot = get_metrics(h, log)
                h.type(f"net get http://10.0.2.2:{http_port}/page.html D:/PAGE.HTM\n")
                time.sleep(3.0)
                f2, tot2 = get_metrics(h, log)
                assert f1 == f2, f"frame leak across net get: before={f1} after={f2}"

                # 3b. Header that spans reads: must not be mistaken for oversized
                h.type(f"net get http://10.0.2.2:{http_port}/bigheader.bin D:/BIG.BIN\n")
                time.sleep(3.0)

                # 4. RFC 1035 DNS A-record query -> D:/DNS.TXT
                h.type(f"net dns minios.test 10.0.2.2:{dns_port} > D:/DNS.TXT\n")
                time.sleep(2.5)
                h.type("sync\n")
                time.sleep(1.0)

                d_bytes = disk_d.read_bytes()
                assert HELLO_BODY in d_bytes, "D:/HELLO.TXT payload missing on disk"
                assert PAGE_BODY in d_bytes, "D:/PAGE.HTM full multi-segment payload missing on disk"
                assert BIGHEADER_BODY in d_bytes, (
                    "D:/BIG.BIN payload missing: a header spanning reads was "
                    "probably rejected as oversized")
                print(f"[PASS] 2. HTTP/1.1 GET small ({len(HELLO_BODY)} B) & multi-segment ({len(PAGE_BODY)} B) persisted to D:", flush=True)

                assert b"minios.test -> 10.0.2.2" in d_bytes, "DNS resolution minios.test -> 10.0.2.2 missing on D:/DNS.TXT"
                print("[PASS] 3. RFC 1035 DNS A-record query (minios.test -> 10.0.2.2) OK", flush=True)
                print(f"[PASS] 4. 0-frame-leak verified across TCP/HTTP ({f2}/{tot2})", flush=True)

                h.cmd("quit")
            finally:
                try:
                    proc.terminate()
                    proc.wait(timeout=5)
                except Exception:
                    try:
                        proc.kill()
                    except Exception:
                        pass
    finally:
        dns_stop.set()
        dns_sock.close()
        httpd.shutdown()
        httpd.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
