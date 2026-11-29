/* MiniCC M15d torture 11 - ISO C23 _Complex, <complex.h> and complex
 * <tgmath.h> dispatch against the Clang and GLIBC `-std=c23` oracles.
 *
 * 100% original clean-room MIT test code.
 */
#include <complex.h>
#include <tgmath.h>
#include <stdarg.h>
#include <stddef.h>
#include "tcommon.h"

#ifndef CMPLX
#define CMPLX(x, y)  __builtin_complex((double)(x), (double)(y))
#endif
#ifndef CMPLXF
#define CMPLXF(x, y) __builtin_complex((float)(x), (float)(y))
#endif
#ifndef CMPLXL
#define CMPLXL(x, y) __builtin_complex((long double)(x), (long double)(y))
#endif
#ifndef I
#define I (__builtin_complex(0.0, 1.0))
#endif

#ifdef __MINICC__
/* MiniOS-specific representation: long double is binary64 on x87 53-bit
 * precision, and complex alignment follows the two-real-component layout. */
static_assert(sizeof(long double _Complex) == 16, "ld complex is 16 bytes");
static_assert(_Alignof(double _Complex) == 4, "double complex align 4");
#endif

static t_u64 q(double x)
{
    const double s = 1000000.0;
    double r;
    if (x < 0.0)
        r = x * s - 0.5;
    else
        r = x * s + 0.5;
    return (t_u64)(long long)r;
}

static t_u64 qz(double complex z)
{
    return q(__real__ z) * 3u + q(__imag__ z);
}

static t_u64 c1101(void)
{
    t_u64 h = 0;
    T_MIX(h, sizeof(float _Complex));
    T_MIX(h, sizeof(double _Complex));
    T_MIX(h, sizeof(_Complex));
    T_MIX(h, sizeof(double _Complex[3]));
    return h;
}

static t_u64 c1102(void)
{
    float complex fz = CMPLXF(1.5f, -2.25f);
    double complex dz = CMPLX(1.5, -2.25);
    double complex iz = 2.0 * I;
    t_u64 h = 0;
    T_MIX(h, t_fbits(__real__ fz));
    T_MIX(h, t_fbits(__imag__ fz));
    T_MIX(h, t_dbits(__real__ dz));
    T_MIX(h, t_dbits(__imag__ dz));
    T_MIX(h, t_dbits(__real__ iz));
    T_MIX(h, t_dbits(__imag__ iz));
    T_MIX(h, t_dbits(__real__ CMPLXL(3.5, 4.5)));
    T_MIX(h, t_dbits(__imag__ CMPLXL(3.5, 4.5)));
    return h;
}

static t_u64 c1103(void)
{
    double complex a = CMPLX(1.0, 2.0);
    double complex b = CMPLX(3.0, -4.0);
    double complex s = a + b;
    double complex d = a - b;
    double complex n = -a;
    double complex p = +b;
    t_u64 h = 0;
    T_MIX(h, t_dbits(__real__ s));
    T_MIX(h, t_dbits(__imag__ s));
    T_MIX(h, t_dbits(__real__ d));
    T_MIX(h, t_dbits(__imag__ d));
    T_MIX(h, t_dbits(__real__ n));
    T_MIX(h, t_dbits(__imag__ n));
    T_MIX(h, t_dbits(__real__ p));
    T_MIX(h, t_dbits(__imag__ p));
    T_MIX(h, a == a);
    T_MIX(h, a != b);
    T_MIX(h, a == CMPLX(1.0, 2.0));
    T_MIX(h, b == CMPLX(3.0, 4.0));
    return h;
}

