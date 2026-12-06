#!/usr/bin/env python3
"""MiniOS SDK v1 - host-side toolkit for `.MEX` applications.

100% original MIT code.  Python 3 standard library only; runs on Windows and
on Linux.

Subcommands
-----------
build          Compile C sources with MiniCC into a `MEX1` executable and wrap
               it in the `UMPZ` container (raw RFC 1951 deflate) by default.
inspect        Verify the `UMPZ` wrapper (Adler-32), the 64-byte `MEX1`
               header and its payload checksum, then print fit checks for
               MiniFS, SaveFS and RAMFS.  Legacy `UMP1` files are also decoded.
push           Binary-safe upload of an arbitrary file into a running MiniOS
               `RAMFS` through the guest `uploadb NAME SIZE` command.
run            Inject a `.MEX` into a *private* copy of `MiniOS-C.img`, boot it
               in QEMU and run it (headless or windowed).
sync-headers   Mirror `c/minicc/rt/include/` into `sdk/include/`.

The real `MiniOS-C.img` is never written by this tool.
"""
from __future__ import annotations

import argparse
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SDK_DIR = ROOT / "sdk"
SDK_INCLUDE = SDK_DIR / "include"
TEMPLATES = SDK_DIR / "templates"
IMAGE = ROOT / "MiniOS-C.img"
RT_INCLUDE = ROOT / "c" / "minicc" / "rt" / "include"
MINICC_BUILD = ROOT / "c" / "minicc" / "build_minicc.py"
HOST_EXE_NAME = "minicc_host.exe" if os.name == "nt" else "minicc_host"
HOST_EXE = ROOT / "c" / "minicc" / "build" / HOST_EXE_NAME
QEMU = Path(os.environ.get(
    "MINIOS_QEMU",
    r"C:\msys64\ucrt64\bin\qemu-system-i386.exe"
    if os.name == "nt" else "qemu-system-i386"))

try:
    sys.path.insert(0, str(ROOT / "c"))
    from minios_layout import FLOPPY_SIZE, FS_LBA, FS_MAX_BYTES, FS_OFFSET, SAVEFS_LBA
except ImportError:
    FLOPPY_SIZE = 1_474_560
    FS_LBA = 584
    FS_OFFSET = FS_LBA * 512
    SAVEFS_LBA = 2560
    FS_MAX_BYTES = (SAVEFS_LBA - FS_LBA) * 512
# SaveFS stores at most 129 data sectors (see c/kernel.c SAVE_DATA_SECTORS).
SAVEFS_MAX_FILE = 129 * 512
# The Ring-3 BIG_CODE_PHYS window is 944 KiB; RAMFS uploads are bounded by it.
RAMFS_MAX_FILE = 0x000EC000

MEX_HEADER_SIZE = 64
MEX_ABI_VERSION = 1
MEX_FLAG_CLI = 0x00000001
MEX_FLAG_GUI = 0x00000002
MEX_FLAG_SLIM = 0x00000004
MEX_FLAGS = ((MEX_FLAG_CLI, "CLI"), (MEX_FLAG_GUI, "GUI"),
             (MEX_FLAG_SLIM, "SLIM"))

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


class SdkError(RuntimeError):
    """A user-facing SDK failure."""


# ---------------------------------------------------------------------------
# Shared helpers
# ---------------------------------------------------------------------------

def fmt_size(value: int) -> str:
    return f"{value:,}"


def fits(limit: int, value: int) -> str:
    return "OK" if value <= limit else "TOO BIG"


def ensure_host_compiler(explicit: str | None = None) -> str:
    """Return the host MiniCC path, building it on first use."""
    if explicit:
        path = Path(explicit)
        if not path.is_file():
            raise SdkError(f"--cc path does not exist: {path}")
        return str(path)
    if HOST_EXE.is_file():
        return str(HOST_EXE)
    if not MINICC_BUILD.is_file():
        raise SdkError(f"MiniCC host compiler not found: {HOST_EXE}")
    print("[sdk] minicc_host not found; building the host compiler first...")
    subprocess.run([sys.executable, str(MINICC_BUILD), "--host"],
                   cwd=str(ROOT), check=True)
    if not HOST_EXE.is_file():
        raise SdkError(f"MiniCC host build did not produce {HOST_EXE}")
    return str(HOST_EXE)


