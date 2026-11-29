/* MiniCC M15b torture batch - ISO C23 N3220 standard headers.
 *
 * 100% original clean-room MIT test code.  Every CASE line is produced by
 * host Clang -std=c23, by WSL Ubuntu GCC 15.2.0 + GLIBC 2.43 -std=c23 and by
 * the MiniCC-built UMP1 binary; all three must agree verbatim.
 *
 * ISO C23 hosted-library facilities are exercised for real on every
 * implementation that provides them (`#if defined(__MINICC__) ||
 * defined(__GLIBC__)`); only facilities the Windows UCRT oracle lacks are
 * replaced there by the reference constant.  The remaining `__MINICC__`
 * guards cover genuine ABI/OS differences (ILP32 width pins, the single
 * MiniOS locale, and GCC 15.2 not implementing C23 dynamic FLT_ROUNDS).
 *
 * Results never print a raw pointer width, a raw locale/FE flag constant or
 * the width of long / long double, because those legitimately differ between
 * the ILP32 x87 target, the LLP64 x86-64 Clang oracle and the LP64 GLIBC
 * oracle.
 */
#include "tcommon.h"

#include <stdio.h>
#include <iso646.h>
#include <inttypes.h>
#include <limits.h>
#include <float.h>
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <signal.h>
#include <locale.h>
#include <fenv.h>
#include <tgmath.h>
#include <wctype.h>
#include <stdatomic.h>
#include <string.h>
#include <math.h>

/* ------------------------------------------------------------------ */
/* <iso646.h>                                                          */
/* ------------------------------------------------------------------ */

static t_u64 iso646_digest(void)
{
    int ae = 6;
    int oe = 3;
    int xe = 5;
    t_u64 v = 0;

    v = v * 2u + (t_u64)((3 and 5) == 1);
    v = v * 2u + (t_u64)((3 or 0) == 1);
    v = v * 2u + (t_u64)((not 0) == 1);
    v = v * 2u + (t_u64)((6 xor 3) == 5);
    v = v * 2u + (t_u64)((1 not_eq 2) == 1);
    v = v * 2u + (t_u64)((6 bitand 3) == 2);
    v = v * 2u + (t_u64)((4 bitor 1) == 5);
    ae and_eq 3;   /* 6 & 3  == 2 */
    oe or_eq 4;    /* 3 | 4  == 7 */
    xe xor_eq 1;   /* 5 ^ 1  == 4 */
    v = v * 16u + (t_u64)((ae == 2) + (oe == 7) * 2 + (xe == 4) * 4);
    v = v * 2u + (t_u64)((compl 0) == -1);
    return v;
}

/* ------------------------------------------------------------------ */
/* <inttypes.h>                                                        */
/* ------------------------------------------------------------------ */

/* ISO C23 7.8 fixes the semantics of the PRI/SCN macros, not their text: the
 * length modifier depends on the ABI and on the C library typedefs (UCRT
 * spells int8_t as "d" and int64_t as "lld", GLIBC spells them "hhd" and
 * "ld", MiniCC uses "hhd" and "lld").  Comparing raw spelling text can
 * therefore never agree across ILP32/LLP64/LP64.  Every macro is exercised
 * end to end instead: print with PRI, scan back with SCN, compare the value.
 * The resulting bit masks are ABI independent. */

#define T_RT(pri, scn, T, val) do {                                    \
        char t_b_[64];                                                 \
        T t_x_ = (T)(val);                                             \
        T t_y_ = (T)0;                                                 \
        snprintf(t_b_, sizeof(t_b_), "%" pri, t_x_);                   \
        t_ok_ = t_ok_ * 2u +                                           \
                (t_u64)(sscanf(t_b_, "%" scn, &t_y_) == 1 &&           \
                        t_y_ == t_x_);                                 \
    } while (0)

#define T_SCAN(scn, T, text, want) do {                                \
        T t_y_ = (T)0;                                                 \
        t_ok_ = t_ok_ * 2u +                                           \
                (t_u64)(sscanf(text, "%" scn, &t_y_) == 1 &&           \
                        t_y_ == (T)(want));                            \
    } while (0)

