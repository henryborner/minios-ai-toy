#!/usr/bin/env python3
"""C++ SDK link-surface regression.

MiniOS runtime headers are also consumed by C++ SDK users.  A C++ translation
unit must see C linkage for malloc/memcpy/abort/sin/minios_* etc.  This test
compiles one C++ probe with clang++ and asserts the undefined symbols in the
object are unmangled (``malloc``, not ``_Z6mallocj``).

100% original MIT code.
"""
from __future__ import annotations

import argparse
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
INCLUDE_DIRS = [
    ROOT / "c" / "minicc" / "rt" / "include",
    ROOT / "sdk" / "include",
]

PROBE = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <assert.h>
#include <complex.h>
#include <minios.h>
#include <ui_card.h>
#include <ui_kit.h>

void cxx_sdk_probe(void)
{
    char buf[4];
    void *p = malloc(4);
    memcpy(buf, "x", 2);
    (void)sin(1.0);
    (void)creal(CMPLX(1.0, 2.0));
    minios_serial_write("x", 1);

    /* NULL must stay a null pointer constant in C++: `((void *)0)` does not
     * convert implicitly to `const char *`. */
    const char *nl = NULL;
    buf[0] = nl ? 'y' : 'n';

    /* Static-inline UI headers are part of the SDK and must parse as C++. */
    UiFileDlg dlg;
    ui_file_dlg_open(&dlg, 0, "C:/X");
    (void)p;
    abort();
}
"""


def find_tool(names: list[str], extra: list[Path]) -> str:
    for name in names:
        path = shutil.which(name)
        if path:
            return path
    for path in extra:
        if path.is_file():
            return str(path)
    raise SystemExit("cxx_sdk_test: missing tool: " + ", ".join(names))


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="MiniOS C++ SDK header test")
    ap.add_argument("--clangxx", default=None)
    ap.add_argument("--nm", default=None)
    args = ap.parse_args(argv)

    clangxx = args.clangxx or find_tool(
        ["clang++"],
        [Path(r"C:/msys64/ucrt64/bin/clang++.exe")],
    )
    nm = args.nm or find_tool(
        ["llvm-nm", "nm"],
        [Path(r"C:/msys64/ucrt64/bin/llvm-nm.exe"),
         Path(r"C:/msys64/ucrt64/bin/nm.exe")],
    )

    with tempfile.TemporaryDirectory(prefix="minios-cxx-") as td_raw:
        td = Path(td_raw)
        src = td / "probe.cpp"
        src.write_text(PROBE, encoding="ascii")
        wanted = ["malloc", "memcpy", "abort", "sin", "creal",
                  "minios_serial_write"]
        for index, include_dir in enumerate(INCLUDE_DIRS):
            obj = td / ("probe%d.o" % index)
            proc = subprocess.run(
                [clangxx, "--target=i386-unknown-none-elf", "-ffreestanding",
                 "-O0", "-I", str(include_dir), "-c", str(src), "-o", str(obj)],
                text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            )
            if proc.returncode != 0:
                print(proc.stdout + proc.stderr, file=sys.stderr)
                raise SystemExit("cxx_sdk_test: clang++ compile failed for %s"
                                 % include_dir)

            nm_out = subprocess.run([nm, str(obj)], text=True,
                                    stdout=subprocess.PIPE,
                                    stderr=subprocess.PIPE)
            if nm_out.returncode != 0:
                print(nm_out.stdout + nm_out.stderr, file=sys.stderr)
                raise SystemExit("cxx_sdk_test: nm failed for %s" % include_dir)

            text = nm_out.stdout
            missing = [s for s in wanted
                       if not re.search(r"\bU " + re.escape(s) + r"\b", text)]
            mangled = [s for s in wanted
                       if re.search(r"\bU _Z[0-9]+" + re.escape(s), text)]
            if missing:
                print(text, file=sys.stderr)
                raise SystemExit("cxx_sdk_test: missing C symbols in %s: %s"
                                 % (include_dir, ", ".join(missing)))
            if mangled:
                print(text, file=sys.stderr)
                raise SystemExit("cxx_sdk_test: mangled symbols in %s: %s"
                                 % (include_dir, ", ".join(mangled)))
            print("CXX-SDK PASS [%s]: malloc/memcpy/abort/sin/creal/"
                  "minios_serial_write have C linkage" % include_dir)
    return 0


if __name__ == "__main__":
    sys.exit(main())