def compress_umpz(raw: bytes) -> bytes:
    """Wrap bytes in the MiniOS `UMPZ` container (raw RFC 1951 deflate)."""
    compressor = zlib.compressobj(level=9, wbits=-15)
    payload = compressor.compress(raw) + compressor.flush()
    return (b"UMPZ"
            + (len(raw) & 0xFFFFFFFF).to_bytes(4, "little")
            + (len(payload) & 0xFFFFFFFF).to_bytes(4, "little")
            + (zlib.adler32(raw) & 0xFFFFFFFF).to_bytes(4, "little")
            + payload)


def decompress_umpz(data: bytes) -> tuple[bytes, dict]:
    """Expand and fully verify a `UMPZ` container."""
    if len(data) < 16 or data[:4] != b"UMPZ":
        raise SdkError("not a UMPZ container")
    orig, comp, adler = (int.from_bytes(data[4:8], "little"),
                         int.from_bytes(data[8:12], "little"),
                         int.from_bytes(data[12:16], "little"))
    payload = data[16:]
    if len(payload) != comp:
        raise SdkError(
            f"UMPZ payload is {len(payload)} bytes, header says {comp}")
    try:
        raw = zlib.decompress(payload, -15)
    except zlib.error as exc:
        raise SdkError(f"UMPZ deflate stream is corrupt: {exc}") from exc
    if len(raw) != orig:
        raise SdkError(
            f"UMPZ inflated {len(raw)} bytes, header says {orig}")
    actual = zlib.adler32(raw) & 0xFFFFFFFF
    if actual != adler:
        raise SdkError(
            f"UMPZ Adler-32 mismatch: 0x{actual:08x} != 0x{adler:08x}")
    return raw, {"orig": orig, "comp": comp, "adler": adler}


def flags_text(flags: int) -> str:
    names = [name for bit, name in MEX_FLAGS if flags & bit]
    unknown = flags & ~(MEX_FLAG_CLI | MEX_FLAG_GUI | MEX_FLAG_SLIM)
    if unknown:
        names.append(f"0x{unknown:x}")
    return ", ".join(names) if names else "none"


def parse_mex1(raw: bytes) -> dict:
    """Parse and validate a raw (already inflated) `MEX1` image."""
    if len(raw) < MEX_HEADER_SIZE or raw[:4] != b"MEX1":
        raise SdkError("missing MEX1 magic")
    abi_ver = int.from_bytes(raw[4:6], "little")
    header_size = int.from_bytes(raw[6:8], "little")
    flags = int.from_bytes(raw[8:12], "little")
    entry = int.from_bytes(raw[12:16], "little")
    image = int.from_bytes(raw[16:20], "little")
    bss = int.from_bytes(raw[20:24], "little")
    heap = int.from_bytes(raw[24:28], "little")
    ro = int.from_bytes(raw[28:32], "little")
    name = raw[32:48].split(b"\0", 1)[0].decode("ascii", "replace")
    crc = int.from_bytes(raw[48:52], "little")
    if header_size < MEX_HEADER_SIZE:
        raise SdkError(f"MEX1 header_size {header_size} < 64")
    if header_size > len(raw):
        raise SdkError(f"MEX1 header_size {header_size} exceeds file size")
    if image == 0:
        raise SdkError("MEX1 image_size is zero")
    if header_size + image > len(raw):
        raise SdkError(
            f"MEX1 image_size {image} does not fit the payload")
    if entry >= image:
        raise SdkError(f"MEX1 entry_offset 0x{entry:x} >= image_size")
    payload = raw[header_size:header_size + image]
    crc_ok = None
    if crc:
        actual = zlib.adler32(payload) & 0xFFFFFFFF
        crc_ok = actual == crc
        if not crc_ok:
            raise SdkError(
                f"MEX1 payload Adler-32 mismatch: 0x{actual:08x} != 0x{crc:08x}")
    return {
        "format": "MEX1", "abi_ver": abi_ver, "header_size": header_size,
        "flags": flags, "entry": entry, "image": image, "bss": bss,
        "heap": heap, "ro": ro, "name": name, "crc": crc, "crc_ok": crc_ok,
        "payload": payload,
    }