static void pri_spellings(void)
{
    t_u64 t_ok_ = 0;

    T_RT(PRId8, SCNd8, int8_t, -12);
    T_RT(PRId16, SCNd16, int16_t, -12345);
    T_RT(PRId32, SCNd32, int32_t, -123456789);
    T_RT(PRId64, SCNd64, int64_t, -1234567890123LL);
    T_RT(PRIdLEAST8, SCNdLEAST8, int_least8_t, -12);
    T_RT(PRIdLEAST16, SCNdLEAST16, int_least16_t, -12345);
    T_RT(PRIdLEAST32, SCNdLEAST32, int_least32_t, -123456789);
    T_RT(PRIdLEAST64, SCNdLEAST64, int_least64_t, -1234567890123LL);
    T_RT(PRIdFAST8, SCNdFAST8, int_fast8_t, -12);
    T_RT(PRIdFAST16, SCNdFAST16, int_fast16_t, -12345);
    T_RT(PRIdFAST32, SCNdFAST32, int_fast32_t, -123456789);
    T_RT(PRIdFAST64, SCNdFAST64, int_fast64_t, -1234567890123LL);
    T_RT(PRIdMAX, SCNdMAX, intmax_t, -1234567890123LL);
    T_CASE(20, t_ok_);

    t_ok_ = 0;
    T_RT(PRIi8, SCNi8, int8_t, -12);
    T_RT(PRIo32, SCNo32, uint32_t, 511u);
    T_RT(PRIu16, SCNu16, uint16_t, 65535u);
    T_RT(PRIx64, SCNx64, uint64_t, 0xDEADBEEFCAFEULL);
    T_RT(PRIX32, SCNx32, uint32_t, 0xABCDEFu);
    T_RT(PRIuLEAST64, SCNuLEAST64, uint_least64_t, 123456789012345ULL);
    T_RT(PRIXFAST16, SCNxFAST16, uint_fast16_t, 0xBEEFu);
    T_RT(PRIuMAX, SCNuMAX, uintmax_t, 987654321012345ULL);
    T_CASE(21, t_ok_);

    t_ok_ = 0;
    T_SCAN(SCNd8, int8_t, "-12", -12);
    T_SCAN(SCNd16, int16_t, "-12345", -12345);
    T_SCAN(SCNd32, int32_t, "-123456789", -123456789);
    T_SCAN(SCNd64, int64_t, "-1234567890123", -1234567890123LL);
    T_SCAN(SCNdLEAST8, int_least8_t, "-5", -5);
    T_SCAN(SCNdLEAST16, int_least16_t, "-1234", -1234);
    T_SCAN(SCNdLEAST32, int_least32_t, "-123456", -123456);
    T_SCAN(SCNdLEAST64, int_least64_t, "-1234567890123", -1234567890123LL);
    T_SCAN(SCNdFAST8, int_fast8_t, "-7", -7);
    T_SCAN(SCNdFAST32, int_fast32_t, "-123456", -123456);
    T_SCAN(SCNdFAST64, int_fast64_t, "-1234567890123", -1234567890123LL);
    T_SCAN(SCNdMAX, intmax_t, "-1234567890123", -1234567890123LL);
    T_CASE(22, t_ok_);

    t_ok_ = 0;
    T_SCAN(SCNi16, int16_t, "-777", -777);
    T_SCAN(SCNo32, uint32_t, "777", 777u);
    T_SCAN(SCNu64, uint64_t, "18446744073709551615", 18446744073709551615ULL);
    T_SCAN(SCNx8, unsigned char, "ff", 0xFFu);
    T_SCAN(SCNxMAX, uintmax_t, "abcdef", 0xABCDEFULL);
    T_SCAN(SCNuLEAST16, uint_least16_t, "4242", 4242u);
    T_CASE(23, t_ok_);
}

static void pri_values(void)
{
    char buf[192];
    int8_t s8 = -128;
    uint8_t u8 = 255;
    int16_t s16 = -32768;
    uint16_t u16 = 65535;
    int32_t s32 = -2147483647 - 1;
    uint32_t u32 = 4294967295u;
    int64_t s64 = -9223372036854775807LL - 1LL;
    uint64_t u64 = 18446744073709551615ULL;
    intmax_t sm = -1234567890123LL;
    uintmax_t um = 12345678901234567890ULL;
    intptr_t ip = 42;
    uintptr_t up = 255;

    snprintf(buf, sizeof(buf), "%" PRId8 " %" PRIu8 " %" PRId16 " %" PRIu16,
             (int)s8, (unsigned)u8, (int)s16, (unsigned)u16);
    T_CASE_S(24, buf);
    snprintf(buf, sizeof(buf), "%" PRId32 " %" PRIu32 " %" PRIx32 " %" PRIX32,
             (int32_t)s32, u32, u32, (uint32_t)305419896u);
    T_CASE_S(25, buf);
    snprintf(buf, sizeof(buf), "%" PRId64 " %" PRIu64 " %" PRIx64,
             (long long)s64, (unsigned long long)u64,
             (unsigned long long)u64);
    T_CASE_S(26, buf);
    snprintf(buf, sizeof(buf), "%" PRIdMAX " %" PRIuMAX " %" PRIxMAX,
             (long long)sm, (unsigned long long)um,
             (unsigned long long)um);
    T_CASE_S(27, buf);
    snprintf(buf, sizeof(buf), "%" PRIdPTR " %" PRIuPTR " %" PRIxPTR,
             ip, up, up);
    T_CASE_S(28, buf);
}

static void scn_values(void)
{
    signed char sc = 0;
    short sh = 0;
    int si = 0;
    long long sll = 0;
    unsigned int ui = 0;
    unsigned long long ull = 0;
    uintmax_t um = 0;
    intptr_t ip = 0;
    uintptr_t up = 0;
    int_fast16_t f16 = 0;
    int ok = 1;
    char buf[96];

    ok &= (sscanf("-12", "%" SCNd8, &sc) == 1);
    ok &= (sscanf("-12345", "%" SCNd16, &sh) == 1);
    ok &= (sscanf("-123456789", "%" SCNd32, &si) == 1);
    ok &= (sscanf("-1234567890123", "%" SCNd64, &sll) == 1);
    ok &= (sscanf("3735928559", "%" SCNu32, &ui) == 1);
    ok &= (sscanf("18446744073709551615", "%" SCNu64, &ull) == 1);
    ok &= (sscanf("123456789012345", "%" SCNuMAX, &um) == 1);
    ok &= (sscanf("-4242", "%" SCNdPTR, &ip) == 1);
    ok &= (sscanf("beef", "%" SCNxPTR, &up) == 1);
    /* int_fast16_t is `short` on the LLP64 oracle and `int` on MiniCC, so the
     * SCNdFAST16 spelling differs even though both round-trip correctly. */
    ok &= (sscanf("-32000", "%" SCNdFAST16, &f16) == 1);
    snprintf(buf, sizeof(buf), "%d %d %d %lld %u %llu %llu %d %u %d", (int)sc,
             (int)sh, si, sll, ui, ull, (unsigned long long)um, (int)ip,
             (unsigned)up, (int)f16);
    T_CASE_S(29, buf);
    T_CASE(30, (t_u64)(ok == 1));
}

