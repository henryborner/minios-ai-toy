#!/usr/bin/env python3
"""MiniCC host regression suite plus pure in-guest self-hosted E2E tests.

`--host-only` runs the Milestone M4 corpus: compile with
c/minicc/build/minicc_host.exe, inject the UMP1 files into a temporary image
and verify every PASS token over COM1.

The default mode and `--guest-only` run the Milestone M5 self-hosted loop on
the REAL freshly built MiniOS-C.img with ZERO host-precompiled user binaries:
the guest compiles HELLO.C, DRAW.C, a live RAMFS-authored source, the injected
plain-text M6..M11 integration sources and a faulting program with its own
CC.BIN, exercises `cc -run RUNME.C alpha 42 -flag` (ephemeral RAMFS image,
zero floppy writes), then a SaveFS persistence reboot round-trip.  Only USER.C
and PERSIST.C are authored keystroke-by-keystroke inside the guest; the larger
M6..M11/RUNME/FAULT sources are injected as plain .C text (never precompiled)
so the guest still does 100% of the compilation while the suite finishes in
minutes, not hours.

Every QEMU instance uses a dynamically allocated TCP monitor port.  Temporary
images are removed automatically and all spawned QEMU processes are reaped.
"""
from __future__ import annotations

import argparse
import re
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "c"))
from minios_layout import FLOPPY_SIZE, FS_LBA, FS_MAX_BYTES, FS_OFFSET, SAVEFS_LBA

IMAGE = ROOT / "MiniOS-C.img"
HOST_EXE = ROOT / "c" / "minicc" / "build" / ("minicc_host.exe" if os.name == "nt" else "minicc_host")
BUILD_SCRIPT = ROOT / "c" / "minicc" / "build_minicc.py"
QEMU = Path(os.environ.get(
    "MINIOS_QEMU",
    shutil.which("qemu-system-i386") or (
        r"C:\msys64\ucrt64\bin\qemu-system-i386.exe" if os.name == "nt" else "qemu-system-i386"
    ),
))

KEYMAP = {
    " ": "spc", "\n": "ret", "-": "minus", ".": "dot", "/": "slash",
    "=": "equal", "*": "shift-8", "(": "shift-9", ")": "shift-0",
    "+": "shift-equal", ":": "shift-semicolon", "_": "shift-minus",
    ",": "comma", ";": "semicolon", "'": "apostrophe", "\\": "backslash",
    "[": "bracket_left", "]": "bracket_right", "<": "shift-comma",
    ">": "shift-dot", "\"": "shift-apostrophe", "{": "shift-bracket_left",
    "}": "shift-bracket_right", "!": "shift-1", "@": "shift-2",
    "#": "shift-3", "$": "shift-4", "%": "shift-5", "^": "shift-6",
    "&": "shift-7", "|": "shift-backslash", "?": "shift-slash",
    "~": "shift-grave_accent",
}


# ---------------------------------------------------------------------------
# Test sources
# ---------------------------------------------------------------------------

T1 = r"""
#include <stdio.h>
#include <string.h>
#include <minios.h>

static int finish(int ok, const char *pass, const char *fail)
{
    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

int main(void)
{
    int ok = 1;
    int a = -17, b = 5;
    unsigned int u = 0xFFFFFFF0u;
    char buf[96];

    ok &= (7 + 5 == 12);
    ok &= (7 - 5 == 2);
    ok &= (7 * 5 == 35);
    ok &= (17 / 5 == 3);
    ok &= (17 % 5 == 2);
    ok &= (a / b == -3);
    ok &= (a % b == -2);
    ok &= (u / 16u == 0x0FFFFFFFu);
    ok &= (u % 16u == 0u);
    ok &= ((-8 >> 2) == -2);
    ok &= ((0x80000000u >> 4) == 0x08000000u);
    ok &= ((1 << 5) == 32);
    ok &= ((-1 < 1) != 0);
    ok &= ((0xFFFFFFFFu > 1u) != 0);
    ok &= ((unsigned char)300 == 44);
    ok &= ((signed char)200 == -56);
    ok &= ((unsigned short)0x12345 == 0x2345);
    ok &= ((~0) == -1);
    ok &= (((6 & 3) == 2) && ((6 | 3) == 7) && ((6 ^ 3) == 5));
    {
        _Bool bb = 5;
        ok &= (bb == 1);
        bb = 0;
        ok &= (bb == 0);
    }
    {
        int x = 0;
        ok &= (0 && (x = 1)) == 0;
        ok &= (x == 0);
        ok &= (1 || (x = 2)) == 1;
        ok &= (x == 0);
    }
    ok &= ((1 ? 10 : 20) == 10);
    {
        int x = 0;
        (x = 3, x += 2);
        ok &= (x == 5);
    }
    ok &= (sizeof(int) == 4 && sizeof(long) == 4 && sizeof(char) == 1);
    ok &= (sizeof(short) == 2 && sizeof(int *) == 4);
    ok &= (snprintf(buf, sizeof(buf), "%d %u %x", -5, 4000000000u, 0xabc) > 0);
    ok &= (strcmp(buf, "-5 4000000000 abc") == 0);
    return finish(ok, "MINICC:T1:PASS\n", "MINICC:T1:FAIL\n");
}
"""

T2 = r"""
#include <string.h>
#include <minios.h>

static int finish(int ok, const char *pass, const char *fail)
{
    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

int main(void)
{
    int ok = 1;
    int a[5] = {10, 20, 30, 40, 50};
    int *p = a;
    int *e = &a[4];
    int x = 42;
    int *q = &x;
    int **qq = &q;
    int m[2][3] = {{1, 2, 3}, {4, 5, 6}};
    char s[] = "abcdef";
    char *cp = s;

    ok &= (p[0] == 10 && *(p + 2) == 30);
    ok &= (e - p == 4);
    p += 2;
    ok &= (*p == 30);
    p--;
    ok &= (*p == 20);
    ok &= (p - a == 1);
    ok &= (*(*(m + 1) + 1) == 5);
    ok &= (m[1][2] == 6);
    ok &= (m[0][0] == 1 && m[0][2] == 3);
    ok &= (**qq == 42);
    *q += 8;
    ok &= (x == 50);
    ok &= (cp[3] == 'd');
    ok &= (*(cp + 5) == 'f');
    cp += 2;
    ok &= (strcmp(cp, "cdef") == 0);
    {
        int **pp = &p;
        ok &= (**pp == 20);
    }
    {
        void *vp = a;
        int *zp = (int *)vp;
        ok &= (zp[3] == 40);
    }
    {
        char c = 'A';
        char *pc = &c;
        *pc = 'B';
        ok &= (c == 'B');
    }
    return finish(ok, "MINICC:T2:PASS\n", "MINICC:T2:FAIL\n");
}
"""

T3 = r"""
#include <string.h>
#include <minios.h>

typedef struct Point {
    int x;
    int y;
} Point;

struct Rect {
    Point a;
    Point b;
    int id;
};

union U {
    unsigned int i;
    unsigned char c[4];
};

enum Color { RED = 0, GREEN = 5, BLUE };

typedef unsigned int u32;

static int finish(int ok, const char *pass, const char *fail)
{
    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

int main(void)
{
    int ok = 1;
    Point p = {3, 4};
    Point q = p;
    struct Rect r = {{1, 2}, {3, 4}, 9};
    struct Rect r2;
    Point *pp = &p;
    struct Rect *rp = &r;
    union U u;
    int arr[6] = {1, 2};
    char s[8] = "hi";
    u32 big = 0xFFFFFFFFu;

    ok &= (p.x == 3 && p.y == 4);
    q.x = 7;
    ok &= (p.x == 3 && q.x == 7);
    ok &= (r.a.x == 1 && r.a.y == 2 && r.b.x == 3 && r.b.y == 4);
    ok &= (r.id == 9);
    ok &= (pp->y == 4);
    ok &= (rp->b.x == 3 && rp->id == 9);
    {
        struct Rect copy = r;
        ok &= (copy.b.y == 4 && copy.id == 9);
    }
    r2 = r;
    ok &= (r2.id == 9 && r2.a.x == 1);
    u.i = 0x01020304u;
    ok &= (u.c[0] == 4 && u.c[3] == 1);
    ok &= (GREEN == 5 && BLUE == 6 && RED == 0);
    ok &= (arr[0] == 1 && arr[1] == 2 && arr[2] == 0 && arr[5] == 0);
    ok &= (s[0] == 'h' && s[1] == 'i' && s[2] == 0);
    ok &= (sizeof(Point) == 8);
    ok &= (sizeof(struct Rect) == 20);
    ok &= (big == 0xFFFFFFFFu);
    {
        typedef struct Point P2;
        P2 z = {8, 9};
        ok &= (z.x == 8 && z.y == 9);
    }
    return finish(ok, "MINICC:T3:PASS\n", "MINICC:T3:FAIL\n");
}
"""

T4 = r"""
#include <string.h>
#include <minios.h>

static int finish(int ok, const char *pass, const char *fail)
{
    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

int main(void)
{
    int ok = 1;
    int i;
    int sum = 0;

    for (i = 0; i < 10; i++) {
        if ((i & 1) == 0)
            continue;
        sum += i;
    }
    ok &= (sum == 25);

    sum = 0;
    i = 0;
    while (i < 5) {
        sum += i;
        i++;
    }
    ok &= (sum == 10);

    sum = 0;
    i = 0;
    do {
        sum += i;
        i++;
    } while (i < 3);
    ok &= (sum == 3);

    sum = 0;
    for (i = 0; i < 10; i++) {
        if (i == 5)
            break;
        sum += i;
    }
    ok &= (sum == 10);

    i = 0;
back:
    i++;
    if (i < 3)
        goto back;
    ok &= (i == 3);

    goto forward;
    ok &= 0;
forward:
    sum = 0;
    switch (3) {
    case 1:
        sum += 1;
        break;
    case 3:
        sum += 10;
    case 4:
        sum += 20;
        break;
    default:
        sum = 99;
    }
    ok &= (sum == 30);

    sum = 0;
    switch (99) {
    case 1:
        sum = 1;
    default:
        sum = 42;
    }
    ok &= (sum == 42);

    sum = 0;
    switch (2) {
    case 1:
        sum = 1;
        break;
    case 2:
        sum = 2;
        break;
    }
    ok &= (sum == 2);

    {
        int n;
        int total = 0;
        for (n = 0; n < 3; n++) {
            int k;
            for (k = 0; k < 3; k++) {
                if (k == 1)
                    continue;
                total++;
            }
        }
        ok &= (total == 6);
    }
    return finish(ok, "MINICC:T4:PASS\n", "MINICC:T4:FAIL\n");
}
"""

