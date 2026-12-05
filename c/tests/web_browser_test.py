#!/usr/bin/env python3
"""Phase N2 end-to-end headless GUI HTTP/HTML browser (WEB.MEX) regression test.

Boots MiniOS-C.img in headless QEMU with Intel e1000 (-netdev user):
  1. Starts a host ThreadingHTTPServer serving /index.html (with <script> block and
     <a href="/page2.html"> link) and /page2.html.
  2. Launches `web http://10.0.2.2:<port>/index.html` from SHELL.MEX and verifies:
     - Host server receives GET /index.html.
     - WEB.MEX renders its 600x400 32bpp window visually distinct from the terminal.
  3. Clicks the rendered hyperlink with the PS/2 mouse and verifies:
     - Host server receives GET /page2.html.
     - Document viewport pixels update to Page 2.
  4. Clicks the Back toolbar button with the PS/2 mouse and verifies:
     - Host server receives a second GET /index.html.
  5. Closes WEB.MEX via Ctrl+Q and verifies 0 physical frame leaks.

Run:
    python3 c/tests/web_browser_test.py
"""

from __future__ import annotations

import http.server
import os
import shutil
import socketserver
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

from PIL import Image

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))

from fat32_test import Hmp, free_port, wait_for, get_metrics  # noqa: E402

QEMU = os.environ.get(
    "MINIOS_QEMU",
    r"C:\msys64\ucrt64\bin\qemu-system-i386.exe" if os.name == "nt"
    else "qemu-system-i386",
)
IMAGE = ROOT / "MiniOS-C.img"

PAGE1_HTML = (
    b"<html><head><title>MiniOS Start</title>"
    b"<script>var hidden = 'SHOULD_NOT_RENDER';</script>"
    b"<style>body { color: red; }</style></head><body>"
    b"<h1>Welcome to MiniOS Web</h1>"
    b"<p>Native 32bpp HTTP/1.1 browser inside 1.44 MB floppy OS.</p>"
    b"<a href=\"/page2.html\">Click Here For Page Two</a>"
    b"</body></html>"
)

PAGE2_HTML = (
    b"<html><head><title>Second Page</title></head><body>"
    b"<h1>Page Two Loaded Successfully</h1>"
    b"<p>Hyperlink navigation over real TCP and HTTP/1.1 works end-to-end.</p>"
    b"<hr><li>Item One</li><li>Item Two</li>"
    b"<a href=\"/index.html\">Return To Page One</a>"
    b"</body></html>"
)


def screendump(h: Hmp, dst: Path) -> Image.Image:
    if dst.exists():
        dst.unlink()
    h.cmd(f"screendump {dst}")
    deadline = time.time() + 10.0
    while time.time() < deadline:
        if dst.exists() and dst.stat().st_size > 64:
            time.sleep(0.1)
            return Image.open(dst).convert("RGB")
        time.sleep(0.1)
    raise AssertionError(f"screendump did not produce {dst}")


def roi_diff_count(a: Image.Image, b: Image.Image, rect: tuple[int, int, int, int] | None = None) -> int:
    assert a.size == b.size, f"size mismatch: {a.size} vs {b.size}"
    if rect is not None:
        x, y, w, h = rect
        a = a.crop((x, y, x + w, y + h))
        b = b.crop((x, y, x + w, y + h))
    ba = a.tobytes()
    bb = b.tobytes()
    diff = 0
    for i in range(0, len(ba), 3):
        if ba[i] != bb[i] or ba[i + 1] != bb[i + 1] or ba[i + 2] != bb[i + 2]:
            diff += 1
    return diff


def mouse_move_to(h: Hmp, x: int, y: int, chunk: int = 60) -> None:
    for _ in range(40):
        h.cmd(f"mouse_move {-chunk} {-chunk}")
    cx, cy = 0, 0
    while cx < x or cy < y:
        dx = min(chunk, x - cx)
        dy = min(chunk, y - cy)
        h.cmd(f"mouse_move {dx} {dy}")
        cx += dx
        cy += dy
    time.sleep(0.05)


def mouse_click(h: Hmp, x: int, y: int, settle: float = 0.8) -> None:
    mouse_move_to(h, x, y)
    h.cmd("mouse_button 1")
    time.sleep(0.06)
    h.cmd("mouse_button 0")
    time.sleep(settle)


def web_client_origin(scr_w: int, img_term: Image.Image, img_web: Image.Image) -> tuple[int, int]:
    """Derive WEB.MEX 600x400 client-area (cx, cy) from gui.c canvas slot placement."""
    ui_hi = scr_w >= 800
    title_h = 32 if ui_hi else 16
    best_slot = 0
    best_diff = -1
    for slot in range(4):
        wx = (180 + slot * 28) if ui_hi else ((120 + slot * 24) if scr_w >= 640 else (50 + slot * 8))
        wy = (72 + slot * 26) if ui_hi else ((34 + slot * 22) if scr_w >= 640 else (30 + slot * 6))
        d = roi_diff_count(img_term, img_web, (wx + 2, wy + title_h, 600, 400))
        if d > best_diff:
            best_diff = d
            best_slot = slot
    wx = (180 + best_slot * 28) if ui_hi else ((120 + best_slot * 24) if scr_w >= 640 else (50 + best_slot * 8))
    wy = (72 + best_slot * 26) if ui_hi else ((34 + best_slot * 22) if scr_w >= 640 else (30 + best_slot * 6))
    return (wx + 2, wy + title_h)