static t_u64 c1104(void)
{
    double complex a = CMPLX(1.0, 2.0);
    double complex b = CMPLX(3.0, 4.0);
    double complex p = a * b;
    double complex q1 = CMPLX(6.0, 4.0) / CMPLX(2.0, 2.0);
    double complex big = CMPLX(1e200, 1e200) / CMPLX(1e200, 1e200);
    double complex tiny = CMPLX(1e-200, 1e-200) * CMPLX(1e-200, 1e-200);
    t_u64 h = 0;
    T_MIX(h, t_dbits(__real__ p));
    T_MIX(h, t_dbits(__imag__ p));
    T_MIX(h, t_dbits(__real__ q1));
    T_MIX(h, t_dbits(__imag__ q1));
    T_MIX(h, t_dbits(__real__ big));
    T_MIX(h, t_dbits(__imag__ big));
    T_MIX(h, t_dbits(__real__ tiny));
    T_MIX(h, t_dbits(__imag__ tiny));
    return h;
}

static t_u64 c1105(void)
{
    double complex z = CMPLX(2.75, -9.5);
    float complex f = (float complex)z;
    double complex back = (double complex)f;
    double re = (double)z;
    int ri = (int)z;
    double complex fromreal = (double complex)3.25;
    t_u64 h = 0;
    T_MIX(h, t_fbits(__real__ f));
    T_MIX(h, t_fbits(__imag__ f));
    T_MIX(h, t_dbits(__real__ back));
    T_MIX(h, t_dbits(__imag__ back));
    T_MIX(h, t_dbits(re));
    T_MIX(h, ri);
    T_MIX(h, t_dbits(__real__ fromreal));
    T_MIX(h, t_dbits(__imag__ fromreal));
    return h;
}

static t_u64 c1106(void)
{
    double complex z0 = CMPLX(0.0, 0.0);
    double complex zr = CMPLX(1.0, 0.0);
    double complex zi = CMPLX(0.0, 1.0);
    double complex z = CMPLX(1.0, 2.0);
    t_u64 h = 0;
    T_MIX(h, (int)(z0 != 0.0));
    T_MIX(h, (int)(zr != 0.0));
    T_MIX(h, (int)(zi != 0.0));
    T_MIX(h, z ? 1 : 0);
    T_MIX(h, z0 ? 1 : 0);
    T_MIX(h, !z);
    T_MIX(h, !z0);
    T_MIX(h, (z && zr));
    T_MIX(h, (z0 || zi));
    T_MIX(h, (z0 || z0));
    T_MIX(h, z ? 7 : 9);
    T_MIX(h, z0 ? 7 : 9);
    T_MIX(h, (int)(_Bool)z);
    T_MIX(h, (int)(_Bool)z0);
    return h;
}

static double complex addc(double complex a, double complex b)
{
    return a + b;
}

static double complex scale2(double complex z)
{
    return z * CMPLX(2.0, 0.0);
}

struct SC {
    int tag;
    double complex z;
};

static struct SC make_sc(int tag, double complex z)
{
    struct SC s;
    s.tag = tag;
    s.z = z;
    return s;
}

static t_u64 c1107(void)
{
    double complex a = CMPLX(1.0, 2.0);
    double complex b = CMPLX(3.0, 4.0);
    double complex (*fp)(double complex, double complex) = &addc;
    double complex (*fs)(double complex) = &csin;
    double complex r = addc(a, b);
    double complex s = scale2(a);
    struct SC sc = make_sc(5, a);
    double complex arr[2];
    t_u64 h = 0;

    arr[0] = a;
    arr[1] = b;
    T_MIX(h, t_dbits(__real__ r));
    T_MIX(h, t_dbits(__imag__ r));
    T_MIX(h, t_dbits(__real__ s));
    T_MIX(h, t_dbits(__imag__ s));
    T_MIX(h, t_dbits(__real__ fp(a, b)));
    T_MIX(h, t_dbits(__imag__ fp(a, b)));
    T_MIX(h, sc.tag);
    T_MIX(h, t_dbits(__real__ sc.z));
    T_MIX(h, t_dbits(__imag__ sc.z));
    T_MIX(h, t_dbits(__real__ arr[1]));
    T_MIX(h, t_dbits(__imag__ arr[1]));
    T_MIX(h, sizeof(arr));
    T_MIX(h, qz(fs(CMPLX(0.5, 0.25))));
    return h;
}

