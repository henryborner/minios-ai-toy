#!/usr/bin/env python3
"""Phase 2B end-to-end test: MiniOS SDK v1 and the `.MEX` executable format.

Six live checks on the unmodified, read-only retail floppy plus a separate
temporary FAT32 test disk mounted as D:, with dynamically allocated TCP ports:

1. `sdk/minios-sdk.py build` + `inspect` for the two official SDK templates
   (CLI `cli_sysinfo` and GUI `gui_bounce`): `MEX1` inside `UMPZ`, ABI 1,
   correct CLI/GUI/SLIM flags, valid Adler-32 payload checksum and a
   compressed size below 10,000 bytes.
2. Path and bare-command execution with arguments: `D:/CLIINFO.MEX --selftest`
   and after `cd D:` the bare `cliinfo --selftest` / `demo --selftest` ->
   `[cli_sysinfo] PASS` / `[demo-mex] PASS`.
3. The full ABI v1 runtime suite: identity, sysinfo, task list, stat, readdir,
   native `.MEX` producer/consumer IPC through `minios_pipe()` +
   `minios_spawn_ex()`, `minios_kill()` of a spinning child, and the complete
   Canvas API including `minios_canvas_blit()` and `minios_canvas_capture()`.
4. Binary-safe `uploadb` over live QEMU TCP serial using
   `minios-sdk.py push --wait-ready`: the uploaded image explicitly contains
   `0x1A` (Ctrl-Z) bytes; the guest verifies the byte count and Adler-32 and
   then runs the freshly uploaded `.MEX` (`[uploadb-mex] PASS`).
5. In-guest native compilation: `cc -O1 --slim --mex HELLO.C -o H.MEX`, then
   bare `h` -> `[minicc-hello] PASS`.
6. Future-ABI rejection: a `MEX1` with `abi_ver = 99` is refused
   (`[mex] unsupported ABI version`), the payload never executes, no BADABI
   task appears, the frame pool does not leak, and `selftest` still passes.

The production `MiniOS-C.img` is only ever opened read-only; every QEMU is
spawned by this script on a free monitor port and reaped through its own HMP
`quit` (or by PID if it refuses to exit).  No QEMU is ever killed by name.

100% original MIT code.
"""
from __future__ import annotations

import hashlib
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
SDK = ROOT / "sdk" / "minios-sdk.py"
TEMPLATES = ROOT / "sdk" / "templates"
FIXTURES = HERE / "sdk_fixtures"
IMAGE = ROOT / "MiniOS-C.img"
QEMU = Path(os.environ.get(
    "MINIOS_QEMU",
    r"C:\msys64\ucrt64\bin\qemu-system-i386.exe"
    if os.name == "nt" else "qemu-system-i386"))

sys.path.insert(0, str(ROOT / "c"))
from minios_layout import FLOPPY_SIZE, FS_LBA, FS_MAX_BYTES, FS_OFFSET
import test_disk
MAX_MEX_FILE = 10_000

KEYMAP = {
    " ": "spc", "\n": "ret", "-": "minus", ".": "dot", "/": "slash",
    "=": "equal", "*": "shift-8", "(": "shift-9", ")": "shift-0",
    "+": "shift-equal", ":": "shift-semicolon", "_": "shift-minus",
    ",": "comma", ";": "semicolon", "'": "apostrophe", "\\": "backslash",
    "[": "bracket_left", "]": "bracket_right", "<": "shift-comma",
    ">": "shift-dot", '"': "shift-apostrophe", "{": "shift-bracket_left",
    "}": "shift-bracket_right", "!": "shift-1", "@": "shift-2",
    "#": "shift-3", "$": "shift-4", "%": "shift-5", "^": "shift-6",
    "&": "shift-7", "|": "shift-backslash", "?": "shift-slash",
    "~": "shift-grave_accent",
}

SETTLE = 0.7
SPAWNED_QEMU: list[subprocess.Popen] = []


# ---------------------------------------------------------------------------
# Logging and process helpers
# ---------------------------------------------------------------------------

def step(title: str) -> None:
    print(f"\n[sdk-test] === {title} ===", flush=True)