T5 = r"""
#include <stdlib.h>
#include <string.h>
#include <minios.h>

int g_num = 11;
int g_arr[4] = {2, 4, 6, 8};
char g_msg[] = "global";
char *g_ptr = g_msg;
int *g_ip = &g_num;
int g_bss[4];
int g_zero = 0;
char g_buf[8];
static int g_static = 3;

int fact(int n);
int (*g_fp)(int) = fact;

int fact(int n)
{
    return n <= 1 ? 1 : n * fact(n - 1);
}

int fib(int n)
{
    if (n < 2)
        return n;
    return fib(n - 1) + fib(n - 2);
}

int cmpi(const void *a, const void *b)
{
    const int *ia = (const int *)a;
    const int *ib = (const int *)b;
    int x = *ia;
    int y = *ib;
    if (x < y)
        return -1;
    if (x > y)
        return 1;
    return 0;
}

int bump(void)
{
    static int calls;
    calls++;
    return calls;
}

static int finish(int ok, const char *pass, const char *fail)
{
    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

int main(void)
{
    int ok = 1;
    int local[4] = {9, 8, 7, 6};
    char ls[8] = "local";
    int sortme[6] = {5, 1, 4, 2, 6, 3};
    int (*fp)(int) = fact;
    int (*fp2)(int) = &fact;

    ok &= (fact(5) == 120);
    ok &= (fib(10) == 55);
    ok &= (fp(4) == 24 && fp2(4) == 24 && g_fp(3) == 6);
    ok &= (g_num == 11 && *g_ip == 11);
    ok &= (g_arr[0] == 2 && g_arr[3] == 8);
    ok &= (strcmp(g_msg, "global") == 0);
    ok &= (strcmp(g_ptr, "global") == 0);
    ok &= (g_bss[0] == 0 && g_bss[3] == 0 && g_buf[0] == 0);
    ok &= (g_zero == 0);
    ok &= (g_static == 3);
    ok &= (local[0] == 9 && local[3] == 6);
    ok &= (strcmp(ls, "local") == 0 && ls[5] == 0);
    qsort(sortme, 6, sizeof(int), cmpi);
    ok &= (sortme[0] == 1 && sortme[1] == 2 && sortme[5] == 6);
    ok &= (bump() == 1 && bump() == 2 && bump() == 3);
    {
        char *msg = "literal";
        ok &= (msg[0] == 'l' && msg[6] == 'l' && msg[7] == 0);
        ok &= ("abc"[1] == 'b');
    }
    return finish(ok, "MINICC:T5:PASS\n", "MINICC:T5:FAIL\n");
}
"""

T6 = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <minios.h>

static int finish(int ok, const char *pass, const char *fail)
{
    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
    int ok = 1;
    int i;
    int *p;
    int *q;
    char buf[128];
    FILE *fp;
    size_t n;
    long pos;

    p = (int *)malloc(10 * sizeof(int));
    if (!p) {
        ok = 0;
    } else {
        for (i = 0; i < 10; i++)
            p[i] = i * i;
        ok &= (p[9] == 81);
    }
    p = (int *)realloc(p, 20 * sizeof(int));
    if (!p) {
        ok = 0;
    } else {
        ok &= (p[3] == 9);
        p[19] = 77;
        ok &= (p[19] == 77);
    }
    free(p);

    q = (int *)calloc(8, sizeof(int));
    if (!q) {
        ok = 0;
    } else {
        ok &= (q[0] == 0 && q[7] == 0);
        q[2] = 5;
        ok &= (q[2] == 5);
        free(q);
    }

    n = (size_t)snprintf(buf, sizeof(buf), "%d:%s:%c:%x",
                         42, "ok", 'Z', 0xbeef);
    ok &= (n > 0 && strcmp(buf, "42:ok:Z:beef") == 0);

    fp = fopen("MTEST.TMP", "w");
    if (!fp) {
        ok = 0;
    } else {
        n = fwrite("hello-ramfs", 1, 11, fp);
        ok &= (n == 11);
        fclose(fp);
    }

    fp = fopen("MTEST.TMP", "r");
    if (!fp) {
        ok = 0;
    } else {
        for (i = 0; i < 128; i++)
            buf[i] = 0;
        n = fread(buf, 1, 11, fp);
        ok &= (n == 11 && strcmp(buf, "hello-ramfs") == 0);
        ok &= (fseek(fp, 6, SEEK_SET) == 0);
        ok &= (fgetc(fp) == 'r');
        pos = ftell(fp);
        ok &= (pos == 7);
        fclose(fp);
    }
    unlink("MTEST.TMP");

    ok &= (argc >= 3);
    if (argc >= 3) {
        ok &= (strcmp(argv[1], "alpha") == 0 ||
               strcmp(argv[1], "ALPHA") == 0);
        ok &= (strcmp(argv[2], "beta") == 0 ||
               strcmp(argv[2], "BETA") == 0);
    }
    return finish(ok, "MINICC:T6:PASS\n", "MINICC:T6:FAIL\n");
}
"""

MULTI_A = r"""
#include <string.h>
#include <minios.h>

#define SQUARE(x) ((x) * (x))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

#ifdef FEATURE
#define TAGVAL 3
#else
#define TAGVAL 9
#endif

#if TAGVAL == 3
#define GOOD 1
#else
#define GOOD 0
#endif

int helper_add(int a, int b);
extern int shared_value;
extern int multi_b_probe(void);

/* M13a: file-scope names private to this translation unit.  MULTI_B.C
 * declares identically named statics and a different `local_int` typedef;
 * neither unit may see the other's. */
typedef long local_int;
static int counter = 5;
static int bump(void)
{
    return counter * 2;
}

