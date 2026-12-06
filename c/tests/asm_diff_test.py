#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""M19c: Clang differential + live MiniOS QEMU assembly test suite.

Part A (host, fast)
    Compile the same assembly corpus with
        c/minicc/build/minicc_host.exe -c
    and
        clang --target=i386-unknown-none-elf -m32 -c
    in both AT&T and Intel syntax, disassemble both objects with
    `objdump -d -M intel -r`, and compare every instruction semantically.
    Addresses and branch widths are normalised (a branch target becomes the
    ordinal of the instruction it targets); mnemonics, operand order, widths,
    SIB bytes and every other visible operand must match exactly.  Any
    `(bad)` byte sequence in MiniCC's output is a hard failure.

Part B (live)
    Boot a private 1.44 MB MiniOS floppy in QEMU on a dynamically allocated
    HMP port, compile a multi-translation-unit corpus with the freshly built
    guest CC.BIN at -O0/-O1 and -masm=att/-masm=intel, execute every binary
    and verify all 80+ numeric results against golden values.  The same
    portable C+asm corpus is also compiled by host Clang -m32 and executed
    under WSL when available, which gives a second independent oracle.

100% original MIT code.  The production MiniOS-C.img is never modified: all
floppy images live in a private temporary directory.  QEMU processes are
spawned by PID on their own TCP monitor port and reaped through HMP `quit`.
"""
from __future__ import annotations

import argparse
import difflib
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TESTS = ROOT / "c" / "tests"
MINICC_DIR = ROOT / "c" / "minicc"
SRC_DIR = MINICC_DIR / "src"
BUILD_DIR = MINICC_DIR / "build"
HOST_EXE = BUILD_DIR / ("minicc_host.exe" if os.name == "nt" else "minicc_host")
CC_BIN = BUILD_DIR / "cc.bin"
IMAGE = ROOT / "MiniOS-C.img"

CLANG = shutil.which("clang") or r"C:\msys64\ucrt64\bin\clang.exe"
OBJDUMP = shutil.which("objdump") or r"C:\msys64\ucrt64\bin\objdump.exe"
OBJCOPY = shutil.which("objcopy") or r"C:\msys64\ucrt64\bin\objcopy.exe"
QEMU = (
    os.environ.get("MINIOS_QEMU")
    or shutil.which("qemu-system-i386")
    or (r"C:\msys64\ucrt64\bin\qemu-system-i386.exe" if os.name == "nt" else "qemu-system-i386")
)

FLOPPY_SIZE = 1_474_560


# ---------------------------------------------------------------------------
# Part A corpus
# ---------------------------------------------------------------------------

ALU_OPS = ["add", "adc", "sub", "sbb", "and", "or", "xor", "cmp"]
ALU_WIDTHS = [
    ("b", "al", "bl", "byte"),
    ("w", "ax", "bx", "word"),
    ("l", "eax", "ebx", "dword"),
]


def alu_cases():
    att, intel = [], []
    for op in ALU_OPS:
        for suf, r1, r2, size in ALU_WIDTHS:
            # reg,reg / reg,mem / mem,reg / reg,imm / mem,imm
            att.append(f"  {op}{suf} %{r1}, %{r2}")
            intel.append(f"  {op} {r2}, {r1}")
            att.append(f"  {op}{suf} %{r1}, (%ebx)")
            intel.append(f"  {op} {size} ptr [ebx], {r1}")
            att.append(f"  {op}{suf} (%ebx), %{r1}")
            intel.append(f"  {op} {r1}, {size} ptr [ebx]")
            att.append(f"  {op}{suf} $5, %{r1}")
            intel.append(f"  {op} {r1}, 5")
            att.append(f"  {op}{suf} $5, (%ebx)")
            intel.append(f"  {op} {size} ptr [ebx], 5")
    return att, intel


MOV_ATT = r"""
  testb %al, %bl
  testw %ax, %bx
  testl %eax, %ebx
  testb %al, (%ebx)
  testw %ax, (%ebx)
  testl %eax, (%ebx)
  testb $1, %al
  testw $2, %ax
  testl $3, %eax
  testb $4, (%ebx)
  testw $5, (%ebx)
  testl $6, (%ebx)
  incb %al
  incw %ax
  incl %eax
  incb (%ebx)
  incw (%ebx)
  incl (%ebx)
  decb %al
  decw %ax
  decl %eax
  decb (%ebx)
  decw (%ebx)
  decl (%ebx)
  negb %al
  negw %ax
  negl %eax
  negb (%ebx)
  negw (%ebx)
  negl (%ebx)
  notb %al
  notw %ax
  notl %eax
  notb (%ebx)
  notw (%ebx)
  notl (%ebx)
  testb (%ebx), %al
  testw (%ebx), %ax
  testl (%ebx), %eax
  movb $1, %al
  movw $0x1234, %ax
  movl $0x12345678, %eax
  movb %al, %bl
  movw %ax, %bx
  movl %eax, %ebx
  movb %al, (%ebx)
  movw %ax, (%ebx)
  movl %eax, (%ebx)
  movb (%ebx), %al
  movw (%ebx), %ax
  movl (%ebx), %eax
  movzbl (%ebx), %eax
  movzbw (%ebx), %ax
  movzwl (%ebx), %eax
  movsbl (%ebx), %eax
  movsbw (%ebx), %ax
  movswl (%ebx), %eax
  movzbl %al, %eax
  movsbl %al, %eax
  movzwl %ax, %eax
  movswl %ax, %eax
  movzbl %ah, %eax
  movsbl %ah, %eax
  leal 4(%ebx), %eax
  leal 8(%ebx,%ecx,4), %eax
  xchgb %al, %bl
  xchgw %ax, %bx
  xchgl %eax, %ebx
  xchgl %eax, (%ebx)
  xaddb %al, (%ebx)
  xaddw %ax, (%ebx)
  xaddl %eax, (%ebx)
  cmpxchgb %al, (%ebx)
  cmpxchgw %ax, (%ebx)
  cmpxchgl %eax, (%ebx)
  cmpxchg8b (%ebx)
  bswap %eax
  pushl %eax
  pushw %ax
  pushl (%ebx)
  pushw (%ebx)
  pushl $0x1234
  pushl $0x12345678
  pushw $0x1234
  pushw %ds
  pushl %ds
  pushw %fs
  pushl %fs
  popl %eax
  popw %ax
  popl (%ebx)
  popw (%ebx)
  popw %ds
  popl %ds
  popw %fs
  popl %fs
  pusha
  popa
  pushf
  popf
  pushfd
  popfd
  cbw
  cwde
  cwd
  cdq
  lahf
  sahf
  enter $16, $0
  leave
"""

MOV_INTEL = r"""
  test bl, al
  test bx, ax
  test ebx, eax
  test byte ptr [ebx], al
  test word ptr [ebx], ax
  test dword ptr [ebx], eax
  test al, 1
  test ax, 2
  test eax, 3
  test byte ptr [ebx], 4
  test word ptr [ebx], 5
  test dword ptr [ebx], 6
  inc al
  inc ax
  inc eax
  inc byte ptr [ebx]
  inc word ptr [ebx]
  inc dword ptr [ebx]
  dec al
  dec ax
  dec eax
  dec byte ptr [ebx]
  dec word ptr [ebx]
  dec dword ptr [ebx]
  neg al
  neg ax
  neg eax
  neg byte ptr [ebx]
  neg word ptr [ebx]
  neg dword ptr [ebx]
  not al
  not ax
  not eax
  not byte ptr [ebx]
  not word ptr [ebx]
  not dword ptr [ebx]
  test al, byte ptr [ebx]
  test ax, word ptr [ebx]
  test eax, dword ptr [ebx]
  mov al, 1
  mov ax, 0x1234
  mov eax, 0x12345678
  mov bl, al
  mov bx, ax
  mov ebx, eax
  mov byte ptr [ebx], al
  mov word ptr [ebx], ax
  mov dword ptr [ebx], eax
  mov al, byte ptr [ebx]
  mov ax, word ptr [ebx]
  mov eax, dword ptr [ebx]
  movzx eax, byte ptr [ebx]
  movzx ax, byte ptr [ebx]
  movzx eax, word ptr [ebx]
  movsx eax, byte ptr [ebx]
  movsx ax, byte ptr [ebx]
  movsx eax, word ptr [ebx]
  movzx eax, al
  movsx eax, al
  movzx eax, ax
  movsx eax, ax
  movzx eax, ah
  movsx eax, ah
  lea eax, [ebx+4]
  lea eax, [ebx+ecx*4+8]
  xchg bl, al
  xchg bx, ax
  xchg ebx, eax
  xchg dword ptr [ebx], eax
  xadd byte ptr [ebx], al
  xadd word ptr [ebx], ax
  xadd dword ptr [ebx], eax
  cmpxchg byte ptr [ebx], al
  cmpxchg word ptr [ebx], ax
  cmpxchg dword ptr [ebx], eax
  cmpxchg8b qword ptr [ebx]
  bswap eax
  push eax
  push ax
  push dword ptr [ebx]
  push word ptr [ebx]
  push 0x1234
  push 0x12345678
  push ds
  push fs
  pop eax
  pop ax
  pop dword ptr [ebx]
  pop word ptr [ebx]
  pop ds
  pop fs
  pusha
  popa
  pushf
  popf
  pushfd
  popfd
  cbw
  cwde
  cwd
  cdq
  lahf
  sahf
  enter 16, 0
  leave