def run(args: list[str], cwd: Path = ROOT, capture: bool = False
        ) -> subprocess.CompletedProcess:
    printable = " ".join(str(a) for a in args)
    print(f"$ {printable}", flush=True)
    return subprocess.run([str(a) for a in args], cwd=str(cwd),
                          check=False, text=True,
                          capture_output=capture)


def must_run(args: list[str], cwd: Path = ROOT) -> str:
    result = run(args, cwd, capture=True)
    if result.returncode != 0:
        raise AssertionError(
            f"command failed ({result.returncode}): {' '.join(map(str, args))}\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}")
    if result.stdout:
        print(result.stdout.rstrip())
    return result.stdout


def free_port() -> int:
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
    sock.close()
    return port


def log_bytes(path: Path) -> bytes:
    try:
        return path.read_bytes()
    except OSError:
        return b""


def log_size(path: Path) -> int:
    try:
        return path.stat().st_size
    except OSError:
        return 0


def wait_serial(log: Path, token: bytes, offset: int = 0, timeout: float = 60.0,
                label: str = "") -> None:
    deadline = time.time() + timeout
    while time.time() < deadline:
        data = log_bytes(log)[offset:]
        idx = data.find(token)
        if idx >= 0 and b"\n" in data[idx:]:
            return
        time.sleep(0.1)
    what = label or token.decode("ascii", "replace")
    tail = log_bytes(log)[-2000:].decode("ascii", "replace")
    raise AssertionError(f"timed out waiting for {what!r}; serial tail:\n{tail}")


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


# ---------------------------------------------------------------------------
# Legacy MiniFS-copy helper (kept for historical low-level kernel/audio tests)
# ---------------------------------------------------------------------------
# New fixture tests must use test_disk.py and run from the separate D: disk.
# Some older probe tests (kernel_k4/k5/k6/k9/k10, audio_sb16) still inject a
# probe into a disposable *copy* of the system floppy.  They never modify the
# production image.  Do not add new callers; migrate them to test_disk.py.

def read_minifs(image: bytes) -> dict[str, bytes]:
    if image[FS_OFFSET:FS_OFFSET + 4] != b"MFS1":
        raise AssertionError("MiniOS image has no MFS1 MiniFS")
    count = int.from_bytes(image[FS_OFFSET + 4:FS_OFFSET + 6], "little")
    files: dict[str, bytes] = {}
    for i in range(count):
        off = FS_OFFSET + 8 + i * 24
        name = image[off:off + 16].split(b"\0", 1)[0].decode("ascii")
        lba = int.from_bytes(image[off + 16:off + 20], "little")
        size = int.from_bytes(image[off + 20:off + 24], "little")
        files[name] = image[lba * 512:lba * 512 + size]
    return files


def build_minifs(files: dict[str, bytes]) -> bytes:
    names = list(files)
    dir_bytes = 8 + len(names) * 24
    dir_sectors = (dir_bytes + 511) // 512
    next_lba = FS_LBA + dir_sectors
    header = bytearray(b"MFS1") + len(names).to_bytes(2, "little") + b"\0\0"
    entries = bytearray()
    payload = bytearray()
    for name in names:
        raw_name = name.upper().encode("ascii")
        if len(raw_name) > 15:
            raise AssertionError(f"MiniFS name too long: {name}")
        data = files[name]
        entries += raw_name.ljust(16, b"\0")
        entries += next_lba.to_bytes(4, "little")
        entries += len(data).to_bytes(4, "little")
        sectors = (len(data) + 511) // 512
        payload += data + bytes(sectors * 512 - len(data))
        next_lba += sectors
    fs = header + entries
    fs += bytes(dir_sectors * 512 - len(fs))
    fs += payload
    if len(fs) > FS_MAX_BYTES:
        raise AssertionError(f"MiniFS too large: {len(fs)} > {FS_MAX_BYTES}")
    return bytes(fs)