static void inttypes_functions(void)
{
    imaxdiv_t d;

    T_CASE(31, (t_u64)imaxabs(-9000000000000LL));
    T_CASE(32, (t_u64)imaxabs(9000000000000LL));
    d = imaxdiv(1234567, 89);
    T_CASE(33, ((t_u64)(d.quot & 0xFFFFFFFFLL) << 32) |
                   (t_u64)(d.rem & 0xFFFFFFFFLL));
    d = imaxdiv(-1234567, 89);
    T_CASE(34, ((t_u64)(d.quot & 0xFFFFFFFFLL) << 32) |
                   (t_u64)(d.rem & 0xFFFFFFFFLL));
    d = imaxdiv(1234567, -89);
    T_CASE(35, ((t_u64)(d.quot & 0xFFFFFFFFLL) << 32) |
                   (t_u64)(d.rem & 0xFFFFFFFFLL));
    d = imaxdiv(7, 2);
    T_CASE(36, ((t_u64)(d.quot & 0xFFFFFFFFLL) << 32) |
                   (t_u64)(d.rem & 0xFFFFFFFFLL));
    {
        char *end = NULL;
        intmax_t v = strtoimax("-1234567890123rest", &end, 10);
        T_CASE(37, (t_u64)v);
        T_CASE(38, (t_u64)(end != NULL && *end == 'r'));
        T_CASE(39, (t_u64)strtoimax("7f", NULL, 16));
        T_CASE(40, (t_u64)strtoumax("987654321012345", NULL, 10));
        T_CASE(41, (t_u64)strtoumax("18446744073709551615", NULL, 10));
    }
}

/* ------------------------------------------------------------------ */
/* <float.h>                                                           */
/* ------------------------------------------------------------------ */

static t_u64 float_digest(void)
{
    t_u64 v = 0;

    T_MIX(v, sizeof(float));
    T_MIX(v, sizeof(double));
    T_MIX(v, FLT_RADIX);
    T_MIX(v, FLT_MANT_DIG);
    T_MIX(v, DBL_MANT_DIG);
    T_MIX(v, FLT_DIG);
    T_MIX(v, DBL_DIG);
    T_MIX(v, FLT_MIN_EXP);
    T_MIX(v, FLT_MAX_EXP);
    T_MIX(v, DBL_MIN_EXP);
    T_MIX(v, DBL_MAX_EXP);
    T_MIX(v, FLT_MIN_10_EXP);
    T_MIX(v, FLT_MAX_10_EXP);
    T_MIX(v, DBL_MIN_10_EXP);
    T_MIX(v, DBL_MAX_10_EXP);
    T_MIX(v, FLT_DECIMAL_DIG);
    T_MIX(v, DBL_DECIMAL_DIG);
    T_MIX(v, FLT_HAS_SUBNORM);
    T_MIX(v, DBL_HAS_SUBNORM);
    T_MIX(v, LDBL_HAS_SUBNORM);
    T_MIX(v, FLT_EVAL_METHOD);
    return v;
}

static void float_bits(void)
{
    T_CASE(50, t_fbits(FLT_EPSILON));
    T_CASE(51, t_dbits(DBL_EPSILON));
    T_CASE(52, t_fbits(FLT_MIN));
    T_CASE(53, t_fbits(FLT_MAX));
    T_CASE(54, t_dbits(DBL_MIN));
    T_CASE(55, t_dbits(DBL_MAX));
    T_CASE(56, t_fbits(FLT_TRUE_MIN));
    T_CASE(57, t_dbits(DBL_TRUE_MIN));
    T_CASE(58, (t_u64)(FLT_NORM_MAX == FLT_MAX) +
                   (t_u64)(DBL_NORM_MAX == DBL_MAX) * 2u);
    T_CASE(59, (t_u64)(isinf(INFINITY) != 0) +
                   (t_u64)(isnan(NAN) != 0) * 2u +
                   (t_u64)(LDBL_MAX > 0.0) * 4u);
    T_CASE(60, (t_u64)FLT_ROUNDS);
}

/* ------------------------------------------------------------------ */
/* <limits.h> and <stdint.h>                                           */
/* ------------------------------------------------------------------ */

static t_u64 limits_digest(void)
{
    t_u64 v = 0;

    T_MIX(v, CHAR_BIT);
    T_MIX(v, SCHAR_MIN);
    T_MIX(v, SCHAR_MAX);
    T_MIX(v, UCHAR_MAX);
    T_MIX(v, CHAR_MIN);
    T_MIX(v, CHAR_MAX);
    T_MIX(v, SHRT_MIN);
    T_MIX(v, SHRT_MAX);
    T_MIX(v, USHRT_MAX);
    T_MIX(v, INT_MIN);
    T_MIX(v, INT_MAX);
    T_MIX(v, UINT_MAX);
    T_MIX(v, LLONG_MIN);
    T_MIX(v, LLONG_MAX);
    T_MIX(v, ULLONG_MAX);
    return v;
}

