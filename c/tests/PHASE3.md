# MiniCC assignment refactor - Phase 3 (in progress)

Commits: `7111da7` (volatile RMW), `08a99e2` (discarded assignments through
the unified entry), `0bc9835` (32-bit scalar simple/trunc through CgLvRef),
`e7c7817` (byte/short/`_Bool` direct-local parity), `f5833bc` (32-bit
bit-field simple/compound through CgLvRef), `0b7d406` (64-bit bit-field
simple/compound through CgLvRef), `ead74d1` (32-bit bit-field FP RHS),
`5602b5c` (complex bit-field RHS), `0e3b69f` (64-bit bit-field FP RHS).

## Landed

- `cg_direct_rmw` no longer suppresses `x += 0` / `x ^= 0` for `volatile`
  objects: the RMW is always emitted.  This restores the C11 6.7.3p7 access.
  `T_ASSIGN` now checks `volatile int v = 5; v += 0; v ^= 0;` at `-O0` and
  `-O1`, and both QEMU runs pass.
- `cg_gen_discard` no longer calls `cg_direct_rmw` as a separate ND_ASSIGN
  entry; assignment statements go through `cg_gen_assign_unified`.  The
  direct-local RMW optimization remains inside `cg_gen_assign`.
- `0bc9835`: 32-bit scalar `int`/enum simple and non-div/non-shift compound
  assignments use `cg_gen_scalar_ref` (`CgLvRef`), with single evaluation and
  the standard result location.  `char`/`short`/`_Bool` still use the legacy
  byte/word direct-local forms so the M18 `-O1` shape checks stay green;
  `e7c7817` adds that parity guard.
- `f5833bc`: 32-bit-common bit-field simple and non-div compound assignments
  use `cg_gen_bf_binop_ref`; 64-bit-common/FP/complex/shift bit-fields stay on
  `i64_gen_bf_assign`/`cg_gen_bf_assign32` until the next slice.
- `0b7d406`: 64-bit-common bit-field simple and non-div compound assignments
  use `cg_gen_bf_i64_binop_ref` (`i64_binop_stack`) through `CgLvRef`; FP,
  complex, wide-RHS and shift bit-fields remain on the legacy path.
- `ead74d1`: 32-bit bit-field FP RHS (`= += -= *= /=`) uses
  `cg_gen_bf_fp_ref`; the old `cg_gen_bf_fp_assign32` helper is deleted.
- `5602b5c`: complex bit-field assignments use `CgLvRef`; the old
  push/pop `cg_cx_gen_bf_assign` body is gone.
- `0e3b69f`: 64-bit bit-field FP RHS uses `cg_gen_bf_i64_fp_ref`; the
  duplicate FP block in `i64_gen_bf_assign` is deleted.
- CC.BIN: 518,256 B (limit 520,192).

## Gates

- 971-case matrix QEMU: PASS.
- `T_ASSIGN` QEMU `-O0` and `-O1`: PASS.
- `minicc_test.py --host-only` (30 guests): PASS.

## Remaining Phase 3

- 32/64-bit bit-field shift assignments through `CgLvRef`.
- `char`/`short`/`_Bool` scalar simple/trunc (non-direct-local) and
  pointer/VLA edge cases.
- FP LHS simple/compound remaining on `cg_fp_gen_assign` until Phase 4.
