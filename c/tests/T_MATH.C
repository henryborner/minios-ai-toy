/* MiniCC M6f <math.h> regression: x87 hardware libm subset.
 *
 * Compiled by minicc_host.exe (host corpus) and executed inside the QEMU
 * MiniOS guest, so every call lands in rt_blob's rt_math.c and exercises the
 * real x87 instructions (fsqrt/fsin/fcos/fptan/fpatan/fyl2x/f2xm1/fscale/
 * fprem).  Also covers NaN/Inf classification, 18-digit decimal literal
 * precision (405403.5), user va_list and printf("%.4f %lld").
 */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include <minios.h>

static int fail;

#define CHK(x, id) if (!(x)) { if (!fail) fail = id; }

#define TOL 1.0e-12

static int close_to(double a, double b)
{
    double d = a - b;
    double m = b < 0.0 ? -b : b;

    if (m < 1.0)
        m = 1.0;
    if (d < 0.0)
        d = -d;
    return d <= TOL * m;
}

static int finish(int ok, const char *pass, const char *bad)
{
    if (ok) {
        minios_serial_write(pass, (unsigned int)strlen(pass));
    } else {
        char buf[48];
        snprintf(buf, sizeof(buf), "M6F:MATH:FAIL id %d\n", fail);
        minios_serial_write(buf, (unsigned int)strlen(buf));
        minios_serial_write(bad, (unsigned int)strlen(bad));
    }
    return ok ? 0 : 1;
}

double g_pi = M_PI;
double g_e = M_E;
double g_nan = NAN;
double g_inf = INFINITY;
double g_exact = 405403.5;

/* user-space va_list helpers */
static double va_avg(int n, ...)
{
    va_list ap;
    double s = 0.0;
    int i;

    va_start(ap, n);
    for (i = 0; i < n; i++)
        s += va_arg(ap, double);
    va_end(ap);
    return n > 0 ? s / n : 0.0;
}

static long long va_sumll(int n, ...)
{
    va_list ap;
    long long s = 0;
    int i;

    va_start(ap, n);
    for (i = 0; i < n; i++)
        s += va_arg(ap, long long);
    va_end(ap);
    return s;
}

static double mix_args(float f, double d, long long n)
{
    return (double)f + d + (double)n;
}