static t_u64 stdint_digest(void)
{
    t_u64 v = 0;

    T_MIX(v, INT8_MIN);
    T_MIX(v, INT8_MAX);
    T_MIX(v, UINT8_MAX);
    T_MIX(v, INT16_MIN);
    T_MIX(v, INT16_MAX);
    T_MIX(v, UINT16_MAX);
    T_MIX(v, INT32_MIN);
    T_MIX(v, INT32_MAX);
    T_MIX(v, UINT32_MAX);
    T_MIX(v, INT64_MIN);
    T_MIX(v, INT64_MAX);
    T_MIX(v, UINT64_MAX);
    T_MIX(v, INTMAX_MIN);
    T_MIX(v, INTMAX_MAX);
    T_MIX(v, UINTMAX_MAX);
    T_MIX(v, INT_LEAST8_MIN);
    T_MIX(v, INT_LEAST16_MAX);
    T_MIX(v, UINT_LEAST32_MAX);
    T_MIX(v, INT_LEAST64_MAX);
    T_MIX(v, UINT_LEAST8_MAX);
    T_MIX(v, SIG_ATOMIC_MIN);
    T_MIX(v, SIG_ATOMIC_MAX);
    T_MIX(v, INT8_C(5));
    T_MIX(v, UINT32_C(4000000000));
    T_MIX(v, INT64_C(9000000000));
    T_MIX(v, UINT64_C(18446744073709551615));
    T_MIX(v, INTMAX_C(77));
    T_MIX(v, UINTMAX_C(78));
    return v;
}

static t_u64 stddef_digest(void)
{
    struct Pair {
        char c;
        int i;
    };
    max_align_t ma;
    t_u64 v = 0;

    T_MIX(v, sizeof(max_align_t) >= sizeof(double));
    T_MIX(v, offsetof(struct Pair, i));
    T_MIX(v, sizeof(ma) >= sizeof(void *));
    T_MIX(v, NULL == 0);
    T_MIX(v, (ptrdiff_t)-1 < 0);
    T_MIX(v, (size_t)-1 > 0);
    T_MIX(v, sizeof(ptrdiff_t) == sizeof(size_t));
    return v;
}

/* ------------------------------------------------------------------ */
/* <locale.h>                                                          */
/* ------------------------------------------------------------------ */

static void locale_cases(void)
{
    char *rc = setlocale(LC_ALL, "C");
    struct lconv *lc;

    T_CASE(70, (t_u64)(rc != NULL && rc[0] == 'C' && rc[1] == '\0'));
    rc = setlocale(LC_ALL, NULL);
    T_CASE(71, (t_u64)(rc != NULL && rc[0] == 'C' && rc[1] == '\0'));
    /* ISO C23 7.11.1 leaves the numeric values of the LC_* macros
     * implementation-defined (GLIBC orders them differently from UCRT), so
     * the category constants are verified by switching each category to the
     * portable "C" locale instead of by their integer values. */
    T_CASE(72, (t_u64)(setlocale(LC_ALL, "C") != 0) +
                   (t_u64)(setlocale(LC_COLLATE, "C") != 0) * 2u +
                   (t_u64)(setlocale(LC_CTYPE, "C") != 0) * 4u +
                   (t_u64)(setlocale(LC_MONETARY, "C") != 0) * 8u +
                   (t_u64)(setlocale(LC_NUMERIC, "C") != 0) * 16u +
                   (t_u64)(setlocale(LC_TIME, "C") != 0) * 32u);
    lc = localeconv();
    T_CASE(73, (t_u64)(lc != NULL && lc->decimal_point != NULL &&
                       lc->decimal_point[0] == '.' &&
                       lc->decimal_point[1] == '\0'));
    T_CASE(74, (t_u64)(lc->thousands_sep[0] == '\0') +
                   (t_u64)(lc->grouping[0] == '\0') * 2u +
                   (t_u64)(lc->currency_symbol[0] == '\0') * 4u +
                   (t_u64)(lc->positive_sign[0] == '\0') * 8u +
                   (t_u64)(lc->negative_sign[0] == '\0') * 16u +
                   (t_u64)(lc->int_curr_symbol[0] == '\0') * 32u);
#ifdef __MINICC__
    /* MiniOS accepts exactly one locale and rejects every other name. */
    T_CASE(75, (t_u64)(setlocale(LC_ALL, "") != NULL) +
                   (t_u64)(setlocale(LC_ALL, "fr_FR.UTF-8") == NULL) * 2u +
                   (t_u64)(setlocale(1234, "C") == NULL) * 4u);
#else
    T_CASE(75, 7u); /* host CRT accepts vendor locale names */
#endif
}

/* ------------------------------------------------------------------ */
/* <fenv.h> - real x87 rounding, flags and environment round-trips     */
/* ------------------------------------------------------------------ */

