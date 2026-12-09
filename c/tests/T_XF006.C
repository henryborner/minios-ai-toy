/* XF-ASSIGN-006 regression: simple `=` from setjmp() to a wide _BitInt or a
 * _Complex lvalue must survive the longjmp return path.  The destination
 * address used to be pushed on the stack across the setjmp() call; the saved
 * ESP sits one slot above it, so the longjmp arguments overwrote it and the
 * resumed store wrote through a stale pointer.  The fix keeps the destination
 * in the parser-allocated frame slot (assign_off).
 *
 * Compiled by c/tests/minicc_test.py and run inside MiniOS; keep it UB-free.
 */
#include <setjmp.h>
#include <stdint.h>
#include <complex.h>
#include <minios.h>

static _BitInt(70) w;
static double _Complex z;
static jmp_buf env;
static int ok = 1;

static void say(const char *s, int n) { minios_serial_write(s, (unsigned int)n); }

static void ck(int cond) { if (!cond) ok = 0; }

int main(void)
{
    volatile int r;

    /* T1: plain wide assignment (no setjmp) still works. */
    w = (_BitInt(70))1234567890123LL;
    ck((long long)w == 1234567890123LL);

    /* T2: scalar setjmp/longjmp control (known-good path). */
    r = setjmp(env);
    if (r == 0)
        longjmp(env, 7);
    ck(r == 7);

    /* T3: wide _BitInt = setjmp(), normal and longjmp returns. */
    w = 123;
    w = setjmp(env);
    ck((long long)w == 0);
    w = 0;
    w = setjmp(env);
    if ((long long)w == 0)
        longjmp(env, 7);
    ck((long long)w == 7);

    /* T4: double _Complex = setjmp(), normal and longjmp returns. */
    z = 1.0;
    z = setjmp(env);
    ck(creal(z) == 0.0 && cimag(z) == 0.0);
    z = 0.0;
    z = setjmp(env);
    if (creal(z) == 0.0 && cimag(z) == 0.0)
        longjmp(env, 7);
    ck((long long)creal(z) == 7 && cimag(z) == 0.0);

    say(ok ? "XF006:PASS\n" : "XF006:FAIL\n", 11);
    return ok ? 0 : 1;
}