def parse_ump1(raw: bytes) -> dict:
    if len(raw) < 32 or raw[:4] != b"UMP1":
        raise SdkError("missing UMP1 magic")
    entry, image, bss, heap, ro = (int.from_bytes(raw[i:i + 4], "little")
                                   for i in (4, 8, 12, 16, 20))
    if image == 0 or entry >= image:
        raise SdkError("invalid UMP1 entry/image sizes")
    return {"format": "UMP1", "entry": entry, "image": image, "bss": bss,
            "heap": heap, "ro": ro}


def read_executable(path: Path) -> dict:
    """Load a `.MEX`/`.UMP1` file, transparently expanding `UMPZ`."""
    try:
        data = path.read_bytes()
    except OSError as exc:
        raise SdkError(f"cannot read {path}: {exc}") from exc
    if not data:
        raise SdkError(f"{path} is empty")
    info: dict = {"path": path, "file_size": len(data), "container": "raw"}
    payload = data
    if data[:4] == b"UMPZ":
        payload, meta = decompress_umpz(data)
        info["container"] = "UMPZ"
        info["umpz"] = meta
    if payload[:4] == b"MEX1":
        info.update(parse_mex1(payload))
    elif payload[:4] == b"UMP1":
        info.update(parse_ump1(payload))
    else:
        raise SdkError(
            f"{path.name}: unknown format (expected UMPZ/MEX1/UMP1)")
    info["raw_size"] = len(payload)
    return info


# ---------------------------------------------------------------------------
# MiniFS helper (used by `run` for private floppy copies)
# ---------------------------------------------------------------------------

def read_minifs(image: bytes) -> dict[str, bytes]:
    if image[FS_OFFSET:FS_OFFSET + 4] != b"MFS1":
        raise SdkError("MiniOS image has no MFS1 MiniFS")
    count = int.from_bytes(image[FS_OFFSET + 4:FS_OFFSET + 6], "little")
    if count > 200:
        raise SdkError(f"MiniFS entry count {count} looks corrupt")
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
    data = bytearray()
    for name in names:
        raw_name = name.upper().encode("ascii")
        if len(raw_name) > 15:
            raise SdkError(f"MiniFS name too long (15 max): {name}")
        payload = files[name]
        entries += raw_name.ljust(16, b"\0")
        entries += next_lba.to_bytes(4, "little")
        entries += len(payload).to_bytes(4, "little")
        sectors = (len(payload) + 511) // 512
        data += payload + bytes(sectors * 512 - len(payload))
        next_lba += sectors
    fs = header + entries
    fs += bytes(dir_sectors * 512 - len(fs))
    fs += data
    if len(fs) > FS_MAX_BYTES:
        raise SdkError(
            f"MiniFS would need {len(fs)} B, only {FS_MAX_BYTES} B available")
    return bytes(fs)


def inject_into_image(src: Path, files: dict[str, bytes], dst: Path) -> None:
    """Write a private copy of `src` whose MiniFS also contains `files`."""
    image = bytearray(src.read_bytes())
    if len(image) != FLOPPY_SIZE:
        raise SdkError(
            f"{src.name} is {len(image)} B, expected {FLOPPY_SIZE} B")
    existing = read_minifs(image)
    for name, payload in files.items():
        existing[name.upper()] = payload
    fs = build_minifs(existing)
    image[FS_OFFSET:FS_OFFSET + FS_MAX_BYTES] = bytes(FS_MAX_BYTES)
    image[FS_OFFSET:FS_OFFSET + len(fs)] = fs
    dst.write_bytes(image)
    if dst.stat().st_size != FLOPPY_SIZE:
        raise SdkError("injected floppy changed size")


# ---------------------------------------------------------------------------
# QEMU monitor + serial helpers
# ---------------------------------------------------------------------------

def free_port() -> int:
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
    sock.close()
    return port