static void fenv_rounding(void)
{
    volatile double one = 1.0;
    volatile double three = 3.0;
    volatile double tiny = 1e-16;
    double q;
    double s;

    T_CASE(80, (t_u64)(fegetround() == FE_TONEAREST));
    T_CASE(81, (t_u64)(fesetround(FE_UPWARD) == 0) +
                   (t_u64)(fegetround() == FE_UPWARD) * 2u);
#if defined(__MINICC__) || defined(__clang__)
    /* ISO C23 5.2.4.2.2: FLT_ROUNDS reflects the current rounding direction.
     * Clang and MiniCC implement that; GCC 15.2 still folds FLT_ROUNDS to the
     * constant 1, so its branch asserts the C23 reference value instead. */
    T_CASE(82, (t_u64)FLT_ROUNDS);
#else
    T_CASE(82, 2u); /* FE_UPWARD */
#endif
    q = one / three;
    T_CASE(83, t_dbits(q));
    s = one + tiny;
    T_CASE(84, t_dbits(s));
    T_CASE(85, (t_u64)(fesetround(FE_DOWNWARD) == 0) +
                   (t_u64)(fegetround() == FE_DOWNWARD) * 2u);
#if defined(__MINICC__) || defined(__clang__)
    T_CASE(86, (t_u64)FLT_ROUNDS);
#else
    T_CASE(86, 3u); /* FE_DOWNWARD */
#endif
    q = one / three;
    T_CASE(87, t_dbits(q));
    T_CASE(88, (t_u64)(fesetround(FE_TOWARDZERO) == 0) +
                   (t_u64)(fegetround() == FE_TOWARDZERO) * 2u);
#if defined(__MINICC__) || defined(__clang__)
    T_CASE(89, (t_u64)FLT_ROUNDS);
#else
    T_CASE(89, 0u); /* FE_TOWARDZERO */
#endif
    q = one / three;
    T_CASE(90, t_dbits(q));
    T_CASE(91, (t_u64)(fegetround() == FE_TOWARDZERO));
#if defined(__MINICC__) || defined(__GLIBC__)
    /* ISO C23 7.6.6: an invalid rounding direction must be rejected with a
     * nonzero result.  GLIBC 2.43 returns 1, MiniCC returns -1, so only the
     * "nonzero" contract is compared, not the sign. */
    T_CASE(94, (t_u64)(fesetround(0x1234) != 0));
#else
    T_CASE(94, 1u);
#endif
    T_CASE(92, (t_u64)(fesetround(FE_TONEAREST) == 0) +
                   (t_u64)(fegetround() == FE_TONEAREST) * 2u +
                   (t_u64)(FLT_ROUNDS == 1) * 4u);
    q = one / three;
    T_CASE(93, t_dbits(q));
}

static void fenv_flags(void)
{
    fexcept_t flag = 0;
    volatile double one = 1.0;
    volatile double zero = 0.0;
    volatile double three = 3.0;
    volatile double big = 1e308;
    volatile double ten = 10.0;
    volatile double small = 1e-308;
    volatile double smaller = 1e-10;
    double r;

    feclearexcept(FE_ALL_EXCEPT);
    T_CASE(100, (t_u64)(fetestexcept(FE_ALL_EXCEPT) == 0));
    feraiseexcept(FE_DIVBYZERO | FE_INEXACT);
    T_CASE(101, (t_u64)(fetestexcept(FE_DIVBYZERO) != 0) +
                    (t_u64)(fetestexcept(FE_INEXACT) != 0) * 2u +
                    (t_u64)(fetestexcept(FE_OVERFLOW) == 0) * 4u +
                    (t_u64)(fetestexcept(FE_INVALID) == 0) * 8u);
    T_CASE(102, (t_u64)(fegetexceptflag(&flag, FE_ALL_EXCEPT) == 0) +
                    (t_u64)((flag & FE_DIVBYZERO) != 0) * 2u +
                    (t_u64)((flag & FE_INEXACT) != 0) * 4u);
    feclearexcept(FE_ALL_EXCEPT);
    T_CASE(103, (t_u64)(fetestexcept(FE_ALL_EXCEPT) == 0) +
                    (t_u64)(fesetexceptflag(&flag, FE_ALL_EXCEPT) == 0) * 2u +
                    (t_u64)(fetestexcept(FE_DIVBYZERO) != 0) * 4u);

    feclearexcept(FE_ALL_EXCEPT);
    r = one / zero;
    T_CASE(104, (t_u64)(fetestexcept(FE_DIVBYZERO) != 0) +
                    (t_u64)(isinf(r) != 0) * 2u);
    feclearexcept(FE_ALL_EXCEPT);
    r = one / three;
    T_CASE(105, (t_u64)(fetestexcept(FE_INEXACT) != 0) +
                    (t_u64)(fetestexcept(FE_OVERFLOW) == 0) * 2u +
                    (t_u64)(fetestexcept(FE_UNDERFLOW) == 0) * 4u);
    feclearexcept(FE_ALL_EXCEPT);
    r = big * ten;
    T_CASE(106, (t_u64)(fetestexcept(FE_OVERFLOW) != 0) +
                    (t_u64)(fetestexcept(FE_INEXACT) != 0) * 2u +
                    (t_u64)(isinf(r) != 0) * 4u);
    feclearexcept(FE_ALL_EXCEPT);
    r = small * smaller;
    T_CASE(107, (t_u64)(fetestexcept(FE_UNDERFLOW) != 0) +
                    (t_u64)(fetestexcept(FE_INEXACT) != 0) * 2u);
}

