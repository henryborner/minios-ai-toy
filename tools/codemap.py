#!/usr/bin/env python3
"""Zero-token repo codemap generator, symbol locator, and context slicer for MiniOS 2.0.

Usage:
  python tools/codemap.py map
  python tools/codemap.py find <regex>
  python tools/codemap.py slice <path:start-end> [<path2:start-end> ...] [-o out.txt]
"""
from __future__ import annotations

import argparse
import glob
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))

MAP_PATTERNS = [
    "c/*.h",
    "c/*.c",
    "sdk/include/*.h",
    "sdk/apps/*/*.c",
    "c/mpy_port/syscall.h",
    "c/mpy_port/vfs_minios.c",
    "c/minicc/rt/include/*.h",
    "c/minicc/rt/rt_syscall.h",
    "c/minicc/rt/rt_minios.c",
    "c/minicc/src/*.h",
    "c/minicc/src/*.c",
]

SKIP_BASENAMES = {"rt_embed.h", "builtin_inc.c"}

FUNC_RE = re.compile(
    r"^(?:static\s+|inline\s+|extern\s+)*"
    r"(?:const\s+|unsigned\s+|signed\s+|struct\s+\w+\s+|enum\s+\w+\s+)*"
    r"[A-Za-z_]\w*(?:\s*\*+\s*|\s+)([A-Za-z_]\w*)\s*\([^;]*\)\s*\{"
)
STRUCT_RE = re.compile(r"^(?:typedef\s+)?(struct|enum|union)\s+([A-Za-z_]\w*)\s*\{")


def iter_tracked_files() -> list[str]:
    seen: set[str] = set()
    files: list[str] = []
    for pat in MAP_PATTERNS:
        for p in sorted(glob.glob(os.path.join(ROOT, pat))):
            rel = os.path.relpath(p, ROOT).replace("\\", "/")
            if os.path.basename(rel) in SKIP_BASENAMES:
                continue
            if rel not in seen and os.path.isfile(p):
                seen.add(rel)
                files.append(rel)
    return files


def scan_symbols(rel_path: str) -> tuple[int, list[tuple[int, str]]]:
    full = os.path.join(ROOT, rel_path)
    with open(full, "r", encoding="utf-8", errors="replace") as f:
        lines = f.readlines()
    syms: list[tuple[int, str]] = []
    for idx, raw in enumerate(lines, 1):
        if raw.startswith((" ", "\t", "/", "*", "#")):
            continue
        s = raw.strip()
        m = STRUCT_RE.match(s)
        if m:
            syms.append((idx, f"{m.group(1)} {m.group(2)}"))
            continue
        m = FUNC_RE.match(s)
        if m:
            name = m.group(1)
            if name not in {"if", "for", "while", "switch", "else"}:
                syms.append((idx, f"{name}()"))
    return len(lines), syms


def cmd_map(out_path: str) -> None:
    files = iter_tracked_files()
    out_lines = [
        "# MiniOS 2.0 Code Map (Auto-generated)",
        "",
        "Use this index to locate exact line ranges before reading any file.",
        "Refresh with `python tools/codemap.py map`.",
        "",
    ]
    for rel in files:
        nlines, syms = scan_symbols(rel)
        out_lines.append(f"## `{rel}` ({nlines} lines)")
        if not syms:
            out_lines.append("- (no top-level definitions parsed)")
        else:
            # Compact: pack up to 4 symbols per line for dense low-token scanning
            chunks = [f"`L{ln}:{name}`" for ln, name in syms]
            for i in range(0, len(chunks), 5):
                out_lines.append("- " + " | ".join(chunks[i : i + 5]))
        out_lines.append("")
    full_out = os.path.join(ROOT, out_path)
    os.makedirs(os.path.dirname(full_out), exist_ok=True)
    with open(full_out, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out_lines))
    print(f"Wrote {out_path}: {len(files)} files indexed, {len(out_lines)} lines.")


def cmd_find(pattern: str) -> None:
    rx = re.compile(pattern, re.IGNORECASE)
    hits = 0
    for rel in iter_tracked_files():
        _, syms = scan_symbols(rel)
        for ln, name in syms:
            if rx.search(name):
                print(f"{rel}:{ln}  {name}")
                hits += 1
    if hits == 0:
        print(f"No top-level symbols matching /{pattern}/")


def cmd_slice(specs: list[str], out_path: str | None) -> None:
    parts: list[str] = []
    total_lines = 0
    for spec in specs:
        m = re.match(r"^(.+):(\d+)-(\d+)$", spec)
        if not m:
            raise SystemExit(f"Invalid slice spec (expected path:start-end): {spec}")
        rel, start_s, end_s = m.group(1), int(m.group(2)), int(m.group(3))
        full = os.path.join(ROOT, rel)
        with open(full, "r", encoding="utf-8", errors="replace") as f:
            lines = f.readlines()
        start = max(1, start_s)
        end = min(len(lines), end_s)
        parts.append(f"=== {rel}:{start}-{end} (total {len(lines)} lines) ===")
        for ln in range(start, end + 1):
            parts.append(f"{ln:5d}: {lines[ln - 1].rstrip()}")
        parts.append("")
        total_lines += max(0, end - start + 1)
    text = "\n".join(parts)
    if out_path:
        os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
        with open(out_path, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        print(f"Sliced {len(specs)} ranges ({total_lines} lines, {len(text)} bytes) -> {out_path}")
    else:
        sys.stdout.write(text)


def main() -> None:
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    p_map = sub.add_parser("map")
    p_map.add_argument("-o", "--out", default="docs/CODE_MAP.md")
    p_find = sub.add_parser("find")
    p_find.add_argument("pattern")
    p_slice = sub.add_parser("slice")
    p_slice.add_argument("specs", nargs="+")
    p_slice.add_argument("-o", "--out", default=None)
    args = ap.parse_args()
    if args.cmd == "map":
        cmd_map(args.out)
    elif args.cmd == "find":
        cmd_find(args.pattern)
    elif args.cmd == "slice":
        cmd_slice(args.specs, args.out)


if __name__ == "__main__":
    main()