def inject(image: Path, additions: dict[str, Path], out: Path) -> Path:
    data = bytearray(image.read_bytes())
    if len(data) != FLOPPY_SIZE:
        raise AssertionError(f"{image.name} is not a 1.44 MB floppy")
    files = read_minifs(data)
    for name, path in additions.items():
        files[name.upper()] = path.read_bytes()
    fs = build_minifs(files)
    data[FS_OFFSET:FS_OFFSET + FS_MAX_BYTES] = bytes(FS_MAX_BYTES)
    data[FS_OFFSET:FS_OFFSET + len(fs)] = fs
    if len(data) != FLOPPY_SIZE:
        raise AssertionError("private floppy changed size")
    out.write_bytes(data)
    return out


# ---------------------------------------------------------------------------
# QEMU monitor and guest session
# ---------------------------------------------------------------------------

class QemuLost(RuntimeError):
    pass


class Hmp:
    def __init__(self, port: int):
        self.port = port
        self.sock: socket.socket | None = None
        self.proc: subprocess.Popen | None = None
        self._open()

    def _open(self) -> None:
        last: Exception | None = None
        deadline = time.time() + 10
        while time.time() < deadline:
            try:
                self.sock = socket.create_connection(
                    ("127.0.0.1", self.port), timeout=1)
                break
            except OSError as exc:
                last = exc
                time.sleep(0.1)
        if self.sock is None:
            raise AssertionError(f"cannot connect to QEMU monitor: {last}")
        self.sock.settimeout(0.2)
        time.sleep(0.2)
        self._drain()

    def _drain(self) -> None:
        if self.sock is None:
            return
        try:
            while self.sock.recv(4096):
                pass
        except Exception:
            pass

    def _send(self, line: str) -> None:
        if self.sock is None:
            raise OSError("QEMU monitor is not connected")
        self.sock.sendall((line + "\n").encode())

    def cmd(self, line: str) -> None:
        self._send(line)
        time.sleep(0.03)
        self._drain()

    def key(self, name: str) -> None:
        self.cmd("sendkey " + name)

    def type(self, text: str) -> None:
        for ch in text:
            if ch == "\n":
                self.key("ret")
            elif ch.isupper():
                self.key("shift-" + ch.lower())
            else:
                self.key(KEYMAP.get(ch, ch))
            time.sleep(0.022)

    def close(self) -> None:
        try:
            if self.sock is not None:
                self.sock.close()
        except Exception:
            pass
        self.sock = None


class GuestSession:
    """One QEMU boot with dynamic HMP + COM1 TCP ports.

    COM1 uses a QEMU socket chardev with `logfile=`: the guest's output is
    captured to a file even while `minios-sdk.py push` temporarily owns the
    single TCP client, and host-to-guest upload bytes are not logged.
    """

    def __init__(self, image: Path, log: Path,
                 extra_drives: list[Path] | None = None):
        self.log = log
        if log.exists():
            log.unlink()
        self.mon_port = free_port()
        self.ser_port = free_port()
        cmd = [
            str(QEMU), "-name", "MiniOS-sdk-mex",
            "-drive", f"file={image.as_posix()},if=floppy,format=raw,readonly=on",
            "-boot", "a", "-m", "128", "-vga", "std", "-display", "none",
            "-monitor", f"tcp:127.0.0.1:{self.mon_port},server,nowait",
            "-chardev",
            f"socket,id=com1,host=127.0.0.1,port={self.ser_port},"
            f"server=on,wait=off,logfile={log.as_posix()}",
            "-serial", "chardev:com1",
            "-rtc", "base=localtime",
        ]
        # Extra data disks ride on IDE; the kernel auto-mounts FAT32 volumes
        # as D:, E:, ... in block-device order.  The retail floppy stays
        # read-only and untouched.
        for extra in extra_drives or []:
            cmd += ["-drive", f"file={extra},if=ide,format=raw"]
        self.err_file = open(log.with_suffix(".qemu.err"), "wb")
        print(f"[sdk-test] QEMU monitor={self.mon_port} serial={self.ser_port}")
        self.proc = subprocess.Popen(cmd, stdout=self.err_file,
                                     stderr=subprocess.STDOUT)
        SPAWNED_QEMU.append(self.proc)
        self.hmp = Hmp(self.mon_port)
        self.hmp.proc = self.proc
        time.sleep(3.0)

    def alive(self) -> bool:
        return self.proc.poll() is None

    def check_alive(self, exc: BaseException) -> None:
        if not self.alive():
            raise QemuLost(f"QEMU exited during a guest step "
                           f"(code {self.proc.poll()})") from exc

    def close(self) -> None:
        if self.hmp is not None:
            try:
                self.hmp.cmd("quit")
            except Exception:
                pass
            self.hmp.close()
            self.hmp = None
        if self.proc is not None:
            try:
                self.proc.wait(timeout=8)
            except Exception:
                # Only the exact PID this script spawned is ever stopped.
                self.proc.kill()
                try:
                    self.proc.wait(timeout=4)
                except Exception:
                    pass
            self.proc = None
        try:
            self.err_file.close()
        except Exception:
            pass

    def __enter__(self) -> "GuestSession":
        return self

    def __exit__(self, *_exc) -> None:
        self.close()