static double complex g_static_z = CMPLX(2.5, -1.5);
static float complex g_static_fz = CMPLXF(0.5f, 0.25f);
static constexpr double complex g_ce_z = CMPLX(3.0, 4.0);
static double complex g_carr[2] = { CMPLX(1.5, -2.5), CMPLX(3.5, 4.5) };
static struct SC g_csc = { 7, CMPLX(5.0, 6.0) };

static t_u64 vsum(int n, ...)
{
    va_list ap;
    double complex z;
    t_u64 h = 0;
    va_start(ap, n);
    z = va_arg(ap, double complex);
    T_MIX(h, t_dbits(__real__ z));
    T_MIX(h, t_dbits(__imag__ z));
    z = va_arg(ap, double complex);
    T_MIX(h, t_dbits(__real__ z));
    T_MIX(h, t_dbits(__imag__ z));
    va_end(ap);
    T_MIX(h, n);
    return h;
}

static t_u64 c1108(void)
{
    struct SC s;
    double complex z = CMPLX(1.0, 2.0);
    int gi = _Generic(z, float _Complex: 1, double _Complex: 2, default: 3);
    int gf = _Generic(CMPLXF(1.0f, 2.0f), float _Complex: 1,
                      double _Complex: 2, default: 3);
    int gr = _Generic(1.0, double _Complex: 2, double: 4, default: 3);
    t_u64 h = 0;

    s.tag = 9;
    s.z = g_static_z;
    T_MIX(h, t_dbits(__real__ g_static_z));
    T_MIX(h, t_dbits(__imag__ g_static_z));
    T_MIX(h, t_fbits(__real__ g_static_fz));
    T_MIX(h, t_fbits(__imag__ g_static_fz));
    T_MIX(h, t_dbits(__real__ g_ce_z));
    T_MIX(h, t_dbits(__imag__ g_ce_z));
    T_MIX(h, t_dbits(__real__ g_carr[0]));
    T_MIX(h, t_dbits(__imag__ g_carr[0]));
    T_MIX(h, t_dbits(__real__ g_carr[1]));
    T_MIX(h, t_dbits(__imag__ g_carr[1]));
    T_MIX(h, g_csc.tag);
    T_MIX(h, t_dbits(__real__ g_csc.z));
    T_MIX(h, t_dbits(__imag__ g_csc.z));
    T_MIX(h, s.tag);
    T_MIX(h, t_dbits(__real__ s.z));
    T_MIX(h, t_dbits(__imag__ s.z));
    T_MIX(h, t_dbits(__real__ (z + g_static_z)));
    T_MIX(h, t_dbits(__imag__ (z + g_static_z)));
    T_MIX(h, gi);
    T_MIX(h, gf);
    T_MIX(h, gr);
    T_MIX(h, vsum(2, CMPLX(1.0, 2.0), CMPLX(3.0, 4.0)));
    return h;
}

static t_u64 c1109(void)
{
    double complex z = CMPLX(0.5, 0.25);
    double complex w = CMPLX(1.5, -0.5);
    t_u64 h = 0;
    T_MIX(h, qz(creal(z)));
    T_MIX(h, qz(cimag(z)));
    T_MIX(h, qz(cabs(z)));
    T_MIX(h, qz(carg(z)));
    T_MIX(h, qz(conj(z)));
    T_MIX(h, qz(cproj(z)));
    T_MIX(h, qz(cexp(z)));
    T_MIX(h, qz(clog(z)));
    T_MIX(h, qz(csqrt(z)));
    T_MIX(h, qz(cpow(w, z)));
    T_MIX(h, qz(csin(z)));
    T_MIX(h, qz(ccos(z)));
    T_MIX(h, qz(ctan(z)));
    T_MIX(h, qz(csinh(z)));
    T_MIX(h, qz(ccosh(z)));
    T_MIX(h, qz(ctanh(z)));
    T_MIX(h, qz(casin(z)));
    T_MIX(h, qz(cacos(z)));
    T_MIX(h, qz(catan(z)));
    T_MIX(h, qz(casinh(z)));
    T_MIX(h, qz(cacosh(w)));
    T_MIX(h, qz(catanh(z)));
    {
        volatile double zero = 0.0;
        double complex infz = CMPLX(1.0 / zero, -2.0);
        double complex pr = cproj(infz);
        T_MIX(h, t_dbits(__real__ pr));
        T_MIX(h, t_dbits(__imag__ pr));
    }
    return h;
}

