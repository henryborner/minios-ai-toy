/* MiniCC M14a torture 06 - IEEE-754 x87 NaN/zero/deep-spill, variadics,
 * variable length arrays and setjmp/longjmp.
 * 100% original clean-room MIT test code.
 */
#include <stdarg.h>
#include <setjmp.h>
#include <stddef.h>
#include "tcommon.h"

static t_u64 c601(void)
{
    volatile double z = 0.0;
    double nan = z / z;
    t_u64 h = 0;
    T_MIX(h, nan == nan);
    T_MIX(h, nan != nan);
    T_MIX(h, nan < 0.0);
    T_MIX(h, nan <= 0.0);
    T_MIX(h, nan > 0.0);
    T_MIX(h, nan >= 0.0);
    T_MIX(h, !(nan < 0.0));
    T_MIX(h, nan == nan ? 1 : 0);
    T_MIX(h, !(nan == nan));
    return h;
}

static t_u64 c602(void)
{
    volatile double zero = 0.0;
    volatile double one = 1.0;
    double negz = -zero;
    double inf = one / zero;
    double ninf = -one / zero;
    double nan = inf - inf;
    t_u64 h = 0;
    T_MIX(h, negz == zero);
    T_MIX(h, t_dbits(negz) != t_dbits(zero));
    T_MIX(h, inf > 1e308);
    T_MIX(h, inf == inf);
    T_MIX(h, inf + one == inf);
    T_MIX(h, ninf < -1e308);
    T_MIX(h, ninf == ninf);
    T_MIX(h, nan != nan);
    T_MIX(h, inf > ninf);
    return h;
}

static t_u64 c603(void)
{
    double a = 1.5, b = 2.25, c = 3.75, d = 4.5;
    double e = 8.0, f = 0.5, g = 16.0, j = 0.25;
    double k = 32.0, l = 64.0, m = 0.125, n = 2.0;
    double r = ((a + b) * (c + d) + (e + f) * (g + j)) +
               ((k + l) * (m + n) + (a + c) * (b + d)) +
               (e + g) * (f + j) + (k + m) * (l + n);
    t_u64 h = 0;
    T_MIX(h, t_dbits(r));
    T_MIX(h, r == 1209.8125);
    return h;
}

static t_u64 c604(void)
{
    volatile double d;
    volatile float f;
    t_u64 h = 0;
    d = 2147483648.0;
    T_MIX(h, (unsigned int)(unsigned long long)d);
    d = 3000000000.0;
    T_MIX(h, (unsigned int)d);
    d = -1.0;
    T_MIX(h, (int)d);
    d = 2147483647.0;
    T_MIX(h, (int)d);
    f = 3.9f;
    T_MIX(h, (int)f);
    f = -3.9f;
    T_MIX(h, (int)f);
    d = 0.5;
    T_MIX(h, (unsigned int)d);
    return h;
}

static t_u64 c605(void)
{
    volatile double d;
    t_u64 h = 0;
    d = 1e15;
    T_MIX(h, (long long)d);
    d = -1e15;
    T_MIX(h, (long long)d);
    d = 9007199254740992.0;
    T_MIX(h, (long long)d);
    d = 4294967296.0;
    T_MIX(h, (t_u64)d);
    d = 10000000000000000000.0;
    T_MIX(h, (t_u64)d);
    d = -9007199254740992.0;
    T_MIX(h, (long long)d);
    return h;
}

static t_u64 c606(void)
{
    volatile double d;
    volatile float f;
    t_u64 h = 0;
    d = -3.9;
    T_MIX(h, (int)d);
    d = 3.9;
    T_MIX(h, (int)d);
    d = -0.5;
    T_MIX(h, (int)d);
    d = 0.5;
    T_MIX(h, (int)d);
    d = -0.999;
    T_MIX(h, (int)d);
    f = -2.75f;
    T_MIX(h, (int)f);
    return h;
}

static t_u64 c607(void)
{
    volatile float f;
    volatile double d;
    t_u64 h = 0;
    f = 0.1f;
    T_MIX(h, t_fbits(f));
    T_MIX(h, t_fbits((float)0.1));
    d = (double)f;
    T_MIX(h, t_dbits(d));
    T_MIX(h, t_fbits((float)(1.0 / 3.0)));
    f = 16777216.0f;
    f += 1.0f;
    T_MIX(h, t_fbits(f));
    f = -0.0f;
    T_MIX(h, t_fbits(f));
    return h;
}

static t_u64 sum_mixed(int n, ...)
{
    va_list ap;
    t_u64 h = 0;
    int i;
    double d;
    long long ll;
    const char *s;

    va_start(ap, n);
    i = va_arg(ap, int);
    d = va_arg(ap, double);
    ll = va_arg(ap, long long);
    s = va_arg(ap, const char *);
    va_end(ap);
    T_MIX(h, i);
    T_MIX(h, t_dbits(d));
    T_MIX(h, ll);
    while (*s)
        T_MIX(h, *s++);
    return h;
}