def guest_cmd(session: GuestSession, command: str, token: bytes,
              timeout: float = 90.0, label: str = "", settle: float = SETTLE
              ) -> tuple[int, bytes]:
    """Type one shell command and wait for a COM1 token."""
    offset = log_size(session.log)
    display = label or command.strip()
    print(f"[sdk-test] guest> {display}")
    session.hmp.type(command + "\n")
    try:
        wait_serial(session.log, token, offset, timeout, display)
    except AssertionError as exc:
        session.check_alive(exc)
        raise
    time.sleep(settle)
    return offset, log_bytes(session.log)[offset:]


def guest_metrics(session: GuestSession, timeout: float = 20.0
                  ) -> tuple[int, int]:
    offset = log_size(session.log)
    session.hmp.type("metrics\n")
    pattern = re.compile(rb"\[metrics\] free=(\d+) total=(\d+)")
    deadline = time.time() + timeout
    while time.time() < deadline:
        found = pattern.findall(log_bytes(session.log)[offset:])
        if found:
            return int(found[-1][0]), int(found[-1][1])
        time.sleep(0.1)
    exc = AssertionError("guest metrics did not appear on COM1")
    session.check_alive(exc)
    raise exc


# ---------------------------------------------------------------------------
# Checks
# ---------------------------------------------------------------------------

def check_build_and_inspect(td: Path) -> dict[str, Path]:
    step("check 1: SDK build + inspect (CLIINFO.MEX, DEMO.MEX)")
    cli = td / "CLIINFO.MEX"
    demo = td / "DEMO.MEX"
    must_run([sys.executable, SDK, "build",
              TEMPLATES / "cli_sysinfo" / "main.c",
              "-o", cli, "--slim", "-O1", "--name", "CLIINFO"])
    must_run([sys.executable, SDK, "build",
              TEMPLATES / "gui_bounce" / "main.c",
              "-o", demo, "--gui", "--slim", "-O1",
              "--name", "Bounce Demo"])

    for path, flags in ((cli, "CLI, SLIM"), (demo, "GUI, SLIM")):
        out = must_run([sys.executable, SDK, "inspect", path])
        audit = {
            "container  : UMPZ": "UMPZ wrapper",
            "format     : MEX1": "MEX1 format",
            "abi_ver      : 1": "ABI version 1",
            "header_size  : 64": "64-byte header",
            "MEX1 inspect OK": "inspect verdict",
            "(Adler-32) OK": "payload checksum",
            "payload      : UMP1 runtime image": "UMP1 payload",
            f"({flags})": f"{flags} flags",
        }
        for token, label in audit.items():
            if token not in out:
                raise AssertionError(
                    f"{path.name}: inspect output is missing {label} "
                    f"({token!r})\n{out}")
        size = path.stat().st_size
        if size >= MAX_MEX_FILE:
            raise AssertionError(
                f"{path.name} is {size} B, expected < {MAX_MEX_FILE} B")
        # Independently verify the UMPZ Adler-32 and the MEX1 payload CRC.
        data = path.read_bytes()
        if data[:4] != b"UMPZ":
            raise AssertionError(f"{path.name} is not UMPZ wrapped")
        orig = int.from_bytes(data[4:8], "little")
        comp = int.from_bytes(data[8:12], "little")
        adler = int.from_bytes(data[12:16], "little")
        raw = zlib.decompress(data[16:], -15)
        if len(raw) != orig or len(data[16:]) != comp:
            raise AssertionError(f"{path.name}: UMPZ length mismatch")
        if zlib.adler32(raw) & 0xFFFFFFFF != adler:
            raise AssertionError(f"{path.name}: UMPZ Adler-32 mismatch")
        if raw[:4] != b"MEX1":
            raise AssertionError(f"{path.name}: inflated payload is not MEX1")
        if int.from_bytes(raw[4:6], "little") != 1:
            raise AssertionError(f"{path.name}: abi_ver != 1")
        if int.from_bytes(raw[6:8], "little") != 64:
            raise AssertionError(f"{path.name}: header_size != 64")
        image_size = int.from_bytes(raw[16:20], "little")
        payload = raw[64:64 + image_size]
        crc = int.from_bytes(raw[48:52], "little")
        if crc and zlib.adler32(payload) & 0xFFFFFFFF != crc:
            raise AssertionError(f"{path.name}: payload Adler-32 mismatch")
        print(f"[sdk-test] {path.name}: {size:,} B (raw {orig:,} B), "
              f"ABI 1, {flags}, checksums OK")
    return {"cli": cli, "demo": demo}