static t_u64 c1110(void)
{
    float complex z = CMPLXF(0.5f, 0.25f);
    float complex w = CMPLXF(1.5f, -0.5f);
    t_u64 h = 0;
    T_MIX(h, q(crealf(z)));
    T_MIX(h, q(cimagf(z)));
    T_MIX(h, q(cabsf(z)));
    T_MIX(h, q(cargf(z)));
    T_MIX(h, qz(conjf(z)));
    T_MIX(h, qz(cprojf(z)));
    T_MIX(h, qz(cexpf(z)));
    T_MIX(h, qz(clogf(z)));
    T_MIX(h, qz(csqrtf(z)));
    T_MIX(h, qz(cpowf(w, z)));
    T_MIX(h, qz(csinf(z)));
    T_MIX(h, qz(ccosf(z)));
    T_MIX(h, qz(ctanf(z)));
    T_MIX(h, qz(csinhf(z)));
    T_MIX(h, qz(ccoshf(z)));
    T_MIX(h, qz(ctanhf(z)));
    T_MIX(h, qz(casinf(z)));
    T_MIX(h, qz(cacosf(z)));
    T_MIX(h, qz(catanf(z)));
    T_MIX(h, qz(casinhf(z)));
    T_MIX(h, qz(cacoshf(w)));
    T_MIX(h, qz(catanhf(z)));
    return h;
}

static t_u64 c1111(void)
{
    double complex z = CMPLX(0.5, 0.25);
    float complex fz = CMPLXF(0.5f, 0.25f);
    t_u64 h = 0;
    T_MIX(h, qz(sin(z)));
    T_MIX(h, qz(cos(z)));
    T_MIX(h, qz(exp(z)));
    T_MIX(h, qz(log(z)));
    T_MIX(h, qz(sqrt(z)));
    T_MIX(h, qz(pow(z, CMPLX(1.5, 0.5))));
    T_MIX(h, q(fabs(z)));
    T_MIX(h, q(cabs(z)));
    T_MIX(h, qz(sin(fz)));
    T_MIX(h, qz(exp(fz)));
    T_MIX(h, qz(sqrt(fz)));
    T_MIX(h, qz(pow(fz, CMPLXF(1.5f, 0.5f))));
    T_MIX(h, q(fabs(fz)));
    T_MIX(h, q(cabsf(fz)));
    T_MIX(h, q(creal(z)));
    T_MIX(h, q(cimag(z)));
    T_MIX(h, q(conj(z)));
    return h;
}

static t_u64 c1112(void)
{
    double complex z = CMPLX(1.0, 2.0);
    double complex t = z;
    t += CMPLX(3.0, 4.0);
    {
        t_u64 h = 0;
        T_MIX(h, t_dbits(__real__ t));
        T_MIX(h, t_dbits(__imag__ t));
        t -= CMPLX(1.0, 1.0);
        T_MIX(h, t_dbits(__real__ t));
        T_MIX(h, t_dbits(__imag__ t));
        t *= CMPLX(2.0, 0.0);
        T_MIX(h, t_dbits(__real__ t));
        T_MIX(h, t_dbits(__imag__ t));
        t /= CMPLX(2.0, 0.0);
        T_MIX(h, t_dbits(__real__ t));
        T_MIX(h, t_dbits(__imag__ t));
        z = z + 1.0;
        T_MIX(h, t_dbits(__real__ z));
        T_MIX(h, t_dbits(__imag__ z));
        z = 2.0 + z;
        T_MIX(h, t_dbits(__real__ z));
        T_MIX(h, t_dbits(__imag__ z));
        z = z * 2.0;
        T_MIX(h, t_dbits(__real__ z));
        T_MIX(h, t_dbits(__imag__ z));
        z = 2.0 / z;
        T_MIX(h, qz(z));
        {
            double d = 5.0;
            d += CMPLX(2.0, 9.0);
            d -= CMPLX(1.0, 0.0);
            d *= CMPLX(2.0, 0.0);
            d /= CMPLX(4.0, 0.0);
            T_MIX(h, t_dbits(d));
        }
        return h;
    }
}