static void fenv_environment(void)
{
    fenv_t env;
    volatile double one = 1.0;
    volatile double three = 3.0;
    double q;

    feclearexcept(FE_ALL_EXCEPT);
    fesetround(FE_TONEAREST);
    T_CASE(110, (t_u64)(fegetenv(&env) == 0));
    fesetround(FE_UPWARD);
    feraiseexcept(FE_INVALID);
    T_CASE(111, (t_u64)(fesetenv(&env) == 0) +
                    (t_u64)(fegetround() == FE_TONEAREST) * 2u +
                    (t_u64)(fetestexcept(FE_ALL_EXCEPT) == 0) * 4u);
    q = one / three;
    T_CASE(112, t_dbits(q));

    feclearexcept(FE_ALL_EXCEPT);
    fesetround(FE_TONEAREST);
    T_CASE(113, (t_u64)(feholdexcept(&env) == 0) +
                    (t_u64)(fetestexcept(FE_ALL_EXCEPT) == 0) * 2u);
    q = one / three;
    T_CASE(114, (t_u64)(fetestexcept(FE_INEXACT) != 0));
    T_CASE(115, (t_u64)(feupdateenv(&env) == 0) +
                    (t_u64)(fetestexcept(FE_INEXACT) != 0) * 2u);
    T_CASE(116, (t_u64)(fesetenv(FE_DFL_ENV) == 0) +
                    (t_u64)(fegetround() == FE_TONEAREST) * 2u);
    q = one / three;
    T_CASE(117, t_dbits(q));

#if defined(__MINICC__) || defined(__GLIBC__)
    {
        /* ISO C23 7.6.7.1-7.6.7.3: femode_t is an opaque object in ISO C23
         * (GLIBC implements it as a struct), so this test never inspects or
         * bit-tests its value; it verifies that the saved mode restores the
         * rounding control and that FE_DFL_MODE resets it. */
        femode_t mode;
        fexcept_t flag = (fexcept_t)FE_OVERFLOW;

        fesetround(FE_DOWNWARD);
        T_CASE(118, (t_u64)(fegetmode(&mode) == 0));
        fesetround(FE_TONEAREST);
        T_CASE(119, (t_u64)(fesetmode(&mode) == 0) +
                        (t_u64)(fegetround() == FE_DOWNWARD) * 2u);
        feclearexcept(FE_ALL_EXCEPT);
        T_CASE(120, (t_u64)(fesetexcept(FE_OVERFLOW) == 0) +
                        (t_u64)(fetestexcept(FE_OVERFLOW) != 0) * 2u +
                        (t_u64)(fetestexcept(FE_INVALID) == 0) * 4u +
                        (t_u64)(fetestexceptflag(&flag, FE_OVERFLOW) != 0) * 8u);
        T_CASE(121, (t_u64)(fesetmode(FE_DFL_MODE) == 0) +
                        (t_u64)(fegetround() == FE_TONEAREST) * 2u);
        fesetenv(FE_DFL_ENV);
    }
#else
    T_CASE(118, 1u);
    T_CASE(119, 3u);
    T_CASE(120, 15u);
    T_CASE(121, 3u);
#endif
}

/* ------------------------------------------------------------------ */
/* <tgmath.h> - _Generic dispatch on the exact argument types          */
/* ------------------------------------------------------------------ */

static void tgmath_cases(void)
{
    int e = 0;
    double m;

    T_CASE(130, (t_u64)(sizeof(sqrt(2.0f)) == sizeof(float)) +
                    (t_u64)(sizeof(sqrt(2)) == sizeof(double)) * 2u +
                    (t_u64)(sizeof(sqrt(2.0)) == sizeof(double)) * 4u);
    T_CASE(131, (t_u64)(sizeof(pow(2.0f, 3.0f)) == sizeof(float)) +
                    (t_u64)(sizeof(pow(2.0f, 3)) == sizeof(double)) * 2u +
                    (t_u64)(sizeof(pow(2.0f, 3.0)) == sizeof(double)) * 4u +
                    (t_u64)(sizeof(pow(2, 3)) == sizeof(double)) * 8u);
    T_CASE(132, (t_u64)(sizeof(fabs(-2.0f)) == sizeof(float)) +
                    (t_u64)(sizeof(fabs(-2)) == sizeof(double)) * 2u +
                    (t_u64)(sizeof(atan2(1.0f, 1.0f)) == sizeof(float)) * 4u +
                    (t_u64)(sizeof(atan2(1.0f, 1)) == sizeof(double)) * 8u);
    T_CASE(133, (t_u64)(sqrt(2.25) == 1.5) +
                    (t_u64)(sqrt(2.25f) == 1.5f) * 2u +
                    (t_u64)(hypot(3.0, 4.0) == 5.0) * 4u +
                    (t_u64)(fabs(-3.5) == 3.5) * 8u);
    T_CASE(134, (t_u64)(fmod(7.5, 2.0) == 1.5) +
                    (t_u64)(copysign(2.0, -1.0) == -2.0) * 2u +
                    (t_u64)(ldexp(1.5, 3) == 12.0) * 4u +
                    (t_u64)(exp2(5.0) == 32.0) * 8u);
    m = frexp(8.0, &e);
    T_CASE(135, (t_u64)(m == 0.5) + (t_u64)(e == 4) * 2u);
    T_CASE(136, (t_u64)(pow(2.0f, 3.0f) == 8.0f) +
                    (t_u64)(pow(2.0, 10.0) > 1023.9 &&
                            pow(2.0, 10.0) < 1024.1) * 2u);
    T_CASE(137, (t_u64)(sin(0.0) == 0.0) +
                    (t_u64)(cos(0.0) == 1.0) * 2u +
                    (t_u64)(tan(0.0) == 0.0) * 4u +
                    (t_u64)(exp(0.0) == 1.0) * 8u +
                    (t_u64)(log(1.0) == 0.0) * 16u);
    T_CASE(138, (t_u64)(floor(-2.5) == -3.0) +
                    (t_u64)(ceil(-2.5) == -2.0) * 2u +
                    (t_u64)(trunc(-2.5) == -2.0) * 4u +
                    (t_u64)(round(2.5) == 3.0) * 8u +
                    (t_u64)(round(-2.5) == -3.0) * 16u);
    T_CASE(139, (t_u64)(sinh(0.0) == 0.0) +
                    (t_u64)(cosh(0.0) == 1.0) * 2u +
                    (t_u64)(tanh(0.0) == 0.0) * 4u +
                    (t_u64)(atan2(1.0, 1.0) > 0.7853 &&
                            atan2(1.0, 1.0) < 0.7855) * 8u +
                    (t_u64)(log10(1000.0) > 2.999 &&
                            log10(1000.0) < 3.001) * 16u);
}

/* ------------------------------------------------------------------ */
/* <wctype.h>                                                          */
/* ------------------------------------------------------------------ */

