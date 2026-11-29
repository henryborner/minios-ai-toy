/* MiniCC M14a torture 07 - ISO C11/C23 edge cases against Clang and GLIBC
 * `-std=c23` oracles.
 * 100% original clean-room MIT test code.
 */
#include <stddef.h>
#include <stdio.h>
#include <stdint.h>
#include <stdckdint.h>
#include <stdatomic.h>

#if defined(__MINICC__) || defined(__GLIBC__)
/* MiniCC ships its own header-only <stdbit.h>; GLIBC 2.43 provides the real
 * ISO C23 one.  The UCRT64 Windows host still has none, so the Clang oracle
 * keeps the independent reference implementation below. */
#include <stdbit.h>
#define T_LZ(x)    stdc_leading_zeros((unsigned)(x))
#define T_LO(x)    stdc_leading_ones((unsigned)(x))
#define T_TZ(x)    stdc_trailing_zeros((unsigned)(x))
#define T_TO(x)    stdc_trailing_ones((unsigned)(x))
#define T_FLZ(x)   stdc_first_leading_zero((unsigned)(x))
#define T_FLO(x)   stdc_first_leading_one((unsigned)(x))
#define T_FTZ(x)   stdc_first_trailing_zero((unsigned)(x))
#define T_FTO(x)   stdc_first_trailing_one((unsigned)(x))
#define T_CZ(x)    stdc_count_zeros((unsigned)(x))
#define T_CO(x)    stdc_count_ones((unsigned)(x))
#define T_HSB(x)   stdc_has_single_bit((unsigned)(x))
#define T_BW(x)    stdc_bit_width((unsigned)(x))
#define T_BF(x)    stdc_bit_floor((unsigned)(x))
#define T_BC(x)    stdc_bit_ceil((unsigned)(x))
#else
/* The UCRT64 host has no <stdbit.h>; this is an independent reference
 * implementation of the same C23 semantics, built from the compiler's
 * popcount/clz/ctz builtins. */
static unsigned int t_lz(unsigned int x)
{
    return x ? (unsigned int)__builtin_clz(x) : 32u;
}
static unsigned int t_tz(unsigned int x)
{
    return x ? (unsigned int)__builtin_ctz(x) : 32u;
}
static unsigned int t_lo(unsigned int x)
{
    return t_lz(~x);
}
static unsigned int t_to(unsigned int x)
{
    return t_tz(~x);
}
static unsigned int t_flz(unsigned int x)
{
    return x == 0xFFFFFFFFu ? 0u : t_lo(x) + 1u;
}
static unsigned int t_flo(unsigned int x)
{
    return x == 0u ? 0u : t_lz(x) + 1u;
}
static unsigned int t_ftz(unsigned int x)
{
    return x == 0xFFFFFFFFu ? 0u : t_to(x) + 1u;
}
static unsigned int t_fto(unsigned int x)
{
    return x == 0u ? 0u : t_tz(x) + 1u;
}
static unsigned int t_cz(unsigned int x)
{
    return 32u - (unsigned int)__builtin_popcount(x);
}
static unsigned int t_co(unsigned int x)
{
    return (unsigned int)__builtin_popcount(x);
}
static unsigned int t_hsb(unsigned int x)
{
    return x != 0u && (x & (x - 1u)) == 0u;
}
static unsigned int t_bw(unsigned int x)
{
    return x ? 32u - t_lz(x) : 0u;
}
static unsigned int t_bf(unsigned int x)
{
    return x ? (1u << (t_bw(x) - 1u)) : 0u;
}
static unsigned int t_bc(unsigned int x)
{
    if (x <= 1u)
        return 1u;
    if (x > (1u << 31))
        return 0u; /* ISO C23 7.18.14: unrepresentable result is zero. */
    if (t_hsb(x))
        return x;
    return 1u << t_bw(x);
}
#define T_LZ(x)  t_lz((unsigned)(x))
#define T_LO(x)  t_lo((unsigned)(x))
#define T_TZ(x)  t_tz((unsigned)(x))
#define T_TO(x)  t_to((unsigned)(x))
#define T_FLZ(x) t_flz((unsigned)(x))
#define T_FLO(x) t_flo((unsigned)(x))
#define T_FTZ(x) t_ftz((unsigned)(x))
#define T_FTO(x) t_fto((unsigned)(x))
#define T_CZ(x)  t_cz((unsigned)(x))
#define T_CO(x)  t_co((unsigned)(x))
#define T_HSB(x) t_hsb((unsigned)(x))
#define T_BW(x)  t_bw((unsigned)(x))
#define T_BF(x)  t_bf((unsigned)(x))
#define T_BC(x)  t_bc((unsigned)(x))
#endif

