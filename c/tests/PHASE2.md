# MiniCC assignment refactor - Phase 2 (in progress)

Commits: `9475e3a` (2-A slots), `907647f` (2-B1 lvalue refs + 32-bit
divmod), `3fd07ec` (2-B2 64-bit divmod + dead-code slimming), `0814a67`
(2-B3 32/64-bit bit-field divmod).

## Landed

- `parser.c`: every assignment gets an EBP-relative `assign_off`.
- `CgLvRef`/`cg_lv_ref_init`/`cg_lv_addr`/`cg_lv_load_int`/`cg_lv_store_int`:
  the destination address is evaluated once; scalar and 32/64-bit bit-field
  load/store go through the abstraction.
- 32-bit scalar `/=` and `%=` use `cg_gen_i32_divmod_lv`.
- 64-bit common `/=` and `%=` (long long, 8-byte enum, `_BitInt(33..64)`,
  and narrow LHS + 64-bit RHS) use `cg_gen_i64_divmod_lv`.
- 32/64-bit bit-field `/=` and `%=` use the same cores; this fixes
  `unsigned int b:5; b /= -1LL` style high-half truncation and the
  `b /= (1LL<<32)` SIGFPE path.
- Removed the now-dead scalar i64 divmod branch and divmod-only normalization
  block from `cg_gen_assign`; removed unused FP/wide CgLvRef helpers.
- CC.BIN: 518,544 B (peak during the slice was 519,488); limit 520,192.

## Gates passed

- 971-case matrix host `-O0/-O1` + GCC16 oracle: PASS.
- 971-case matrix QEMU: PASS.
- `minicc_test.py --host-only` (30 guests): PASS.
- `T_ASSIGN`: PASS (new 64-bit divmod-expression, narrow+i64, 32-bit
  bit-field + `1LL<<32` cases).
- `kernel_minicc_test.py`: `MINICC M17c PASS`.
- `c/build_c.py`: image 1,474,560 B; `tools/smoke_test.py`: PASS.

## Remaining Phase 2 work

- Wide-common `/=`/`%=` for narrow LHS (`cg_bi_gen_narrow_assign`) and
  bit-fields (`cg_bi_gen_bf_narrow_assign`): move to a `CgLvRef`-based wide
  divmod core and delete the old push/pop helpers.
- Delete the remaining scalar/bitfield divmod special cases in
  `cg_gen_bf_assign32`/`i64_gen_bf_assign` once wide-common is migrated.
- After that, Phase 3: scalar/bitfield simple/trunc/FP, volatile guard,
  `cg_gen_discard` bypass.