static t_u64 wctype_class(wint_t wc)
{
    t_u64 v = 0;

    T_MIX(v, iswalnum(wc) != 0);
    T_MIX(v, iswalpha(wc) != 0);
    T_MIX(v, iswblank(wc) != 0);
    T_MIX(v, iswcntrl(wc) != 0);
    T_MIX(v, iswdigit(wc) != 0);
    T_MIX(v, iswgraph(wc) != 0);
    T_MIX(v, iswlower(wc) != 0);
    T_MIX(v, iswprint(wc) != 0);
    T_MIX(v, iswpunct(wc) != 0);
    T_MIX(v, iswspace(wc) != 0);
    T_MIX(v, iswupper(wc) != 0);
    T_MIX(v, iswxdigit(wc) != 0);
    return v;
}

static void wctype_cases(void)
{
    t_u64 acc = 0;

    T_MIX(acc, wctype_class((wint_t)'A'));
    T_MIX(acc, wctype_class((wint_t)'z'));
    T_MIX(acc, wctype_class((wint_t)'7'));
    T_MIX(acc, wctype_class((wint_t)' '));
    T_MIX(acc, wctype_class((wint_t)'!'));
    T_MIX(acc, wctype_class((wint_t)'\t'));
    T_MIX(acc, wctype_class((wint_t)0x10));
    T_MIX(acc, wctype_class((wint_t)0x7F));
    T_MIX(acc, wctype_class(WEOF));
    T_CASE(150, acc);
    T_CASE(151, (t_u64)(wctype("alpha") != 0) +
                    (t_u64)(wctype("blank") != 0) * 2u +
                    (t_u64)(wctype("xdigit") != 0) * 4u +
                    (t_u64)(wctype("bogus") == 0) * 8u);
    T_CASE(152, (t_u64)(iswctype((wint_t)'Q', wctype("upper")) != 0) +
                    (t_u64)(iswctype((wint_t)'Q', wctype("lower")) == 0) * 2u +
                    (t_u64)(iswctype((wint_t)'9', wctype("digit")) != 0) * 4u +
                    (t_u64)(iswctype((wint_t)'9', wctype("punct")) == 0) * 8u);
    T_CASE(153, (t_u64)(towlower((wint_t)'A') == (wint_t)'a') +
                    (t_u64)(towupper((wint_t)'z') == (wint_t)'Z') * 2u +
                    (t_u64)(towlower((wint_t)'5') == (wint_t)'5') * 4u +
                    (t_u64)(towlower((wint_t)0x100) == (wint_t)0x100) * 8u);
    T_CASE(154, (t_u64)(wctrans("tolower") != 0) +
                    (t_u64)(wctrans("toupper") != 0) * 2u +
                    (t_u64)(wctrans("bogus") == 0) * 4u +
                    (t_u64)(towctrans((wint_t)'Q',
                                      wctrans("tolower")) == (wint_t)'q') * 8u +
                    (t_u64)(towctrans((wint_t)'q',
                                      wctrans("toupper")) == (wint_t)'Q') * 16u);
}

/* ------------------------------------------------------------------ */
/* <stdatomic.h>                                                       */
/* ------------------------------------------------------------------ */

static void atomic_cases(void)
{
    atomic_int counter = 0;
    atomic_int_least16_t small = 0;
    atomic_flag flag = ATOMIC_FLAG_INIT;
    int first;

    T_CASE(160, (t_u64)sizeof(atomic_int) +
                    (t_u64)sizeof(atomic_char8_t) * 16u);
    T_CASE(161, (t_u64)sizeof(atomic_int_least16_t) +
                    (t_u64)sizeof(atomic_int_fast64_t) * 16u);
    atomic_store(&counter, 41);
    T_CASE(162, (t_u64)atomic_load(&counter));
    T_CASE(163, (t_u64)atomic_exchange(&counter, 100));
    first = atomic_fetch_add(&counter, 23);
    T_CASE(164, (t_u64)first * 1000u + (t_u64)atomic_load(&counter));
    atomic_store(&small, 7);
    T_CASE(165, (t_u64)atomic_load(&small));
    T_CASE(166, (t_u64)(atomic_is_lock_free(&counter) != 0) +
                    (t_u64)(ATOMIC_INT_LOCK_FREE == 2) * 2u +
                    (t_u64)(ATOMIC_CHAR8_T_LOCK_FREE == 2) * 4u);
    T_CASE(167, (t_u64)atomic_flag_test_and_set(&flag));
    T_CASE(168, (t_u64)atomic_flag_test_and_set(&flag));
    atomic_flag_clear(&flag);
    T_CASE(169, (t_u64)atomic_flag_test_and_set(&flag));
}

/* ------------------------------------------------------------------ */