#include "tcommon.h"

#define TY(x) _Generic((x), int: 1, unsigned int: 2, long: 3, \
                       long long: 4, float: 5, double: 6,      \
                       char: 7, default: 0)

static t_u64 c701(void)
{
    t_u64 h = 0;
    T_MIX(h, TY(1));
    T_MIX(h, TY(1u));
    T_MIX(h, TY(1L));
    T_MIX(h, TY(1LL));
    T_MIX(h, TY(1.0f));
    T_MIX(h, TY(1.0));
    T_MIX(h, TY((char)1));
    T_MIX(h, _Generic(1, int: 10, default: 0));
    T_MIX(h, _Generic(2u, unsigned int: 20, default: 0));
    return h;
}

static int fn702(int x)
{
    return x + 1;
}

static t_u64 c702(void)
{
    int arr[3];
    const int ci = 4;
    t_u64 h = 0;
    arr[0] = 1;
    T_MIX(h, _Generic(arr, int *: 1, int[3]: 2, default: 0));
    T_MIX(h, _Generic(&arr, int (*)[3]: 1, default: 0));
    T_MIX(h, _Generic(fn702, int (*)(int): 1, default: 0));
    T_MIX(h, _Generic(ci, int: 1, const int: 2, default: 0));
    T_MIX(h, _Generic(&ci, const int *: 1, default: 0));
    T_MIX(h, fn702(arr[0]));
    return h;
}

static t_u64 c703(void)
{
    t_u64 h = 0;
    T_MIX(h, _Generic((char)0, char: 1, signed char: 2, unsigned char: 3,
                      default: 0));
    T_MIX(h, _Generic((signed char)0, signed char: 2, default: 0));
    T_MIX(h, _Generic((unsigned char)0, unsigned char: 3, default: 0));
    T_MIX(h, _Generic(nullptr, nullptr_t: 1, void *: 2, default: 0));
    T_MIX(h, _Generic((void *)0, void *: 2, nullptr_t: 1, default: 0));
    return h;
}

#define NEST(x) _Generic((x), \
    int: _Generic((x), int: 11, default: 0), \
    double: _Generic((x), double: 22, default: 0), \
    default: 33)

static t_u64 c704(void)
{
    t_u64 h = 0;
    T_MIX(h, NEST(1));
    T_MIX(h, NEST(1.0));
    T_MIX(h, NEST(1u));
    T_MIX(h, _Generic((int)0, int: _Generic(1.0, double: 41, default: 0),
                      default: 0));
    return h;
}

static t_u64 c705(void)
{
    typeof(int[3]) arr3 = { 1, 2, 3 };
    const int cval = 5;
    typeof(cval) c2 = 6;
    typeof_unqual(cval) c3 = 7;
    const int * const p = &cval;
    typeof_unqual(p) q = &c3;
    int i = 1;
    typeof(i++) j = 3;
    t_u64 h = 0;
    c3 = 8;
    T_MIX(h, sizeof(arr3));
    T_MIX(h, arr3[2]);
    T_MIX(h, c2);
    T_MIX(h, c3);
    T_MIX(h, *p);
    T_MIX(h, *q);
    T_MIX(h, i);
    T_MIX(h, j);
    T_MIX(h, sizeof(typeof(arr3)));
    return h;
}

struct CS {
    int x;
    unsigned bf : 3;
    int arr[2];
};

static t_u64 c706(void)
{
    auto a = 5;
    auto b = 2.5;
    auto c = 1u;
    constexpr int N = 3;
    constexpr struct CS cs = { 7, 5, { 1, 2 } };
    constexpr double CD = 0.1 + 0.2;
    t_u64 h = 0;
    static_assert(cs.x == 7 && N == 3, "constexpr aggregate");
#ifdef __MINICC__
    /* GCC 15.2 cannot fold a constexpr array element in a static assertion
     * ("expression in static assertion is not constant"), even though the
     * C23 constexpr object is fully constant-evaluated by MiniCC and Clang.
     * The runtime CASE below still checks the same element against every
     * oracle, so this compile-time assertion is only lost on the GCC branch. */
    static_assert(cs.arr[1] == 2, "constexpr array");
#endif
    T_MIX(h, N);
    T_MIX(h, cs.x);
    T_MIX(h, cs.bf);
    T_MIX(h, cs.arr[1]);
    T_MIX(h, CD == 0.1 + 0.2);
    T_MIX(h, sizeof(a));
    T_MIX(h, b == 2.5);
    T_MIX(h, c);
    return h;
}