class Hmp:
    """Tiny QEMU human-monitor-protocol client."""

    def __init__(self, port: int, timeout: float = 10.0):
        self.port = port
        self.sock: socket.socket | None = None
        deadline = time.time() + timeout
        last: Exception | None = None
        while time.time() < deadline:
            try:
                self.sock = socket.create_connection(("127.0.0.1", port),
                                                     timeout=1)
                break
            except OSError as exc:
                last = exc
                time.sleep(0.1)
        if self.sock is None:
            raise SdkError(f"cannot connect to QEMU monitor: {last}")
        self.sock.settimeout(0.2)
        time.sleep(0.15)
        self._drain()

    def _drain(self) -> None:
        if self.sock is None:
            return
        try:
            while self.sock.recv(4096):
                pass
        except Exception:
            pass

    def cmd(self, line: str) -> None:
        if self.sock is None:
            raise SdkError("QEMU monitor is not connected")
        self.sock.sendall((line + "\n").encode())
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
            time.sleep(0.02)

    def close(self) -> None:
        try:
            if self.sock is not None:
                self.sock.close()
        except Exception:
            pass
        self.sock = None


# ---------------------------------------------------------------------------
# build
# ---------------------------------------------------------------------------

def _truncate_name(name: str) -> str:
    if len(name.encode("ascii", "replace")) > 15:
        print(f"[sdk] warning: app name {name!r} truncated to 15 bytes")
        return name.encode("ascii", "replace")[:15].decode("ascii")
    return name


def build_mex(sources: list[Path], output: Path, *, slim: bool = True,
              gui: bool = False, name: str | None = None, opt: str = "-O1",
              includes: list[str] | None = None,
              defines: list[str] | None = None,
              cc: str | None = None, compress: bool = True) -> dict:
    for src in sources:
        if not src.is_file():
            raise SdkError(f"source not found: {src}")
    compiler = ensure_host_compiler(cc)
    args = [compiler, "--mex-gui" if gui else "--mex"]
    # MiniCC normally derives the MEX1 app name from the output path, but the
    # real output is written after UMPZ packing, so always pass the name
    # explicitly (from --name, or from the requested output file stem).
    app_name = name if name else output.stem
    if app_name:
        args += ["--mex-name", _truncate_name(app_name)]
    if slim:
        args.append("--slim")
    args.append(opt)
    if SDK_INCLUDE.is_dir():
        args += ["-I", str(SDK_INCLUDE)]
    for inc in includes or []:
        args += ["-I", inc]
    for macro in defines or []:
        args += ["-D", macro]
    args += [str(src) for src in sources]

    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="minios-sdk-build-") as td:
        raw_path = Path(td) / "app.MEX"
        args += ["-o", str(raw_path)]
        result = subprocess.run(args, cwd=str(ROOT))
        if result.returncode != 0:
            raise SdkError(f"MiniCC failed with exit code {result.returncode}")
        if not raw_path.is_file():
            raise SdkError("MiniCC reported success but wrote no file")
        raw = raw_path.read_bytes()
        if raw[:4] != b"MEX1":
            raise SdkError("MiniCC did not emit a MEX1 image")
        if compress:
            packed = compress_umpz(raw)
        else:
            packed = raw
        output.write_bytes(packed)

    info = read_executable(output)
    raw_size = len(raw)
    packed_size = len(packed)
    saved = raw_size - packed_size
    pct = 100.0 * saved / raw_size if raw_size else 0.0
    print(f"[sdk] MEX1 raw    : {fmt_size(raw_size)} B")
    if compress:
        print(f"[sdk] UMPZ packed : {fmt_size(packed_size)} B "
              f"(deflate level 9, saved {fmt_size(saved)} B, {pct:.1f}%)")
    else:
        print("[sdk] UMPZ packed : disabled (--no-compress)")
    print(f"[sdk] output      : {output}")
    print(f"[sdk] SaveFS fit  : {fits(SAVEFS_MAX_FILE, packed_size)} "
          f"(64.5 KiB budget: {fmt_size(packed_size)} / "
          f"{fmt_size(SAVEFS_MAX_FILE)} B)")
    print(f"[sdk] RAMFS fit   : {fits(RAMFS_MAX_FILE, packed_size)} "
          f"(944 KiB window: {fmt_size(packed_size)} / "
          f"{fmt_size(RAMFS_MAX_FILE)} B)")
    if packed_size > SAVEFS_MAX_FILE:
        print("[sdk] warning: file is larger than one SaveFS snapshot budget")
    info["packed_size"] = packed_size
    info["raw_size"] = raw_size
    return info