"""

MULDIV_ATT = r"""
  mull %ebx
  imull %ebx
  divl %ebx
  idivl %ebx
  mulb %bl
  mulw %bx
  imulw %bx
  divw %bx
  divb %bl
  idivb %bl
  imull %eax, %ebx
  imull (%ebx), %eax
  imull $5, %eax, %ebx
  imull $0x12345678, %eax, %ebx
  imull $5, %eax
  imull $0x12345678, %eax
  imulw $5, %ax, %bx
  shlb $1, %al
  shlw $1, %ax
  shll $1, %eax
  salb $1, %al
  salw $1, %ax
  sall $1, %eax
  shrb $2, %al
  shrw $2, %ax
  shrl $2, %eax
  sarb $3, %al
  sarw $3, %ax
  sarl $3, %eax
  rolb $4, %al
  rolw $4, %ax
  roll $4, %eax
  rorw $5, %ax
  rorl $5, %eax
  rcll $6, %eax
  rcrl $6, %eax
  rcrl %cl, %eax
  shll %cl, %eax
  shlw %cl, %ax
  shlb %cl, %al
  shld $4, %eax, %ebx
  shrd $8, %eax, %ebx
  shld %cl, %eax, %ebx
  shrd %cl, %eax, %ebx
  shld $4, %eax, (%ebx)
  btl %eax, %ebx
  btsl %eax, %ebx
  btrl %eax, %ebx
  btcl %eax, %ebx
  btl $5, %ebx
  btsl $6, (%ebx)
  btrl $7, %eax
  btcl $8, %eax
  bsfw %ax, %bx
  bsfl %eax, %ebx
  bsrw %ax, %bx
  bsrl (%ebx), %eax
"""

MULDIV_INTEL = r"""
  mul ebx
  imul ebx
  div ebx
  idiv ebx
  mul bl
  mul bx
  imul bx
  div bx
  div bl
  idiv bl
  imul ebx, eax
  imul eax, dword ptr [ebx]
  imul ebx, eax, 5
  imul ebx, eax, 0x12345678
  imul eax, 5
  imul eax, 0x12345678
  imul bx, ax, 5
  shl al, 1
  shl ax, 1
  shl eax, 1
  sal al, 1
  sal ax, 1
  sal eax, 1
  shr al, 2
  shr ax, 2
  shr eax, 2
  sar al, 3
  sar ax, 3
  sar eax, 3
  rol al, 4
  rol ax, 4
  rol eax, 4
  ror ax, 5
  ror eax, 5
  rcl eax, 6
  rcr eax, 6
  rcr eax, cl
  shl eax, cl
  shl ax, cl
  shl al, cl
  shld ebx, eax, 4
  shrd ebx, eax, 8
  shld ebx, eax, cl
  shrd ebx, eax, cl
  shld dword ptr [ebx], eax, 4
  bt ebx, eax
  bts ebx, eax
  btr ebx, eax
  btc ebx, eax
  bt ebx, 5
  bts dword ptr [ebx], 6
  btr eax, 7
  btc eax, 8
  bsf bx, ax
  bsf ebx, eax
  bsr bx, ax
  bsr eax, dword ptr [ebx]
"""

ADDR_ATT = r"""
  movl (%eax), %ebx
  movl (%esp), %eax
  movl (%ebp), %eax
  movl 4(%ebp), %eax
  movl -4(%ebp), %eax
  movl (%eax,%ecx,4), %ebx
  movl 8(%eax,%ecx,4), %ebx
  movl -8(%eax,%ecx,4), %ebx
  movl 0x100(,%ecx,4), %eax
  movl 0x200(%ebp,%esi,2), %eax
  movl (%ebx,%esi,8), %eax
  movl (%ebx,%esi,1), %eax
  movl sym, %eax
  movl sym+4, %eax
  movl sym(%ebx), %eax
  movl sym+8(%ebx,%ecx,4), %eax
  movb %fs:0x10, %al
  movl %fs:0x10, %eax
  movl %gs:0x20, %eax
  movl %ds:0x30, %eax
  leal 0x100(%ebx), %eax
  leal -0x100(%ebx), %eax
  leal 0x100000(%ebx), %eax
  movl $0, 0x100(%ebx)
"""

ADDR_INTEL = r"""
  mov ebx, dword ptr [eax]
  mov eax, dword ptr [esp]
  mov eax, dword ptr [ebp]
  mov eax, dword ptr [ebp+4]
  mov eax, dword ptr [ebp-4]
  mov ebx, dword ptr [eax+ecx*4]
  mov ebx, dword ptr [eax+ecx*4+8]
  mov ebx, dword ptr [eax+ecx*4-8]
  mov eax, dword ptr [ecx*4+0x100]
  mov eax, dword ptr [ebp+esi*2+0x200]
  mov eax, dword ptr [ebx+esi*8]
  mov eax, dword ptr [ebx+esi*1]
  mov eax, dword ptr [sym]
  mov eax, dword ptr [sym+4]
  mov eax, dword ptr [ebx+sym]
  mov eax, dword ptr [ebx+ecx*4+sym+8]
  mov al, byte ptr fs:[0x10]
  mov eax, dword ptr fs:[0x10]
  mov eax, dword ptr gs:[0x20]
  mov eax, dword ptr ds:[0x30]
  lea eax, [ebx+0x100]
  lea eax, [ebx-0x100]
  lea eax, [ebx+0x100000]
  mov dword ptr [ebx+0x100], 0
"""

SYS_ATT = r"""
  lock xaddl %eax, (%ebx)
  lock cmpxchgl %eax, (%ebx)
  lock incl (%ebx)
  lock addl $1, (%ebx)
  rep movsb
  rep movsw
  rep movsl
  rep stosb
  rep stosw
  rep stosl
  repe cmpsb
  repne scasb
  repne scasl
  cld
  std
  clc
  stc
  cmc
  int $0x80
  int3
  inb $0x60, %al
  inw $0x60, %ax
  inl $0x60, %eax
  inb %dx, %al
  inw %dx, %ax
  inl %dx, %eax
  outb %al, $0x60
  outw %ax, $0x60
  outl %eax, $0x60
  outb %al, %dx
  outw %ax, %dx
  outl %eax, %dx
  cli
  sti
  hlt
  nop
  pause
  ud2
  cpuid
  rdtsc
  rdmsr
  wrmsr
  lgdt (%ebx)
  lidt (%ebx)
  sgdt (%ebx)
  sidt (%ebx)
  ltr %ax
  invlpg (%ebx)
  movl %cr0, %eax
  movl %eax, %cr0
  movl %cr3, %eax
  movl %eax, %cr3
"""

SYS_INTEL = r"""
  lock xadd dword ptr [ebx], eax
  lock cmpxchg dword ptr [ebx], eax
  lock inc dword ptr [ebx]
  lock add dword ptr [ebx], 1
  rep movsb
  rep movsw
  rep movsd
  rep stosb
  rep stosw
  rep stosd
  repe cmpsb
  repne scasb
  repne scasd
  cld
  std
  clc
  stc
  cmc
  int 0x80
  int3
  in al, 0x60
  in ax, 0x60
  in eax, 0x60
  in al, dx
  in ax, dx
  in eax, dx
  out 0x60, al
  out 0x60, ax
  out 0x60, eax
  out dx, al
  out dx, ax
  out dx, eax
  cli
  sti
  hlt
  nop
  pause
  ud2
  cpuid
  rdtsc
  rdmsr
  wrmsr
  lgdt fword ptr [ebx]
  lidt fword ptr [ebx]
  sgdt fword ptr [ebx]
  sidt fword ptr [ebx]
  ltr ax
  invlpg byte ptr [ebx]
  mov eax, cr0
  mov cr0, eax
  mov eax, cr3
  mov cr3, eax
"""

X87_ATT = r"""
  flds (%ebx)
  fldl (%ebx)
  fldt (%ebx)
  fld %st(0)
  fld %st(1)
  fld %st(7)
  fsts (%ebx)
  fstl (%ebx)
  fst %st(0)
  fst %st(3)
  fstps (%ebx)
  fstpl (%ebx)
  fstpt (%ebx)
  fstp %st(0)
  fstp %st(5)
  filds (%ebx)
  fildl (%ebx)
  fildll (%ebx)
  fists (%ebx)
  fistl (%ebx)
  fistps (%ebx)
  fistpl (%ebx)
  fistpll (%ebx)
  fldz
  fld1
  fldpi
  fadds (%ebx)
  faddl (%ebx)
  fadd %st(1), %st
  fadd %st, %st(1)
  faddp
  faddp %st, %st(1)
  faddp %st, %st(3)
  fsubs (%ebx)
  fsubl (%ebx)
  fsub %st(1), %st
  fsub %st, %st(1)
  fsubp
  fsubp %st, %st(1)
  fsubp %st, %st(2)
  fsubrs (%ebx)
  fsubrl (%ebx)
  fsubr %st(1), %st
  fsubr %st, %st(1)
  fsubrp
  fsubrp %st, %st(1)
  fsubrp %st, %st(3)
  fmuls (%ebx)
  fmull (%ebx)
  fmul %st(1), %st
  fmul %st, %st(1)
  fmulp
  fmulp %st, %st(1)
  fmulp %st, %st(2)
  fdivs (%ebx)
  fdivl (%ebx)
  fdiv %st(1), %st
  fdiv %st, %st(1)
  fdivp
  fdivp %st, %st(1)
  fdivp %st, %st(2)
  fdivrs (%ebx)
  fdivrl (%ebx)
  fdivr %st(1), %st
  fdivr %st, %st(1)
  fdivrp
  fdivrp %st, %st(1)
  fdivrp %st, %st(3)
  fsqrt
  fsin
  fcos
  fabs
  fchs
  fxch
  fxch %st(2)
  fcomi %st(3), %st
  fcomip %st(4), %st
  fucomi %st(5), %st
  fucomip %st(6), %st
  fnstcw (%ebx)
  fldcw (%ebx)
  fnstsw %ax
  fsave (%ebx)
  frstor (%ebx)
