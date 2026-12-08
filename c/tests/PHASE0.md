# MiniCC assignment refactor - Phase 0 baseline

Commit at freeze: `9407508` (plus the Phase 0 test commits listed below).
This file records what was actually run, not what was planned.

## Gates that pass

| Gate | Command | Result |
|---|---|---|
| Symmetry matrix (host, GCC16 oracle) | `python c/tests/symm_matrix.py --host --oracle <gcc-16> --opt -O0 --opt -O1` | 971 cases, 0 diff, O0/O1 PASS |
| Symmetry matrix (QEMU/UMP1) | `python c/tests/symm_matrix.py --qemu` | 971 cases, `MATRIX-COUNT 971`, PASS |
| Assignment regression (guest) | `python c/tests/minicc_test.py --host-only` | `T_ASSIGN.BIN: ASSIGN:PASS`; full corpus PASS |
| Assignment regression (host UBSan) | `gcc -x c -std=c23 -DMINICC_HOST_TEST -fsanitize=undefined ... T_ASSIGN.C` | `ASSIGN:PASS`, UBSan clean |
| Expected-fail gate | `python c/tests/expected_fail_test.py` | 8/8 rejected with expected diagnostics |
| MiniCC-built kernel | `python c/tests/kernel_minicc_test.py` | `MINICC M17c PASS` |
| Stage-2 self-hosting | `python c/tests/bootstrap_stage2_test.py` | `STAGE-2 PASS` (3.5 MiB window, `-O1`) |
| Inline-ASM differential | `python c/tests/asm_diff_test.py --part all --no-guest` | `ALL PASS` |
| Full kernel build | `python c/build_c.py` | image 1,474,560 B; kernel 168,304 B |
| Smoke | `python tools/smoke_test.py` | `SMOKE PASS` |

## Known pre-existing xfails

`XF-BOOTSTRAP-002`: stage-3 fixed-point bootstrap prepares ~1.27 MB of
sources/headers/`CC2.UMPZ` and exceeds the 1,011,712-byte MiniFS.  Stage-2 now
passes with the 3.5 MiB UMP1 window (`0x400000..0x780000`) and `-O1`; only the
stage-3 fixed point remains blocked by MiniFS capacity, not by the assignment
refactor.  Track it as a separate MiniFS/minification task.

The earlier `XF-BOOTSTRAP-001` (stage-2 image over 944 KiB) is resolved by the
3.5 MiB window; `bootstrap_stage2_test.py` is green.

## Size baseline

| Artifact | Size | Limit |
|---|---:|---:|
| `MiniOS-C.img` | 1,474,560 | 1,474,560 |
| `c/build/kernel.bin` | 168,304 | 262,144 |
| `c/build/cc.bin` (CC.BIN) | 517,232 | 524,288 |
| `c/minicc/build/rt_blob.bin` | 55,952 | 65,536 |

All commits of the assignment refactor must keep `CC.BIN <= 520,192`.

## Phase 0 exit

The test assets are in place and the positive baseline is frozen.  The only
non-green item is the pre-existing `XF-BOOTSTRAP-001`, explicitly recorded.
Phase 1 may start (facade dispatch, no `CgLvRef`, output-identical).