def cmd_build(args) -> int:
    sources = [Path(s) for s in args.sources]
    if args.output:
        output = Path(args.output)
    else:
        output = Path(sources[0].stem + ".MEX")
    build_mex(sources, output, slim=not args.full, gui=args.gui, name=args.name,
              opt=args.opt, includes=args.include, defines=args.define,
              cc=args.cc, compress=not args.no_compress)
    return 0


# ---------------------------------------------------------------------------
# inspect
# ---------------------------------------------------------------------------

def _print_fit(label: str, limit: int, size: int, human: str) -> None:
    pct = 100.0 * size / limit if limit else 0.0
    print(f"[sdk] {label:<7} {human:<9}: {fits(limit, size):<7} "
          f"{fmt_size(size)} / {fmt_size(limit)} B ({pct:.1f}%)")


def cmd_inspect(args) -> int:
    path = Path(args.file)
    info = read_executable(path)
    print(f"[sdk] file       : {path.name} ({fmt_size(info['file_size'])} B)")
    if info["container"] == "UMPZ":
        meta = info["umpz"]
        print(f"[sdk] container  : UMPZ (raw {fmt_size(meta['orig'])} B, "
              f"payload {fmt_size(meta['comp'])} B, "
              f"Adler-32 0x{meta['adler']:08x} OK)")
    else:
        print("[sdk] container  : none (raw image)")
    print(f"[sdk] format     : {info['format']}")
    if info["format"] == "MEX1":
        print(f"[sdk]   abi_ver      : {info['abi_ver']}")
        print(f"[sdk]   header_size  : {info['header_size']}")
        print(f"[sdk]   flags        : 0x{info['flags']:08x} "
              f"({flags_text(info['flags'])})")
        print(f"[sdk]   app_name     : {info['name'] or '(none)'}")
        print(f"[sdk]   entry_offset : 0x{info['entry']:x}")
        print(f"[sdk]   image_size   : {fmt_size(info['image'])} B")
        print(f"[sdk]   bss_size     : {fmt_size(info['bss'])} B")
        print(f"[sdk]   heap_size    : {fmt_size(info['heap'])} B")
        print(f"[sdk]   ro_size      : {fmt_size(info['ro'])} B")
        if info["crc"]:
            print(f"[sdk]   payload CRC  : 0x{info['crc']:08x} "
                  f"(Adler-32) {'OK' if info['crc_ok'] else 'MISMATCH'}")
        else:
            print("[sdk]   payload CRC  : unchecked (0)")
        if info["payload"][:4] == b"UMP1":
            print("[sdk]   payload      : UMP1 runtime image")
        else:
            print("[sdk]   payload      : unknown (expected UMP1)")
        if info["abi_ver"] > MEX_ABI_VERSION:
            print(f"[sdk] warning: abi_ver {info['abi_ver']} is newer than "
                  f"this SDK ({MEX_ABI_VERSION}); MiniOS will reject it")
        if info["flags"] & MEX_FLAG_GUI and info["flags"] & MEX_FLAG_CLI:
            print("[sdk] warning: both CLI and GUI flags are set")
        print("[sdk] MEX1 inspect OK")
    else:
        print(f"[sdk]   entry_offset : 0x{info['entry']:x}")
        print(f"[sdk]   image_size   : {fmt_size(info['image'])} B")
        print(f"[sdk]   bss_size     : {fmt_size(info['bss'])} B")
        print(f"[sdk]   heap_size    : {fmt_size(info['heap'])} B")
        print(f"[sdk]   ro_size      : {fmt_size(info['ro'])} B")
        print("[sdk] UMP1 inspect OK")
    _print_fit("SaveFS", SAVEFS_MAX_FILE, info["file_size"], "64.5 KiB")
    _print_fit("RAMFS", RAMFS_MAX_FILE, info["file_size"], "944 KiB")
    if info["file_size"] > SAVEFS_MAX_FILE:
        print("[sdk] note: larger than one 64.5 KiB SaveFS snapshot; "
              "store it in the base MiniFS image instead")
    return 0