def check_bare_commands(session: GuestSession) -> None:
    step("check 2: path/bare command + --selftest arguments")
    guest_cmd(session, "D:/CLIINFO.MEX --selftest", b"[cli_sysinfo] PASS", 60,
              "D:/CLIINFO.MEX --selftest")
    guest_cmd(session, "cd D: ; cliinfo --selftest", b"[cli_sysinfo] PASS", 60,
              "cd D: ; cliinfo --selftest")
    guest_cmd(session, "demo --selftest", b"[demo-mex] PASS", 90,
              "demo --selftest (cwd D:)")
    guest_cmd(session, "cd C: ; selftest", b"[selftest] PASS", 60,
              "cd C: ; selftest")


def check_abi_suite(session: GuestSession) -> None:
    step("check 3: full ABI v1 API suite (ipc, kill, canvas)")
    offset, data = guest_cmd(session, "D:/ABI.MEX", b"[abi-suite] PASS", 120,
                             "D:/ABI.MEX")
    for line in data.splitlines():
        if b"[abi-suite]" in line:
            print("  " + line.decode("ascii", "replace"))
    if b"[abi-suite] FAIL" in data:
        raise AssertionError("ABI suite reported a failure")
    expected = (
        b"abi_version", b"getpid", b"sysinfo", b"task_list", b"stat",
        b"readdir", b"spawn_ex", b"pipe_ipc", b"pipe_status", b"kill_spawn",
        b"kill_wait", b"kill_gone", b"screen_size", b"canvas_open",
        b"canvas_draw", b"canvas_close",
    )
    for token in expected:
        if token not in data:
            raise AssertionError(f"ABI suite did not report {token.decode()}")


def check_uploadb(session: GuestSession, utest: Path) -> None:
    step("check 4: binary-safe uploadb over live TCP serial")
    data = utest.read_bytes()
    if b"\x1a" not in data:
        raise AssertionError("UTEST.MEX does not contain a 0x1A byte")
    ctrl_z = data.count(b"\x1a")
    print(f"[sdk-test] UTEST.MEX: {len(data):,} B, "
          f"{ctrl_z} x 0x1A, "
          f"Adler-32 0x{zlib.adler32(data) & 0xFFFFFFFF:08x}")

    push = subprocess.Popen(
        [sys.executable, str(SDK), "push", str(utest),
         "--name", "UTEST.MEX", "--host", "127.0.0.1",
         "--port", str(session.ser_port), "--wait-ready", "--timeout", "60"],
        cwd=str(ROOT), stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        text=True)
    # Give the pusher time to connect and block on [serial] READY, then make
    # the guest enter the binary upload loop.
    time.sleep(1.5)
    session.hmp.type(f"uploadb UTEST.MEX {len(data)}\n")
    try:
        out, _ = push.communicate(timeout=120)
    except subprocess.TimeoutExpired:
        push.kill()
        out, _ = push.communicate()
        raise AssertionError(f"minios-sdk.py push timed out:\n{out}")
    print(out.rstrip())
    if push.returncode != 0:
        raise AssertionError(
            f"minios-sdk.py push failed ({push.returncode}):\n{out}")
    if "[sdk] uploadb OK" not in out:
        raise AssertionError("push did not report [sdk] uploadb OK")
    if "Adler-32" not in out or "match" not in out:
        raise AssertionError("push did not confirm the Adler-32 match")
    wait_serial(session.log, b"[serial] uploadb OK", 0, 5.0,
                "serial log uploadb OK")
    # The stock shell owns the exact word `utest` (a legacy diagnostic path),
    # so run the uploaded `.MEX` with its explicit extension.  It resolves
    # from C: RAMFS, not from the test disk, and proves an uploaded MEX runs
    # without `exec`.
    guest_cmd(session, "utest.mex", b"[uploadb-mex] PASS", 60, "utest.mex")


