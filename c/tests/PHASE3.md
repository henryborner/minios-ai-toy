# MiniCC assignment refactor - Phase 3 (in progress)

Commits: `7111da7` (volatile RMW), `08a99e2` (discarded assignments through
the unified entry).

## Landed

- `cg_direct_rmw` no longer suppresses `x += 0` / `x ^= 0` for `volatile`
  objects: the RMW is always emitted.  This restores the C11 6.7.3p7 access.
  `T_ASSIGN` now checks `volatile int v = 5; v += 0; v ^= 0;` at `-O0` and
  `-O1`, and both QEMU runs pass.
- `cg_gen_discard` no longer calls `cg_direct_rmw` as a separate ND_ASSIGN
  entry; assignment statements go through `cg_gen_assign_unified`.  The
  direct-local RMW optimization remains inside `cg_gen_assign`.
- CC.BIN: 517,472 B (limit 520,192).

## Gates

- 971-case matrix QEMU: PASS.
- `T_ASSIGN` QEMU `-O0` and `-O1`: PASS.
- `minicc_test.py --host-only` (30 guests): PASS.

## Remaining Phase 3

- Scalar/bit-field simple and non-div compound assignments through
  `CgLvRef`; then delete the corresponding legacy branches in
  `cg_gen_assign`/`cg_gen_bf_assign32`/`i64_gen_assign`.
- Bit-field FP/complex paths through `CgLvRef`.
- `_Bool`/enum/pointer/VLA edge cases and `cg_direct_local` fast-path parity.