# ---------------------------------------------------------------------------
# push
# ---------------------------------------------------------------------------

def cmd_push(args) -> int:
    path = Path(args.file)
    if not path.is_file():
        raise SdkError(f"file not found: {path}")
    data = path.read_bytes()
    if not data:
        raise SdkError("refusing to push an empty file")
    adler = zlib.adler32(data) & 0xFFFFFFFF
    remote = (args.name or path.name).upper()
    if len(remote) > 15:
        raise SdkError(f"remote name too long (15 max): {remote}")
    print(f"[sdk] pushing    : {path.name} -> {remote} "
          f"({fmt_size(len(data))} B, Adler-32 0x{adler:08x})")

    sock = socket.create_connection((args.host, args.port),
                                    timeout=args.timeout)
    sock.settimeout(0.25)
    received = bytearray()

    def pump(deadline: float, needle: bytes | None = None) -> bool:
        while time.time() < deadline:
            try:
                chunk = sock.recv(4096)
            except socket.timeout:
                if needle is None:
                    continue
                continue
            except OSError:
                return False
            if not chunk:
                return False
            received.extend(chunk)
            if needle is not None and needle in received:
                return True
        return needle is None

    try:
        if args.wait_ready:
            print("[sdk] waiting for guest [serial] READY ...")
            if not pump(time.time() + args.timeout, b"[serial] READY"):
                tail = bytes(received[-600:]).decode("ascii", "replace")
                raise SdkError(
                    "guest never sent [serial] READY (did you type "
                    f"`uploadb {remote} {len(data)}`?); tail: {tail!r}")
        for offset in range(0, len(data), 512):
            sock.sendall(data[offset:offset + 512])
            time.sleep(0.001)
        deadline = time.time() + args.timeout
        while time.time() < deadline:
            if b"[serial] uploadb OK" in received or \
                    b"[serial] uploadb FAIL" in received:
                break
            pump(time.time() + 0.25)
        text = bytes(received)
        match = re.search(
            rb"\[serial\] uploadb (OK|FAIL) (\S+) (\d+) ([0-9a-fA-F]{8})",
            text)
        if not match:
            tail = text[-600:].decode("ascii", "replace")
            raise SdkError(f"no uploadb result from guest; tail: {tail!r}")
        status, guest_name, guest_size, guest_adler = match.groups()
        size = int(guest_size)
        checksum = int(guest_adler, 16)
        if status != b"OK":
            raise SdkError(f"guest reported uploadb FAIL for {guest_name!r}")
        if size != len(data):
            raise SdkError(f"guest stored {size} B, sent {len(data)} B")
        if checksum != adler:
            raise SdkError(
                f"Adler-32 mismatch: guest 0x{checksum:08x}, "
                f"host 0x{adler:08x}")
        print(f"[sdk] uploadb OK : {guest_name.decode('ascii', 'replace')} "
              f"{fmt_size(size)} B, Adler-32 0x{checksum:08x} (match)")
        return 0
    finally:
        try:
            sock.close()
        except OSError:
            pass


# ---------------------------------------------------------------------------
# run
# ---------------------------------------------------------------------------

def _stream_tail(log: Path, offset: int) -> int:
    try:
        with log.open("rb") as handle:
            handle.seek(offset)
            data = handle.read()
    except OSError:
        return offset
    if data:
        sys.stdout.write(data.decode("utf-8", "replace"))
        sys.stdout.flush()
        offset += len(data)
    return offset


def _wait_login(log: Path, timeout: float) -> None:
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            if b"[mouse]" in log.read_bytes():
                return
        except OSError:
            pass
        time.sleep(0.15)
    raise SdkError("guest never reached the MiniOS desktop ([mouse] marker)")