int main(void)
{
    int ok = 1;
    int e = 0;
    double nan;
    double inf;
    double x;
    double y;
    double m;
    float ff;
    char buf[96];

    /* --- constants --- */
    CHK(close_to(g_pi, 3.141592653589793), 1);
    CHK(close_to(g_e, 2.718281828459045), 2);
    CHK(M_PI_2 > 1.5707 && M_PI_2 < 1.5708, 3);
    CHK(M_SQRT2 > 1.4142 && M_SQRT2 < 1.4143, 4);

    /* --- NaN / Inf classification --- */
    nan = 0.0 / 0.0;
    inf = INFINITY;
    CHK(isnan(nan) == 1, 10);
    CHK(isnan(g_nan) == 1, 11);
    CHK(isnan(1.0) == 0, 12);
    CHK(isinf(inf) == 1, 13);
    CHK(isinf(g_inf) == 1, 14);
    CHK(isinf(1.0) == 0, 15);
    CHK(isinf(-INFINITY) == 1, 16);
    CHK(isfinite(1.0) == 1, 17);
    CHK(isfinite(inf) == 0, 18);
    CHK(isfinite(nan) == 0, 19);
    CHK(signbit(-1.5) == 1, 20);
    CHK(signbit(1.5) == 0, 21);
    CHK(signbit(-0.0) == 1, 22);
    CHK(inf > 1.0e308, 23);
    CHK(nan == nan ? 0 : 1, 24);
    CHK(__rt_isnan(nan) == 1, 25);
    CHK(__rt_signbit(-2.0) == 1, 26);

    /* --- absolute value / sign --- */
    CHK(fabs(-3.5) == 3.5, 30);
    CHK(fabs(3.5) == 3.5, 31);
    CHK(fabs(nan) != fabs(nan), 32);
    CHK(fabs(-0.0) == 0.0, 33);
    CHK(copysign(3.0, -1.0) == -3.0, 34);
    CHK(copysign(-3.0, 1.0) == 3.0, 35);
    ff = fabsf(-2.25f);
    CHK(ff == 2.25f, 36);
    ff = copysignf(1.5f, -2.0f);
    CHK(ff == -1.5f, 37);

    /* --- square root --- */
    CHK(sqrt(16.0) == 4.0, 40);
    CHK(sqrt(0.0) == 0.0, 41);
    CHK(close_to(sqrt(2.0), 1.4142135623730951), 42);
    CHK(isnan(sqrt(-1.0)) == 1, 43);
    ff = sqrtf(9.0f);
    CHK(ff == 3.0f, 44);

    /* --- rounding --- */
    CHK(floor(2.7) == 2.0, 50);
    CHK(floor(-2.1) == -3.0, 51);
    CHK(ceil(2.1) == 3.0, 52);
    CHK(ceil(-2.7) == -2.0, 53);
    CHK(trunc(2.9) == 2.0, 54);
    CHK(trunc(-2.9) == -2.0, 55);
    CHK(round(2.5) == 3.0, 56);
    CHK(round(-2.5) == -3.0, 57);
    CHK(round(2.4) == 2.0, 58);
    CHK(round(-2.4) == -2.0, 59);
    CHK(floorf(3.9f) == 3.0f, 60);
    CHK(ceilf(3.1f) == 4.0f, 61);
    CHK(truncf(-3.9f) == -3.0f, 62);
    CHK(roundf(1.5f) == 2.0f, 63);
    CHK(signbit(round(-0.4)) == 1, 64);

    /* --- fmod / ldexp / frexp --- */
    CHK(fmod(7.5, 2.0) == 1.5, 70);
    CHK(fmod(-7.5, 2.0) == -1.5, 71);
    CHK(fmod(7.5, -2.0) == 1.5, 72);
    CHK(fmod(5.0, 3.0) == 2.0, 73);
    CHK(isnan(fmod(1.0, 0.0)) == 1, 74);
    CHK(fmod(1.25f, 0.5f) == 0.25f, 75);
    CHK(ldexp(1.5, 3) == 12.0, 76);
    CHK(ldexp(1.0, -2) == 0.25, 77);
    CHK(ldexp(1.0, 10) == 1024.0, 78);
    m = frexp(12.0, &e);
    CHK(m == 0.75 && e == 4, 79);
    m = frexp(-0.375, &e);
    CHK(m == -0.75 && e == -1, 80);
    m = frexp(1024.0, &e);
    CHK(m == 0.5 && e == 11, 81);
    CHK(ldexpf(2.0f, 4) == 32.0f, 82);

    /* --- trigonometry --- */
    CHK(sin(0.0) == 0.0, 90);
    CHK(cos(0.0) == 1.0, 91);
    CHK(close_to(sin(M_PI_2), 1.0), 92);
    CHK(close_to(cos(M_PI), -1.0), 93);
    CHK(close_to(sin(M_PI / 6.0), 0.5), 94);
    CHK(close_to(cos(M_PI / 3.0), 0.5), 95);
    CHK(close_to(tan(M_PI_4), 1.0), 96);
    CHK(close_to(atan(1.0), M_PI_4), 97);
    CHK(close_to(atan2(1.0, 1.0), M_PI_4), 98);
    CHK(atan2(0.0, -1.0) == M_PI, 99);
    CHK(atan2(0.0, 1.0) == 0.0, 100);
    CHK(close_to(asin(1.0), M_PI_2), 101);
    CHK(close_to(asin(0.5), M_PI / 6.0), 102);
    CHK(close_to(acos(-1.0), M_PI), 103);
    CHK(close_to(acos(0.5), M_PI / 3.0), 104);
    CHK(isnan(asin(2.0)) == 1, 105);
    CHK(isnan(acos(2.0)) == 1, 106);
    ff = sinf(0.0f);
    CHK(ff == 0.0f, 107);
    ff = cosf(0.0f);
    CHK(ff == 1.0f, 108);
    ff = tanf(0.0f);
    CHK(ff == 0.0f, 109);
    ff = atanf(1.0f);
    CHK(ff > 0.7853f && ff < 0.7855f, 110);

    /* --- exponential / logarithm --- */
    CHK(exp(0.0) == 1.0, 120);
    CHK(close_to(exp(1.0), 2.718281828459045), 121);
    CHK(close_to(exp(-1.0), 0.36787944117144233), 122);
    CHK(exp2(0.0) == 1.0, 123);
    CHK(exp2(10.0) == 1024.0, 124);
    CHK(exp2(-1.0) == 0.5, 125);
    CHK(log(1.0) == 0.0, 126);
    CHK(close_to(log(M_E), 1.0), 127);
    CHK(log2(8.0) == 3.0, 128);
    CHK(close_to(log10(1000.0), 3.0), 129);
    CHK(isnan(log(-1.0)) == 1, 130);
    CHK(isinf(log(0.0)) == 1, 131);
    CHK(pow(2.0, 10.0) == 1024.0, 132);
    CHK(pow(3.0, 4.0) == 81.0, 133);
    CHK(pow(4.0, 0.5) == 2.0, 134);
    CHK(pow(2.0, -3.0) == 0.125, 135);
    CHK(pow(-2.0, 3.0) == -8.0, 136);
    CHK(pow(-2.0, -2.0) == 0.25, 137);
    CHK(isnan(pow(-2.0, 0.5)) == 1, 138);
    CHK(pow(10.0, 0.0) == 1.0, 139);
    CHK(pow(0.0, 2.0) == 0.0, 140);
    CHK(isinf(pow(0.0, -2.0)) == 1, 141);
    CHK(close_to(pow(2.0, 0.5), 1.4142135623730951), 142);
    CHK(pow(9.0, 2.0) == 81.0, 143);
    ff = powf(2.0f, 3.0f);
    CHK(ff == 8.0f, 144);
    ff = expf(0.0f);
    CHK(ff == 1.0f, 145);
    ff = logf(1.0f);
    CHK(ff == 0.0f, 146);

    /* --- hyperbolic / hypotenuse --- */
    CHK(close_to(hypot(3.0, 4.0), 5.0), 150);
    CHK(close_to(hypot(-3.0, 4.0), 5.0), 151);
    CHK(close_to(hypot(5.0, 12.0), 13.0), 152);
    CHK(hypot(0.0, 0.0) == 0.0, 153);
    CHK(sinh(0.0) == 0.0, 154);
    CHK(cosh(0.0) == 1.0, 155);
    CHK(tanh(0.0) == 0.0, 156);
    CHK(close_to(tanh(1.0), 0.7615941559557649), 157);
    CHK(close_to(sinh(1.0), 1.1752011936438014), 158);
    CHK(close_to(cosh(1.0), 1.5430806348152437), 159);
    CHK(sinh(-1.0) < 0.0, 160);
    CHK(tanh(-0.5) < 0.0, 161);
    ff = hypotf(3.0f, 4.0f);
    CHK(ff == 5.0f, 162);

    /* --- decimal literal precision (18-digit uint64 mantissa fix) ----- */
    CHK(g_exact == 405403.5, 170);
    x = 405403.5;
    CHK(x == 405403.5, 171);
    CHK((long long)x == 405403LL, 172);
    x = 4054035e-1;
    CHK(x == 405403.5, 173);
    x = 40.54035e4;
    CHK(x == 405403.5, 174);
    x = 3.141592653589793;
    CHK(close_to(x, M_PI), 175);

    /* --- argument passing with mixed float/double/long long --------- */
    CHK(mix_args(1.5f, 2.25, 4LL) == 7.75, 180);
    y = va_avg(3, 1.5, 2.5, 6.0);
    CHK(y == 10.0 / 3.0, 181);
    CHK(va_sumll(3, 1LL, 0x100000000LL, -1LL) == 0x100000000LL, 182);

    /* --- printf %f / %lld / %.4f -------------------------------- */
    ok &= snprintf(buf, sizeof(buf), "%.4f %lld", 405403.5, -1234567890123LL) > 0;
    CHK(strcmp(buf, "405403.5000 -1234567890123") == 0, 190);
    ok &= snprintf(buf, sizeof(buf), "%.3f %.2f", sqrt(2.0), M_PI) > 0;
    CHK(strcmp(buf, "1.414 3.14") == 0, 191);
    printf("M6F printf: %.4f %lld\n", 405403.5, -1234567890123LL);
    printf("M6F pi=%.6f e=%.6f\n", M_PI, M_E);

    ok = (fail == 0) && ok;
    return finish(ok, "M6F:MATH:PASS\n", "M6F:MATH:FAIL\n");
}