static t_u64 c608(void)
{
    return sum_mixed(4, 42, 1.5, -9000000000LL, "abc");
}

static t_u64 copy_sum(int n, ...)
{
    va_list ap;
    va_list aq;
    int a, b, c, d;
    t_u64 h = 0;

    va_start(ap, n);
    va_copy(aq, ap);
    a = va_arg(ap, int);
    b = va_arg(aq, int);
    c = va_arg(ap, int);
    d = va_arg(aq, int);
    va_end(aq);
    va_end(ap);
    T_MIX(h, a);
    T_MIX(h, b);
    T_MIX(h, c);
    T_MIX(h, d);
    return h;
}

static t_u64 c609(void)
{
    return copy_sum(2, 3, 4);
}

static int vsum(int rows, int cols, int m[rows][cols])
{
    int total = 0;
    int i, j;
    for (i = 0; i < rows; i++)
        for (j = 0; j < cols; j++)
            total += m[i][j] * (i + 1);
    return total;
}

static t_u64 c610(void)
{
    int rows = 3;
    int cols = 4;
    int a[rows][cols];
    t_u64 h = 0;
    int i, j;
    for (i = 0; i < rows; i++)
        for (j = 0; j < cols; j++)
            a[i][j] = i * 10 + j;
    T_MIX(h, vsum(rows, cols, a));
    T_MIX(h, sizeof(a));
    T_MIX(h, sizeof(a[0]));
    T_MIX(h, sizeof(a[0][0]));
    T_MIX(h, &a[1][2] - &a[0][0]);
    T_MIX(h, a[2][3]);
    return h;
}

static t_u64 c611(void)
{
    int total = 0;
    int i;
    t_u64 h = 0;
    for (i = 0; i < 6; i++) {
        int n = i + 2;
        int v[n];
        int j;
        for (j = 0; j < n; j++)
            v[j] = j + i;
        if (i == 1)
            continue;
        total += v[n - 1];
        if (i == 4)
            break;
    }
    T_MIX(h, total);
    T_MIX(h, i);
    return h;
}

static t_u64 c612(void)
{
    int n = 3;
    int a[n];
    int i = 2;
    size_t s;
    t_u64 h = 0;
    a[0] = 1;
    a[1] = 2;
    a[2] = 3;
    T_MIX(h, sizeof(a));
    T_MIX(h, sizeof(a[0]));
    T_MIX(h, a[2]);
    s = sizeof(int[i++]);
    T_MIX(h, s);
    T_MIX(h, i);
    s = sizeof(char[n++]);
    T_MIX(h, s);
    T_MIX(h, n);
    return h;
}

static jmp_buf env613;
static int trace613;

static void lvl4(int v)
{
    trace613 = v;
    longjmp(env613, v);
}

static void lvl3(int v)
{
    lvl4(v + 1);
}

static void lvl2(int v)
{
    lvl3(v + 1);
}

static void lvl1(int v)
{
    lvl2(v + 1);
}

static t_u64 c613(void)
{
    volatile int r = setjmp(env613);
    t_u64 h = 0;
    trace613 = 0;
    if (r == 0)
        lvl1(1);
    T_MIX(h, r);
    T_MIX(h, trace613);
    return h;
}

static t_u64 promoted(int n, ...)
{
    va_list ap;
    t_u64 h = 0;
    double d;
    int i;
    int c;

    va_start(ap, n);
    d = va_arg(ap, double);
    i = va_arg(ap, int);
    c = va_arg(ap, int);
    va_end(ap);
    T_MIX(h, t_dbits(d));
    T_MIX(h, i);
    T_MIX(h, c);
    return h;
}

static t_u64 c614(void)
{
    float f = 2.5f;
    short s = -7;
    char ch = 'A';
    return promoted(3, f, s, ch);
}

static t_u64 c615(void)
{
    volatile float a;
    volatile float b;
    volatile float x;
    volatile float y;
    volatile double d;
    t_u64 h = 0;
    a = 1.0f / 3.0f;
    b = (float)a;
    d = (double)a;
    T_MIX(h, t_fbits(a));
    T_MIX(h, t_fbits(b));
    T_MIX(h, t_dbits(d));
    T_MIX(h, b == (double)a);
    T_MIX(h, a * 3.0f > 1.0f);
    x = 0.1f;
    y = 0.2f;
    T_MIX(h, t_fbits(x + y));
    T_MIX(h, (x + y) == 0.3f);
    T_MIX(h, (float)(0.1 + 0.2) == 0.3);
    return h;
}

int main(void)
{
    T_CASE(601, c601());
    T_CASE(602, c602());
    T_CASE(603, c603());
    T_CASE(604, c604());
    T_CASE(605, c605());
    T_CASE(606, c606());
    T_CASE(607, c607());
    T_CASE(608, c608());
    T_CASE(609, c609());
    T_CASE(610, c610());
    T_CASE(611, c611());
    T_CASE(612, c612());
    T_CASE(613, c613());
    T_CASE(614, c614());
    T_CASE(615, c615());
    t_done(6);
    return 0;
}