def check_guest_compile(session: GuestSession) -> None:
    step("check 5: in-guest native MEX compilation")
    guest_cmd(session, "cc -O1 --slim --mex HELLO.C -o H.MEX",
              b"[minicc] OK H.MEX", 300, "cc ... H.MEX", settle=1.2)
    guest_cmd(session, "h", b"[minicc-hello] PASS", 60, "h")


def check_future_abi(session: GuestSession) -> None:
    step("check 6: future ABI rejection + zero frame leak")
    before = guest_metrics(session)
    print(f"[sdk-test] metrics before: free={before[0]} total={before[1]}")

    offset = log_size(session.log)
    print("[sdk-test] guest> exec D:/BADABI.MEX (abi_ver = 99)")
    session.hmp.type("exec D:/BADABI.MEX\n")
    time.sleep(2.0)
    session.check_alive(AssertionError("QEMU died on the bad ABI image"))
    data = log_bytes(session.log)[offset:]
    if b"[badabi] EXECUTED" in data:
        raise AssertionError("MiniOS executed a MEX1 with abi_ver = 99")
    # `jobs` mirrors the live task table to COM1: a rejected image must not
    # create a BADABI task.
    jobs_offset = log_size(session.log)
    print("[sdk-test] guest> jobs")
    session.hmp.type("jobs\n")
    wait_serial(session.log, b"JOBS", jobs_offset, 30, "jobs table")
    time.sleep(1.0)
    jobs = log_bytes(session.log)[jobs_offset:]
    if b"BADABI" in jobs:
        raise AssertionError("rejected MEX1 created a BADABI task")
    print("[sdk-test] rejection confirmed: no [badabi] marker, no BADABI task")

    after = guest_metrics(session)
    print(f"[sdk-test] metrics after:  free={after[0]} total={after[1]}")
    if before != after:
        raise AssertionError(
            f"frame leak around bad-ABI exec: {before} -> {after}")

    guest_cmd(session, "selftest", b"[selftest] PASS", 60, "selftest")


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

def build_fixtures(td: Path) -> dict[str, Path]:
    step("fixtures: full ABI suite, pipe producer, spinner, upload probe")
    apps: dict[str, Path] = {}
    specs = (
        ("ABI.MEX", FIXTURES / "abi_suite.c", ["--name", "ABI"]),
        ("PPROD.MEX", FIXTURES / "pipe_prod.c", ["--name", "PPROD"]),
        ("SPINNY.MEX", FIXTURES / "spin_child.c", ["--name", "SPINNY"]),
        ("UTEST.MEX", FIXTURES / "uploadb_probe.c",
         ["--name", "UTEST", "--no-compress"]),
        ("BADABI.MEX", FIXTURES / "badabi_payload.c",
         ["--name", "BADABI", "--no-compress"]),
    )
    for name, src, extra in specs:
        out = td / name
        must_run([sys.executable, SDK, "build", src, "-o", out,
                  "--slim", "-O1", *extra])
        apps[name] = out

    # Turn BADABI.MEX into a valid MEX1 with an impossible ABI version.
    bad = bytearray(apps["BADABI.MEX"].read_bytes())
    if bad[:4] != b"MEX1":
        raise AssertionError("BADABI fixture is not a raw MEX1 image")
    bad[4:6] = (99).to_bytes(2, "little")
    apps["BADABI.MEX"].write_bytes(bad)
    out = must_run([sys.executable, SDK, "inspect", apps["BADABI.MEX"]])
    if "abi_ver      : 99" not in out:
        raise AssertionError("BADABI.MEX patch did not stick")
    if "newer than this SDK" not in out:
        raise AssertionError("inspect did not warn about the future ABI")
    if b"\x1a" not in apps["UTEST.MEX"].read_bytes():
        raise AssertionError("UTEST.MEX has no 0x1A byte")
    return apps


