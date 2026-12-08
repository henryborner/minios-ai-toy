# MiniCC assignment refactor - Phase 2 complete

Commits: `9475e3a` (2-A slots), `907647f` (2-B1 lvalue refs + 32-bit
divmod), `3fd07ec` (2-B2 64-bit divmod + dead-code slimming), `0814a67`
(2-B3 32/64-bit bit-field divmod), `346f9c3` (2-C wide-common divmod and
deletion of the old push/pop helpers), `40b5829` (i64 divmod stack balance
fix + loop regressions).

## Landed

- Every assignment gets an EBP-relative `assign_off`.
- `CgLvRef`/`cg_lv_ref_init`/`cg_lv_addr`/`cg_lv_load_int`/`cg_lv_store_int`:
  the destination address is evaluated once; scalar and bit-field load/store
  go through the abstraction.
- 32-bit scalar `/=` and `%=` use `cg_gen_i32_divmod_lv`.
- 64-bit common `/=` and `%=` (long long, 8-byte enum, `_BitInt(33..64)`,
  and narrow LHS + 64-bit RHS) use `cg_gen_i64_divmod_lv`.
- Wide-common narrow/bit-field `/=` and `%=` use `cg_gen_wide_divmod_ref`
  with `__bi_divmod`; the old `cg_bi_gen_narrow_assign` and
  `cg_bi_gen_bf_narrow_assign` push/pop helpers are deleted.
- 32/64-bit bit-field `/=` and `%=` use the same cores; this fixes
  `b /= -1LL` high-half truncation and the `b /= (1LL<<32)` SIGFPE path.
- Removed the dead scalar i64 divmod branch, the divmod-only normalization
  block, and the old wide helper call sites.
- `40b5829`: `cg_gen_i64_divmod_lv` pushed 24 B but only released 16 B after
  `__divdi3`; a 100,000-iteration loop would exhaust the guest stack. Fixed
  to 24 B and added loop, negative-divmod and packed signed-bit-field tests.

## Results

| Gate | Result |
|---|---|
| 971-case matrix host `-O0/-O1` + GCC16 oracle | PASS |
| 971-case matrix QEMU | PASS |
| `minicc_test.py --host-only` (30 guests) | PASS |
| `T_ASSIGN` | PASS |
| `bootstrap_stage2_test.py` | PASS |
| `kernel_minicc_test.py` | `MINICC M17c PASS` |
| `c/build_c.py` | image 1,474,560 B; kernel 170,000 B |
| `tools/smoke_test.py` | PASS |

CC.BIN: **517,552 B** (limit 520,192; hard limit 524,288). This is below the
Phase 1 baseline 517,696 despite adding the new cores.

## Next

Phase 3: scalar/bit-field simple/trunc/FP, volatile guard in `cg_direct_rmw`,
`cg_gen_discard` direct-rmw bypass, `_Bool`/enum/pointer/VLA edge cases.
