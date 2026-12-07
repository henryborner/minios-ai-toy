/* MiniCC complex overflow regression (ISO C23 <complex.h>).
 *
 * Once |x| >= 1420, sinh(x)/cosh(x) overflow to +-Inf.  A mathematically zero
 * component must stay +-0 instead of becoming Inf * 0 = NaN.
 * Compiled and executed inside MiniOS by c/tests/minicc_test.py.
 * 100% original MIT test code.
 */
#include <complex.h>
#include <math.h>
#include <string.h>
#include <minios.h>

static int ok = 1;

static void ck(int cond)
{
    if (!cond)
        ok = 0;
}

#define CHECK(c) ck(!!(c))

int main(void)
{
    double _Complex v;

    /* csinh on the real axis. */
    v = csinh(CMPLX(1500.0, 0.0));
    CHECK(isinf(creal(v)) && creal(v) > 0.0);
    CHECK(cimag(v) == 0.0 && !signbit(cimag(v)));

    v = csinh(CMPLX(-1500.0, 0.0));
    CHECK(isinf(creal(v)) && creal(v) < 0.0);
    CHECK(cimag(v) == 0.0 && !signbit(cimag(v)));

    v = csinh(CMPLX(1500.0, -0.0));
    CHECK(isinf(creal(v)) && creal(v) > 0.0);
    CHECK(cimag(v) == 0.0 && signbit(cimag(v)));

    /* ccosh on the real axis. */
    v = ccosh(CMPLX(1500.0, 0.0));
    CHECK(isinf(creal(v)) && creal(v) > 0.0);
    CHECK(cimag(v) == 0.0 && !signbit(cimag(v)));

    v = ccosh(CMPLX(-1500.0, 0.0));
    CHECK(isinf(creal(v)) && creal(v) > 0.0);
    CHECK(cimag(v) == 0.0 && signbit(cimag(v)));

    /* csin / ccos on the imaginary axis (they reuse cx_sinh / cx_cosh). */
    v = csin(CMPLX(0.0, 1500.0));
    CHECK(creal(v) == 0.0 && !signbit(creal(v)));
    CHECK(isinf(cimag(v)) && cimag(v) > 0.0);

    v = csin(CMPLX(0.0, -1500.0));
    CHECK(creal(v) == 0.0 && !signbit(creal(v)));
    CHECK(isinf(cimag(v)) && cimag(v) < 0.0);

    v = ccos(CMPLX(0.0, 1500.0));
    CHECK(isinf(creal(v)) && creal(v) > 0.0);
    CHECK(cimag(v) == 0.0 && signbit(cimag(v)));

    v = ccos(CMPLX(0.0, -1500.0));
    CHECK(isinf(creal(v)) && creal(v) > 0.0);
    CHECK(cimag(v) == 0.0 && !signbit(cimag(v)));

    /* Infinite inputs take the same path. */
    v = csinh(CMPLX(INFINITY, 0.0));
    CHECK(isinf(creal(v)) && creal(v) > 0.0);
    CHECK(cimag(v) == 0.0);

    v = ccosh(CMPLX(-INFINITY, 0.0));
    CHECK(isinf(creal(v)) && creal(v) > 0.0);
    CHECK(cimag(v) == 0.0);

    if (ok)
        minios_serial_write("M23:CXOVF:PASS\n", 15);
    else
        minios_serial_write("M23:CXOVF:FAIL\n", 15);
    return ok ? 0 : 1;
}