enum E8 : uint8_t { E8_A = 250, E8_B = 255 };
enum S8 : int8_t { S8_A = -128, S8_B = 127 };
enum E16 : int16_t { E16_A = -30000, E16_B = 30000 };
enum U64 : uint64_t { U64_A = 0xFFFFFFFFFFFFFFF0ULL, U64_B = 1 };
enum S64 : int64_t { S64_A = -9000000000000000000LL };
enum EB : bool { EB_F = false, EB_T = true };
struct PE {
    enum E8 e;
    char c;
};

static t_u64 c707(void)
{
    t_u64 h = 0;
    enum E8 e = E8_A;
    T_MIX(h, sizeof(enum E8));
    T_MIX(h, sizeof(enum E16));
    T_MIX(h, sizeof(enum U64));
    T_MIX(h, sizeof(enum EB));
    T_MIX(h, sizeof(struct PE));
    T_MIX(h, (int)E8_A + 10);
    T_MIX(h, (int)S8_A);
    T_MIX(h, S8_A < S8_B);
    T_MIX(h, (int)E16_A + (int)E16_B);
    T_MIX(h, (t_u64)U64_A + 16);
    T_MIX(h, (long long)S64_A);
    T_MIX(h, EB_F == false);
    T_MIX(h, EB_T == true);
    e = (enum E8)((int)e + 10);
    T_MIX(h, (int)e);
    switch (e) {
    case E8_B:
        h += 1000;
        break;
    default:
        h += 7;
        break;
    }
    return h;
}

static t_u64 c708(void)
{
    _BitInt(3) s3 = 3;
    unsigned _BitInt(3) u3 = 7;
    _BitInt(13) s13 = -4096;
    unsigned _BitInt(13) u13 = 8191;
    t_u64 h = 0;
    s3 += 2;
    T_MIX(h, (int)s3);
    u3++;
    T_MIX(h, (int)u3);
    s13--;
    T_MIX(h, (int)s13);
    u13 += 2;
    T_MIX(h, (int)u13);
    T_MIX(h, (int)(u13 << 2));
    T_MIX(h, (int)(u13 / 3));
    T_MIX(h, (int)(u13 % 3));
    T_MIX(h, (int)(s13 >> 2));
    T_MIX(h, _Generic(5wb, _BitInt(4): 1, default: 0));
    T_MIX(h, _Generic(127wb, _BitInt(8): 1, default: 0));
    T_MIX(h, (int)(_BitInt(5))40);
    return h;
}

static t_u64 c709(void)
{
    _BitInt(37) s37 = -12345678901LL;
    _BitInt(37) p37 = 68719476735LL;
    unsigned _BitInt(65) u65 = (unsigned _BitInt(65))1 << 64;
    t_u64 h = 0;
    T_MIX(h, (long long)s37);
    T_MIX(h, (long long)(s37 / 7));
    T_MIX(h, (long long)(s37 % 7));
    T_MIX(h, (long long)(p37 / 3));
    T_MIX(h, (long long)(p37 * 2));
    T_MIX(h, (t_u64)(u65 >> 60));
    T_MIX(h, (t_u64)(u65 >> 64));
    u65 += (unsigned _BitInt(65))0xFFFFFFFFFFFFFFFFULL;
    T_MIX(h, (t_u64)(u65 >> 64));
    T_MIX(h, (t_u64)(u65 & 0xFFFFFFFFFFFFFFFFULL));
    return h;
}

static t_u64 c710(void)
{
    unsigned _BitInt(128) u = (unsigned _BitInt(128))1 << 100;
    _BitInt(128) s = -5;
    t_u64 h = 0;
    T_MIX(h, (t_u64)(u >> 64));
    T_MIX(h, (t_u64)(u >> 100));
    u += 0xFFFFFFFFFFFFFFFFuwb;
    T_MIX(h, (t_u64)(u & 0xFFFFFFFFFFFFFFFFULL));
    T_MIX(h, (t_u64)(u >> 64));
    T_MIX(h, (t_u64)(u / 3));
    T_MIX(h, (t_u64)(u % 3));
    T_MIX(h, (int)(s / 2));
    T_MIX(h, (int)(s % 2));
    T_MIX(h, (int)((_BitInt(128))-1 >> 120));
    T_MIX(h, (t_u64)((u << 10) >> 110));
    return h;
}