def main() -> int:
    if not IMAGE.exists() or IMAGE.stat().st_size != 1_474_560:
        raise SystemExit(f"bad MiniOS-C.img: {IMAGE}")

    hits: list[str] = []
    hits_lock = threading.Lock()

    class _Handler(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, fmt: str, *args: object) -> None:
            pass

        def do_GET(self) -> None:
            with hits_lock:
                hits.append(self.path)
            if self.path == "/index.html":
                body = PAGE1_HTML
                self.send_response(200)
                self.send_header("Content-Type", "text/html")
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Connection", "close")
                self.end_headers()
                self.wfile.write(body)
            elif self.path == "/page2.html":
                self.send_response(200)
                self.send_header("Content-Type", "text/html")
                self.send_header("Transfer-Encoding", "chunked")
                self.send_header("Connection", "close")
                self.end_headers()
                mid = len(PAGE2_HTML) // 2
                for part in (PAGE2_HTML[:mid], PAGE2_HTML[mid:]):
                    self.wfile.write(f"{len(part):x}\r\n".encode() + part + b"\r\n")
                self.wfile.write(b"0\r\n\r\n")
            else:
                self.send_response(404)
                self.send_header("Content-Length", "9")
                self.send_header("Connection", "close")
                self.end_headers()
                self.wfile.write(b"NOT FOUND")

    class _Srv(socketserver.ThreadingMixIn, http.server.HTTPServer):
        daemon_threads = True
        allow_reuse_address = True

    httpd = _Srv(("127.0.0.1", 0), _Handler)
    http_port = httpd.server_address[1]
    threading.Thread(target=httpd.serve_forever, daemon=True).start()

    def wait_hit(path: str, min_count: int = 1, timeout: float = 12.0) -> None:
        deadline = time.time() + timeout
        while time.time() < deadline:
            with hits_lock:
                if hits.count(path) >= min_count:
                    return
            time.sleep(0.15)
        with hits_lock:
            raise AssertionError(f"timed out waiting for {path} x{min_count}; hits={hits!r}")

    try:
        with tempfile.TemporaryDirectory() as td:
            td_path = Path(td)
            log = td_path / "web.log"
            mon_port = free_port()
            proc = subprocess.Popen([
                QEMU, "-name", "minios-web-n2",
                "-drive", f"file={IMAGE},if=floppy,format=raw,readonly=on",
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
                assert b"[e1000]" in boot_log, f"missing e1000 init: {boot_log[:800]!r}"
                print("[PASS] 1. Intel e1000 initialized", flush=True)

                time.sleep(3.5)
                h = Hmp(mon_port)
                f1, tot = get_metrics(h, log)
                mouse_move_to(h, 4, 4)
                img_term = screendump(h, td_path / "term.ppm")

                # 2. Launch WEB.MEX with Page 1 URL
                h.type(f"web http://10.0.2.2:{http_port}/index.html\n")
                wait_hit("/index.html", 1, 15.0)
                time.sleep(1.5)
                img_p1 = screendump(h, td_path / "page1.ppm")
                diff_open = roi_diff_count(img_term, img_p1)
                assert diff_open > 10000, f"WEB.MEX did not visually render (diff={diff_open})"
                cx, cy = web_client_origin(img_p1.width, img_term, img_p1)
                print(f"[PASS] 2. WEB.MEX loaded /index.html & rendered 600x400 GUI (diff={diff_open})", flush=True)

                # 3. Click the blue hyperlink (<a href="/page2.html">) on line 3/4 of Page 1
                # Line layout: 0=H1, 1=blank, 2=p, 3=link (NAV_H=32, PAD_Y=8, LINE_H=16)
                link_x = cx + 60
                link_y = cy + 22 + 32 + 8 + 4 * 16 + 8
                mouse_click(h, link_x, link_y, settle=1.0)
                wait_hit("/page2.html", 1, 10.0)
                time.sleep(1.0)
                mouse_move_to(h, 4, 4)
                time.sleep(0.3)
                p2_ppm = td_path / "page2.ppm"
                img_p2 = screendump(h, p2_ppm)
                viewport = (cx + 8, cy + 36, 560, 330)
                diff_nav = roi_diff_count(img_p1, img_p2, viewport)
                assert diff_nav > 500, f"Viewport did not update on Page 2 navigation (diff={diff_nav})"
                shots_dir = ROOT / "screenshots"
                shots_dir.mkdir(exist_ok=True)
                shutil.copy2(p2_ppm, shots_dir / "n2_web_browser.ppm")
                print(f"[PASS] 3. Hyperlink click navigated to /page2.html (viewport diff={diff_nav})", flush=True)

                # 4. Click Back (x=6..50) -> /index.html, then Fwd (x=53..89) -> /page2.html
                mouse_click(h, cx + 26, cy + 22 + 16, settle=1.0)
                wait_hit("/index.html", 2, 10.0)
                mouse_click(h, cx + 70, cy + 22 + 16, settle=1.0)
                wait_hit("/page2.html", 2, 10.0)
                print("[PASS] 4. Back -> /index.html & Fwd -> /page2.html (chunked) OK", flush=True)

                # 5. Close via Ctrl+Q and verify 0-frame-leak
                h.key("ctrl-q")
                time.sleep(1.5)
                f2, tot2 = get_metrics(h, log)
                assert f1 == f2, f"frame leak across WEB.MEX session: before={f1} after={f2}"
                print(f"[PASS] 5. Ctrl+Q close & 0-frame-leak verified ({f2}/{tot2})", flush=True)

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
        httpd.shutdown()
        httpd.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