"""

X87_INTEL = r"""
  fld dword ptr [ebx]
  fld qword ptr [ebx]
  fld tbyte ptr [ebx]
  fld st(0)
  fld st(1)
  fld st(7)
  fst dword ptr [ebx]
  fst qword ptr [ebx]
  fst st(0)
  fst st(3)
  fstp dword ptr [ebx]
  fstp qword ptr [ebx]
  fstp tbyte ptr [ebx]
  fstp st(0)
  fstp st(5)
  fild word ptr [ebx]
  fild dword ptr [ebx]
  fild qword ptr [ebx]
  fist word ptr [ebx]
  fist dword ptr [ebx]
  fistp word ptr [ebx]
  fistp dword ptr [ebx]
  fistp qword ptr [ebx]
  fldz
  fld1
  fldpi
  fadd dword ptr [ebx]
  fadd qword ptr [ebx]
  fadd st, st(1)
  fadd st(1), st
  faddp
  faddp st(1), st
  faddp st(3), st
  fsub dword ptr [ebx]
  fsub qword ptr [ebx]
  fsub st, st(1)
  fsub st(1), st
  fsubp
  fsubp st(1), st
  fsubp st(2), st
  fsubr dword ptr [ebx]
  fsubr qword ptr [ebx]
  fsubr st, st(1)
  fsubr st(1), st
  fsubrp
  fsubrp st(1), st
  fsubrp st(3), st
  fmul dword ptr [ebx]
  fmul qword ptr [ebx]
  fmul st, st(1)
  fmul st(1), st
  fmulp
  fmulp st(1), st
  fmulp st(2), st
  fdiv dword ptr [ebx]
  fdiv qword ptr [ebx]
  fdiv st, st(1)
  fdiv st(1), st
  fdivp
  fdivp st(1), st
  fdivp st(2), st
  fdivr dword ptr [ebx]
  fdivr qword ptr [ebx]
  fdivr st, st(1)
  fdivr st(1), st
  fdivrp
  fdivrp st(1), st
  fdivrp st(3), st
  fsqrt
  fsin
  fcos
  fabs
  fchs
  fxch
  fxch st(2)
  fcomi st, st(3)
  fcomip st, st(4)
  fucomi st, st(5)
  fucomip st, st(6)
  fnstcw word ptr [ebx]
  fldcw word ptr [ebx]
  fnstsw ax
  fsave dword ptr [ebx]
  frstor dword ptr [ebx]
"""

CONDS = ["o", "no", "b", "ae", "e", "ne", "be", "a",
         "s", "ns", "p", "np", "l", "ge", "le", "g"]


def cond_cases():
    att, intel = [], []
    for cc in CONDS:
        att.append(f"  set{cc} %al")
        intel.append(f"  set{cc} al")
        att.append(f"  set{cc} (%ebx)")
        intel.append(f"  set{cc} byte ptr [ebx]")
        att.append(f"  cmov{cc} %eax, %ebx")
        intel.append(f"  cmov{cc} ebx, eax")
        att.append(f"  cmov{cc} (%ebx), %eax")
        intel.append(f"  cmov{cc} eax, dword ptr [ebx]")
    for cc in CONDS:
        att.append(f".Lcc_{cc}:")
        intel.append(f".Lcc_{cc}:")
        att.append(f"  j{cc} .Lcc_{cc}")
        intel.append(f"  j{cc} .Lcc_{cc}")
    att += [
        "  jmp .Lend",
        "  jecxz .Lend",
        "  jcxz .Lend",
        "  loop .Lend",
        "  loope .Lend",
        "  loopne .Lend",
        "  call .Lsub",
        "  jmp *%ecx",
        "  call *%ecx",
        "  jmp *(%eax)",
        "  call *(%eax)",
        "  jmp *sym",
        "  call *sym",
        ".Lsub:",
        "  ret",
        ".Lend:",
    ]
    intel += [
        "  jmp .Lend",
        "  jecxz .Lend",
        "  jcxz .Lend",
        "  loop .Lend",
        "  loope .Lend",
        "  loopne .Lend",
        "  call .Lsub",
        "  jmp ecx",
        "  call ecx",
        "  jmp dword ptr [eax]",
        "  call dword ptr [eax]",
        "  jmp dword ptr [sym]",
        "  call dword ptr [sym]",
        ".Lsub:",
        "  ret",
        ".Lend:",
    ]
    return att, intel


def instruction_lines(body: str):
    out = []
    for raw in body.splitlines():
        s = raw.strip()
        if not s or s.startswith(".") and ":" not in s:
            continue
        if s.endswith(":"):
            continue
        out.append(raw)
    return out


def build_part_a_sources():
    a_alu, i_alu = alu_cases()
    a_cond, i_cond = cond_cases()
    att = (a_alu
           + instruction_lines(MOV_ATT)
           + instruction_lines(MULDIV_ATT)
           + instruction_lines(ADDR_ATT)
           + instruction_lines(SYS_ATT)
           + instruction_lines(X87_ATT)
           + a_cond)
    intel = (i_alu
             + instruction_lines(MOV_INTEL)
             + instruction_lines(MULDIV_INTEL)
             + instruction_lines(ADDR_INTEL)
             + instruction_lines(SYS_INTEL)
             + instruction_lines(X87_INTEL)
             + i_cond)
    return att, intel


DATA_ATT = r"""
.data
.globl d1
d1:
  .byte 1, 2, 0xff
  .align 4
d2:
  .word 0x1234, 5
  .long d1, d1+4
  .ascii "AB\n"
  .asciz "hi"
  .zero 3
  .equ E, 7
  .set F, E+1
  .long E, F
  .p2align 4
d3:
  .long 0x11223344
.rodata
.globl r1
r1:
  .byte 9, 8, 7
  .align 2
r2:
  .word 0xabcd
.bss
.globl b1
b1:
  .zero 16
.text
.globl data_code
.type data_code,@function
data_code:
  nop
  ret
"""

DATA_INTEL = r"""
.intel_syntax noprefix
.data
.globl d1
d1:
  .byte 1, 2, 0xff
  .align 4
d2:
  .word 0x1234, 5
  .long d1, d1+4
  .ascii "AB\n"
  .asciz "hi"
  .zero 3
  .equ E, 7
  .set F, E+1
  .long E, F
  .p2align 4
d3:
  .long 0x11223344
.rodata
.globl r1
r1:
  .byte 9, 8, 7
  .align 2
r2:
  .word 0xabcd
.bss
.globl b1
b1:
  .zero 16
.text
.globl data_code
.type data_code, @function
data_code:
  nop
  ret
"""

MIXED = r"""
.att_syntax prefix
.text
.globl mixed_syntax
.type mixed_syntax,@function
mixed_syntax:
  movl $1, %eax
  .intel_syntax noprefix
  add eax, 2
  .att_syntax prefix
  subl $3, %eax
  ret
