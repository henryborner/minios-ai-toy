# MiniCC assignment refactor v3 - Phase A+B

Commit: `44d8274` (`minicc: widen scalar lvalue core to 1/2-byte objects`).

## Landed

- `cg_gen_assign_unified`'s scalar route now accepts `lt->size == 1/2/4`
  (was `== 4`), so non-direct-local `char`/`short`/`_Bool` simple and
  compound assignments use `CgLvRef` + `cg_gen_i32_binop_lv`.
- direct-local `char`/`short` still goes through `cg_direct_local` /
  `cg_gen_assign`, preserving the -O1 byte/word store shapes.
- `test_frontend.c` M18:
  - removed the global `p_byte_load_ecx` assertion (it would be satisfied by
    `ld()` anyway and become tautological);
  - added `test_m18_addc_byte_load`: a separate CcState containing only
    `void addc(char *p, int n) { *p += n; }`, asserting EAX-base
    `0F BE 00` and absence of ECX-base `0F BE 01`.
- `T_ASSIGN.C`:
  - non-direct-local `unsigned char *q` store canary (neighbors unchanged);
  - non-direct-local `char *cp` compound `+= 1` canary.
- The other M18 store-width assertions remain, since they cover the
  direct-local fast path that is intentionally preserved.

## Gates

- `--test-frontend`: 1614 checks PASS (now 1616 with the isolated M18 test).
- `T_ASSIGN` QEMU `-O0` and `-O1`: PASS.
- 971-case matrix QEMU: PASS.
- 971-case matrix host `-O0/-O1` + GCC16 oracle (server): PASS.
- `minicc_test.py --host-only`: PASS.
- stage2 self-hosting: PASS.
- `build_c.py`: image 1,474,560 B; kernel 174,712 B.
- `smoke_test.py`: PASS.

CC.BIN: **518,320 B** (limit 520,192; 1,872 B headroom).

## Next

Phase C: pointer/VLA core.  Per v3:
- OP_ASSIGN pointer does not enter the core;
- `+=`/`-=` first try `cg_direct_rmw`;
- old pointer value saved across RHS;
- RHS wide/i64 explicit conversions;
- VLA `lt->base->vla_size_off`;
- `base->size == 0` -> stride 1.
