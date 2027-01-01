# MiniOS 2.0 Agent Working Rules

This repository builds **MiniOS 2.0** (`MiniOS-C.img`), a 32-bit x86 protected-mode hobby OS targeting a single **1.44 MB floppy disk**.

## Hard Invariants (NEVER Violate)
1. `MiniOS-C.img` must be **exactly `1,474,560` bytes** (2,880 sectors × 512 bytes).
2. `c/build/kernel.bin` must stay **≤ `262,144` bytes** (512 sectors) and `__bss_end < 0x400000`.
3. **100% MIT / permissive licensing**: Do not copy GPL/LGPL code into this repository.
4. **Do not revert or discard unrelated local changes** in `c/kernel.c` or `c/tests/` (memory A-phase hardening may have uncommitted edits in the working tree).
5. Preserve `MPY.BIN` and all existing MiniOS commands and smoke tests.

## Toolchain & Commands (Windows)
- NASM: `tools/nasm-2.16.03/nasm.exe`
- LLVM/Clang/LLD/Objcopy/Objdump: `C:/msys64/ucrt64/bin/` (also on PATH if configured)
- QEMU: `C:/msys64/ucrt64/bin/qemu-system-i386.exe`
- Full OS build: `python c/build_c.py`
- Smoke + regression test: `python tools/smoke_test.py`
- 86Box hardware test (Windows, optional): `python -u c/tests/run_86box.py --profile modern` (or `legacy`; see `docs/86box-testing.zh-CN.md` before touching 86Box)

## Key Architecture Facts
- Ring 3 `UMP1` executables load at virtual base `0x00400000` (image+bss window up to 20 MB, `0x400000..0x1800000`), stack at `0x1900000..0x1940000` (256 KB), heap at `0x1A00000` (1 MB pre-mapped, growable to 128 MB via `SYS_BRK` syscall 20). The loader stages only the on-disk image in physical `0x400000..0x800000` (direct map `0xF0000000`); `.bss` is allocated as zero pages directly in the target page table.
- `UMP1` 24-byte header: `magic="UMP1"`, `entry_offset`, `image_size`, `bss_size`, `heap_size`, `ro_size`. Setting `ro_size = 0` forces private pages so executables never collide with `MPY.BIN`'s `shared_ro`.
- Syscalls use `int 0x80` (`EAX`=num, `EBX`/`ECX`/`EDX`=args 1..3, return in `EAX`); see `c/mpy_port/syscall.h`.
- FPU state is saved/restored per task via `fsave`/`frstor`; user entry `_start` must run `fninit` + `fldcw 0x027F`.
- MiniFS is read-only (LBA `584..2559`), RAMFS is writable in-memory, SaveFS MSV3 (LBA `2560..2819`) atomically snapshots up to 16 RAMFS files / 129 sectors (64.5 KB).
- Filenames are flat, uppercase ASCII, max 15 characters (`char name[16]`), no directories.
- Test fixtures and test data must NOT be packed into the shipped MiniFS. Put them on a separate FAT32 test disk (`D:`) built with `c/tests/test_disk.py`; boot the production `MiniOS-C.img` read-only with `extra_drives`. `c/build_c.py`'s `TEST_ONLY_MINIFS` guard rejects known test assets. Legacy low-level kernel/audio probe tests still use `sdk_mex_test.inject()` on disposable floppy copies only; never modify production image.

## MiniCC Blueprint & Standalone Mirror
- For all MiniCC work, read `docs/minicc-execution-plan.zh-CN.md` first and strictly follow the milestone boundaries, file layout, and acceptance checks defined there.
- **Standalone MiniCC mirror**: `E:/VibeCoding/minicc-ai-toy` (`origin`: `https://github.com/henryborner/minicc-ai-toy.git`, branch `main`). Whenever `c/minicc/` changes are pushed here, also sync `src/`, `rt/`, and `test_frontend.c` to `minicc-ai-toy` (merge `build_minicc.py` changes carefully — **never overwrite** its standalone root paths), verify with `python build_minicc.py --rt-only --test-frontend --host --cc` (setting `NASM=E:/VibeCoding/ostest/tools/nasm-2.16.03/nasm.exe` if needed), then commit and push `main`.
- **Local-only notes**: If an untracked `AGENTS.local.md` exists in the repo root, read it when working on local/remote test infrastructure (e.g., continuous fuzzing servers). Never commit or push `AGENTS.local.md`.

## Context & Quota Discipline (OpenCode / Large Files)
- Never read entire >1,000-line files (`c/kernel.c`, `c/gui.c`, `c/minicc/src/*.c`) or generated files (`c/minicc/gen/rt_embed.h`). Use `docs/CODE_MAP.md` or `python tools/codemap.py find <sym>` to locate exact lines, then read <=200-line slices.
- For delegated OpenCode Go (`surgical` agent) edits: keep sessions short (1 micro-task per session), allow at most 2 local compile-error retries, and stop immediately to report (never chase) cross-file or out-of-scope bugs.