static int finish(int ok, const char *pass, const char *fail)
{
    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

int main(void)
{
    int ok = 1;
    ok &= (SQUARE(5) == 25);
    ok &= (MAX(3, 7) == 7);
    ok &= (GOOD == 1);
    ok &= (helper_add(20, 22) == 42);
    ok &= (shared_value == 77);
    ok &= (bump() == 10);
    ok &= (sizeof(local_int) == 4);
    /* MULTI_B.C: bump() = 100 + 1, sizeof(char) = 1, GOOD must be unseen. */
    ok &= (multi_b_probe() == 102);
    return finish(ok, "MINICC:T7:PASS\n", "MINICC:T7:FAIL\n");
}
"""

MULTI_B = r"""
int shared_value = 77;

/* M13a: same names as MULTI_A.C, completely independent objects. */
typedef char local_int;
static int counter = 100;
static int bump(void)
{
    return counter + 1;
}

#ifdef GOOD
#define GOOD_SEEN 1
#else
#define GOOD_SEEN 0
#endif

int helper_add(int a, int b)
{
    return a + b;
}

int multi_b_probe(void)
{
    return bump() + (int)sizeof(local_int) + GOOD_SEEN;
}
"""

T8 = r"""
#include <stdint.h>
#include <string.h>
#include <minios.h>

static int finish(int ok, const char *pass, const char *fail)
{
    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

int main(void)
{
    int ok = 1;
    uint32_t t1;
    uint32_t t2;
    int w = 0;
    int h = 0;

    t1 = minios_ticks_ms();
    minios_sleep_ms(5);
    t2 = minios_ticks_ms();
    ok &= (t2 >= t1);
    ok &= (t2 > 0);

    ok &= (minios_canvas_open("MINICC M4") == 0);
    minios_canvas_size(&w, &h);
    ok &= (w > 0 && h > 0);
    minios_canvas_clear(0x00102030u);
    minios_canvas_rect(1, 1, 10, 10, 0x00FF0000u);
    minios_canvas_line(0, 0, 20, 20, 0x0000FF00u);
    minios_canvas_present();
    ok &= (minios_canvas_close() == 0);

    return finish(ok, "MINICC:T8:PASS\n", "MINICC:T8:FAIL\n");
}
"""


# Milestone M6 corpus lives in c/tests/ so the same sources can be rebuilt by
# hand; T_I64.C covers EDX:EAX 64-bit integers, T_FP.C the x87 float backend
# and T_MATH.C the <math.h> hardware libm subset (both are guest-executed here,
# so every call lands in the real rt_blob).
def load_test_source(name: str) -> str:
    return (ROOT / "c" / "tests" / name).read_text(encoding="ascii")

TESTS = [
    ("T1.BIN", "MINICC:T1:PASS", [("T1.C", T1)], []),
    ("T2.BIN", "MINICC:T2:PASS", [("T2.C", T2)], []),
    ("T3.BIN", "MINICC:T3:PASS", [("T3.C", T3)], []),
    ("T4.BIN", "MINICC:T4:PASS", [("T4.C", T4)], []),
    ("T5.BIN", "MINICC:T5:PASS", [("T5.C", T5)], []),
    ("T6.BIN", "MINICC:T6:PASS", [("T6.C", T6)], []),
    ("T7.BIN", "MINICC:T7:PASS",
     [("MULTI_A.C", MULTI_A), ("MULTI_B.C", MULTI_B)], ["-D", "FEATURE=1"]),
    ("T8.BIN", "MINICC:T8:PASS", [("T8.C", T8)], []),
    # Milestone M6: 64-bit integers, x87 float/double, <math.h> libm.
    ("T9.BIN", "M6C:I64:PASS", [("T_I64.C", load_test_source("T_I64.C"))], []),
    ("TA.BIN", "M6E:FP:PASS", [("T_FP.C", load_test_source("T_FP.C"))], []),
    ("TB.BIN", "M6F:MATH:PASS", [("T_MATH.C", load_test_source("T_MATH.C"))], []),
    # Milestone M7a: struct/union pass-by-value and return-by-value.
    ("T_SVAL.BIN", "M7A:SVAL:PASS",
     [("T_STRUCT_VAL.C", load_test_source("T_STRUCT_VAL.C"))], []),
    # Milestone M7b: C99 designated initializers and compound literals.
    ("T_INIT.BIN", "M7B:INIT:PASS",
     [("T_C99_INIT.C", load_test_source("T_C99_INIT.C"))], []),
    # Milestone M7c: C99 bit-fields.
    ("T_BFLD.BIN", "M7C:BFLD:PASS",
     [("T_BITFIELD.C", load_test_source("T_BITFIELD.C"))], []),
    # Milestone M7d: C99 VLAs, flexible array members, inline/restrict/__func__.
    ("T_VLA.BIN", "M7D:VLA:PASS",
     [("T_C99_VLA.C", load_test_source("T_C99_VLA.C"))], []),
    # Milestone M8a: C11 anonymous struct/union members, _Static_assert,
    # _Noreturn/<stdnoreturn.h> and _Thread_local.
    ("T_ANON.BIN", "M8A:ANON:PASS",
     [("T_C11_ANON.C", load_test_source("T_C11_ANON.C"))], []),
    # Milestone M8b: C11 _Alignof, _Alignas/<stdalign.h> and _Generic.
    ("T_GEN.BIN", "M8B:GEN:PASS",
     [("T_C11_GEN.C", load_test_source("T_C11_GEN.C"))], []),
    # Milestone M8c: C11 UTF-8/UTF-16/UTF-32/wide literals, UCNs,
    # adjacent literal concatenation and <uchar.h>.
    ("T_UTF.BIN", "M8C:UTF:PASS",
     [("T_C11_UTF.C", load_test_source("T_C11_UTF.C"))], []),
    # Milestone M8d: C11 _Atomic, <stdatomic.h> and i586 hardware atomics.
    ("T_ATOM.BIN", "M8D:ATOM:PASS",
     [("T_C11_ATOMIC.C", load_test_source("T_C11_ATOMIC.C"))], []),
    # Milestone M9a: C23 native keywords, nullptr/nullptr_t, binary
    # literals, digit separators, u8 character/string literals, char8_t.
    ("T_23LX.BIN", "M9A:LEX:PASS",
     [("T_C23_LEX.C", load_test_source("T_C23_LEX.C"))], []),
    # Milestone M9b: ISO C23 preprocessor -- #elifdef/#elifndef, #warning,
    # __VA_OPT__, #embed (binary fixture), __has_embed and __has_include.
    ("T_23PP.BIN", "M9B:PP:PASS",
     [("T_C23_PP.C", load_test_source("T_C23_PP.C"))],
     ["-I", str(ROOT / "c" / "tests")]),
    # Milestone M9c: ISO C23 [[...]] attributes and __has_c_attribute,
    # empty initializer {}, labels before declarations / at block end,
    # unnamed function parameters and () meaning (void).
    ("T_23SY.BIN", "M9C:SYN:PASS",
     [("T_C23_SYN.C", load_test_source("T_C23_SYN.C"))], []),
    # Milestone M10a: ISO C23 typeof / typeof_unqual, auto type inference
    # and fixed-underlying-type enums (including 64-bit enumerators).
    ("T_23TY.BIN", "M10A:TYPE:PASS",
     [("T_C23_TYPE.C", load_test_source("T_C23_TYPE.C"))], []),
    # Milestone M10b: ISO C23 constexpr objects and the compile-time
    # constant evaluator (scalars, FP, aggregates, strings, bit-fields).
    ("T_23CE.BIN", "M10B:CE:PASS",
     [("T_C23_CE.C", load_test_source("T_C23_CE.C"))], []),
    # Milestone M10c: ISO C23 `_BitInt(N)` up to 256 bits, wb/uwb literals
    # and BITINT_MAXWIDTH.
    ("T_23BI.BIN", "M10C:BI:PASS",
     [("T_C23_BITINT.C", load_test_source("T_C23_BITINT.C"))], []),
    # Milestone M10d: ISO C23 unreachable(), <stdckdint.h> checked integer
    # arithmetic and the complete <stdbit.h>.
    ("T_23UT.BIN", "M10D:UTIL:PASS",
     [("T_C23_UTIL.C", load_test_source("T_C23_UTIL.C"))], []),
    # Milestone M11a: ISO C23 <stdio.h> %b/%B + scanf family, <stdlib.h>
    # strtoll/strtoull/strtod/strtof/bsearch/atexit/memalignment/div and
    # <string.h> strdup/strndup/memset_explicit/memccpy/strtok/strpbrk.
    ("T_23L1.BIN", "M11A:LIB1:PASS",
     [("T_C23_LIB1.C", load_test_source("T_C23_LIB1.C"))], []),
    # Milestone M11b: ISO C23 <setjmp.h> (setjmp/longjmp), <time.h>
    # (clock/time/timespec_get/difftime/gmtime/localtime/mktime/timegm/
    # strftime/asctime/ctime) and <signal.h> (signal/raise + abort()).
    ("T_23L2.BIN", "M11B:LIB2:PASS",
     [("T_C23_LIB2.C", load_test_source("T_C23_LIB2.C"))], []),
    # Milestone M12b: grand cross-feature ISO C23 conformance audit in ONE
    # integrated program -- predefined optional-feature macros, #embed,
    # #elifdef, __VA_OPT__, literals, constexpr aggregate with enum : uint8_t
    # / anonymous union / bit-field, typeof/auto/nullptr/_Generic/alignas,
    # _BitInt(128), <stdckdint.h>, <stdbit.h>, unreachable(), VLA + empty
    # initializer, flexible array member, attributes, _Atomic, setjmp/longjmp,
    # <signal.h>, <time.h>, <math.h>, %b/%lf, strdup/memset_explicit/
    # memalignment and atexit().
    ("T_23AU.BIN", "M12:C23:PASS",
     [("T_C23_AUDIT.C", load_test_source("T_C23_AUDIT.C"))],
     ["-I", str(ROOT / "c" / "tests")]),
    # Complex overflow: |x| >= 1420 must keep a mathematically zero component
    # at +-0 instead of Inf * 0 = NaN (csinh/ccosh/csin/ccos).
    ("T_CXOVF.BIN", "M23:CXOVF:PASS",
     [("T_CX_OVERFLOW.C", load_test_source("T_CX_OVERFLOW.C"))], []),
    # Assignment-semantics regression (Phase 0 of the assignment refactor):
    # assignment expression values, side-effecting lvalues, bit-field/wide/
    # complex/FP compound assignments, VLA and aggregate assignment.
    ("T_ASSIGN.BIN", "ASSIGN:PASS",
     [("T_ASSIGN.C", load_test_source("T_ASSIGN.C"))], []),
    # XF-ASSIGN-006 regression: wide _BitInt / _Complex simple assignment from
    # setjmp() must survive the longjmp return path (the destination address
    # stays in the frame slot instead of on the stack).
    ("T_XF006.BIN", "XF006:PASS",
     [("T_XF006.C", load_test_source("T_XF006.C"))], []),
]


# ---------------------------------------------------------------------------
# Milestone M5: sources created INSIDE the guest (never host-compiled).
# ---------------------------------------------------------------------------

GUEST_USER_C = """\
#include <stdlib.h>
#include <string.h>
#include <minios.h>
struct P{int k;};
int cmp(const void*a,const void*b){int x=((const struct P*)a)->k,y=((const struct P*)b)->k;return x<y?-1:x>y;}
int fact(int n){return n<2?1:n*fact(n-1);}
int main(void){int ok=1,i,*h;struct P p[4]={{4},{1},{3},{2}};int(*fp)(int)=fact;qsort(p,4,sizeof(struct P),cmp);for(i=0;i<4;i++)if(p[i].k!=i+1)ok=0;h=(int*)malloc(8);if(!h)ok=0;else{h[0]=5;h[1]=6;if(h[1]!=6)ok=0;free(h);}if(fp(5)!=120)ok=0;if(ok)minios_serial_write("[minicc-guest-user] PASS\\n",25);else minios_serial_write("[minicc-guest-user] FAIL\\n",25);return ok?0:1;}
"""

GUEST_FAULT_C = """\
#include <string.h>
#include <minios.h>
int main(void){minios_serial_write("[minicc-fault] START\\n",21);*(volatile int*)0=1;minios_serial_write("[minicc-fault] SURVIVED\\n",24);return 0;}
"""

GUEST_PERSIST_C = """\
#include <string.h>
#include <minios.h>
int main(void){const char *p="[minicc-persist] PASS\\n";minios_serial_write(p,(unsigned int)strlen(p));return 0;}
"""

# Milestone M6 in-guest self-hosted test: the guest's own CC.BIN compiles this
# source (long long, x87 double, <math.h> sqrt/pow/sin/cos, printf %.4f/%lld).
GUEST_M6_C = """\
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <minios.h>
int main(void){int ok=1;long long a=0x100000001LL;double x,y;char b[64];x=sqrt(16.0);if(x!=4.0)ok=0;y=pow(2.0,10.0);if(y!=1024.0)ok=0;if(sin(0.0)!=0.0)ok=0;if(cos(0.0)!=1.0)ok=0;if(a*3LL!=0x300000003LL)ok=0;snprintf(b,64,"%.4f %lld",405403.5,-1234567890123LL);if(strcmp(b,"405403.5000 -1234567890123")!=0)ok=0;if(ok)minios_serial_write("[minicc-m6] PASS\\n",18);else minios_serial_write("[minicc-m6] FAIL\\n",18);return ok?0:1;}
"""

# Milestone M7 in-guest self-hosted test (648 bytes): the guest's own CC.BIN
# compiles C99 inline/restrict/__func__, aggregate pass/return by value,
# designated initializers + compound literals, bit-fields, a 1D VLA and a
# flexible array member.
GUEST_M7_C = """\
#include<stdlib.h>
#include<string.h>
#include<minios.h>
typedef struct Pt{int x,y;}P;
P A(P a,P b){a.x+=b.x;a.y+=b.y;return a;}
static inline int S(int*restrict p){return*p;}
struct B{unsigned u:3;signed s:4;};struct F{int n;char d[];};
int main(){int k=1,n=5,a[4]={[2]=9,1},v[n];P q;struct B b={7,-3};struct F*f;
k&=!strcmp(__func__,"main")&&sizeof(__func__)==5;
q=A((P){.y=5,.x=3},(P){1,2});k&=q.x==4&&q.y==7;
k&=a[2]==9&&a[3]==1;
k&=b.u==7&&b.s==-3;
v[4]=5;k&=sizeof(v)==n*4&&S(v+4)==5;
f=(struct F*)malloc(8);f->d[0]=1;k&=sizeof(struct F)==4&&f->d[0]==1;free(f);
minios_serial_write(k?"[minicc-m7] PASS\\n":"[minicc-m7] FAIL\\n",17);
return!k;}
"""

# Milestone M8e in-guest self-hosted test (649 bytes): the guest's own CC.BIN
# compiles ISO C17 macros, anonymous members, alignas/alignof, _Generic,
# <uchar.h> UTF-16 literals and <stdatomic.h> in one program.
GUEST_M8_C = """\
#include<stdalign.h>
#include<stdatomic.h>
#include<uchar.h>
#include<minios.h>
struct S{int t;union{int a;short b;};};
int main(){int k=1,e=15;const char16_t*u=u"A\\u4E2D";struct S s={1};alignas(16) int x;atomic_int c=10;atomic_flag f=ATOMIC_FLAG_INIT;
_Static_assert(__STDC_VERSION__>=201710L,"c17");
k&=(((unsigned int)&x&15)==0)&&alignof(struct S)==4;
s.a=7;k&=s.t==1&&s.b==7;
k&=_Generic(1L,long:2,int:1,default:0)==2;
k&=u[0]==0x41&&u[1]==0x4E2D;
k&=atomic_fetch_add(&c,5)==10;
k&=atomic_compare_exchange_strong(&c,&e,20)&&c==20;
k&=!atomic_flag_test_and_set(&f);
minios_serial_write(k?"[minicc-m8] PASS\\n":"[minicc-m8] FAIL\\n",17);
return!k;}
"""

# Milestone M9d in-guest self-hosted test (677 bytes): the guest's own CC.BIN
# compiles ISO C23 -- __STDC_VERSION__ 202311L, native bool/true/false,
# nullptr/nullptr_t, binary literals + digit separators, #elifdef,
# __VA_OPT__(,), #embed of HELLO.C from MiniFS (limit 4), __has_c_attribute,
# [[nodiscard]], unnamed parameters, empty VLA initializer and C23 labels.
GUEST_M9_C = """\
#include<stddef.h>
#include<minios.h>
static_assert(__STDC_VERSION__==202311L);
#define A
#if 0
#elifdef A
#define B 1
#endif
#if __has_c_attribute(nodiscard)!=202311L
#error x
#endif
#define V(a,...) (a __VA_OPT__(,9))
static const char emb[]={
#embed "HELLO.C" limit(4)
};
[[nodiscard]] static int pick(int,int b){return b;}
int main(){int k=1,n=6;int v[n]={};bool t=true;nullptr_t p=nullptr;
k&=B&&V(3)==3&&V(3,4)==9&&pick(1,7)==7&&t&&!false&&p==nullptr;
k&=0b1010'0101==0xA5&&1'000==1000&&!v[0]&&!v[n-1];
goto L;L:int z=3;k&=z==3;
{if(0)goto D;D:}
k&=sizeof(emb)==4&&emb[0]=='/'&&emb[1]=='*';
minios_serial_write(k?"[minicc-m9] PASS\\n":"[minicc-m9] FAIL\\n",18);
return!k;}
"""

# Milestone M10e in-guest self-hosted integration test: the guest's own CC.BIN
# compiles the complete M10 core type system at once -- typeof/typeof_unqual,
# native `auto`, a fixed-underlying-type enum, constexpr scalar + struct,
# _BitInt(5) and _BitInt(128), <stdckdint.h>, <stdbit.h> and unreachable().
GUEST_M10_C = """\
#include<stddef.h>
#include<stdint.h>
#include<stdckdint.h>
#include<stdbit.h>
#include<minios.h>
static_assert(__STDC_VERSION__==202311L);
enum Tiny:uint8_t{T_A=1,T_B=250};
static_assert(sizeof(enum Tiny)==1,"tiny");
constexpr struct Pt{int x,y;}P={3,4};
static_assert(P.x+P.y==7);
static_assert(sizeof(struct Pt)==8);
static int dead(int v){switch(v){case 1:return 11;default:unreachable();}return 0;}
int main(void){int k=1;
const int cx=7;typeof_unqual(cx) y=cx;y+=3;k&=y==10&&sizeof(y)==sizeof(int);
typeof(typeof(int)*)ip=&y;k&=*ip==10;
auto a=10LL+5;auto d=2.5;k&=sizeof(a)==8&&a==15&&d>2.4&&d<2.6;
enum Tiny t=T_B;k&=t==250&&sizeof(t)==1;
k&=P.x==3&&P.y==4&&T_A==1;
unsigned _BitInt(5)u5=31;u5+=1;k&=u5==0&&sizeof(u5)==1;
unsigned _BitInt(128)b=(unsigned _BitInt(128))1uwb<<80;b+=7uwb;
k&=(b>>80)==1uwb&&(b&0x7)==7uwb&&sizeof(b)==16;
int r;bool ov;
ov=ckd_add(&r,1,2);k&=!ov&&r==3;
ov=ckd_add(&r,2147483647,1);k&=ov&&r==(-2147483647-1);
ov=ckd_mul(&r,65536,65536);k&=ov&&r==0;
ov=ckd_mul(&r,-3,7);k&=!ov&&r==-21;
k&=stdc_count_ones((unsigned)0xF0u)==4;
k&=stdc_bit_width((unsigned)0x81u)==8;
k&=stdc_has_single_bit((unsigned)64u)&&!stdc_has_single_bit((unsigned)6u);
k&=__STDC_ENDIAN_NATIVE__==__STDC_ENDIAN_LITTLE__;
k&=dead(1)==11;
minios_serial_write(k?"[minicc-m10] PASS\\n":"[minicc-m10] FAIL\\n",18);
return!k;}
"""

# Milestone M11c in-guest self-hosted integration test: the guest's own CC.BIN
# compiles the whole M11 C23 runtime surface at once -- snprintf %#b/%08b,
# sscanf %b/%lld/%lf/%[a-z], strtoll/strtod/bsearch/memalignment/strdup/
# memset_explicit/memccpy, setjmp/longjmp, <time.h> and <signal.h> -- and the
# PASS token is emitted from an atexit() handler.
GUEST_M11_C = """\
#include<stddef.h>
#include<stdint.h>
#include<stdio.h>
#include<stdlib.h>
#include<string.h>
#include<setjmp.h>
#include<time.h>
#include<signal.h>
#include<minios.h>
static_assert(__STDC_VERSION__==202311L);
static int ok=1;
static void ck(int c){if(!c)ok=0;}
#define CK(c) ck(!!(c))
static jmp_buf env;
static volatile int hits;
static void on_abrt(int s){hits++;CK(s==SIGABRT);}
static void on_int(int s){(void)s;hits++;longjmp(env,7);}
static int cmp(const void*a,const void*b){int x=*(const int*)a,y=*(const int*)b;return x<y?-1:(x>y);}
static void on_exit(void){const char*p=ok?"[minicc-m11] PASS\\n":"[minicc-m11] FAIL\\n";
 minios_serial_write(p,(unsigned int)strlen(p));}
int main(void){
 char buf[64];int d=0,bv=0;long long ll=0;double dv=0.0;char word[16];
 int arr[5]={2,4,6,8,10};int key=8;int*hit;
 CK(atexit(on_exit)==0);
 snprintf(buf,sizeof(buf),"%#b",5u);CK(strcmp(buf,"0b101")==0);
 snprintf(buf,sizeof(buf),"%08b",5u);CK(strcmp(buf,"00000101")==0);
 CK(sscanf("11 0b1011 -42 2.5 abcXYZ","%d %b %lld %lf %[a-z]",
   &d,&bv,&ll,&dv,word)==5);
 CK(d==11&&bv==11&&ll==-42&&dv==2.5&&strcmp(word,"abc")==0);
 CK(strtoll("-9000000000",0,10)==-9000000000LL);
 CK(strtod("2.75",0)==2.75);
 hit=(int*)bsearch(&key,arr,5,sizeof(int),cmp);CK(hit!=0&&*hit==8);
 key=7;CK(bsearch(&key,arr,5,sizeof(int),cmp)==0);
 {int x;size_t al=memalignment(&x);CK(al>=4&&(al&(al-1))==0);
  CK(memalignment((const void*)0x1230)==16);}
 {char*p=strdup("dup");CK(p!=0&&strcmp(p,"dup")==0);free(p);}
 memset(buf,'Z',sizeof(buf));memset_explicit(buf,'x',3);
 CK(buf[0]=='x'&&buf[2]=='x'&&buf[3]=='Z');
 memset(buf,0,sizeof(buf));
 CK((char*)memccpy(buf,"abcdef",'d',6)==buf+4&&strcmp(buf,"abcd")==0);
 {volatile int r;r=setjmp(env);if(r==0)longjmp(env,0);CK(r==1);}
 {struct timespec ts;struct tm tm;clock_t c0=clock();time_t t=951782400LL;
  minios_sleep_ms(20);CK(clock()>=c0);
  CK(timespec_get(&ts,TIME_UTC)==TIME_UTC&&ts.tv_sec>=1700000000LL);
  CK(gmtime_r(&t,&tm)==&tm&&tm.tm_year==100&&tm.tm_mday==29);
  CK(mktime(&tm)==t);
  CK(strftime(buf,sizeof(buf),"%Y-%m-%d",&tm)==10);
  CK(strcmp(buf,"2000-02-29")==0);}
 {void(*prev)(int);
  hits=0;prev=signal(SIGABRT,on_abrt);CK(prev==SIG_DFL);
  CK(raise(SIGABRT)==0&&hits==1);
  CK(signal(SIGTERM,SIG_IGN)==SIG_DFL);CK(raise(SIGTERM)==0);
  CK(signal(SIGTERM,SIG_DFL)==SIG_IGN);
  {volatile int r;r=setjmp(env);
   if(r==0){signal(SIGINT,on_int);raise(SIGINT);CK(0);}
   else CK(r==7&&hits==2);}}
 return ok?0:1;}
"""

# Milestone M12b in-guest self-hosted C23 audit: the guest's own CC.BIN
# compiles a cross-feature program that #embeds HELLO.C straight off MiniFS,
# and combines constexpr + fixed-underlying enum + auto/typeof_unqual +
# _BitInt(128) + <stdckdint.h> + <stdbit.h> + alignas + _Atomic + setjmp +
# snprintf("%#b") + atexit emitting the PASS token.
GUEST_C23_C = """\
#include<stdint.h>
#include<stdatomic.h>
#include<stdckdint.h>
#include<stdbit.h>
#include<stdio.h>
#include<stdlib.h>
#include<string.h>
#include<setjmp.h>
#include<minios.h>
static int ok=1;
static void ck(int c){if(!c)ok=0;}
#define CK(c) ck(!!(c))
static jmp_buf env;
enum Mode:uint8_t{M_IDLE,M_RUN};
constexpr struct Cfg{enum Mode m;int v;}CFG={.m=M_RUN,.v=42};
alignas(16) static int ga=7;
static const unsigned char emb[]={
#embed "HELLO.C" limit(4)
};
static void on_exit(void){const char*p=ok?"[minicc-c23] PASS\\n":"[minicc-c23] FAIL\\n";
 minios_serial_write(p,(unsigned int)strlen(p));}
int main(void){
 char buf[32];int ci=0;bool ov;const int cx=5;typeof_unqual(cx) u=cx;
 auto d=2.5;alignas(16) int la=3;_Atomic int at=1;
 CK(atexit(on_exit)==0);
 CK(sizeof(enum Mode)==1&&sizeof(struct Cfg)==8);
 CK(CFG.m==M_RUN&&CFG.v==42);
 CK(sizeof(emb)==4&&emb[0]=='/'&&emb[1]=='*');
 u+=2;CK(u==7&&d>2.4&&d<2.6);
 {unsigned _BitInt(128)b=(unsigned _BitInt(128))1uwb<<90;b+=3uwb;
  CK((b>>90)==1uwb&&(b&7uwb)==3uwb);}
 ov=ckd_mul(&ci,1000,1000);CK(!ov&&ci==1000000);
 CK(stdc_count_ones((unsigned)0x0Fu)==4);
 CK(((unsigned int)&la&15u)==0u&&((unsigned int)&ga&15u)==0u);
 atomic_fetch_add(&at,41);CK(at==42);
 {volatile int r=setjmp(env);if(r==0)longjmp(env,5);CK(r==5);}
 snprintf(buf,sizeof(buf),"%#b",(unsigned)5u);CK(strcmp(buf,"0b101")==0);
 return ok?0:1;}
"""


# Milestone M11c `cc -run`: this source is never compiled with `-o` and never
# launched with `exec`.  `cc -run RUNME.C alpha 42 -flag` emits it straight into
# an ephemeral RAMFS CCRUN.BIN and spawns the child with the real argv.
GUEST_RUNME_C = """\
#include<stdlib.h>
#include<string.h>
#include<minios.h>
int main(int argc,char**argv){
 int ok=0;
 if(argc==4&&argv!=0&&argv[0]!=0&&argv[1]!=0&&argv[2]!=0&&argv[3]!=0){
  ok=1;
  if(strcmp(argv[1],"alpha")!=0)ok=0;
  if(atoi(argv[2])!=42)ok=0;
  if(strcmp(argv[3],"-flag")!=0)ok=0;
 }
 minios_serial_write(ok?"[minicc-run] PASS\\n":"[minicc-run] FAIL\\n",18);
 return ok?0:1;}
"""

# Python code sent through `py -c` has a 126-byte shell buffer, so guest
# source files are appended in small, verified chunks.
GUEST_MARKER = b"K"
GUEST_CHUNK_ESCAPED = 48


# ---------------------------------------------------------------------------
# MiniFS injection
# ---------------------------------------------------------------------------

def read_minifs(image: Path) -> dict[str, bytes]:
    data = image.read_bytes()
    if data[FS_OFFSET:FS_OFFSET + 4] != b"MFS1":
        raise AssertionError("MiniOS image has no MiniFS")
    count = struct.unpack_from("<H", data, FS_OFFSET + 4)[0]
    if count == 0 or count > 64:
        raise AssertionError(f"bad MiniFS entry count {count}")
    files: dict[str, bytes] = {}
    for i in range(count):
        off = FS_OFFSET + 8 + i * 24
        raw_name = data[off:off + 16].split(b"\0", 1)[0]
        name = raw_name.decode("ascii", "replace")
        lba, size = struct.unpack_from("<II", data, off + 16)
        files[name] = data[lba * 512:lba * 512 + size]
    return files


class MiniFSOverflow(AssertionError):
    """A rebuilt MiniFS would not fit the reserved region."""

    def __init__(self, size: int) -> None:
        self.size = size
        super().__init__(f"MiniFS too large: {size} > {FS_MAX_BYTES}")


def build_minifs(files: dict[str, bytes]) -> bytes:
    names = list(files.keys())
    dir_bytes = 8 + len(names) * 24
    dir_sectors = (dir_bytes + 511) // 512
    next_lba = FS_LBA + dir_sectors
    header = bytearray(b"MFS1") + struct.pack("<HH", len(names), 0)
    entries = bytearray()
    payload = bytearray()
    for name in names:
        raw_name = name.upper().encode("ascii")
        if len(raw_name) > 15:
            raise AssertionError(f"MiniFS name too long: {name}")
        data = files[name]
        entries += raw_name.ljust(16, b"\0")
        entries += struct.pack("<II", next_lba, len(data))
        sectors = (len(data) + 511) // 512
        payload += data
        payload += bytes(sectors * 512 - len(data))
        next_lba += sectors
    fs = header + entries
    fs += bytes(dir_sectors * 512 - len(fs))
    fs += payload
    if len(fs) > FS_MAX_BYTES:
        raise MiniFSOverflow(len(fs))
    return bytes(fs)


def inject(image: Path, additions: list[tuple[str, Path]], outdir: Path,
           keep: set[str] | None = None) -> Path:
    """Rebuild the image's MiniFS with `additions` appended.

    `keep` restricts the base file set carried over (None keeps every file).
    Large corpora must pass an explicit allowlist: the shipped image is a demo
    set (UI programs included) and its free space is not budgeted for them.
    """
    files = read_minifs(image)
    if keep is not None:
        if not keep:
            raise AssertionError("inject: keep set must not be empty")
        missing = sorted(keep - set(files))
        if missing:
            raise AssertionError(f"inject: keep names not in image: {missing}")
        files = {name: data for name, data in files.items() if name in keep}
    base_bytes = len(build_minifs(files))
    for name, path in additions:
        files[name.upper()] = path.read_bytes()
    try:
        fs = build_minifs(files)
    except MiniFSOverflow as exc:
        total = exc.size
        raise AssertionError(
            f"MiniFS too large: base={base_bytes:,} need={total - base_bytes:,} "
            f"total={total:,} limit={FS_MAX_BYTES:,} "
            f"shortfall={total - FS_MAX_BYTES:,}") from None
    slack = FS_MAX_BYTES - len(fs)
    print(f"[inject] base={base_bytes:,} need={len(fs) - base_bytes:,} "
          f"total={len(fs):,} limit={FS_MAX_BYTES:,} slack={slack:,}")
    data = bytearray(image.read_bytes())
    data[FS_OFFSET:FS_OFFSET + FS_MAX_BYTES] = bytes(FS_MAX_BYTES)
    data[FS_OFFSET:FS_OFFSET + len(fs)] = fs
    if len(data) != FLOPPY_SIZE:
        raise AssertionError("injected image changed size")
    out = outdir / "MiniOS-minicc-test.img"
    out.write_bytes(data)
    return out


# ---------------------------------------------------------------------------
# QEMU monitor helper
# ---------------------------------------------------------------------------

class QemuLost(RuntimeError):
    """Raised when the QEMU process or its monitor disappears mid-test."""


class Hmp:
    def __init__(self, port: int):
        self.port = port
        self.s = None
        self.proc = None
        self._open()

    def _open(self) -> None:
        last = None
        deadline = time.time() + 8
        while time.time() < deadline:
            try:
                self.s = socket.create_connection(
                    ("127.0.0.1", self.port), timeout=1)
                break
            except OSError as exc:
                last = exc
                time.sleep(0.1)
        if self.s is None:
            raise AssertionError(f"cannot connect to QEMU monitor: {last}")
        self.s.settimeout(0.2)
        time.sleep(0.2)
        self._drain()

    def _drain(self) -> None:
        try:
            while self.s.recv(4096):
                pass
        except Exception:
            pass

    def _probe(self) -> bool:
        try:
            self.s.sendall(b"info status\n")
            time.sleep(0.15)
            data = b""
            deadline = time.time() + 1.0
            while time.time() < deadline:
                try:
                    chunk = self.s.recv(4096)
                except socket.timeout:
                    break
                if not chunk:
                    break
                data += chunk
                if b"VM status" in data:
                    break
            return b"VM status" in data
        except OSError:
            return False

    def reconnect(self) -> bool:
        try:
            self.close()
        except Exception:
            pass
        try:
            self._open()
        except Exception:
            return False
        if not self._probe():
            self.close()
            return False
        self._drain()
        return True

    def _send(self, line: str) -> None:
        if self.s is None:
            raise OSError("QEMU monitor is not connected")
        self.s.sendall((line + "\n").encode())

    def _lost(self, exc: BaseException) -> QemuLost:
        poll = self.proc.poll() if self.proc is not None else "?"
        return QemuLost(f"HMP connection lost: {exc}; qemu poll={poll}")

    def cmd(self, line: str) -> None:
        try:
            self._send(line)
        except OSError as exc:
            # QEMU sometimes drops the HMP TCP socket while the guest keeps
            # running (observed on Windows TCG and under external load).
            if not self.reconnect():
                raise self._lost(exc) from exc
            try:
                self._send(line)
            except OSError as exc2:
                raise self._lost(exc2) from exc2
        time.sleep(0.03)
        self._drain()

    def key(self, k: str) -> None:
        self.cmd("sendkey " + k)

    def _type_once(self, text: str) -> None:
        for c in text:
            if c == "\n":
                self.key("ret")
            elif c.isupper():
                self.key("shift-" + c.lower())
            else:
                self.key(KEYMAP.get(c, c))
            time.sleep(0.025)

    def type(self, text: str) -> None:
        for attempt in range(4):
            try:
                # Clear any partial line left by a dropped monitor command,
                # then type the whole command so a retry cannot duplicate it.
                self.cmd("sendkey ctrl-u")
                self._type_once(text)
                return
            except OSError:
                if not self.reconnect():
                    raise
                time.sleep(0.25)
        raise AssertionError("could not type command after monitor reconnects")

    def close(self) -> None:
        try:
            if self.s is not None:
                self.s.close()
        except Exception:
            pass
        self.s = None


def free_port() -> int:
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


# ---------------------------------------------------------------------------
# Compilation and execution
# ---------------------------------------------------------------------------

def compile_tests(td: Path) -> list[tuple[str, Path]]:
    if not HOST_EXE.exists():
        print("[minicc-test] minicc_host.exe missing; running --host build")
        subprocess.run([sys.executable, str(BUILD_SCRIPT), "--host"],
                       cwd=str(ROOT), check=True)
    if not HOST_EXE.exists():
        raise SystemExit(f"missing host compiler: {HOST_EXE}")

    produced: list[tuple[str, Path]] = []
    for out_name, _token, srcs, extra in TESTS:
        src_paths = []
        for name, text in srcs:
            path = td / name
            path.write_text(text, encoding="ascii")
            src_paths.append(path)
        out_path = td / out_name
        cmd = [str(HOST_EXE), *extra, "-o", str(out_path)]
        cmd += [str(p) for p in src_paths]
        result = subprocess.run(cmd, cwd=str(td), text=True,
                                capture_output=True)
        if result.stdout:
            print(result.stdout.rstrip())
        if result.returncode != 0:
            print(result.stderr, file=sys.stderr)
            raise SystemExit(f"compilation failed: {out_name}")
        size = out_path.stat().st_size
        print(f"[minicc-test] {out_name}: {size} bytes")
        produced.append((out_name, out_path))
    return produced


def run_qemu(image: Path, td: Path, log: Path,
             tests: list[tuple[str, str]]) -> None:
    port = free_port()
    cmd = [
        str(QEMU), "-name", "MiniOS-minicc-m4",
        "-drive", f"file={image},if=floppy,format=raw,readonly=on",
        "-boot", "a", "-m", "128", "-vga", "std",
        "-display", "none",
        "-monitor", f"tcp:127.0.0.1:{port},server,nowait",
        "-serial", f"file:{log}",
        "-rtc", "base=localtime",
    ]
    proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL,
                            stderr=subprocess.STDOUT)
    hmp = None
    try:
        hmp = Hmp(port)
        time.sleep(4.5)
        for out_name, token in tests:
            cmdline = f"exec {out_name.lower()}"
            if out_name == "T6.BIN":
                cmdline += " alpha beta"
            hmp.type(cmdline + "\n")
            deadline = time.time() + 20
            found = False
            while time.time() < deadline:
                data = log.read_bytes() if log.exists() else b""
                if token.encode() in data:
                    found = True
                    break
                time.sleep(0.15)
            if not found:
                data = log.read_bytes() if log.exists() else b""
                tail = data[-2000:].decode("ascii", "replace")
                raise AssertionError(
                    f"{out_name} did not emit {token}; serial tail:\n{tail}")
            print(f"[minicc-test] {out_name}: {token}")
            time.sleep(0.3)
        hmp.cmd("quit")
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
            proc.kill()
        try:
            proc.wait(timeout=3)
        except Exception:
            pass


# ---------------------------------------------------------------------------
# Milestone M5: pure in-guest self-hosted E2E helpers
# ---------------------------------------------------------------------------

SPAWNED_QEMU: list[subprocess.Popen] = []


def log_bytes(log: Path) -> bytes:
    try:
        return log.read_bytes()
    except OSError:
        return b""


def log_size(log: Path) -> int:
    try:
        return log.stat().st_size
    except OSError:
        return 0


def wait_serial(log: Path, token: bytes, offset: int = 0,
                timeout: float = 60.0) -> None:
    deadline = time.time() + timeout
    while time.time() < deadline:
        data = log_bytes(log)[offset:]
        idx = data.find(token)
        if idx >= 0 and b"\n" in data[idx:]:
            return
        time.sleep(0.15)
    tail = log_bytes(log)[-2500:].decode("ascii", "replace")
    raise AssertionError(
        f"timed out waiting for {token!r}; serial tail:\n{tail}")


def wait_marker_count(log: Path, marker: bytes, count: int,
                      offset: int, timeout: float = 60.0) -> None:
    deadline = time.time() + timeout
    while time.time() < deadline:
        if log_bytes(log)[offset:].count(marker) >= count:
            return
        time.sleep(0.1)
    raise AssertionError(
        f"timed out waiting for {count} guest markers {marker!r}")


def escape_py_string(text: str) -> str:
    # `py -c '<code>'` is wrapped in shell single quotes, so a literal quote
    # in the source (C23 digit separators like 1'000) must not reach the shell:
    # emit it as a Python \\x27 escape instead.
    return (text.replace("\\", "\\\\")
                .replace('"', '\\"')
                .replace("'", "\\x27")
                .replace("\r", "\\r")
                .replace("\n", "\\n"))


def split_guest_source(text: str, limit: int = GUEST_CHUNK_ESCAPED) -> list[str]:
    pieces: list[str] = []
    cur = ""
    for ch in text:
        if cur and len(escape_py_string(cur + ch)) > limit:
            pieces.append(cur)
            cur = ch
        else:
            cur += ch
    if cur:
        pieces.append(cur)
    return pieces


class GuestSession:
    """One QEMU boot with a dynamically allocated HMP monitor port."""

    def __init__(self, image: Path, log: Path, readonly: bool = True,
                 boot_wait: float = 5.0,
                 extra_drives: list[Path] | None = None):
        self.image = image
        self.log = log
        self.port = free_port()
        drive = f"file={image},if=floppy,format=raw"
        if readonly:
            drive += ",readonly=on"
        else:
            drive += ",cache=writethrough"
        cmd = [
            str(QEMU), "-name", "MiniOS-minicc-m5",
            "-drive", drive,
            "-boot", "a", "-m", "128", "-vga", "std",
            "-display", "none",
            "-monitor", f"tcp:127.0.0.1:{self.port},server,nowait",
            "-serial", f"file:{log}",
            "-rtc", "base=localtime",
        ]
        # Extra data disks ride on IDE; the kernel auto-mounts FAT32 volumes as
        # D:, E:, ... in block-device order (c/kernel.c blk_init loop).
        for extra in extra_drives or []:
            cmd += ["-drive", f"file={extra},if=ide,format=raw"]
        self.err_path = log.with_suffix(".qemu.err")
        self.err_file = open(self.err_path, "wb")
        self.proc = subprocess.Popen(cmd, stdout=self.err_file,
                                     stderr=subprocess.STDOUT)
        SPAWNED_QEMU.append(self.proc)
        self.hmp = Hmp(self.port)
        self.hmp.proc = self.proc
        print(f"[minicc-test] QEMU boot on monitor port {self.port}")
        time.sleep(boot_wait)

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

    def __exit__(self, *exc) -> None:
        self.close()


# The guest prints its marker from inside the running CC.BIN / py task, but the
# Shell prompt only comes back after that task exits.  Give the guest time to
# finish tearing the task down before pushing the next keystrokes, otherwise a
# `sendkey` can be swallowed while the Shell is still waiting on the child.
GUEST_SETTLE = 0.45


def qemu_died(session: GuestSession, exc: BaseException) -> None:
    """Turn a guest wait timeout into QemuLost if QEMU is gone."""
    if session.proc is not None:
        poll = session.proc.poll()
        if poll is not None:
            raise QemuLost(
                f"QEMU exited during a guest step (code {poll})") from exc


def guest_compile(session: GuestSession, src: str, out: str,
                  timeout: float = 150.0) -> None:
    offset = log_size(session.log)
    print(f"[minicc-test] guest: cc {src} -o {out}")
    session.hmp.type(f"cc {src} -o {out}\n")
    try:
        wait_serial(session.log, f"[minicc] OK {out}".encode(), offset, timeout)
    except AssertionError as exc:
        qemu_died(session, exc)
        raise
    time.sleep(GUEST_SETTLE)


def guest_exec(session: GuestSession, name: str, token: str,
               timeout: float = 60.0) -> None:
    offset = log_size(session.log)
    print(f"[minicc-test] guest: exec {name}")
    session.hmp.type(f"exec {name}\n")
    try:
        wait_serial(session.log, token.encode(), offset, timeout)
    except AssertionError as exc:
        qemu_died(session, exc)
        raise


def guest_cc_run(session: GuestSession, src: str, args: str = "",
                 timeout: float = 240.0) -> None:
    """M11c: `cc -run SRC [args...]` -- compile to RAMFS and spawn directly.

    Nothing is written to the floppy, no `-o` file and no `exec` step: the
    guest compiler must emit CCRUN.BIN, free its own heap, spawn the child
    with the real argv, reap it and unlink the ephemeral image.
    """
    cmdline = f"cc -run {src}"
    if args:
        cmdline += " " + args
    offset = log_size(session.log)
    print(f"[minicc-test] guest: {cmdline}")
    session.hmp.type(cmdline + "\n")
    try:
        wait_serial(session.log, b"[minicc-run] PASS", offset, timeout)
        wait_serial(session.log, b"[minicc] RUN OK", offset, 60.0)
    except AssertionError as exc:
        qemu_died(session, exc)
        raise
    time.sleep(GUEST_SETTLE)


def guest_file_present(session: GuestSession, name: str,
                       timeout: float = 90.0) -> bool:
    """Ask the guest Python task whether `name` still exists (RAMFS+MiniFS)."""
    code = (f'import os,minios as m;m.serial_write("YESFILE" if "{name}" in '
            f'os.listdir() else "NOFILE")')
    if len(code) > 121:
        raise AssertionError(f"guest py probe too long: {len(code)}")
    offset = log_size(session.log)
    session.hmp.type("py -c '" + code + "'\n")
    deadline = time.time() + timeout
    while time.time() < deadline:
        chunk = log_bytes(session.log)[offset:]
        if b"YESFILE" in chunk:
            time.sleep(GUEST_SETTLE)
            return True
        if b"NOFILE" in chunk:
            time.sleep(GUEST_SETTLE)
            return False
        time.sleep(0.1)
    exc = AssertionError(f"guest did not answer the {name} probe")
    qemu_died(session, exc)
    raise exc


def create_guest_source(session: GuestSession, name: str, text: str,
                        timeout: float = 60.0) -> None:
    """Create a source file INSIDE the guest through `py -c`.

    The shell gives `py -c` a 126-byte argument buffer, so the source is
    appended in small chunks.  Each chunk ends with a COM1 marker written by
    the guest Python task, which makes the appends strictly sequential.
    """
    pieces = split_guest_source(text)
    offset = log_size(session.log)
    print(f"[minicc-test] guest writes {name} via py -c "
          f"({len(pieces)} chunk(s))")
    for i, piece in enumerate(pieces):
        mode = "w" if i == 0 else "a"
        code = (f'import minios as m;open("{name}","{mode}").write('
                f'"{escape_py_string(piece)}");m.serial_write("K")')
        if len(code) > 121:
            raise AssertionError(f"guest py chunk too long: {len(code)}")
        session.hmp.type("py -c '" + code + "'\n")
        try:
            wait_marker_count(session.log, GUEST_MARKER, i + 1, offset,
                              timeout)
        except AssertionError as exc:
            qemu_died(session, exc)
            raise
        time.sleep(GUEST_SETTLE)


def guest_metrics(session: GuestSession, timeout: float = 20.0) -> tuple[int, int]:
    offset = log_size(session.log)
    session.hmp.type("metrics\n")
    deadline = time.time() + timeout
    pattern = re.compile(rb"\[metrics\] free=(\d+) total=(\d+)")
    while time.time() < deadline:
        found = pattern.findall(log_bytes(session.log)[offset:])
        if found:
            free, total = found[-1]
            return int(free), int(total)
        time.sleep(0.1)
    exc = AssertionError("guest metrics did not appear on COM1")
    qemu_died(session, exc)
    raise exc


def guest_selftest(session: GuestSession, timeout: float = 30.0) -> None:
    offset = log_size(session.log)
    session.hmp.type("selftest\n")
    try:
        wait_serial(session.log, b"[selftest] PASS", offset, timeout)
    except AssertionError as exc:
        qemu_died(session, exc)
        raise


def run_host_suite() -> None:
    """Milestone M4 host corpus against temporary injected images.

    The 1.44 MB floppy only has room for so many injected binaries, so the
    corpus is split into as many private images as needed.  Every chunk runs
    in its own QEMU instance on a dynamically allocated monitor port.
    """
    if not IMAGE.exists():
        raise SystemExit(f"missing {IMAGE}")
    if IMAGE.stat().st_size != FLOPPY_SIZE:
        raise SystemExit("MiniOS-C.img has an unexpected size")

    with tempfile.TemporaryDirectory(prefix="minicc-m4-") as raw_td:
        td = Path(raw_td)
        produced = compile_tests(td)

        base = read_minifs(IMAGE)
        base_payload = sum(((len(v) + 511) // 512) * 512 for v in base.values())
        token_of = {out: token for out, token, _s, _e in TESTS}

        def projected(extra_sizes: list[int]) -> int:
            n = len(base) + len(extra_sizes)
            dir_sectors = ((8 + n * 24) + 511) // 512
            return (dir_sectors * 512 + base_payload
                    + sum(((s + 511) // 512) * 512 for s in extra_sizes))

        chunks: list[list[tuple[str, Path]]] = []
        current: list[tuple[str, Path]] = []
        for item in produced:
            sizes = [p.stat().st_size for _n, p in current] + [
                item[1].stat().st_size]
            if current and projected(sizes) > FS_MAX_BYTES:
                chunks.append(current)
                current = [item]
            else:
                current.append(item)
        if current:
            chunks.append(current)

        text = ""
        for index, chunk in enumerate(chunks, 1):
            print(f"[minicc-test] host image {index}/{len(chunks)}: "
                  f"{len(chunk)} binaries")
            image = inject(IMAGE, chunk, td)
            log = td / f"serial-{index}.log"
            run_qemu(image, td, log,
                     [(name, token_of[name]) for name, _p in chunk])
            text += log.read_bytes().decode("ascii", "replace")
            image.unlink()
        missing = [token for _out, token, _s, _e in TESTS
                   if token not in text]
        if missing:
            raise SystemExit("missing PASS tokens: " + ", ".join(missing))
    print("MINICC M4/M6 HOST PASS: host corpus compiled and all guests "
          "emitted PASS over COM1")


def run_guest_e2e_core(td: Path) -> None:
    # M6..M11, RUNME and FAULT are injected as PLAIN .C SOURCE TEXT (no
    # precompiled binaries): the guest's own CC.BIN still compiles and runs
    # every one of them.  Authoring them as files instead of 75 `py -c` HMP
    # keystroke batches removes ~25 minutes of sendkey typing while keeping
    # 100% of the in-guest compilation coverage.  USER.C and PERSIST.C stay
    # live in-guest RAMFS authoring so those paths remain fully exercised.
    injected = [
        ("M6.C", GUEST_M6_C),
        ("M7.C", GUEST_M7_C),
        ("M8.C", GUEST_M8_C),
        ("M9.C", GUEST_M9_C),
        ("M10.C", GUEST_M10_C),
        ("M11.C", GUEST_M11_C),
        ("C23.C", GUEST_C23_C),
        ("RUNME.C", GUEST_RUNME_C),
        ("FAULT.C", GUEST_FAULT_C),
    ]
    src_files: list[tuple[str, Path]] = []
    for name, text in injected:
        path = td / name
        path.write_text(text, encoding="ascii")
        src_files.append((name, path))

    # MiniFS injection works on a private temp image: a concurrent
    # `python c/build_c.py` in this repo rewrites MiniOS-C.img in place, which
    # would corrupt the running guest's floppy behind QEMU's back.  inject()
    # merges every existing MiniFS file (CC.BIN, MPY.BIN, HELLO.C, DRAW.C, ...)
    # and adds only the plain C sources above.
    core_img = inject(IMAGE, src_files, td)
    log = td / "guest-core.log"
    with GuestSession(core_img, log, readonly=True) as s:
        # (a) built-in HELLO.C compiles and runs fully in-guest.
        guest_compile(s, "HELLO.C", "HELLO.BIN")
        guest_exec(s, "HELLO.BIN", "[minicc-hello] PASS")
        time.sleep(0.3)

        # (b) built-in DRAW.C exercises the Canvas API.
        guest_compile(s, "DRAW.C", "DRAW.BIN")
        guest_exec(s, "DRAW.BIN", "[minicc-draw] PASS")
        time.sleep(0.3)

        # (c) brand-new source typed into RAMFS inside the guest.
        create_guest_source(s, "USER.C", GUEST_USER_C)
        guest_compile(s, "USER.C", "USER.BIN")
        guest_exec(s, "USER.BIN", "[minicc-guest-user] PASS")
        time.sleep(0.3)

        # (d) Milestone M6: long long + x87 double + <math.h> + %.4f/%lld.
        guest_compile(s, "M6.C", "M6.BIN")
        guest_exec(s, "M6.BIN", "[minicc-m6] PASS")
        time.sleep(0.3)

        # (d2) Milestone M7: in-guest C99 features compiled by CC.BIN.
        guest_compile(s, "M7.C", "M7.BIN")
        guest_exec(s, "M7.BIN", "[minicc-m7] PASS")
        time.sleep(0.3)

        # (d3) Milestone M8: in-guest C11/C17 integration compiled by CC.BIN.
        guest_compile(s, "M8.C", "M8.BIN")
        guest_exec(s, "M8.BIN", "[minicc-m8] PASS")
        time.sleep(0.3)

        # (d4) Milestone M9: in-guest ISO C23 integration compiled by CC.BIN,
        # including #embed of HELLO.C straight off the MiniFS image.
        guest_compile(s, "M9.C", "M9.BIN")
        guest_exec(s, "M9.BIN", "[minicc-m9] PASS")
        time.sleep(0.3)

        # (d5) Milestone M10: in-guest ISO C23 core type system integration
        # compiled by CC.BIN (typeof, auto, enum : uint8_t, constexpr struct,
        # _BitInt(5)/_BitInt(128), <stdckdint.h>, <stdbit.h>, unreachable()).
        guest_compile(s, "M10.C", "M10.BIN")
        guest_exec(s, "M10.BIN", "[minicc-m10] PASS")
        time.sleep(0.3)

        # (d6) Milestone M11: in-guest ISO C23 stdlib integration compiled by
        # CC.BIN -- %#b/%08b, sscanf %b/%lld/%lf/%[a-z], strtoll/strtod/
        # bsearch/memalignment/strdup/memset_explicit/memccpy, setjmp/longjmp,
        # <time.h>, <signal.h>; PASS comes from an atexit() handler.
        guest_compile(s, "M11.C", "M11.BIN", timeout=240.0)
        guest_exec(s, "M11.BIN", "[minicc-m11] PASS")
        time.sleep(0.3)

        # (d6b) Milestone M12b: final in-guest ISO C23 conformance audit.
        # CC.BIN compiles a cross-feature program that #embeds HELLO.C from
        # MiniFS and combines constexpr + enum : uint8_t + auto/typeof_unqual
        # + _BitInt(128) + <stdckdint.h> + <stdbit.h> + alignas + _Atomic +
        # setjmp + snprintf("%#b"); PASS comes from an atexit() handler.
        guest_compile(s, "C23.C", "C23.BIN", timeout=240.0)
        guest_exec(s, "C23.BIN", "[minicc-c23] PASS")
        time.sleep(0.3)

        # (d7) Milestone M11c: `cc -run RUNME.C alpha 42 -flag`.  No -o and no
        # exec: CC.BIN emits an ephemeral RAMFS CCRUN.BIN, frees its own heap,
        # spawns the child through SYS_SPAWN_ARGS, reaps it and unlinks it.
        guest_cc_run(s, "RUNME.C", "alpha 42 -flag")
        if guest_file_present(s, "CCRUN.BIN"):
            raise AssertionError(
                "cc -run left CCRUN.BIN behind in RAMFS (not unlinked)")
        print("[minicc-test] guest: CCRUN.BIN unlinked after cc -run")

        # (e) Ring 3 fault isolation: compile and run a null dereference.
        guest_compile(s, "FAULT.C", "FAULT.BIN")
        fault_off = log_size(s.log)
        s.hmp.type("exec FAULT.BIN\n")
        time.sleep(2.5)
        guest_selftest(s)
        fault_log = log_bytes(s.log)[fault_off:]
        if b"[minicc-fault] START" not in fault_log:
            raise AssertionError("FAULT.BIN did not start")
        if b"[minicc-fault] SURVIVED" in fault_log:
            raise AssertionError(
                "FAULT.BIN survived a null dereference (crash not exercised)")

        # Warmed 0-leak cycle: compile + run + delete.  CC.BIN and MPY.BIN
        # are both in the 2-slot warm cache by now, so the only possible
        # difference is a real frame leak.
        guest_compile(s, "HELLO.C", "WARM.BIN")
        guest_exec(s, "WARM.BIN", "[minicc-hello] PASS")
        s.hmp.type("rm WARM.BIN\n")
        time.sleep(2.5)

        before = guest_metrics(s)
        print(f"[minicc-test] warmed metrics before: free={before[0]} "
              f"total={before[1]}")
        guest_compile(s, "HELLO.C", "H2.BIN")
        guest_exec(s, "H2.BIN", "[minicc-hello] PASS")
        s.hmp.type("rm H2.BIN\n")
        time.sleep(2.5)
        after = guest_metrics(s)
        print(f"[minicc-test] warmed metrics after:  free={after[0]} "
              f"total={after[1]}")
        if before != after:
            raise AssertionError(
                f"frame leak after in-guest compile cycle: {before} -> {after}")

    text = log_bytes(log)
    for token in (b"[minicc-hello] PASS", b"[minicc-draw] PASS",
                  b"[minicc-guest-user] PASS", b"[minicc-m6] PASS",
                  b"[minicc-m7] PASS", b"[minicc-m8] PASS",
                  b"[minicc-m9] PASS", b"[minicc-m10] PASS",
                  b"[minicc-m11] PASS", b"[minicc-c23] PASS",
                  b"[minicc-run] PASS",
                  b"[minicc] RUN OK", b"[selftest] PASS"):
        if token not in text:
            raise AssertionError(
                f"missing guest token {token.decode()}")
    print("MINICC M12 C23 PASS: host corpus + in-guest self-hosted E2E")


def run_guest_persistence(td: Path) -> None:
    persist_img = td / "MiniOS-persist.img"
    shutil.copyfile(IMAGE, persist_img)
    log1 = td / "guest-persist-1.log"
    log2 = td / "guest-persist-2.log"

    with GuestSession(persist_img, log1, readonly=False) as s:
        create_guest_source(s, "PERSIST.C", GUEST_PERSIST_C)
        s.hmp.type("sync\n")
        time.sleep(3.5)
    print("[minicc-test] SaveFS snapshot written; rebooting same floppy")

    with GuestSession(persist_img, log2, readonly=False) as s:
        guest_compile(s, "PERSIST.C", "PERSIST.BIN")
        guest_exec(s, "PERSIST.BIN", "[minicc-persist] PASS")

    if b"[minicc-persist] PASS" not in log_bytes(log2):
        raise AssertionError("SaveFS persistence round-trip failed")
    print("MINICC M5 PERSIST PASS: source survived sync + reboot on one floppy")


def qemu_command_lines() -> list[str]:
    """Best-effort snapshot of running QEMU command lines.

    Returns an empty list when no usable process lister exists.  Only used to
    look for leftovers of THIS test run, so unrelated QEMU instances that a
    parallel agent may be running are irrelevant and must never fail us.
    """
    wmic = shutil.which("wmic")
    if wmic:
        try:
            out = subprocess.run(
                [wmic, "process", "where",
                 "name='qemu-system-i386.exe'", "get", "CommandLine"],
                capture_output=True, text=True, timeout=20).stdout
            lines = [ln.strip() for ln in out.splitlines()[1:] if ln.strip()]
            if lines:
                return lines
        except (OSError, subprocess.SubprocessError):
            pass
    ps = shutil.which("powershell") or shutil.which("pwsh")
    if ps:
        script = ("Get-CimInstance Win32_Process "
                  "-Filter \"Name='qemu-system-i386.exe'\" | "
                  "ForEach-Object { $_.CommandLine }")
        try:
            out = subprocess.run(
                [ps, "-NoProfile", "-NonInteractive", "-Command", script],
                capture_output=True, text=True, timeout=30).stdout
            return [ln.strip() for ln in out.splitlines() if ln.strip()]
        except (OSError, subprocess.SubprocessError):
            pass
    return []


def assert_no_stray_qemu(td: Path) -> None:
    # (1) Only processes this test spawned are ever killed or reported.
    for proc in SPAWNED_QEMU:
        if proc.poll() is None:
            proc.kill()
            try:
                proc.wait(timeout=5)
            except Exception:
                pass
            raise AssertionError("stray QEMU process was still running")

    # (2) Command-line scan restricted to images/logs under THIS run's temp
    # dir.  A concurrent test's QEMU (different temp dir and different image)
    # never matches, so it can never fail this suite.
    mine = str(td).replace("/", "\\").lower()
    strays = [ln for ln in qemu_command_lines()
              if mine in ln.replace("/", "\\").lower()]
    if strays:
        raise AssertionError(
            "stray QEMU still references temp images: " + " | ".join(strays))
    print("[minicc-test] no stray QEMU processes; temporary images removed")


def run_guest_e2e() -> None:
    if not IMAGE.exists():
        raise SystemExit(f"missing {IMAGE}")
    if IMAGE.stat().st_size != FLOPPY_SIZE:
        raise SystemExit("MiniOS-C.img has an unexpected size")

    # A parallel agent or a host watchdog can terminate QEMU mid-run.  That is
    # an environment failure, not a MiniCC failure, so retry the complete
    # self-hosted suite from a fresh temporary floppy.
    attempts = 4
    last_lost: QemuLost | None = None
    for attempt in range(1, attempts + 1):
        with tempfile.TemporaryDirectory(prefix="minicc-m5-") as raw_td:
            td = Path(raw_td)
            failed = False
            try:
                run_guest_e2e_core(td)
                run_guest_persistence(td)
                print("MINICC M5/M6/M7/M8/M9/M10/M11/M12 GUEST PASS: fully "
                      "self-hosted in-guest E2E suite")
                return
            except QemuLost as exc:
                failed = True
                last_lost = exc
                print(f"[minicc-test] QEMU terminated externally ({exc}); "
                      f"retrying full guest suite "
                      f"({attempt}/{attempts})")
            except Exception:
                failed = True
                for err in td.glob("*.qemu.err"):
                    text = err.read_bytes().decode("ascii", "replace").strip()
                    if text:
                        print(f"[minicc-test] QEMU stderr ({err.name}):\n{text}")
                raise
            finally:
                try:
                    assert_no_stray_qemu(td)
                except AssertionError as exc:
                    # Never mask the real failure with a cleanup complaint.
                    if not failed:
                        raise
                    print(f"[minicc-test] cleanup note: {exc}")
    raise SystemExit(f"guest E2E could not complete; QEMU was repeatedly "
                     f"terminated: {last_lost}")


def main() -> int:
    parser = argparse.ArgumentParser(description="MiniCC M5 test suite")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--host-only", action="store_true",
                       help="run only the host-compiled M4 corpus")
    group.add_argument("--guest-only", action="store_true",
                       help="run only the pure in-guest self-hosted E2E suite")
    args = parser.parse_args()

    if not args.guest_only:
        run_host_suite()
    if not args.host_only:
        run_guest_e2e()

    if args.host_only:
        print("MINICC HOST-ONLY PASS")
    elif args.guest_only:
        print("MINICC GUEST-ONLY PASS")
    else:
        print("MINICC M12 C23 PASS: host corpus + in-guest self-hosted E2E")
    return 0


if __name__ == "__main__":
    sys.exit(main())