static t_u64 c1113(void)
{
    double complex z0 = CMPLX(0.0, 0.0);
    double complex zr = CMPLX(2.0, 0.0);
    double complex zi = CMPLX(0.0, 3.0);
    double complex z = CMPLX(1.0, 1.0);
    double complex cond = z ? CMPLX(10.0, 20.0) : CMPLX(30.0, 40.0);
    double complex cond0 = z0 ? CMPLX(10.0, 20.0) : CMPLX(30.0, 40.0);
    t_u64 h = 0;
    T_MIX(h, (zr && zi));
    T_MIX(h, (z0 || zi));
    T_MIX(h, (z && !z0));
    T_MIX(h, !(zr || z0));
    T_MIX(h, t_dbits(__real__ cond));
    T_MIX(h, t_dbits(__imag__ cond));
    T_MIX(h, t_dbits(__real__ cond0));
    T_MIX(h, t_dbits(__imag__ cond0));
    return h;
}

static t_u64 c1114(void)
{
    double complex a[3];
    double complex *p = a;
    double complex z = CMPLX(4.0, -5.0);
    typeof(z) tz = z;
    auto az = z;
    t_u64 h = 0;

    a[0] = CMPLX(1.0, 2.0);
    a[1] = CMPLX(3.0, 4.0);
    a[2] = z;
    T_MIX(h, t_dbits(__real__ p[1]));
    T_MIX(h, t_dbits(__imag__ p[1]));
    T_MIX(h, t_dbits(__real__ *(p + 2)));
    T_MIX(h, t_dbits(__imag__ *(p + 2)));
    T_MIX(h, t_dbits(__real__ tz));
    T_MIX(h, t_dbits(__imag__ tz));
    T_MIX(h, t_dbits(__real__ az));
    T_MIX(h, t_dbits(__imag__ az));
    T_MIX(h, sizeof(*p));
    p[0] += z;
    T_MIX(h, t_dbits(__real__ p[0]));
    T_MIX(h, t_dbits(__imag__ p[0]));
    return h;
}

static t_u64 c1115(void)
{    long double complex z = CMPLXL(0.5L, 0.25L);
    long double complex w = CMPLXL(1.5L, -0.5L);
    t_u64 h = 0;
    T_MIX(h, q((double)creall(z)));
    T_MIX(h, q((double)cimagl(z)));
    T_MIX(h, q((double)cabsl(z)));
    T_MIX(h, q((double)cargl(z)));
    T_MIX(h, qz(conjl(z)));
    T_MIX(h, qz(cprojl(z)));
    T_MIX(h, qz(cexpl(z)));
    T_MIX(h, qz(clogl(z)));
    T_MIX(h, qz(csqrtl(z)));
    T_MIX(h, qz(cpowl(w, z)));
    T_MIX(h, qz(csinl(z)));
    T_MIX(h, qz(casinl(z)));
    T_MIX(h, qz(catanl(z)));
    return h;
}

int main(void)
{
    T_CASE(1101, c1101());
    T_CASE(1102, c1102());
    T_CASE(1103, c1103());
    T_CASE(1104, c1104());
    T_CASE(1105, c1105());
    T_CASE(1106, c1106());
    T_CASE(1107, c1107());
    T_CASE(1108, c1108());
    T_CASE(1109, c1109());
    T_CASE(1110, c1110());
    T_CASE(1111, c1111());
    T_CASE(1112, c1112());
    T_CASE(1113, c1113());
    T_CASE(1114, c1114());
    T_CASE(1115, c1115());
    t_done(11);
    return 0;
}
