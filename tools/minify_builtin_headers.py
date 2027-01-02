#!/usr/bin/env python3
"""Semantics-preserving whitespace/comment minifier for embedded headers.

MiniCC's canonical embedded standard/SDK headers live as C string arrays in
``c/minicc/src/builtin_headers.inc``.  This tool removes C comments and leading /
trailing horizontal whitespace while preserving every newline (so header line
numbers in diagnostics and __LINE__ are unchanged), string/character literals,
and preprocessor line continuations.

It rewrites every ``static const char hdr_*[]`` array in place and prints the
saved byte count.  ``tools/compress_builtin_headers.py`` compresses this file
into ``builtin_inc.c``; ``tools/check_header_sync.py`` uses the same
normalization for headers required to stay semantically identical to
``sdk/include``.

Run: python tools/minify_builtin_headers.py [--check]
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILTIN = ROOT / "c" / "minicc" / "src" / "builtin_headers.inc"
HEADER_MARK_RE = re.compile(
    r"/\*\s*@header:\s*([^\s*]+)\s*\*/\s*\n"
    r"\s*static const char (hdr_\w+)\[\]\s*=\s*\n(.*?);\n",
    re.S,
)


def unescape_c_str(s: str) -> str:
    out: list[str] = []
    i = 0
    while i < len(s):
        if s[i] == "\\" and i + 1 < len(s):
            c = s[i + 1]
            out.append({"n": "\n", "t": "\t", "r": "\r", '"': '"',
                        "\\": "\\"}.get(c, c))
            i += 2
        else:
            out.append(s[i])
            i += 1
    return "".join(out)


def escape_c_line(line: str) -> str:
    out: list[str] = []
    for c in line:
        if c == "\\":
            out.append("\\\\")
        elif c == '"':
            out.append('\\"')
        elif c == "\t":
            out.append("\\t")
        elif c == "\r":
            out.append("\\r")
        else:
            out.append(c)
    return "".join(out)


def minify_embedded(text: str) -> str:
    """Remove comments and leading/trailing horizontal whitespace.

    Newlines inside block comments and all normal line breaks are preserved.
    Comments become a single space so tokens separated only by a comment do
    not accidentally merge.  String and character literals are copied
    verbatim, including escape sequences.
    """
    text = text.replace("\r\n", "\n").replace("\r", "\n")
    out: list[str] = []
    state = "code"
    i = 0
    n = len(text)
    while i < n:
        c = text[i]
        if state == "code":
            if c == "/" and i + 1 < n and text[i + 1] == "*":
                out.append(" ")
                i += 2
                state = "block"
                continue
            if c == "/" and i + 1 < n and text[i + 1] == "/":
                i += 2
                state = "line"
                continue
            if c == '"':
                state = "str"
            elif c == "'":
                state = "char"
            out.append(c)
            i += 1
        elif state == "block":
            if c == "*" and i + 1 < n and text[i + 1] == "/":
                state = "code"
                i += 2
                continue
            if c == "\n":
                out.append("\n")
            i += 1
        elif state == "line":
            if c == "\n":
                out.append("\n")
                state = "code"
            i += 1
        else:
            out.append(c)
            i += 1
            if c == "\\" and i < n:
                out.append(text[i])
                i += 1
            elif (state == "str" and c == '"') or (state == "char" and c == "'"):
                state = "code"
    stripped = "".join(out)
    lines = []
    for line in stripped.split("\n"):
        lines.append(line.strip(" \t"))
    return "\n".join(lines)


def parse_array_body(body: str) -> str:
    parts: list[str] = []
    for line in body.splitlines():
        line = line.strip()
        if line.startswith('"') and line.endswith('"'):
            parts.append(unescape_c_str(line[1:-1]))
    return "".join(parts)


def parse_header_source(text: str) -> list[tuple[str, str, str]]:
    """Return (header_name, C symbol, content) in file order."""
    text = text.replace("\r\n", "\n")
    entries: list[tuple[str, str, str]] = []
    for m in HEADER_MARK_RE.finditer(text):
        entries.append((m.group(1), m.group(2), parse_array_body(m.group(3))))
    return entries


def render_array_body(text: str) -> str:
    if text.endswith("\n"):
        lines = text[:-1].split("\n")
        suffix_newline = True
    else:
        lines = text.split("\n")
        suffix_newline = False
    out = []
    for line in lines:
        out.append('\t"' + escape_c_line(line) + '\\n"')
    if not suffix_newline and out:
        # Last line had no newline in the embedded header.
        out[-1] = out[-1][:-2] + '"'
    return "\n".join(out)


def rewrite(builtin: Path, *,
            check_only: bool = False) -> tuple[int, int, int]:
    raw = builtin.read_text(encoding="utf-8", errors="replace")
    nl = "\r\n" if "\r\n" in raw else "\n"
    norm = raw.replace("\r\n", "\n")
    total_before = 0
    total_after = 0
    changed = 0

    def repl(m: re.Match[str]) -> str:
        nonlocal total_before, total_after, changed
        name = m.group(1)
        body = m.group(2)
        content = parse_array_body(body)
        mini = minify_embedded(content)
        total_before += len(content)
        total_after += len(mini)
        if mini != content:
            changed += 1
        if check_only:
            return m.group(0)
        new_body = render_array_body(mini)
        return f"static const char {name}[] =\n{new_body};\n"

    new_norm = re.sub(
        r"^static const char (hdr_\w+)\[\] =\n(.*?);\n",
        repl, norm, flags=re.M | re.S)
    if not check_only and new_norm != norm:
        builtin.write_text(new_norm.replace("\n", nl), encoding="utf-8",
                           newline="")
    return total_before, total_after, changed


def main() -> int:
    check_only = "--check" in sys.argv[1:]
    before, after, changed = rewrite(BUILTIN, check_only=check_only)
    print(f"[minify-headers] {changed} arrays change; "
          f"{before:,} -> {after:,} bytes (saved {before - after:,})")
    if check_only and changed:
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
