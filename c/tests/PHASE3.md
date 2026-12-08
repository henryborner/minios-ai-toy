# MiniCC assignment refactor - Phase 3 (in progress)

Commits: `7111da7` (volatile RMW), `08a99e2` (discarded assignments through
the unified entry), `0bc9835` (32-bit scalar simple/trunc through CgLvRef),
`e7c7817` (byte/short/`_Bool` direct-local parity).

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
- CC.BIN: 517,984 B (limit 520,192).

## Gates

- 971-case matrix QEMU: PASS.
- `T_ASSIGN` QEMU `-O0` and `-O1`: PASS.
- `minicc_test.py --host-only` (30 guests): PASS.

## Remaining Phase 3

- Bit-field simple / non-div compound assignments through `CgLvRef`; then
  delete the corresponding legacy branches in `cg_gen_bf_assign32` and
  `i64_gen_bf_assign`.
- Bit-field FP/complex paths through `CgLvRef`.
- `char`/`short`/`_Bool` and pointer/VLA edge cases; direct-local fast-path
  parity for the new scalar core.
- FP LHS simple/compound remaining on `cg_fp_gen_assign` until Phase 4.