static t_u64 c711(void)
{
    int r = 0;
    long long ll = 0;
    unsigned int ur = 0;
    bool ov;
    t_u64 h = 0;
    ov = ckd_add(&r, 2147483647, 1);
    T_MIX(h, ov);
    T_MIX(h, r);
    ov = ckd_add(&r, 1, 2);
    T_MIX(h, ov);
    T_MIX(h, r);
    ov = ckd_mul(&ll, 1000000000LL, 1000000000LL);
    T_MIX(h, ov);
    T_MIX(h, ll);
    ov = ckd_mul(&ll, 4000000000LL, 4000000000LL);
    T_MIX(h, ov);
    ov = ckd_sub(&ur, 0u, 1u);
    T_MIX(h, ov);
    T_MIX(h, ur);
    ov = ckd_add(&ur, 0xFFFFFFFFu, 1u);
    T_MIX(h, ov);
    T_MIX(h, ur);
    ov = ckd_add(&ur, 1, 2u);
    T_MIX(h, ov);
    T_MIX(h, ur);
    return h;
}

static t_u64 c712(void)
{
    unsigned int vals[5] = { 0u, 1u, 0x80000000u, 0xF0F0u, 0xFFFFFFFFu };
    t_u64 h = 0;
    int i;
    for (i = 0; i < 5; i++) {
        unsigned int v = vals[i];
        T_MIX(h, T_LZ(v));
        T_MIX(h, T_LO(v));
        T_MIX(h, T_TZ(v));
        T_MIX(h, T_TO(v));
        T_MIX(h, T_FLZ(v));
        T_MIX(h, T_FLO(v));
        T_MIX(h, T_FTZ(v));
        T_MIX(h, T_FTO(v));
        T_MIX(h, T_CZ(v));
        T_MIX(h, T_CO(v));
        T_MIX(h, T_HSB(v));
        T_MIX(h, T_BW(v));
        T_MIX(h, T_BF(v));
        T_MIX(h, T_BC(v));
    }
    return h;
}

static t_u64 c713(void)
{
    _Atomic int a = 1;
    int old;
    int expected;
    bool ok;
    t_u64 h = 0;
    old = atomic_fetch_add(&a, 5);
    T_MIX(h, old);
    T_MIX(h, (int)a);
    old = atomic_fetch_sub(&a, 2);
    T_MIX(h, old);
    T_MIX(h, (int)a);
    old = atomic_exchange(&a, 9);
    T_MIX(h, old);
    T_MIX(h, (int)a);
    expected = 9;
    ok = atomic_compare_exchange_strong(&a, &expected, 12);
    T_MIX(h, ok);
    T_MIX(h, (int)a);
    expected = 99;
    ok = atomic_compare_exchange_strong(&a, &expected, 1);
    T_MIX(h, ok);
    T_MIX(h, expected);
    T_MIX(h, (int)a);
    a += 3;
    a++;
    T_MIX(h, (int)a);
    return h;
}

struct P {
    int x;
    int y;
};

static t_u64 c714(void)
{
    int s = {};
    struct P p = {};
    int n = 2;
    int m = 3;
    int v[n][m] = {};
    int arr[4] = {};
    t_u64 h = 0;
    int i, j;
    T_MIX(h, s);
    T_MIX(h, p.x);
    T_MIX(h, p.y);
    T_MIX(h, sizeof(v));
    for (i = 0; i < n; i++)
        for (j = 0; j < m; j++)
            T_MIX(h, v[i][j]);
    for (i = 0; i < 4; i++)
        T_MIX(h, arr[i]);
    v[1][2] = 9;
    T_MIX(h, v[1][2]);
    return h;
}

static void h_bin(char *out, unsigned int v)
{
    char tmp[40];
    int n = 0;
    out[0] = '0';
    out[1] = 'b';
    if (v == 0) {
        out[2] = '0';
        out[3] = '\0';
        return;
    }
    while (v != 0) {
        tmp[n++] = (char)('0' + (int)(v & 1u));
        v >>= 1;
    }
    {
        int i;
        int k = 2;
        for (i = n - 1; i >= 0; i--)
            out[k++] = tmp[i];
        out[k] = '\0';
    }
}