def cmd_run(args) -> int:
    if not IMAGE.is_file():
        raise SdkError(f"missing {IMAGE}; run `python c/build_c.py` first")
    if not QEMU.exists() and shutil.which(str(QEMU)) is None:
        raise SdkError(f"QEMU not found: {QEMU}")

    sources = [Path(s) for s in args.source]
    with tempfile.TemporaryDirectory(prefix="minios-sdk-run-") as td:
        td = Path(td)
        if all(s.suffix.lower() in (".c", ".s") for s in sources):
            app = td / (sources[0].stem.upper() + ".MEX")
            build_mex(sources, app, slim=not args.full, gui=args.gui,
                      name=None, opt="-O1")
        elif len(sources) == 1 and sources[0].suffix.lower() in (".mex", ".bin"):
            app = sources[0]
        else:
            raise SdkError("run takes C sources or one .MEX/.BIN file")

        stem = re.sub(r"[^A-Z0-9_.-]", "_", app.stem.upper())[:11]
        remote = f"{stem}.MEX"
        private = td / "MiniOS-SDK-run.img"
        inject_into_image(IMAGE, {remote: app.read_bytes()}, private)
        print(f"[sdk] private floppy: {private.name} ({fmt_size(private.stat().st_size)} B)")
        print(f"[sdk] injected      : {remote} ({fmt_size(app.stat().st_size)} B)")

        mon_port = free_port()
        log = td / "serial.log"
        cmd = [
            str(QEMU), "-name", "MiniOS-SDK",
            "-drive", f"file={private.as_posix()},if=floppy,format=raw",
            "-boot", "a", "-m", "128", "-vga", "std",
            "-monitor", f"tcp:127.0.0.1:{mon_port},server,nowait",
            "-serial", f"file:{log.as_posix()}",
            "-rtc", "base=localtime",
        ]
        if args.headless:
            cmd += ["-display", "none"]
        err_path = td / "qemu.err"
        err_file = err_path.open("wb")
        proc = subprocess.Popen(cmd, stdout=err_file, stderr=subprocess.STDOUT)
        hmp: Hmp | None = None
        offset = 0
        try:
            hmp = Hmp(mon_port)
            _wait_login(log, 40.0)
            time.sleep(1.0)
            if args.headless:
                offset = _stream_tail(log, offset)
            command = stem.lower()
            if args.args:
                command += " " + args.args
            if len(command) >= 127:
                raise SdkError("command line is longer than the 127-byte "
                               "MiniOS shell buffer")
            print(f"[sdk] guest command: {command}")
            hmp.type(command + "\n")
            deadline = time.time() + args.timeout
            if args.headless:
                while time.time() < deadline and proc.poll() is None:
                    offset = _stream_tail(log, offset)
                    time.sleep(0.15)
                offset = _stream_tail(log, offset)
            else:
                print(f"[sdk] window is open; quitting in {args.timeout:.0f}s "
                      "(Ctrl-C to close now)")
                while time.time() < deadline and proc.poll() is None:
                    time.sleep(0.25)
        except KeyboardInterrupt:
            print("\n[sdk] interrupted")
        finally:
            if hmp is not None:
                try:
                    hmp.cmd("quit")
                except Exception:
                    pass
                hmp.close()
            try:
                proc.wait(timeout=6)
            except Exception:
                # Never touch any other QEMU: only the PID we spawned.
                proc.kill()
                try:
                    proc.wait(timeout=4)
                except Exception:
                    pass
            err_file.close()
            text = ""
            try:
                text = err_path.read_text("utf-8", "replace").strip()
            except OSError:
                pass
            if text:
                print(f"[sdk] qemu stderr:\n{text}")
    return 0


# ---------------------------------------------------------------------------
# sync-headers
# ---------------------------------------------------------------------------

def cmd_sync_headers(_args) -> int:
    if not RT_INCLUDE.is_dir():
        raise SdkError(f"runtime headers not found: {RT_INCLUDE}")
    if SDK_INCLUDE.exists():
        shutil.rmtree(SDK_INCLUDE)
    shutil.copytree(RT_INCLUDE, SDK_INCLUDE)
    count = sum(1 for p in SDK_INCLUDE.rglob("*") if p.is_file())
    total = sum(p.stat().st_size for p in SDK_INCLUDE.rglob("*") if p.is_file())
    print(f"[sdk] mirrored {count} headers ({fmt_size(total)} B) into "
          f"{SDK_INCLUDE.relative_to(ROOT)}")
    return 0


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------