def main() -> int:
    if not IMAGE.exists():
        raise SystemExit(f"missing {IMAGE}; run python c/build_c.py first")
    if IMAGE.stat().st_size != FLOPPY_SIZE:
        raise SystemExit(f"{IMAGE.name} is {IMAGE.stat().st_size} B, "
                         f"expected {FLOPPY_SIZE} B")
    if not QEMU.exists() and shutil.which(str(QEMU)) is None:
        raise SystemExit(f"missing QEMU: {QEMU}")

    before_hash = sha256(IMAGE)
    td = Path(tempfile.mkdtemp(prefix="minios-sdk-test-"))
    print(f"[sdk-test] private work dir: {td}")
    try:
        apps = check_build_and_inspect(td)
        fixtures = build_fixtures(td)

        test_files = {
            "CLIINFO.MEX": apps["cli"],
            "DEMO.MEX": apps["demo"],
            "ABI.MEX": fixtures["ABI.MEX"],
            "PPROD.MEX": fixtures["PPROD.MEX"],
            "SPINNY.MEX": fixtures["SPINNY.MEX"],
            "BADABI.MEX": fixtures["BADABI.MEX"],
        }
        testdisk = test_disk.build(td / "TESTDISK.IMG", test_files)
        print(f"[sdk-test] test disk: {testdisk.name} "
              f"({testdisk.stat().st_size:,} B, {len(test_files)} files); "
              f"system floppy remains read-only")
        if sha256(IMAGE) != before_hash:
            raise AssertionError("the production MiniOS-C.img was modified!")

        step("live QEMU session")
        log = td / "serial.log"
        with GuestSession(IMAGE, log, extra_drives=[testdisk]) as session:
            wait_serial(log, b"[mouse]", 0, 45, "kernel boot marker")
            if not test_disk.wait_mount(log, "D", 20.0):
                raise AssertionError(
                    "the FAT32 test disk was never mounted as D:\n"
                    + log_bytes(log)[-1500:].decode("ascii", "replace"))
            time.sleep(1.5)
            check_bare_commands(session)
            check_abi_suite(session)
            check_uploadb(session, fixtures["UTEST.MEX"])
            check_guest_compile(session)
            check_future_abi(session)
            if not session.alive():
                raise AssertionError("QEMU died before the final verdict")

        if sha256(IMAGE) != before_hash:
            raise AssertionError("the production MiniOS-C.img was modified!")
        print("\n[sdk-test] ALL PASS: 6 / 6 Phase 2B end-to-end checks")
        return 0
    except Exception:
        for log in td.glob("serial*.log"):
            tail = log_bytes(log)[-4000:].decode("ascii", "replace")
            if tail:
                print(f"\n[sdk-test] {log.name} tail:\n{tail}")
        for err in td.glob("*.qemu.err"):
            text = err.read_bytes().decode("ascii", "replace").strip()
            if text:
                print(f"[sdk-test] {err.name}:\n{text}")
        raise
    finally:
        for proc in SPAWNED_QEMU:
            if proc.poll() is None:
                print("[sdk-test] reaping a QEMU process spawned by this "
                      "script")
                proc.kill()
                try:
                    proc.wait(timeout=5)
                except Exception:
                    pass
        shutil.rmtree(td, ignore_errors=True)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except AssertionError as exc:
        print(f"\n[sdk-test] FAIL: {exc}", file=sys.stderr)
        sys.exit(1)