"""


# ---------------------------------------------------------------------------
# Part A oracle
# ---------------------------------------------------------------------------

LINE_RE = re.compile(r"^\s*([0-9a-f]+):\s+((?:[0-9a-f]{2}\s+)+)\s*(.*)$")
NUM_RE = re.compile(r"(?<![\w$-])(-?)(0x[0-9a-fA-F]+|\d+)\b")


def canon_num(s: str) -> str:
    def repl(m):
        sign = "-" if m.group(1) else ""
        v = m.group(2)
        n = int(v, 16) if v.lower().startswith("0x") else int(v, 10)
        return sign + "0x%x" % n
    return NUM_RE.sub(repl, s)


def is_branch(mn: str) -> bool:
    return (mn in ("jmp", "call", "ljmp", "lcall")
            or mn.startswith("j") or mn.startswith("loop"))


def parse_disasm(text: str):
    ins = []
    for line in text.splitlines():
        m = LINE_RE.match(line)
        if not m:
            continue
        body = m.group(3).strip()
        if not body:
            continue
        ins.append((int(m.group(1), 16), body))
    addrmap = {a: i for i, (a, _b) in enumerate(ins)}
    out = []
    for _addr, body in ins:
        body = re.sub(r"\s*<[^>]*>", "", body)
        parts = body.split(None, 1)
        mn = parts[0].lower()
        ops = parts[1] if len(parts) > 1 else ""
        ops = ops.lower()
        ops = re.sub(r"\s+", " ", ops).strip()
        if is_branch(mn):
            bm = re.match(r"^(?:0x)?([0-9a-f]+)$", ops.strip())
            if bm:
                target = int(bm.group(1), 16)
                if target in addrmap:
                    ops = "goto#%d" % addrmap[target]
        ops = canon_num(ops)
        ops = re.sub(r"\bbyte ptr\b", "byte", ops)
        ops = re.sub(r"\bword ptr\b", "word", ops)
        ops = re.sub(r"\bdword ptr\b", "dword", ops)
        ops = re.sub(r"\bqword ptr\b", "qword", ops)
        ops = re.sub(r"\btbyte ptr\b", "tbyte", ops)
        # moffs forms (mov eax,ds:0x..) carry no explicit size annotation in
        # objdump; the register operand fixes the width.
        ops = re.sub(r"\b(byte|word|dword|qword|tbyte) (ds|fs|gs|ss|es):",
                     r"\2:", ops)
        out.append(mn + ((" " + ops) if ops else ""))
    return out


def run(cmd, cwd=None, timeout=180):
    return subprocess.run(cmd, cwd=str(cwd) if cwd else None,
                          capture_output=True, text=True,
                          errors="replace", timeout=timeout)


def disasm(path: Path) -> str:
    r = run([str(OBJDUMP), "-d", "-M", "intel", "-r", str(path)])
    if r.returncode != 0:
        raise SystemExit(f"objdump failed for {path}:\n{r.stderr}")
    return r.stdout


def objdump_sections(path: Path) -> dict[str, tuple[str, int]]:
    r = run([str(OBJDUMP), "-h", str(path)])
    out = {}
    for line in r.stdout.splitlines():
        m = re.match(r"\s*\d+\s+(\S+)\s+([0-9a-f]+)\s+", line)
        if m and m.group(1).startswith("."):
            out[m.group(1)] = (m.group(2), int(m.group(2), 16))
    return out


def section_bytes(path: Path, sec: str) -> bytes:
    tmp = path.with_suffix(path.suffix + "." + sec.lstrip(".") + ".bin")
    r = run([str(OBJCOPY), "-O", "binary", "--only-section", sec,
             str(path), str(tmp)])
    if r.returncode != 0:
        return b""
    data = tmp.read_bytes() if tmp.exists() else b""
    tmp.unlink(missing_ok=True)
    return data


def reloc_records(path: Path):
    text = run([str(OBJDUMP), "-r", str(path)]).stdout
    sec = None
    recs = []
    for line in text.splitlines():
        m = re.match(r"RELOCATION RECORDS FOR \[(.+)\]:", line)
        if m:
            sec = m.group(1)
            continue
        m = re.match(r"^([0-9a-f]+)\s+(R_386_\w+)\s+(.*)$", line.strip())
        if m and sec:
            recs.append((sec, int(m.group(1), 16), m.group(2),
                         m.group(3).strip()))
    return recs


def compile_pair(td: Path, stem: str, src: str, dialect: str):
    src_path = td / f"{stem}.s"
    src_path.write_text(src, encoding="ascii")
    min_obj = td / f"{stem}.min.o"
    cla_obj = td / f"{stem}.clang.o"
    r = run([str(HOST_EXE), "-c", f"-masm={dialect}", str(src_path),
             "-o", str(min_obj)])
    if r.returncode != 0:
        raise SystemExit(f"MiniCC failed on {stem}:\n{r.stdout}{r.stderr}")
    r = run([CLANG, "--target=i386-unknown-none-elf", "-m32",
             f"-masm={dialect}", "-c", str(src_path), "-o", str(cla_obj)])
    if r.returncode != 0:
        raise SystemExit(f"Clang failed on {stem}:\n{r.stdout}{r.stderr}")
    return min_obj, cla_obj


def part_a(td: Path) -> int:
    print("[m19c-A] instruction encoding differential oracle")
    if not HOST_EXE.exists():
        raise SystemExit("missing minicc_host.exe; run "
                         "python c/minicc/build_minicc.py --host")
    att, intel = build_part_a_sources()
    total_forms = 0
    failed = 0
    for dialect, lines in (("att", att), ("intel", intel)):
        prologue = (".att_syntax prefix\n" if dialect == "att"
                    else ".intel_syntax noprefix\n")
        src = (prologue + ".text\n.globl asm_probe\n"
               ".type asm_probe,@function\nasm_probe:\n"
               + "\n".join(lines) + "\n  ret\n")
        min_obj, cla_obj = compile_pair(td, "probe_" + dialect, src, dialect)
        raw_min = disasm(min_obj)
        raw_cla = disasm(cla_obj)
        if "(bad)" in raw_min:
            print(f"[m19c-A] FAIL: MiniCC emitted (bad) bytes in {dialect}")
            failed += 1
        amin = parse_disasm(raw_min)
        acla = parse_disasm(raw_cla)
        forms = len([l for l in lines
                     if l.strip() and not l.strip().endswith(":")
                     and not l.strip().startswith(".globl")
                     and not l.strip().startswith(".type")])
        total_forms += forms
        print(f"[m19c-A] {dialect}: {forms} source forms, "
              f"{len(amin)} MiniCC / {len(acla)} Clang instructions")
        if len(amin) != len(acla):
            failed += 1
        if amin != acla:
            failed += 1
            diff = list(difflib.unified_diff(
                acla, amin, "clang", "minicc", lineterm="", n=3))
            print("\n".join(diff[:120]))
        # Mixed .intel_syntax / .att_syntax switching in one translation unit.
        min_obj, cla_obj = compile_pair(td, "mixed", MIXED, "att")
        if parse_disasm(disasm(min_obj)) != parse_disasm(disasm(cla_obj)):
            failed += 1
            print("[m19c-A] FAIL: mixed syntax block differs")
        # Directives, section contents and relocation offsets/types.
        for dialect2, dsrc in (("att", DATA_ATT), ("intel", DATA_INTEL)):
            min_obj, cla_obj = compile_pair(td, "data_" + dialect2,
                                            dsrc, dialect2)
            if "(bad)" in disasm(min_obj):
                failed += 1
                print("[m19c-A] FAIL: (bad) in directive object")
            for sec in (".data", ".rodata"):
                if section_bytes(min_obj, sec) != section_bytes(cla_obj, sec):
                    failed += 1
                    print(f"[m19c-A] FAIL: {sec} bytes differ "
                          f"({dialect2})")
            sm = objdump_sections(min_obj)
            sc = objdump_sections(cla_obj)
            for sec in (".bss",):
                if sm.get(sec, ("", -1))[1] != sc.get(sec, ("", -1))[1]:
                    failed += 1
                    print(f"[m19c-A] FAIL: {sec} size differs ({dialect2})")
            rm = [(s, o, t) for s, o, t, _n in reloc_records(min_obj)]
            rc = [(s, o, t) for s, o, t, _n in reloc_records(cla_obj)]
            if rm != rc:
                failed += 1
                print(f"[m19c-A] FAIL: relocation offsets/types differ "
                      f"({dialect2})\n  min={rm}\n  clang={rc}")
            if parse_disasm(disasm(min_obj)) != parse_disasm(disasm(cla_obj)):
                failed += 1
                print(f"[m19c-A] FAIL: directive-object code differs "
                      f"({dialect2})")
    if total_forms < 180:
        failed += 1
        print(f"[m19c-A] FAIL: only {total_forms} forms (<180)")
    if failed:
        print(f"[m19c-A] FAIL ({failed} problem(s))")
        return 1
    print(f"[m19c-A] PASS: {total_forms} forms x2 syntaxes, "
          "no (bad) bytes, exact semantic match")
    return 0


# ---------------------------------------------------------------------------
# Part B corpus: compiled by MiniCC inside MiniOS and by host Clang -m32
# ---------------------------------------------------------------------------

MAIN_C = r'''/* M19c portable inline-assembly differential corpus. */
#ifdef ASMDIFF_HOST
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
#else
#include <stdint.h>
#include <minios.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
#endif

static int g_cases;
static int g_fails;
static char g_buf[160];
static u32 g_n;

static void oflush(void)
{
    if (!g_n)
        return;
#ifdef ASMDIFF_HOST
    {
        int r;
        __asm__ __volatile__("{int $0x80|int 0x80}"
                             : "=a"(r)
                             : "a"(4), "b"(1), "c"(g_buf), "d"(g_n)
                             : "memory");
        (void)r;
    }
#else
    minios_serial_write(g_buf, g_n);
#endif
    g_n = 0;
}
static void oc(char c)
{
    if (g_n >= sizeof(g_buf))
        oflush();
    g_buf[g_n++] = c;
}
static void os(const char *s)
{
    while (*s)
        oc(*s++);
}
static void ou(u32 v)
{
    char t[12];
    int i = 0;
    if (!v) {
        oc('0');
        return;
    }
    while (v) {
        t[i++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (i)
        oc(t[--i]);
}
static void check(int id, u32 got, u32 want)
{
    g_cases++;
    os("R");
    ou((u32)id);
    oc('=');
    ou(got);
    oc('\n');
    if (got != want) {
        g_fails++;
        os("F");
        ou((u32)id);
        oc('=');
        ou(got);
        oc(',');
        ou(want);
        oc('\n');
    }
}

int c_helper(int x)
{
    return x + 100;
}

__asm__(".att_syntax prefix\n"
        ".text\n"
        ".globl top_asm_muladd\n"
        ".type top_asm_muladd,@function\n"
        "top_asm_muladd:\n"
        "  pushl %ebp\n"
        "  movl %esp, %ebp\n"
        "  movl 8(%ebp), %eax\n"
        "  imull 12(%ebp), %eax\n"
        "  addl 16(%ebp), %eax\n"
        "  pushl %eax\n"
        "  call c_helper\n"
        "  addl $4, %esp\n"
        "  popl %ebp\n"
        "  ret\n");
int top_asm_muladd(int a, int b, int c);

int asm_att_add(int a, int b, int c);
int asm_intel_add(int a, int b, int c);
int asm_pp_fn(int a);

static void t_alu(void)
{
    u32 a = 0x12345678u, b = 0x0F0F0F0Fu, r;
    u8 x8 = 0xF0, y8 = 0x20, r8 = 0;

    __asm__ __volatile__("{movl %1, %0|mov %0, %1}\n\t"
                         "{addl %2, %0|add %0, %2}"
                         : "=&r"(r) : "r"(a), "r"(b));
    check(1, r, a + b);
    __asm__ __volatile__("{movl %1, %0|mov %0, %1}\n\t"
                         "{subl %2, %0|sub %0, %2}"
                         : "=&r"(r) : "r"(a), "r"(b));
    check(2, r, a - b);
    __asm__ __volatile__("{movl %1, %0|mov %0, %1}\n\t"
                         "{andl %2, %0|and %0, %2}"
                         : "=&r"(r) : "r"(a), "r"(b));
    check(3, r, a & b);
    __asm__ __volatile__("{movl %1, %0|mov %0, %1}\n\t"
                         "{orl %2, %0|or %0, %2}"
                         : "=&r"(r) : "r"(a), "r"(b));
    check(4, r, a | b);
    __asm__ __volatile__("{movl %1, %0|mov %0, %1}\n\t"
                         "{xorl %2, %0|xor %0, %2}"
                         : "=&r"(r) : "r"(a), "r"(b));
    check(5, r, a ^ b);

    __asm__ __volatile__("{movl %1, %0|mov %0, %1}\n\t"
                         "{stc|stc}\n\t{adcl %2, %0|adc %0, %2}"
                         : "=&r"(r) : "r"(a), "r"(b));
    check(6, r, a + b + 1u);
    __asm__ __volatile__("{movl %1, %0|mov %0, %1}\n\t"
                         "{stc|stc}\n\t{sbbl %2, %0|sbb %0, %2}"
                         : "=&r"(r) : "r"(a), "r"(b));
    check(7, r, a - b - 1u);
    __asm__ __volatile__("{movl %1, %0|mov %0, %1}\n\t{negl %0|neg %0}"
                         : "=&r"(r) : "r"(a));
    check(8, r, 0u - a);
    __asm__ __volatile__("{movl %1, %0|mov %0, %1}\n\t{notl %0|not %0}"
                         : "=&r"(r) : "r"(a));
    check(9, r, ~a);
    __asm__ __volatile__("{movl %1, %0|mov %0, %1}\n\t"
                         "{incl %0|inc %0}\n\t{decl %0|dec %0}"
                         : "=&r"(r) : "r"(a));
    check(10, r, a);

    __asm__ __volatile__("{movb %1, %0|mov %0, %1}\n\t"
                         "{addb %2, %0|add %0, %2}"
                         : "=&q"(r8) : "q"(x8), "q"(y8));
    check(11, r8, (u8)(x8 + y8));

    {
        u16 x = 0x1000, y = 3, r16 = 0;
        __asm__ __volatile__("{movw %1, %0|mov %0, %1}\n\t"
                             "{imulw %2, %0|imul %0, %2}"
                             : "=&r"(r16) : "r"(x), "r"(y));
        check(12, r16, (u16)(x * y));
    }
}

static void t_muldiv(void)
{
    u32 x = 0x1000u, y = 0x2000u, lo, hi;
    u32 q, rem;
    u32 n = 100u, d = 7u;
    u32 sn = (u32)-100, sd = 7u;
    u32 r;

    __asm__ __volatile__("{mull %3|mul %3}"
                         : "=a"(lo), "=d"(hi)
                         : "0"(x), "r"(y)
                         : "cc");
    check(13, lo, 0x02000000u);
    check(14, hi, 0u);

    __asm__ __volatile__("{xorl %%edx, %%edx|xor edx, edx}\n\t"
                         "{divl %3|div %3}"
                         : "=a"(q), "=d"(rem)
                         : "0"(n), "r"(d)
                         : "cc");
    check(15, q, 14u);
    check(16, rem, 2u);

    __asm__ __volatile__("{cdq|cdq}\n\t{idivl %3|idiv %3}"
                         : "=a"(q), "=d"(rem)
                         : "0"(sn), "r"(sd)
                         : "cc");
    check(17, q, (u32)-14);
    check(18, rem, (u32)-2);

    __asm__ __volatile__("{movl %1, %0|mov %0, %1}\n\t"
                         "{imull %2, %0|imul %0, %2}"
                         : "=&r"(r) : "r"((u32)-3), "r"(7u));
    check(19, r, (u32)-21);
}

static void t_shift(void)
{
    u32 r;
    u32 v = 0x12345678u, src = 0x9ABCDEF0u;

    __asm__ __volatile__("{movl $1, %0|mov %0, 1}\n\t"
                         "{shll $31, %0|shl %0, 31}" : "=&r"(r));
    check(20, r, 0x80000000u);
    __asm__ __volatile__("{movl $0x80000000, %0|mov %0, 0x80000000}\n\t"
                         "{shrl $4, %0|shr %0, 4}" : "=&r"(r));
    check(21, r, 0x08000000u);
    __asm__ __volatile__("{movl $-16, %0|mov %0, -16}\n\t"
                         "{sarl $2, %0|sar %0, 2}" : "=&r"(r));
    check(22, r, (u32)-4);
    __asm__ __volatile__("{movl %1, %0|mov %0, %1}\n\t"
                         "{roll $8, %0|rol %0, 8}" : "=&r"(r) : "r"(v));
    check(23, r, 0x34567812u);
    __asm__ __volatile__("{movl %1, %0|mov %0, %1}\n\t"
                         "{rorl $8, %0|ror %0, 8}" : "=&r"(r) : "r"(v));
    check(24, r, 0x78123456u);
    __asm__ __volatile__("{movl $0x80000001, %0|mov %0, 0x80000001}\n\t"
                         "{stc|stc}\n\t{rcll $1, %0|rcl %0, 1}" : "=&r"(r));
    check(25, r, 3u);
    __asm__ __volatile__("{movl $3, %0|mov %0, 3}\n\t"
                         "{stc|stc}\n\t{rcrl $1, %0|rcr %0, 1}" : "=&r"(r));
    check(26, r, 0x80000001u);
    __asm__ __volatile__("{movl %1, %0|mov %0, %1}\n\t"
                         "{shldl $8, %2, %0|shld %0, %2, 8}"
                         : "=&r"(r) : "r"(v), "r"(src));
    check(27, r, 0x3456789Au);
    __asm__ __volatile__("{movl %1, %0|mov %0, %1}\n\t"
                         "{shrdl $8, %2, %0|shrd %0, %2, 8}"
                         : "=&r"(r) : "r"(v), "r"(src));
    check(28, r, 0xF0123456u);

    __asm__ __volatile__("{movl %1, %0|mov %0, %1}\n\t"
                         "{movl $3, %%ecx|mov ecx, 3}\n\t"
                         "{shll %%cl, %0|shl %0, cl}"
                         : "=&r"(r) : "r"(5u) : "ecx", "cc");
    check(29, r, 40u);
}

static void t_bit(void)
{
    u32 r;
    u8 c;
    u32 v;

    __asm__ __volatile__("{btl $31, %1|bt %1, 31}\n\t"
                         "{setc %0|setc %0}" : "=q"(c) : "r"(0x80000000u));
    check(30, c, 1u);

    v = 0x80000000u;
    __asm__ __volatile__("{btsl $0, %0|bts %0, 0}" : "+r"(v));
    check(31, v, 0x80000001u);
    v = 0x80000000u;
    __asm__ __volatile__("{btrl $31, %0|btr %0, 31}" : "+r"(v));
    check(32, v, 0u);
    v = 0x80000001u;
    __asm__ __volatile__("{btcl $0, %0|btc %0, 0}" : "+r"(v));
    check(33, v, 0x80000000u);

    __asm__ __volatile__("{bsfl %1, %0|bsf %0, %1}" : "=&r"(r) : "r"(0x100u));
    check(34, r, 8u);
    __asm__ __volatile__("{bsrl %1, %0|bsr %0, %1}"
                         : "=&r"(r) : "r"(0x00010000u));
    check(35, r, 16u);
    __asm__ __volatile__("{movl %1, %0|mov %0, %1}\n\t"
                         "{bswapl %0|bswap %0}"
                         : "=&r"(r) : "r"(0x12345678u));
    check(36, r, 0x78563412u);
}

static void t_cc(void)
{
    u8 r8;
    u32 r;

    __asm__ __volatile__("{cmpl %2, %1|cmp %1, %2}\n\t"
                         "{setl %0|setl %0}"
                         : "=q"(r8) : "r"(5u), "r"(7u));
    check(37, r8, 1u);
    __asm__ __volatile__("{cmpl %2, %1|cmp %1, %2}\n\t"
                         "{sete %0|sete %0}"
                         : "=q"(r8) : "r"(7u), "r"(7u));
    check(38, r8, 1u);
    __asm__ __volatile__("{cmpl %2, %1|cmp %1, %2}\n\t"
                         "{setb %0|setb %0}"
                         : "=q"(r8) : "r"(3u), "r"(9u));
    check(39, r8, 1u);

    r = 0xAA;
    __asm__ __volatile__("{cmpl %1, %1|cmp %1, %1}\n\t"
                         "{cmovel %2, %0|cmove %0, %2}"
                         : "+r"(r) : "r"(4u), "r"(0x5Au));
    check(40, r, 0x5Au);
    r = 0xAA;
    __asm__ __volatile__("{cmpl %2, %1|cmp %1, %2}\n\t"
                         "{cmovbl %2, %0|cmovb %0, %2}"
                         : "+r"(r) : "r"(3u), "r"(9u));
    check(41, r, 9u);
}

static void t_atomic(void)
{
    u32 a = 0x11111111u, b = 0x22222222u;
    u32 mem, exp, nv, old;
    u32 reg;

    __asm__ __volatile__("{xchgl %0, %1|xchg %0, %1}"
                         : "+r"(a), "+r"(b));
    check(42, a, 0x22222222u);
    check(43, b, 0x11111111u);

    mem = 0x1234u; exp = 0x1234u; nv = 0x5678u; old = 0;
    __asm__ __volatile__("{movl %[exp], %%eax|mov eax, %[exp]}\n\t"
                         "{lock cmpxchgl %[nv], %[mem]|"
                         "lock cmpxchg %[mem], %[nv]}\n\t"
                         "{movl %%eax, %[old]|mov %[old], eax}"
                         : [old]"=r"(old), [mem]"+m"(mem)
                         : [exp]"r"(exp), [nv]"r"(nv)
                         : "eax", "cc", "memory");
    check(44, mem, nv);
    check(45, old, exp);

    mem = 5u; reg = 3u;
    __asm__ __volatile__("{lock xaddl %1, %0|lock xadd %0, %1}"
                         : "+m"(mem), "+r"(reg) : : "cc", "memory");
    check(46, mem, 8u);
    check(47, reg, 5u);
}

static void t_sib(void)
{
    int arr[8];
    u32 sum = 0;
    int k;

    for (k = 0; k < 8; k++)
        arr[k] = k + 1;
    __asm__ __volatile__("{xorl %%eax, %%eax|xor eax, eax}\n\t"
                         "{movl $0, %%ecx|mov ecx, 0}\n\t"
                         ".Ls%=:\n\t"
                         "{addl (%%ebx,%%ecx,4), %%eax|"
                         "add eax, dword ptr [ebx+ecx*4]}\n\t"
                         "{incl %%ecx|inc ecx}\n\t"
                         "{cmpl $8, %%ecx|cmp ecx, 8}\n\t"
                         "{jl .Ls%=|jl .Ls%=}"
                         : "=a"(sum)
                         : "b"(arr)
                         : "ecx", "cc", "memory");
    check(48, sum, 36u);
}

static void t_named_mods(void)
{
    u32 r, v = 0x12345678u;

    r = 0;
    __asm__ __volatile__("{addl %[src], %[dst]|add %[dst], %[src]}"
                         : [dst]"+r"(r) : [src]"r"(v));
    check(49, r, v);

    r = 0;
    __asm__ __volatile__("{movb %b1, %b0|mov %0, %1}"
                         : "+r"(r) : "q"(0xABu));
    check(50, r, 0xABu);

    r = 0;
    __asm__ __volatile__("{movb %h1, %h0|mov %0, %1}"
                         : "+r"(r) : "r"(0xAB00u));
    check(51, r, 0xAB00u);

    r = 0;
    __asm__ __volatile__("{movw %w1, %w0|mov %0, %1}"
                         : "+r"(r) : "r"(0xBEEFu));
    check(52, r, 0xBEEFu);

    r = 0;
    __asm__ __volatile__("{movl %k1, %k0|mov %0, %1}"
                         : "+r"(r) : "r"(0xDEADBEEFu));
    check(53, r, 0xDEADBEEFu);

    r = 0;
    __asm__ __volatile__("{movl $%c1, %0|mov %0, %c1}"
                         : "=r"(r) : "i"(0x1234));
    check(54, r, 0x1234u);

    r = 0;
    __asm__ __volatile__("{addl $1, %0|add %0, 1}\n\t"
                         "jmp .L%=\n\t"
                         ".L%=:\n\t"
                         "{addl $2, %0|add %0, 2}" : "+r"(r));
    check(55, r, 3u);

    {
        u32 n = 10, s = 0;
        __asm__ __volatile__(".Ln%=:\n\t"
                             "{addl $1, %0|add %0, 1}\n\t"
                             "{decl %1|dec %1}\n\t"
                             "{jnz .Ln%=|jnz .Ln%=}"
                             : "+r"(s), "+r"(n));
        check(56, s, 10u);
        check(57, n, 0u);
    }
}

#define UNIQ_ADD(x) \
    __asm__ __volatile__("{addl $1, %0|add %0, 1}\n\t" \
                         "jmp .Lu%=\n\t" \
                         ".Lu%=:\n\t" \
                         "{addl $2, %0|add %0, 2}" : "+r"(x))

static void t_unique(void)
{
    u32 r = 0;
    UNIQ_ADD(r);
    UNIQ_ADD(r);
    check(58, r, 6u);
}

static void t_constraints(void)
{
    u32 r, a = 0x1234u;
    u8 b;

    __asm__ __volatile__("{movl %1, %0|mov %0, %1}\n\t"
                         "{addl $7, %0|add %0, 7}"
                         : "=&r"(r) : "r"(a));
    check(59, r, 0x123Bu);

    __asm__ __volatile__("{addl %2, %0|add %0, %2}"
                         : "=r"(r) : "0"(a), "r"(0x1111u));
    check(60, r, 0x2345u);

    __asm__ __volatile__("{addl %2, %0|add %0, %2}"
                         : [out] "=r"(r) : "[out]"(a), "r"(0x2222u));
    check(61, r, 0x3456u);

    b = 0;
    __asm__ __volatile__("{movb %b1, %b0|mov %0, %b1}"
                         : "=q"(b) : "q"(0x5Au));
    check(62, b, 0x5Au);

    r = 0;
    __asm__ __volatile__("{movl %1, %0|mov %0, %1}"
                         : "=r"(r) : "Nd"(0x12u));
    check(63, r, 0x12u);
    {
        u32 portlike = 0x77u;
        r = 0;
        __asm__ __volatile__("{movl %1, %0|mov %0, %1}"
                             : "=r"(r) : "Nd"(portlike));
        check(64, r, 0x77u);
    }

    {
        u64 x = 0x0000000100000002ull;
        u64 y = 0x0000000300000004ull;
        u64 rr = 0;
        __asm__ __volatile__("{addl %k2, %%eax|add eax, %k2}\n\t"
                             "{adcl %k3, %%edx|adc edx, %k3}"
                             : "=A"(rr)
                             : "A"(x), "r"((u32)y), "r"((u32)(y >> 32))
                             : "cc");
        check(65, (u32)rr, 6u);
        check(83, (u32)(rr >> 32), 4u);
    }
}

static u32 t_clobber_state(void)
{
    u32 a = 11, b = 22, c = 33, s = 0;

    s += (u32)c_helper((int)a);
    __asm__ __volatile__("{movl $-1, %%ebx|mov ebx, -1}\n\t"
                         "{movl $-1, %%esi|mov esi, -1}\n\t"
                         "{movl $-1, %%edi|mov edi, -1}"
                         : : : "ebx", "esi", "edi", "memory");
    s += b + c;
    s += (u32)c_helper((int)b);
    return s;
}

static void t_asm_goto(void)
{
    u32 i, sum = 0, esp0 = 0, esp1 = 0;

    __asm__ __volatile__("{movl %%esp, %0|mov %0, esp}" : "=r"(esp0));
    for (i = 0; i < 500u; i++) {
        __asm__ __volatile__ goto("{addl $1, %0|add %0, 1}\n\t"
                                  "{testl $1, %1|test %1, 1}\n\t"
                                  "{jz %l[taken]|jz %l[taken]}"
                                  : "+r"(sum) : "r"(i)
                                  : "ebx", "esi", "edi", "cc" : taken);
        sum += 2u;
        continue;
taken:
        sum += 3u;
    }
    __asm__ __volatile__("{movl %%esp, %0|mov %0, esp}" : "=r"(esp1));
    check(66, sum, 1750u);
    check(67, (esp0 == esp1) ? 1u : 0u, 1u);
}

static void t_x87(void)
{
    double r;
    double ten = 10.0, twelve = 12.0, three = 3.0;

    r = 0.0;
    __asm__ __volatile__("{fsubl %2|fsub qword ptr %2}"
                         : "=t"(r) : "t"(ten), "m"(three));
    check(68, (u32)(int)(r * 100.0), (u32)(int)700);

    r = 0.0;
    __asm__ __volatile__("{fsubrl %2|fsubr qword ptr %2}"
                         : "=t"(r) : "t"(ten), "m"(three));
    check(69, (u32)(int)(r * 100.0), (u32)(int)-700);

    r = 0.0;
    __asm__ __volatile__("{fdivl %2|fdiv qword ptr %2}"
                         : "=t"(r) : "t"(twelve), "m"(three));
    check(70, (u32)(int)(r * 100.0), 400u);

    r = 0.0;
    __asm__ __volatile__("{fdivrl %2|fdivr qword ptr %2}"
                         : "=t"(r) : "t"(twelve), "m"(three));
    check(71, (u32)(int)(r * 100.0), 25u);

    r = 0.0;
    __asm__ __volatile__("{fsqrt|fsqrt}" : "=t"(r) : "t"(81.0));
    check(72, (u32)(int)(r + 0.5), 9u);
}

static void t_cross(void)
{
    check(73, (u32)top_asm_muladd(6, 7, 5), 147u);
    check(74, (u32)asm_att_add(1, 2, 3), 6u);
    check(75, (u32)asm_intel_add(2, 3, 4), 9u);
    check(76, (u32)asm_pp_fn(4), 13u);
}

#ifndef ASMDIFF_HOST
/* Clang always expands `%0` using its global -masm dialect, even when the
 * template switches syntax explicitly; MiniCC tracks the directives.  This
 * case is therefore a MiniCC-only live check (Part A still compares the raw
 * mixed-syntax object against Clang). */
static void t_syntax_switch(void)
{
    u32 r = 0;
    __asm__ __volatile__(".intel_syntax noprefix\n\t"
                         "mov eax, 5\n\t"
                         ".att_syntax prefix\n\t"
                         "addl $2, %0\n\t"
                         : "=a"(r) : : "cc");
    check(84, r, 7u);
}
#endif

#ifndef ASMDIFF_HOST
static void t_numeric_labels(void)
{
    u32 n = 10, s = 0;
    __asm__ __volatile__(".att_syntax prefix\n\t"
                         "1:\n\t"
                         "addl $1, %0\n\t"
                         "decl %1\n\t"
                         "jnz 1b\n\t"
                         ".att_syntax prefix"
                         : "+r"(s), "+r"(n));
    check(78, s, 10u);
    check(79, n, 0u);
}

static void t_syscall(void)
{
    u32 t0 = 0, t1 = 0, n = 0;
    char ch = 'X';

    __asm__ __volatile__("{int $0x80|int 0x80}"
                         : "=a"(t0) : "a"(6u) : "memory");
    __asm__ __volatile__("{int $0x80|int 0x80}"
                         : "=a"(t1) : "a"(6u) : "memory");
    check(80, (t1 >= t0) ? 1u : 0u, 1u);
    __asm__ __volatile__("{int $0x80|int 0x80}"
                         : "=a"(n) : "a"(4u), "b"(&ch), "c"(1u)
                         : "memory");
    check(81, n, 1u);
}
#endif

static void run_cases(void)
{
    t_alu();
    t_muldiv();
    t_shift();
    t_bit();
    t_cc();
    t_atomic();
    t_sib();
    t_named_mods();
    t_unique();
    t_constraints();
    check(77, t_clobber_state(), 288u);
    t_asm_goto();
    t_x87();
    t_cross();
#ifndef ASMDIFF_HOST
    t_syntax_switch();
    t_numeric_labels();
    t_syscall();
#endif
    os("DONE cases=");
    ou((u32)g_cases);
    os(" fails=");
    ou((u32)g_fails);
    oc('\n');
    oflush();
}

#ifdef ASMDIFF_HOST
void _start(void)
{
    run_cases();
    __asm__ __volatile__("{int $0x80|int 0x80}" : : "a"(1), "b"(0));
}
#else
int main(void)
{
    run_cases();
    return g_fails ? 1 : 0;
}
#endif
'''

ATT_S = r'''/* M19c standalone AT&T assembly translation unit (raw .s). */
.att_syntax prefix
.text
.globl asm_att_add
.type asm_att_add,@function
asm_att_add:
    pushl %ebp
    movl %esp, %ebp
    movl 8(%ebp), %eax
    addl 12(%ebp), %eax
    addl 16(%ebp), %eax
    popl %ebp
    ret
'''

INTEL_S = r'''/* M19c standalone Intel-syntax assembly translation unit (raw .s). */
.intel_syntax noprefix
.text
.globl asm_intel_add
.type asm_intel_add, @function
asm_intel_add:
    push ebp
    mov ebp, esp
    mov eax, dword ptr [ebp+8]
    add eax, dword ptr [ebp+12]
    add eax, dword ptr [ebp+16]
    pop ebp
    ret
'''

PP_S = r'''/* M19c preprocessed .S translation unit: #define + #ifdef. */
#define SCALE 3
#ifdef __i386__
#define TAG 1
#else
#define TAG 0
#endif

.att_syntax prefix
.text
.globl asm_pp_fn
.type asm_pp_fn,@function
asm_pp_fn:
    pushl %ebp
    movl %esp, %ebp
    movl 8(%ebp), %eax
    imull $SCALE, %eax, %eax
    addl $TAG, %eax
    popl %ebp
    ret
'''

GOLDEN = {
    1: 558065031, 2: 52774761, 3: 33818120, 4: 524246911, 5: 490428791,
    6: 558065032, 7: 52774760, 8: 3989547400, 9: 3989547399,
    10: 305419896, 11: 16, 12: 12288, 13: 33554432, 14: 0, 15: 14, 16: 2,
    17: 4294967282, 18: 4294967294, 19: 4294967275, 20: 2147483648,
    21: 134217728, 22: 4294967292, 23: 878082066, 24: 2014458966,
    25: 3, 26: 2147483649, 27: 878082202, 28: 4027724886, 29: 40,
    30: 1, 31: 2147483649, 32: 0, 33: 2147483648, 34: 8, 35: 16,
    36: 2018915346, 37: 1, 38: 1, 39: 1, 40: 90, 41: 9, 42: 572662306,
    43: 286331153, 44: 22136, 45: 4660, 46: 8, 47: 5, 48: 36,
    54: 4660, 55: 3, 56: 10, 57: 0, 58: 6, 59: 4667, 60: 9029, 61: 13398,
    62: 90, 63: 18, 64: 119, 65: 6, 83: 4, 77: 288, 66: 1750, 67: 1,
    68: 700, 69: 4294966596, 70: 400, 71: 25, 72: 9,
    73: 147, 74: 6, 75: 9, 76: 13, 78: 10, 79: 0, 80: 1, 81: 1,
    84: 7, 49: 305419896, 50: 171, 51: 43776, 52: 48879,
    53: 3735928559,
}

HOST_GOLDEN = {k: v for k, v in GOLDEN.items()
               if k not in (78, 79, 80, 81, 84)}


def parse_results(text: str):
    res = {}
    for m in re.finditer(r"(?m)^R(\d+)=(\d+)$", text):
        res[int(m.group(1))] = int(m.group(2))
    fails = [int(m.group(1)) for m in re.finditer(r"(?m)^F(\d+)=", text)]
    done = re.search(r"(?m)^DONE cases=(\d+) fails=(\d+)", text)
    return res, fails, (int(done.group(1)), int(done.group(2))) if done else None


def verify_results(label: str, text: str, golden: dict[int, int]) -> int:
    res, fails, done = parse_results(text)
    bad = 0
    if done is None:
        print(f"[m19c-B] FAIL: {label} produced no DONE line")
        return 1
    cases, nfail = done
    if nfail != 0 or fails:
        print(f"[m19c-B] FAIL: {label} reported failures {fails[:8]}")
        bad += 1
    for cid, want in golden.items():
        if cid not in res:
            print(f"[m19c-B] FAIL: {label} missing result R{cid}")
            bad += 1
        elif res[cid] != want:
            print(f"[m19c-B] FAIL: {label} R{cid}={res[cid]}, want {want}")
            bad += 1
    extra = set(res) - set(golden)
    if extra:
        print(f"[m19c-B] FAIL: {label} unexpected ids {sorted(extra)[:8]}")
        bad += 1
    if cases != len(golden):
        print(f"[m19c-B] FAIL: {label} cases={cases}, want {len(golden)}")
        bad += 1
    if not bad:
        print(f"[m19c-B] PASS: {label}: {cases} cases, golden match")
    return bad


def wsl_available() -> bool:
    try:
        r = subprocess.run(["wsl.exe", "-e", "true"], capture_output=True,
                           timeout=20)
        return r.returncode == 0
    except Exception:
        return False


def run_host_corpus(td: Path, opts: list[str]) -> int:
    if not shutil.which("wsl.exe") and not Path(r"C:\Windows\System32\wsl.exe").exists():
        print("[m19c-B] host Clang cross-check skipped (no WSL)")
        return 0
    if not wsl_available():
        print("[m19c-B] host Clang cross-check skipped (WSL unavailable)")
        return 0
    bad = 0
    for opt in opts:
        for dialect in ("att", "intel"):
            name = f"host_{opt}_{dialect}.elf"
            out = td / name
            r = run([CLANG, "--target=i386-unknown-linux-gnu", "-m32",
                     "-nostdlib", "-static", "-fno-pic", "-fuse-ld=lld",
                     "-DASMDIFF_HOST", opt, f"-masm={dialect}",
                     "-Wl,-e,_start", str(td / "main.c"),
                     str(td / "att.s"), str(td / "intel.s"),
                     str(td / "pp.S"), "-o", str(out)], timeout=180)
            if r.returncode != 0:
                print(f"[m19c-B] FAIL: host Clang {opt} {dialect}\n"
                      f"{r.stdout}{r.stderr}")
                bad += 1
                continue
            try:
                wr = run(["wsl.exe", "-e", "wslpath", "-a", str(out)],
                         timeout=30)
                wpath = wr.stdout.strip().splitlines()[-1]
                target = f"/tmp/m19c_{opt}_{dialect}_{os.getpid()}"
                sh = (f"cp '{wpath}' '{target}' && chmod +x '{target}' && "
                      f"'{target}'")
                rr = subprocess.run(["wsl.exe", "-e", "sh", "-c", sh],
                                    capture_output=True, text=True,
                                    errors="replace", timeout=120)
            except Exception as exc:
                print(f"[m19c-B] host cross-check skipped: {exc}")
                return bad
            if rr.returncode != 0:
                print(f"[m19c-B] host run {opt} {dialect} failed: "
                      f"{rr.stderr[-500:]}")
                bad += 1
                continue
            bad += verify_results(f"host-clang {opt} {dialect}",
                                  rr.stdout, HOST_GOLDEN)
    return bad


def ensure_host_compiler() -> None:
    if HOST_EXE.exists():
        return
    print("[m19c] building minicc_host.exe")
    r = run([sys.executable, str(MINICC_DIR / "build_minicc.py"), "--host"],
            timeout=900)
    if r.returncode != 0:
        raise SystemExit(r.stdout + r.stderr)


def ensure_cc_bin() -> None:
    need = not CC_BIN.exists()
    if not need:
        built = CC_BIN.stat().st_mtime
        for path in list(SRC_DIR.glob("*.c")) + list(SRC_DIR.glob("*.h")):
            if path.stat().st_mtime > built:
                need = True
                break
    if need:
        print("[m19c] rebuilding in-guest CC.BIN")
        r = run([sys.executable, str(MINICC_DIR / "build_minicc.py"), "--cc"],
                timeout=1200)
        if r.returncode != 0:
            raise SystemExit(r.stdout + r.stderr)
    if not CC_BIN.exists():
        raise SystemExit("missing c/minicc/build/cc.bin")


def prepare_corpus(td: Path):
    files = []
    for text, disk, stored in ((MAIN_C, "main.c", "MAIN.C"),
                               (ATT_S, "att.s", "ATT.S"),
                               (INTEL_S, "intel.s", "INTEL.S"),
                               (PP_S, "PP.S", "PP.S")):
        p = td / disk
        p.write_text(text, encoding="ascii")
        files.append((stored, p))
    return files


def run_guest_corpus(td: Path, opts: list[str], keep: bool) -> int:
    sys.path.insert(0, str(TESTS))
    sys.path.insert(0, str(ROOT / "c"))
    import minicc_test as mt  # noqa: E402

    if not Path(QEMU).exists():
        print(f"[m19c-B] guest run skipped (no QEMU at {QEMU})")
        return 0
    if not IMAGE.exists() or IMAGE.stat().st_size != FLOPPY_SIZE:
        raise SystemExit("MiniOS-C.img missing or wrong size")

    files = prepare_corpus(td)
    files.append(("CC.BIN", CC_BIN))

    img = mt.inject(IMAGE, files, td)
    log = td / "guest.log"
    variants = []
    for opt in opts:
        variants.append((opt, "", f"A{opt[-1]}.BIN"))
        variants.append((opt, "-masm=intel ", f"I{opt[-1]}.BIN"))

    bad = 0
    try:
        with mt.GuestSession(img, log, readonly=True) as s:
            for opt, dialect, out in variants:
                cmd = f"cc {opt} {dialect}main.c att.s intel.s PP.S -o {out}"
                print(f"[m19c-B] guest: {cmd}")
                off = mt.log_size(s.log)
                s.hmp.type(cmd + "\n")
                try:
                    mt.wait_serial(s.log, f"[minicc] OK {out}".encode(),
                                   off, 300)
                except AssertionError:
                    tail = mt.log_bytes(s.log)[off:].decode("ascii", "replace")
                    print("[m19c-B] FAIL: guest compile\n" + tail[-3000:])
                    bad += 1
                    continue
                time.sleep(0.4)
                off = mt.log_size(s.log)
                s.hmp.type(f"exec {out}\n")
                try:
                    mt.wait_serial(s.log, b"DONE cases=", off, 180)
                except AssertionError:
                    tail = mt.log_bytes(s.log)[off:].decode("ascii", "replace")
                    print("[m19c-B] FAIL: guest exec\n" + tail[-3000:])
                    bad += 1
                    continue
                time.sleep(0.4)
                text = mt.log_bytes(s.log)[off:].decode("ascii", "replace")
                bad += verify_results(f"minios {opt} "
                                      f"{'intel' if dialect else 'att'}",
                                      text, GOLDEN)
    finally:
        if keep:
            print(f"[m19c-B] kept guest image/log in {td}")
        else:
            shutil.rmtree(td, ignore_errors=True)
    return bad


def part_b(td: Path, opts: list[str], keep: bool,
           no_host: bool, no_guest: bool = False) -> int:
    print("[m19c-B] live runtime differential oracle")
    ensure_host_compiler()
    ensure_cc_bin()
    prepare_corpus(td)
    bad = 0
    if not no_host:
        bad += run_host_corpus(td, opts)
    if not no_guest:
        bad += run_guest_corpus(td, opts, keep)
    if bad:
        print(f"[m19c-B] FAIL ({bad} problem(s))")
        return 1
    print(f"[m19c-B] PASS: {len(GOLDEN)} golden cases at "
          f"{'/'.join(opts)} x att/intel, MiniOS QEMU + host Clang")
    return 0


def _opt_argv(argv):
    out = []
    i = 0
    while i < len(argv):
        if argv[i] in ("--opt", "--clang", "--objdump") and i + 1 < len(argv):
            out.append(argv[i] + "=" + argv[i + 1])
            i += 2
            continue
        out.append(argv[i])
        i += 1
    return out


def main() -> int:
    global CLANG, OBJDUMP, OBJCOPY, HOST_EXE
    ap = argparse.ArgumentParser(description="M19c assembly differential test")
    ap.add_argument("--opt", default="both",
                    help="-O0, -O1 or both (default: both)")
    ap.add_argument("--part", choices=["a", "b", "all"], default="all")
    ap.add_argument("--no-host", action="store_true",
                    help="skip the host Clang -m32/WSL cross-check")
    ap.add_argument("--no-guest", action="store_true",
                    help="skip the live MiniOS QEMU run")
    ap.add_argument("--keep", action="store_true",
                    help="keep the private guest image/log directory")
    ap.add_argument("--minicc", default=str(HOST_EXE))
    ap.add_argument("--clang", default=CLANG)
    ap.add_argument("--objdump", default=OBJDUMP)
    args = ap.parse_args(_opt_argv(sys.argv[1:]))
    CLANG = args.clang
    OBJDUMP = args.objdump
    OBJCOPY = str(Path(args.objdump).with_name("objcopy.exe"))
    if not Path(OBJCOPY).exists():
        OBJCOPY = shutil.which("objcopy") or OBJCOPY
    if str(args.minicc) != str(HOST_EXE):
        HOST_EXE = Path(args.minicc)  # noqa: F811

    if args.opt == "both":
        opts = ["-O0", "-O1"]
    elif args.opt in ("-O0", "-O1"):
        opts = [args.opt]
    else:
        raise SystemExit("--opt must be -O0, -O1 or both")

    t0 = time.time()
    td = Path(tempfile.mkdtemp(prefix="m19c-"))
    try:
        rc = 0
        if args.part in ("a", "all"):
            rc |= part_a(td)
        if args.part in ("b", "all"):
            rc |= part_b(td, opts, args.keep, args.no_host, args.no_guest)
    finally:
        if args.keep:
            print(f"[m19c] kept artifacts in {td}")
        else:
            shutil.rmtree(td, ignore_errors=True)
    dt = time.time() - t0
    if rc == 0:
        print(f"[m19c] ALL PASS ({dt:.1f}s)")
    else:
        print(f"[m19c] FAILED ({dt:.1f}s)")
    return rc


if __name__ == "__main__":
    raise SystemExit(main())