def make_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(
        prog="minios-sdk",
        description="MiniOS SDK v1 - build, inspect, push and run .MEX apps")
    sub = ap.add_subparsers(dest="command", required=True)

    b = sub.add_parser("build", help="compile C sources into a .MEX")
    b.add_argument("sources", nargs="+", help="C source files")
    b.add_argument("-o", "--output", help="output file (default: <src>.MEX)")
    b.add_argument("--slim", action="store_true", default=True,
                   help="small integer/string runtime (default)")
    b.add_argument("--full", action="store_true",
                   help="full ISO C23 runtime (floats, wide chars, ...)")
    b.add_argument("--gui", action="store_true",
                   help="mark the app as a GUI (Canvas) application")
    b.add_argument("--name", help="MEX1 application name (<= 15 bytes)")
    opt = b.add_mutually_exclusive_group()
    opt.add_argument("-O0", action="store_const", const="-O0", dest="opt")
    opt.add_argument("-O1", action="store_const", const="-O1", dest="opt")
    b.set_defaults(opt="-O1")
    b.add_argument("-I", dest="include", action="append", default=[],
                   metavar="DIR", help="extra include directory")
    b.add_argument("-D", dest="define", action="append", default=[],
                   metavar="MACRO", help="extra preprocessor definition")
    b.add_argument("--no-compress", action="store_true",
                   help="keep a raw MEX1 payload (no UMPZ wrapper)")
    b.add_argument("--cc", help="path to minicc_host(.exe)")
    b.set_defaults(func=cmd_build)

    i = sub.add_parser("inspect", help="verify a .MEX/.UMP1 image")
    i.add_argument("file")
    i.set_defaults(func=cmd_inspect)

    p = sub.add_parser("push", help="upload a file over QEMU TCP serial")
    p.add_argument("file")
    p.add_argument("--name", help="remote RAMFS name (default: file name)")
    p.add_argument("--host", default="127.0.0.1")
    p.add_argument("--port", type=int, default=5555)
    p.add_argument("--wait-ready", action="store_true",
                   help="wait for the guest [serial] READY marker")
    p.add_argument("--timeout", type=float, default=30.0)
    p.set_defaults(func=cmd_push)

    r = sub.add_parser("run", help="run a .MEX from a private floppy copy")
    r.add_argument("source", nargs="+", help="C sources or one .MEX file")
    r.add_argument("--args", default="", help="guest program arguments")
    r.add_argument("--slim", action="store_true", default=True)
    r.add_argument("--full", action="store_true")
    r.add_argument("--gui", action="store_true")
    r.add_argument("--headless", action="store_true",
                   help="no window; stream COM1 output to stdout")
    r.add_argument("--timeout", type=float, default=30.0)
    r.set_defaults(func=cmd_run)

    s = sub.add_parser("sync-headers",
                       help="copy c/minicc/rt/include into sdk/include")
    s.set_defaults(func=cmd_sync_headers)
    return ap


def _fix_argv(argv: list[str]) -> list[str]:
    """Allow `--args --selftest`: argparse would read the value as an option."""
    out: list[str] = []
    i = 0
    while i < len(argv):
        if argv[i] == "--args" and i + 1 < len(argv):
            out.append("--args=" + argv[i + 1])
            i += 2
            continue
        out.append(argv[i])
        i += 1
    return out


def main(argv: list[str] | None = None) -> int:
    ap = make_parser()
    args = ap.parse_args(_fix_argv(list(sys.argv[1:] if argv is None else argv)))
    try:
        return args.func(args)
    except SdkError as exc:
        print(f"[sdk] error: {exc}", file=sys.stderr)
        return 1
    except subprocess.CalledProcessError as exc:
        print(f"[sdk] error: command failed with {exc.returncode}",
              file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