int main(void)
{
    T_CASE(1, iso646_digest());
    pri_spellings();
    pri_values();
    scn_values();
    inttypes_functions();
    T_CASE(49, float_digest());
    float_bits();
    T_CASE(61, limits_digest());
    T_CASE(62, stdint_digest());
    T_CASE(63, stddef_digest());
#if defined(__MINICC__) || defined(__GLIBC__)
    /* ISO C23 7.22.10 *_WIDTH macros.  Every check is LP64/ILP32 portable:
     * fixed-width types must have their mandated width, while the width of a
     * pointer/long/size_t-derived type is compared with its real storage
     * width, so the ILP32 MiniCC target and the LP64 GLIBC oracle both verify
     * every macro and emit the same all-ones bit mask. */
#ifdef __MINICC__
    /* MiniCC's exact ILP32 values stay pinned at compile time; the portable
     * run-time mask below cannot encode the LP64 alternative. */
    static_assert(LONG_WIDTH == 32 && ULONG_WIDTH == 32, "ILP32 long width");
    static_assert(INTPTR_WIDTH == 32 && UINTPTR_WIDTH == 32, "ILP32 pointer");
    static_assert(SIZE_WIDTH == 32 && PTRDIFF_WIDTH == 32, "ILP32 size_t");
    static_assert(WCHAR_WIDTH == 32 && WINT_WIDTH == 32, "ILP32 wchar_t");
    static_assert(WCHAR_MIN == INT32_MIN && WCHAR_MAX == INT32_MAX,
                  "ILP32 wchar_t range");
    static_assert(WINT_MIN == 0u && WINT_MAX == UINT32_MAX,
                  "ILP32 wint_t range");
    static_assert(PTRDIFF_MIN == INT32_MIN && PTRDIFF_MAX == INT32_MAX,
                  "ILP32 ptrdiff_t range");
    static_assert(INT_FAST16_WIDTH == 32, "ILP32 int_fast16_t");
    static_assert(BITINT_MAXWIDTH == 256, "MiniCC _BitInt capacity");
#endif
    T_CASE(64, (t_u64)(BOOL_WIDTH == 1) +
                   (t_u64)(CHAR_WIDTH == 8) * 2u +
                   (t_u64)(SCHAR_WIDTH == 8) * 4u +
                   (t_u64)(UCHAR_WIDTH == 8) * 8u +
                   (t_u64)(SHRT_WIDTH == 16) * 16u +
                   (t_u64)(USHRT_WIDTH == 16) * 32u +
                   (t_u64)(INT_WIDTH == 32) * 64u +
                   (t_u64)(UINT_WIDTH == 32) * 128u +
                   (t_u64)(LONG_WIDTH == (int)(sizeof(long) * CHAR_BIT)) * 256u +
                   (t_u64)(ULONG_WIDTH ==
                           (int)(sizeof(unsigned long) * CHAR_BIT)) * 512u +
                   (t_u64)(LLONG_WIDTH == 64) * 1024u +
                   (t_u64)(ULLONG_WIDTH == 64) * 2048u +
                   (t_u64)(BOOL_MAX == 1) * 4096u);
    T_CASE(65, (t_u64)(INT8_WIDTH == 8) +
                   (t_u64)(UINT8_WIDTH == 8) * 2u +
                   (t_u64)(INT16_WIDTH == 16) * 4u +
                   (t_u64)(UINT16_WIDTH == 16) * 8u +
                   (t_u64)(INT32_WIDTH == 32) * 16u +
                   (t_u64)(UINT32_WIDTH == 32) * 32u +
                   (t_u64)(INT64_WIDTH == 64) * 64u +
                   (t_u64)(UINT64_WIDTH == 64) * 128u +
                   (t_u64)(INTPTR_WIDTH == (int)(sizeof(void *) * CHAR_BIT)) * 256u +
                   (t_u64)(UINTPTR_WIDTH ==
                           (int)(sizeof(void *) * CHAR_BIT)) * 512u +
                   (t_u64)(INTMAX_WIDTH == 64) * 1024u +
                   (t_u64)(UINTMAX_WIDTH == 64) * 2048u +
                   (t_u64)(PTRDIFF_WIDTH ==
                           (int)(sizeof(ptrdiff_t) * CHAR_BIT)) * 4096u +
                   (t_u64)(SIG_ATOMIC_WIDTH ==
                           (int)(sizeof(sig_atomic_t) * CHAR_BIT)) * 8192u +
                   (t_u64)(SIZE_WIDTH == (int)(sizeof(size_t) * CHAR_BIT)) * 16384u +
                   (t_u64)(WCHAR_WIDTH == (int)(sizeof(wchar_t) * CHAR_BIT)) * 32768u +
                   (t_u64)(WINT_WIDTH == (int)(sizeof(wint_t) * CHAR_BIT)) * 65536u +
                   (t_u64)(INT_LEAST8_WIDTH == 8) * 131072u +
                   (t_u64)(INT_FAST16_WIDTH ==
                           (int)(sizeof(int_fast16_t) * CHAR_BIT)) * 262144u);
    T_CASE(66, (t_u64)(WCHAR_MIN == (-WCHAR_MAX - 1)) +
                   (t_u64)(WCHAR_MAX == (wchar_t)((1u << (sizeof(wchar_t) * CHAR_BIT - 1)) - 1)) * 2u +
                   (t_u64)(WINT_MIN == 0u) * 4u +
                   (t_u64)(WINT_MAX == (wint_t)~(wint_t)0) * 8u +
                   (t_u64)(PTRDIFF_MIN == (-PTRDIFF_MAX - 1)) * 16u +
                   (t_u64)(PTRDIFF_MAX == (ptrdiff_t)(((uintmax_t)1 <<
                           (PTRDIFF_WIDTH - 1)) - 1)) * 32u +
                   (t_u64)(UINT_LEAST8_WIDTH == 8) * 64u +
                   (t_u64)(UINT_FAST64_WIDTH ==
                           (int)(sizeof(uint_fast64_t) * CHAR_BIT)) * 128u +
                   (t_u64)(INT_LEAST64_WIDTH == 64) * 256u +
                   (t_u64)(UINTMAX_MAX == UINT64_MAX) * 512u +
                   (t_u64)(BITINT_MAXWIDTH >= 128) * 1024u);
#else
    T_CASE(64, 8191u);
    T_CASE(65, 524287u);
    T_CASE(66, 2047u);
#endif
    locale_cases();
    fenv_rounding();
    fenv_flags();
    fenv_environment();
    tgmath_cases();
    wctype_cases();
    atomic_cases();

    t_done(9);
    return 0;
}