static t_u64 c715(void)
{
    char b1[64];
    char b2[64];
    t_u64 h = 0;
#if defined(__MINICC__) || defined(__GLIBC__)
    /* ISO C23 7.23.6.1: %b converts an unsigned integer to base 2, and the
     * # flag prefixes a nonzero conversion with 0b. */
    snprintf(b1, sizeof(b1), "%#b", (unsigned)5);
    snprintf(b2, sizeof(b2), "%b", (unsigned)10);
#else
    h_bin(b1, 5);
    {
        char tmp[64];
        int i;
        h_bin(tmp, 10);
        for (i = 0; tmp[i + 2] != '\0'; i++)
            b2[i] = tmp[i + 2];
        b2[i] = '\0';
    }
#endif
    T_CASE_S(715001, b1);
    T_CASE_S(715002, b2);
    T_MIX(h, b1[2]);
    T_MIX(h, b2[0]);
    return h;
}

static t_u64 c716(void)
{
    t_u64 h = 0;
#if defined(__MINICC__) || defined(__GLIBC__)
    unsigned int v = 0;
    unsigned int w = 0;
    int r1 = sscanf("0b1011", "%b", &v);
    int r2 = sscanf("111", "%b", &w);
    T_MIX(h, r1);
    T_MIX(h, v);
    T_MIX(h, r2);
    T_MIX(h, w);
#else
    /* Reference: "0b1011" parses as 1011 base 2 = 11, "111" = 7. */
    T_MIX(h, 1);
    T_MIX(h, 11);
    T_MIX(h, 1);
    T_MIX(h, 7);
#endif
    return h;
}

static int g717(int x)
{
    int r = x;
    {
        if (r > 0)
            goto out;
        r = 5;
    out:
    }
    return r;
}

static int h717(int x)
{
    int r = x;
    goto mid;
    r = 100;
mid:
    int a = 5;
    r += a;
    return r;
}

static t_u64 c717(void)
{
    t_u64 h = 0;
    T_MIX(h, g717(7));
    T_MIX(h, g717(-2));
    T_MIX(h, h717(3));
    return h;
}

static int f718(int a, int, double)
{
    return a + 1;
}

static double g718(double x, int, int)
{
    return x * 2.0;
}

static t_u64 c718(void)
{
    t_u64 h = 0;
    T_MIX(h, f718(1, 2, 3.0));
    T_MIX(h, t_dbits(g718(1.25, 7, 8)));
    return h;
}

static t_u64 c719(void)
{
    constexpr double C1 = 0.1 + 0.2;
    constexpr float C2 = 1.0f / 3.0f;
    constexpr int C3 = (int)3.9;
    t_u64 h = 0;
    static_assert(C1 > 0.3 && C1 < 0.3001, "double constexpr");
    static_assert(C2 > 0.333f && C2 < 0.334f, "float constexpr");
    static_assert((int)-3.9 == -3, "trunc toward zero");
    T_MIX(h, C3);
    T_MIX(h, C1 == 0.1 + 0.2);
    T_MIX(h, t_fbits(C2));
    T_MIX(h, sizeof(C2));
    return h;
}

static t_u64 c720(void)
{
    int x = 4;
    int *p = nullptr;
    void *vp = nullptr;
    nullptr_t nt = nullptr;
    bool b = (p == nullptr);
    t_u64 h = 0;
    T_MIX(h, p == nullptr);
    T_MIX(h, vp == 0);
    T_MIX(h, nt == nullptr);
    T_MIX(h, b);
    T_MIX(h, _Generic(nullptr, nullptr_t: 1, default: 0));
    p = &x;
    T_MIX(h, *p);
    p = nullptr;
    T_MIX(h, p == 0);
    return h;
}

int main(void)
{
    T_CASE(701, c701());
    T_CASE(702, c702());
    T_CASE(703, c703());
    T_CASE(704, c704());
    T_CASE(705, c705());
    T_CASE(706, c706());
    T_CASE(707, c707());
    T_CASE(708, c708());
    T_CASE(709, c709());
    T_CASE(710, c710());
    T_CASE(711, c711());
    T_CASE(712, c712());
    T_CASE(713, c713());
    T_CASE(714, c714());
    T_CASE(715, c715());
    T_CASE(716, c716());
    T_CASE(717, c717());
    T_CASE(718, c718());
    T_CASE(719, c719());
    T_CASE(720, c720());
    t_done(7);
    return 0;
}
