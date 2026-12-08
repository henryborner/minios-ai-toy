# MiniCC assignment refactor: known xfails (Phase 0)

These are **known wrong or unsupported behaviors in the current compiler**.
They are deliberately excluded from `symm_matrix.golden` and from `T_ASSIGN.C`
until the phase that fixes them.  They are not "expected failures" in the
`expected_fail_test.py` sense (that gate only contains combinations that
already fail to compile).

Rule: an xfail entry must have an ID, a detection method, and the phase that
will turn it into either a passing case or an `expected_fail` diagnostic.
An XPASS (the case starts behaving correctly) means remove/move the entry in
the same commit; do not silently leave a stale xfail.

| ID | Pattern | Current behavior | Detection | Target |
|---|---|---|---|---|
| XF-ASSIGN-001 | Any bit-field whose **declared type** is `_BitInt(N>64)`, any `bit_width` | parser accepts; read path treats the unit as a 16-byte wide object and ignores `bit_offset`/`bit_width`; write path stores the whole wide object | compile-only negative / parser diagnostic test | Phase 2: parser rejects |
| XF-ASSIGN-002 | `_Atomic _Complex z; z = w;`, `_Atomic _BitInt(65) w; w = x;` | compiles; only 4 bytes of the object are written (or the real part is integerized) | expected-fail after Phase 5 | Phase 5: reject |
| XF-ASSIGN-003 | `_Atomic float/double a; a += x;` (and complex/wide compound) | compiles; atomic RMW does integer `add` on the FP bit pattern | expected-fail after Phase 5 | Phase 5: reject |
| XF-ASSIGN-004 | `volatile int v; v += 0;` / `v ^= 0;` at `-O1` | `cg_direct_rmw` emits no access at all | host-side asm assertion that the RMW exists; not a value golden | Phase 3: volatile guard |
| XF-ASSIGN-005 | 32-bit bit-field `/=` or `%=` with `long long`/`_BitInt(33..64)` RHS | 32-bit `idiv` only; EDX/RHS high half ignored | matrix case with `long long` RHS; expected-fail/FIX | Phase 2: common-type divmod |
| XF-ASSIGN-006 | `w = setjmp(env)` / `z = setjmp(env)` where `w` is wide `_BitInt` or `z` is `_Complex` | address is pushed on the stack; `longjmp` can turn the store into a wild write | single-case QEMU with timeout, compile-only otherwise | Phase 2: assign_off for all assignments |
| XF-ASSIGN-007 | packed bit-field unit 3/5/6/7 with FP/complex RHS | the new FP/complex helpers now extend EDX; any remaining sibling path must be checked by the matrix | matrix `packed` cases; no golden substitution | Phase 2/3: store contract |
| XF-ASSIGN-008 | `_Atomic` width >8 / aggregate | no atomic path; may silently become a non-atomic copy | compile-only negative | Phase 5: reject |
| XF-BOOTSTRAP-001 | `bootstrap_stage2_test.py` / `bootstrap_stage3_test.py` | stage-2 compiler raw image is ~1,006 KB, over the 944 KiB code window; pre-existing since the 13th `c/minicc/src/*.c` file was added | `python c/tests/bootstrap_stage2_test.py` reports image+bss > 944 KiB; expected-fail until the size-reduction task lands | separate compiler-size task (not assignment refactor) |

Notes:

- `T_ASSIGN.C` must not contain any XF-ASSIGN case; it is the positive baseline.
- `symm_matrix.py` must not generate XF-ASSIGN-001/002/003/005 unless the case
  is marked xfail in the runner; the initial golden contains only supported
  cases.
- XF-ASSIGN-004 is not detectable by value comparison; use the instruction
  check described above, and do not put it in a normal XPASS gate.
