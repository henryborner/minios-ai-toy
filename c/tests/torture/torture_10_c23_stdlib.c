/* MiniCC M15c torture batch - remaining ISO C23 hosted library gaps.
 *
 * 100% original clean-room MIT test code.  Every CASE line is produced by
 * host Clang -std=c23, by WSL Ubuntu GCC 15.2.0 + GLIBC 2.43 -std=c23 and by
 * the MiniCC-built UMP1 binary running in MiniOS; all three must agree.
 *
 * Every real ISO C23 library feature is exercised for real on both MiniCC and
 * GLIBC (`#if defined(__MINICC__) || defined(__GLIBC__)`): C23 strtol binary
 * prefixes, aligned_alloc/free_sized/free_aligned_sized, once_flag/call_once,
 * %wN printf/scanf, mbrtoc8/c8rtomb, timespec_getres, the const-preserving
 * string macros, isblank and the UTF-8 multibyte conversions.  The Windows
 * UCRT oracle prints the equivalent reference constant for the features it
 * lacks.  The remaining `__MINICC__` guards cover genuine OS/ABI or ISO
 * unspecified items (no command processor, the exact PRNG, MiniOS's 10 ms
 * clock, the once_flag representation, floating %wfN being undefined, and
 * GLIBC's legacy UTF-8 repertoire above U+10FFFF).
 *
 * Pointer widths and the width of long double are never printed, so the
 * ILP32 MiniCC target, the LLP64 x86-64 Clang oracle and the LP64 GLIBC
 * oracle stay comparable.
 */
#include "tcommon.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <float.h>
#include <time.h>
#include <uchar.h>
#include <wchar.h>
#include <math.h>
#include <tgmath.h>
#include <stdarg.h>
#include <stdint.h>
#include <locale.h>

/* ------------------------------------------------------------------ */
/* helpers                                                             */
/* ------------------------------------------------------------------ */

static t_u64 sgn(long v)
{
    if (v < 0)
        return (t_u64)-1;
    if (v > 0)
        return (t_u64)1;
    return 0;
}

/* Normalised classification predicates: the host <math.h> returns -1 for
 * t_isnan() and implementation-specific FP_* flag words, while MiniCC's runtime
 * returns 0/1 and small enum values.  All accumulate as exactly 0 or 1. */
static int t_isnan(double x)
{
    return fpclassify(x) == FP_NAN;
}

static int t_isinf(double x)
{
    return fpclassify(x) == FP_INFINITE;
}

static int t_isnormal(double x)
{
    return fpclassify(x) == FP_NORMAL;
}

static int t_signbit(double x)
{
    union {
        double d;
        t_u64 u;
    } bits;

    bits.d = x;
    return (int)(bits.u >> 63);
}

static void wtoa(const wchar_t *w, char *out, int max)
{
    int i = 0;
    while (w[i] && i < max - 1) {
        out[i] = (char)w[i];
        i++;
    }
    out[i] = 0;
}

/* ------------------------------------------------------------------ */
/* <ctype.h> and <errno.h>                                             */
/* ------------------------------------------------------------------ */

static void test_ctype_errno(void)
{
    t_u64 v = 0;

#if defined(__MINICC__) || defined(__GLIBC__)
    v = v * 2u + (t_u64)(isblank(' ') != 0);
    v = v * 2u + (t_u64)(isblank('\t') != 0);
    v = v * 2u + (t_u64)(isblank('\n') == 0);
    v = v * 2u + (t_u64)(isblank('a') == 0);
    v = v * 2u + (t_u64)(isblank(0) == 0);
    v = v * 2u + (t_u64)(EILSEQ == 84);
#else
    /* The UCRT host has no isblank() in <ctype.h> and EILSEQ is 42. */
    v = 0x3Fu; /* 111111: every predicate above is true there */
#endif
    T_CASE(1, v);
}

/* ------------------------------------------------------------------ */
/* <string.h>                                                          */
/* ------------------------------------------------------------------ */

static void test_string(void)
{
    char dst[8];
    char small[8];
    t_u64 v;
    const char *e0;
    const char *e1;
    const char *e2;
    const char *e3;
    size_t r1;
    size_t r2;
    size_t r3;

    v = 0;
    v = v * 4u + (sgn((long)strcoll("abc", "abc")) == 0);
    v = v * 4u + (sgn((long)strcoll("abc", "abd")) == (t_u64)-1);
    v = v * 4u + (sgn((long)strcoll("b", "a")) == 1);
    v = v * 4u + (sgn((long)strcoll("", "a")) == (t_u64)-1);
    T_CASE(3, v);

    memset(dst, 0x7F, sizeof(dst));
    memset(small, 0x7F, sizeof(small));
    r1 = strxfrm(dst, "abc", sizeof(dst));
    r2 = strxfrm(small, "abcdef", 4); /* return value only: truncated
                                       * buffer contents are unspecified */
    r3 = strxfrm(0, "abcdef", 0);
    v = 0;
    v = v * 2u + (t_u64)(r1 == 3);
    v = v * 2u + (t_u64)(strcmp(dst, "abc") == 0);
    v = v * 2u + (t_u64)(r2 == 6);
    v = v * 2u + (t_u64)(r3 == 6);
    T_CASE(4, v);

    e0 = strerror(0);
    e1 = strerror(ENOENT);
    e2 = strerror(ERANGE);
    e3 = strerror(123456);
    v = 0;
    v = v * 2u + (t_u64)(e0 != 0 && e0[0] != 0);
    v = v * 2u + (t_u64)(e1 != 0 && e1[0] != 0);
    v = v * 2u + (t_u64)(e2 != 0 && e2[0] != 0);
    v = v * 2u + (t_u64)(e3 != 0 && e3[0] != 0);
    v = v * 2u + (t_u64)(strcmp(e1, strerror(ENOENT)) == 0);
    T_CASE(5, v);

    /* ISO C23 7.26.5 const-preserving macros: the result types are the
     * compile-time oracle (the runtime values are checked afterwards). */
#if defined(__MINICC__) || defined(__GLIBC__)
    {
        const char *cs = "abcabc";
        char ms[8];

        strcpy(ms, "abcabc");
        v = 0;
        v = v * 2u + (t_u64)(_Generic(strchr(cs, 'a'),
                                      const char *: 1, char *: 0, default: 0));
        v = v * 2u + (t_u64)(_Generic(strchr(ms, 'a'),
                                      const char *: 0, char *: 1, default: 0));
        v = v * 2u + (t_u64)(_Generic(strrchr(cs, 'a'),
                                      const char *: 1, char *: 0, default: 0));
        v = v * 2u + (t_u64)(_Generic(strpbrk(cs, "b"),
                                      const char *: 1, char *: 0, default: 0));
        v = v * 2u + (t_u64)(_Generic(strstr(cs, "b"),
                                      const char *: 1, char *: 0, default: 0));
        v = v * 2u + (t_u64)(_Generic(memchr((const void *)cs, 'a', 3),
                                      const void *: 1, void *: 0, default: 0));
        v = v * 2u + (t_u64)(_Generic(memchr(ms, 'a', 3),
                                      const void *: 0, void *: 1, default: 0));
        T_CASE(28, v);
    }
#else
    /* The Windows CRT predates the C23 const-preserving macros: a
     * const char * + void * conditional collapses to const void *. */
    {
        const char *cs = "abcabc";
        char ms[8];
        v = 0;
        v = v * 2u + (t_u64)(_Generic((1 ? cs : (void *)1),
                                      const void *: 1, void *: 0, default: 0));
        v = v * 2u + (t_u64)(_Generic((1 ? ms : (void *)1),
                                      const void *: 0, void *: 1, default: 0));
        T_CASE(28, 0x7Fu);
    }
#endif
}

/* ------------------------------------------------------------------ */
/* <stdlib.h> numeric conversions                                      */
/* ------------------------------------------------------------------ */

static void test_strtod_family(void)
{
    char *end;
    const char *p;
    t_u64 v;
    long lv;
    long long llv;

    v = 0;
    v = v * 2u + (t_dbits(atof("3.5")) == t_dbits(3.5));
    v = v * 2u + (t_dbits(atof("-0.25")) == t_dbits(-0.25));
    v = v * 2u + (t_dbits(atof("  1e3")) == t_dbits(1000.0));
    v = v * 2u + (t_dbits(atof("+.125")) == t_dbits(0.125));
    v = v * 2u + (t_dbits(atof("not-a-number")) == t_dbits(0.0));
    T_CASE(6, v);

    lv = atol("  -123456");
    llv = atoll("9876543210");
    v = 0;
    v = v * 2u + (t_u64)(lv == -123456L);
    v = v * 2u + (t_u64)(llv == 9876543210LL);
    v = v * 2u + (t_u64)(atol("+77xyz") == 77L);
    v = v * 2u + (t_u64)(atoll("-0") == 0LL);
    v = v * 2u + (t_u64)(atol("xyz") == 0L);
    T_CASE(7, v);

    v = 0;
    v = v * 2u + (t_dbits((double)strtold("2.5", 0)) == t_dbits(2.5));
    v = v * 2u + (t_dbits((double)strtold("-0.125", 0)) == t_dbits(-0.125));
    p = "3.75zz";
    v = v * 2u + (t_dbits((double)strtold(p, &end)) == t_dbits(3.75));
    v = v * 2u + (t_u64)(end == p + 4);
    T_CASE(8, v);
}

static void test_strtol_binary(void)
{
#if defined(__MINICC__) || defined(__GLIBC__)
    char *e;
    const char *sp;
    t_u64 v = 0;
    long l;

    sp = "0b2";
    l = strtol("0b1010", &e, 0);
    v = v * 2u + (t_u64)(l == 10 && *e == 0);
    l = strtol("0B11", &e, 0);
    v = v * 2u + (t_u64)(l == 3 && *e == 0);
    l = strtol(sp, &e, 0);
    v = v * 2u + (t_u64)(l == 0 && *e == 'b' && e == sp + 1);
    l = strtol("0b", &e, 0);
    v = v * 2u + (t_u64)(l == 0 && *e == 'b');
    l = strtol("-0b101", &e, 0);
    v = v * 2u + (t_u64)(l == -5 && *e == 0);
    l = strtol("0b101", &e, 2);
    v = v * 2u + (t_u64)(l == 5 && *e == 0);
    l = strtol("101", &e, 2);
    v = v * 2u + (t_u64)(l == 5 && *e == 0);
    l = strtol("0b2", &e, 2);
    v = v * 2u + (t_u64)(l == 0 && *e == 'b');
    l = strtol("0x1f", &e, 0);
    v = v * 2u + (t_u64)(l == 31 && *e == 0);
    l = strtol("077", &e, 0);
    v = v * 2u + (t_u64)(l == 63 && *e == 0);
    T_CASE(10, v);

    v = 0;
    v = v * 2u + (t_u64)(strtoul("0b1111", &e, 0) == 15UL && *e == 0);
    v = v * 2u + (t_u64)(strtoul("0b2", &e, 0) == 0UL && *e == 'b');
    v = v * 2u + (t_u64)(strtoll("-0b1000", &e, 0) == -8LL && *e == 0);
    v = v * 2u + (t_u64)(strtoull("0B11", &e, 0) == 3ULL && *e == 0);
    v = v * 2u + (t_u64)(strtoll("0b101", &e, 2) == 5LL && *e == 0);
    T_CASE(11, v);
#else
    /* The ucrt strtol has no C23 0b prefix; print the C23 reference. */
    T_CASE(10, 0x3FFu);
    T_CASE(11, 0x1Fu);
#endif
}

/* ------------------------------------------------------------------ */
/* <stdlib.h> rand/srand                                               */
/* ------------------------------------------------------------------ */

static void test_rand(void)
{
    t_u64 v = 0;

#ifdef __MINICC__
    srand(1);
    v = v * 2u + (t_u64)(rand() == 16838);
    v = v * 2u + (t_u64)(rand() == 5758);
    v = v * 2u + (t_u64)(rand() == 10113);
    v = v * 2u + (t_u64)(rand() == 17515);
    srand(42);
    v = v * 2u + (t_u64)(rand() == 19081);
    v = v * 2u + (t_u64)(rand() == 17033);
    v = v * 2u + (t_u64)(RAND_MAX == 32767);
    v = v * 2u + (t_u64)(rand() >= 0 && rand() <= RAND_MAX);
#else
    v = 0xFFu; /* the specified LCG sequence above is the reference */
#endif
    T_CASE(9, v);
}

/* ------------------------------------------------------------------ */
/* <stdlib.h> allocation and process helpers                           */
/* ------------------------------------------------------------------ */

static void test_alloc(void)
{
#if defined(__MINICC__) || defined(__GLIBC__)
    unsigned char *p;
    unsigned char *q;
    t_u64 v = 0;

    p = (unsigned char *)aligned_alloc(64, 100);
    v = v * 2u + (t_u64)(p != 0);
    v = v * 2u + (t_u64)(p != 0 && ((uintptr_t)p % 64u) == 0);
    v = v * 2u + (t_u64)(p != 0 && memalignment(p) >= 64u);
    if (p) {
        int i;
        int good = 1;
        for (i = 0; i < 100; i++)
            p[i] = (unsigned char)(i & 0xFF);
        for (i = 0; i < 100; i++)
            if (p[i] != (unsigned char)(i & 0xFF))
                good = 0;
        v = v * 2u + (t_u64)good;
        q = (unsigned char *)realloc(p, 200);
        v = v * 2u + (t_u64)(q != 0 && q[99] == (unsigned char)99);
        free(q);
    }
    v = v * 2u + (t_u64)(aligned_alloc(3, 16) == 0);
    v = v * 2u + (t_u64)(aligned_alloc(0, 16) == 0);
    v = v * 2u + (t_u64)(aligned_alloc(8, 16) != 0);
    T_CASE(12, v);

    p = (unsigned char *)malloc(10);
    v = 0;
    v = v * 2u + (t_u64)(p != 0);
    free_sized(p, 10);
    q = (unsigned char *)aligned_alloc(32, 40);
    v = v * 2u + (t_u64)(q != 0 && ((uintptr_t)q % 32u) == 0);
    free_aligned_sized(q, 32, 40);
    T_CASE(13, v);
#else
    T_CASE(12, 0xFFu);
    T_CASE(13, 0x3u);
#endif
}

static int once_calls;
static void once_fn(void)
{
    once_calls++;
}

static void quick_fn(void)
{
}

static void test_once_quick(void)
{
#if defined(__MINICC__) || defined(__GLIBC__)
    once_flag flag = ONCE_FLAG_INIT;
    t_u64 v = 0;

    once_calls = 0;
    call_once(&flag, once_fn);
    call_once(&flag, once_fn);
    call_once(&flag, once_fn);
    v = v * 2u + (t_u64)(once_calls == 1);
#ifdef __MINICC__
    /* MiniCC models once_flag as an int, so ONCE_FLAG_INIT is the constant 0.
     * ISO C23 7.24.5 only requires a complete object type plus an initializer
     * macro (GLIBC uses a struct), hence the portable run-time check below is
     * object size; MiniCC's exact representation is pinned here. */
    static_assert(ONCE_FLAG_INIT == 0, "MiniCC ONCE_FLAG_INIT");
    v = v * 2u + (t_u64)(sizeof(once_flag) == sizeof(int));
#else
    v = v * 2u + (t_u64)(sizeof(once_flag) >= 1);
#endif
    v = v * 2u + (t_u64)(at_quick_exit(quick_fn) == 0);
    T_CASE(14, v);
#else
    T_CASE(14, 0x7u);
#endif
    T_CASE(15, (t_u64)(getenv("MINIOS_M15C_NO_SUCH_VARIABLE") == 0));
#ifdef __MINICC__
    T_CASE(16, (t_u64)(system(0) == 0 && system("echo hi") == -1));
#else
    T_CASE(16, 0x1u); /* host has a command processor: system(NULL) != 0 */
#endif
    {
        void (*eptr)(int) = _Exit;
        T_CASE(17, (t_u64)(eptr != 0));
    }
    T_CASE(18, (t_u64)(at_quick_exit(quick_fn) == 0));
}

/* ------------------------------------------------------------------ */
/* <stdio.h> streams and file positions                                */
/* ------------------------------------------------------------------ */

static const char *io_name = "T10IO.TXT";
static const char *io_name2 = "T10IO2.TXT";
static const char *io_name3 = "T10IO3.TXT";

/* Variadic wrapper so vscanf() itself (not just scanf) is under test. */
static int call_vscanf_int(const char *fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = vscanf(fmt, ap);
    va_end(ap);
    return r;
}

static void test_streams(void)
{
    FILE *fp;
    char buf[32];
    int c;
    t_u64 v = 0;

    fp = fopen(io_name, "w");
    if (fp) {
        fputs("ABC", fp);
        fclose(fp);
    }

    /* ungetc() and its interaction with fseek()/rewind(). */
    fp = fopen(io_name, "r");
    v = v * 2u + (t_u64)(fp != 0);
    if (fp) {
        v = v * 2u + (t_u64)(fgetc(fp) == 'A');
        v = v * 2u + (t_u64)(ungetc('Z', fp) == 'Z');
        v = v * 2u + (t_u64)(fgetc(fp) == 'Z');
        v = v * 2u + (t_u64)(fgetc(fp) == 'B');
        v = v * 2u + (t_u64)(ungetc(EOF, fp) == EOF);
        c = fgetc(fp); /* 'C' */
        v = v * 2u + (t_u64)(c == 'C');
        (void)ungetc('Q', fp);
        rewind(fp);
        v = v * 2u + (t_u64)(fgetc(fp) == 'A'); /* rewind clears pushback */
        fclose(fp);
    }
    T_CASE(19, v);

    /* fgetpos()/fsetpos() round-trip, then rewind(). */
    v = 0;
    fp = fopen(io_name, "r");
    if (fp) {
        fpos_t pos;
        v = v * 2u + (t_u64)(fgetpos(fp, &pos) == 0);
        v = v * 2u + (t_u64)(fgetc(fp) == 'A');
        v = v * 2u + (t_u64)(fgetc(fp) == 'B');
        v = v * 2u + (t_u64)(fsetpos(fp, &pos) == 0);
        v = v * 2u + (t_u64)(fgetc(fp) == 'A');
        rewind(fp);
        v = v * 2u + (t_u64)(ftell(fp) == 0);
        fclose(fp);
    }
    T_CASE(20, v);

    /* setvbuf/setbuf + rename() + remove() + freopen(). */
    v = 0;
    fp = fopen(io_name2, "w");
    if (fp) {
        v = v * 2u + (t_u64)(setvbuf(fp, 0, _IONBF, 0) == 0);
        fputs("hello", fp);
        fclose(fp);
    }
    v = v * 2u + (t_u64)(rename(io_name2, io_name3) == 0);
    v = v * 2u + (t_u64)(fopen(io_name2, "r") == 0);
    fp = fopen(io_name3, "r");
    if (fp) {
        memset(buf, 0, sizeof(buf));
        v = v * 2u + (t_u64)(fread(buf, 1, 5, fp) == 5);
        v = v * 2u + (t_u64)(strcmp(buf, "hello") == 0);
        v = v * 2u + (t_u64)(freopen(io_name3, "w", fp) != 0);
        fputs("new", fp);
        fclose(fp);
    }
    fp = fopen(io_name3, "r");
    if (fp) {
        memset(buf, 0, sizeof(buf));
        v = v * 2u + (t_u64)(fread(buf, 1, 3, fp) == 3);
        v = v * 2u + (t_u64)(strcmp(buf, "new") == 0);
        fclose(fp);
    }
    v = v * 2u + (t_u64)(remove(io_name3) == 0);
    v = v * 2u + (t_u64)(fopen(io_name3, "r") == 0);
    T_CASE(21, v);

    /* C11 exclusive create mode: existing file is not truncated. */
    v = 0;
    fp = fopen(io_name3, "w");
    if (fp) {
        fputs("keep", fp);
        fclose(fp);
    }
    errno = 0;
    fp = fopen(io_name3, "wx");
    v = v * 2u + (t_u64)(fp == 0);
    v = v * 2u + (t_u64)(errno == EEXIST);
    fp = fopen(io_name3, "r");
    if (fp) {
        memset(buf, 0, sizeof(buf));
        v = v * 2u + (t_u64)(fread(buf, 1, 4, fp) == 4);
        v = v * 2u + (t_u64)(strcmp(buf, "keep") == 0);
        fclose(fp);
    }
    v = v * 2u + (t_u64)(remove(io_name3) == 0);
    T_CASE(22, v);

    /* setbuf() accepts the documented two forms. */
    v = 0;
    fp = fopen(io_name3, "w");
    if (fp) {
        setbuf(fp, 0);
        v = v * 2u + 1u;
        fclose(fp);
    }
    fp = fopen(io_name3, "w");
    if (fp) {
        v = v * 2u + (t_u64)(setvbuf(fp, 0, _IOFBF, 64) == 0);
        fclose(fp);
    }
    (void)remove(io_name3);
    T_CASE(23, v);

    /* perror() must not crash; its message text is implementation-defined. */
#ifdef __MINICC__
    errno = ENOENT;
    perror("T10");
#endif
    T_CASE(24, 1);

    /* vscanf() through freopen() replacing stdin with a RAMFS/host file. */
    v = 0;
    fp = fopen(io_name3, "w");
    if (fp) {
        fputs("42", fp);
        fclose(fp);
    }
    fp = freopen(io_name3, "r", stdin);
    if (fp) {
        int x = 0;
        int r = call_vscanf_int("%d", &x);
        v = v * 2u + (t_u64)(r == 1);
        v = v * 2u + (t_u64)(x == 42);
    }
    (void)remove(io_name3);
    T_CASE(25, v);
}

/* ------------------------------------------------------------------ */
/* ISO C23 printf/scanf %wN length modifiers                           */
/* ------------------------------------------------------------------ */

static void test_wn_formats(void)
{
    t_u64 v = 0;
#if defined(__MINICC__) || defined(__GLIBC__)
    char buf[96];
    signed char a = 0;
    short b = 0;
    int c = 0;
    long long d = 0;
    int n;

    n = snprintf(buf, sizeof(buf), "%w8d|%w16d|%w32d|%w64d", -1, 1234, 42,
                 1234567890123LL);
    v = v * 2u + (t_u64)(n == 24);
    v = v * 2u + (t_u64)(strcmp(buf, "-1|1234|42|1234567890123") == 0);
    snprintf(buf, sizeof(buf), "%w16u|%w64x|%w8x", 65535u, 0x1122334455667788ULL,
             0xABu);
    v = v * 2u + (t_u64)(strcmp(buf, "65535|1122334455667788|ab") == 0);
    n = sscanf("12 -34 56 789012345678", "%w8d %w16d %w32d %w64d",
               &a, &b, &c, &d);
    v = v * 2u + (t_u64)(n == 4);
    v = v * 2u + (t_u64)(a == 12 && b == -34 && c == 56 &&
                         d == 789012345678LL);
#else
    v = 0x1Fu; /* the five integer wN checks are the C23 reference */
#endif
#ifdef __MINICC__
    {
        /* ISO C23 7.23.6.1 defines the wN/wfN modifiers for integer
         * conversions only.  GCC 15.2 diagnoses a floating conversion with a
         * wfN modifier as "either no effect or undefined behavior", and on
         * LP64 GLIBC 2.43 therefore reads a long double for "%wf32f"; the
         * floating form is only meaningful to MiniCC's implementation. */
        float f = 0.0f;
        double g = 0.0;

        snprintf(buf, sizeof(buf), "%wf32f|%wf64f", 1.5, 2.25);
        v = v * 2u + (t_u64)(strcmp(buf, "1.500000|2.250000") == 0);
        n = sscanf("2.5 7.25", "%wf32f %wf64f", &f, &g);
        v = v * 2u + (t_u64)(n == 2 && f == 2.5f && g == 7.25);
    }
#else
    v = v * 2u + 1u;
    v = v * 2u + 1u;
#endif
    T_CASE(26, v);
}

/* ------------------------------------------------------------------ */
/* <time.h> timespec_getres                                            */
/* ------------------------------------------------------------------ */

static void test_timespec_getres(void)
{
#if defined(__MINICC__) || defined(__GLIBC__)
    struct timespec ts;
    t_u64 v = 0;

    memset(&ts, 0, sizeof(ts));
    v = v * 2u + (t_u64)(timespec_getres(&ts, TIME_UTC) == TIME_UTC);
#ifdef __MINICC__
    /* MiniOS reports the 100 Hz scheduler tick. */
    v = v * 2u + (t_u64)(ts.tv_sec == 0 && ts.tv_nsec == 10000000L);
#else
    /* GLIBC reports the real clock resolution (1 ns on this kernel), so only
     * the range is portable while MiniCC's exact 10 ms value stays pinned. */
    v = v * 2u + (t_u64)(ts.tv_sec == 0 && ts.tv_nsec >= 0 &&
                         ts.tv_nsec < 1000000000L);
#endif
    v = v * 2u + (t_u64)(timespec_getres(&ts, TIME_MONOTONIC) ==
                         TIME_MONOTONIC);
    v = v * 2u + (t_u64)(ts.tv_nsec >= 0 && ts.tv_nsec < 1000000000L);
    v = v * 2u + (t_u64)(timespec_getres(0, TIME_UTC) == TIME_UTC);
    v = v * 2u + (t_u64)(timespec_getres(&ts, 999) == 0);
    T_CASE(27, v);
#else
    T_CASE(27, 0x3Fu);
#endif
}

/* ------------------------------------------------------------------ */
/* <uchar.h> UTF-8 / UTF-16 / UTF-32 conversions                       */
/* ------------------------------------------------------------------ */

static void test_uchar(void)
{
#if defined(__MINICC__) || defined(__GLIBC__)
    mbstate_t st;
    char8_t b8[8];
    char16_t c16 = 0;
    char32_t c32 = 0;
    char out[8];
    t_u64 v = 0;
    size_t r;

#ifdef __GLIBC__
    /* GLIBC's multibyte conversions follow LC_CTYPE; C.UTF-8 selects the same
     * UTF-8 encoding MiniOS uses unconditionally. */
    setlocale(LC_CTYPE, "C.UTF-8");
#endif

    /* ISO C23 7.30.1.1: mbrtoc8 writes exactly ONE UTF-8 code unit per call.
     * When a multibyte character expands to several code units, the remaining
     * ones are produced by subsequent calls that return (size_t)-3 without
     * consuming further input. */
    memset(&st, 0, sizeof(st));
    r = mbrtoc8(b8, "A", 1, &st);
    v = v * 2u + (t_u64)(r == 1 && b8[0] == (char8_t)0x41);
    memset(&st, 0, sizeof(st));
    r = mbrtoc8(b8, "\xC3\xA9", 2, &st);
    v = v * 2u + (t_u64)(r == 2 && b8[0] == (char8_t)0xC3);
    r = mbrtoc8(&b8[1], "", 0, &st);
    v = v * 2u + (t_u64)(r == (size_t)-3 && b8[1] == (char8_t)0xA9);
    memset(&st, 0, sizeof(st));
    r = mbrtoc8(b8, "\0", 1, &st);
    v = v * 2u + (t_u64)(r == 0 && b8[0] == 0);
    memset(&st, 0, sizeof(st));
    memset(b8, 0, sizeof(b8));
    r = mbrtoc8(b8, "\xF0\x9F\x98\x80", 4, &st); /* U+1F600 */
    v = v * 2u + (t_u64)(r == 4 && b8[0] == (char8_t)0xF0);
    r = mbrtoc8(&b8[1], "", 0, &st);
    v = v * 2u + (t_u64)(r == (size_t)-3 && b8[1] == (char8_t)0x9F);
    r = mbrtoc8(&b8[2], "", 0, &st);
    v = v * 2u + (t_u64)(r == (size_t)-3 && b8[2] == (char8_t)0x98);
    r = mbrtoc8(&b8[3], "", 0, &st);
    v = v * 2u + (t_u64)(r == (size_t)-3 && b8[3] == (char8_t)0x80);
    T_CASE(30, v);

    memset(&st, 0, sizeof(st));
    r = c8rtomb(out, (char8_t)0x41, &st);
    v = 0;
    v = v * 2u + (t_u64)(r == 1 && out[0] == 'A');
    memset(&st, 0, sizeof(st));
    r = c8rtomb(out, (char8_t)0xC3, &st);
    v = v * 2u + (t_u64)(r == 0);
    r = c8rtomb(out, (char8_t)0xA9, &st);
    v = v * 2u + (t_u64)(r == 2 && out[0] == (char)0xC3 &&
                         out[1] == (char)0xA9);
    memset(&st, 0, sizeof(st));
    errno = 0;
    r = c8rtomb(out, (char8_t)0x80, &st);
    v = v * 2u + (t_u64)(r == (size_t)-1 && errno == EILSEQ);
    T_CASE(31, v);

    memset(&st, 0, sizeof(st));
    r = mbrtoc16(&c16, "A", 1, &st);
    v = 0;
    v = v * 2u + (t_u64)(r == 1 && c16 == 0x41);
    r = mbrtoc16(&c16, "\xC3\xA9", 2, &st);
    v = v * 2u + (t_u64)(r == 2 && c16 == 0xE9);
    memset(&st, 0, sizeof(st));
    r = mbrtoc16(&c16, "\xF0\x9F\x98\x80", 4, &st); /* U+1F600 */
    v = v * 2u + (t_u64)(r == 4 && c16 == 0xD83D);
    r = mbrtoc16(&c16, 0, 0, &st);
    v = v * 2u + (t_u64)(r == (size_t)-3 && c16 == 0xDE00);
    T_CASE(32, v);

    memset(&st, 0, sizeof(st));
    r = c16rtomb(out, 0x41, &st);
    v = 0;
    v = v * 2u + (t_u64)(r == 1 && out[0] == 'A');
    memset(&st, 0, sizeof(st));
    errno = 0;
    r = c16rtomb(out, 0xDE00, &st); /* lone low surrogate */
    v = v * 2u + (t_u64)(r == (size_t)-1 && errno == EILSEQ);
    memset(&st, 0, sizeof(st));
    r = c16rtomb(out, 0xD83D, &st);
    v = v * 2u + (t_u64)(r == 0);
    r = c16rtomb(out, 0xDE00, &st);
    v = v * 2u + (t_u64)(r == 4 && (unsigned char)out[0] == 0xF0 &&
                         (unsigned char)out[1] == 0x9F &&
                         (unsigned char)out[2] == 0x98 &&
                         (unsigned char)out[3] == 0x80);
    T_CASE(33, v);

    memset(&st, 0, sizeof(st));
    r = mbrtoc32(&c32, "\xE2\x82\xAC", 3, &st); /* U+20AC */
    v = 0;
    v = v * 2u + (t_u64)(r == 3 && c32 == 0x20AC);
    r = mbrtoc32(&c32, "\xF0\x9F\x98\x80", 4, &st);
    v = v * 2u + (t_u64)(r == 4 && c32 == 0x1F600);
    memset(&st, 0, sizeof(st));
    r = c32rtomb(out, 0x20AC, &st);
    v = v * 2u + (t_u64)(r == 3 && (unsigned char)out[0] == 0xE2 &&
                         (unsigned char)out[1] == 0x82 &&
                         (unsigned char)out[2] == 0xAC);
    memset(&st, 0, sizeof(st));
    errno = 0;
    r = c32rtomb(out, 0xD800, &st);
    v = v * 2u + (t_u64)(r == (size_t)-1 && errno == EILSEQ);
#ifdef __MINICC__
    /* MiniOS uses strict Unicode UTF-8 (largest scalar value U+10FFFF).
     * GLIBC's legacy UTF-8 module still encodes/decodes the 5- and 6-byte
     * forms up to 0x7FFFFFFF, so the repertoire above U+10FFFF is a genuine
     * implementation-defined encoding difference. */
    errno = 0;
    r = c32rtomb(out, 0x110000, &st);
    v = v * 2u + (t_u64)(r == (size_t)-1 && errno == EILSEQ);
#else
    v = v * 2u + 1u;
#endif
    T_CASE(34, v);

    v = 0;
    memset(&st, 0, sizeof(st));
    errno = 0;
    v = v * 2u + (t_u64)(mbrtoc32(&c32, "\x80", 1, &st) == (size_t)-1 &&
                         errno == EILSEQ);
    errno = 0;
    v = v * 2u + (t_u64)(mbrtoc32(&c32, "\xC0\x80", 2, &st) == (size_t)-1 &&
                         errno == EILSEQ);
    errno = 0;
    v = v * 2u + (t_u64)(mbrtoc32(&c32, "\xE0\x80\x80", 3, &st) ==
                         (size_t)-1 && errno == EILSEQ);
    errno = 0;
    v = v * 2u + (t_u64)(mbrtoc32(&c32, "\xED\xA0\x80", 3, &st) ==
                         (size_t)-1 && errno == EILSEQ);
#ifdef __MINICC__
    errno = 0;
    v = v * 2u + (t_u64)(mbrtoc32(&c32, "\xF4\x90\x80\x80", 4, &st) ==
                         (size_t)-1 && errno == EILSEQ);
#else
    v = v * 2u + 1u; /* see the U+10FFFF repertoire note above */
#endif
    v = v * 2u + (t_u64)(mbrtoc32(&c32, "\xE2\x82", 2, &st) == (size_t)-2);
    T_CASE(35, v);

#ifdef __GLIBC__
    setlocale(LC_CTYPE, "C");
#endif
#else
    T_CASE(30, 0xFFu);
    T_CASE(31, 0xFu);
    T_CASE(32, 0xFu);
    T_CASE(33, 0xFu);
    T_CASE(34, 0x1Fu);
    T_CASE(35, 0x3Fu);
#endif
}

static void test_mb_wc(void)
{
    /* ASCII conversions are portable across the 16-bit host wchar_t and the
     * 32-bit MiniCC wchar_t. */
    wchar_t w = 0;
    char buf[8];
    char tiny[4];
    wchar_t wb[8];
    size_t r;
    t_u64 v = 0;

    v = v * 2u + (t_u64)(mblen("A", 1) == 1);
    v = v * 2u + (t_u64)(mblen("", 1) == 0);
    v = v * 2u + (t_u64)(mbtowc(&w, "A", 1) == 1 && w == (wchar_t)'A');
    v = v * 2u + (t_u64)(mbtowc(0, 0, 0) == 0);
    v = v * 2u + (t_u64)(wctomb(buf, (wchar_t)'B') == 1 && buf[0] == 'B');
    v = v * 2u + (t_u64)(wctomb(0, (wchar_t)'C') == 0);
    v = v * 2u + (t_u64)(mbstowcs(wb, "abc", 8) == 3 && wb[0] == (wchar_t)'a' &&
                         wb[2] == (wchar_t)'c' && wb[3] == 0);
    r = wcstombs(buf, L"xyz", 8);
    v = v * 2u + (t_u64)(r == 3 && buf[0] == 'x' && buf[2] == 'z' &&
                         buf[3] == 0);
    v = v * 2u + (t_u64)(wcstombs(tiny, L"ab", 3) == 2);
    T_CASE(36, v);

#if defined(__MINICC__) || defined(__GLIBC__)
#ifdef __GLIBC__
    /* The narrow multibyte functions follow LC_CTYPE; switch to the UTF-8
     * locale for the non-ASCII part and restore "C" immediately after. */
    setlocale(LC_CTYPE, "C.UTF-8");
#endif
    memset(&w, 0, sizeof(w));
    v = 0;
    v = v * 2u + (t_u64)(mblen("\xC3\xA9", 2) == 2);
    v = v * 2u + (t_u64)(mbtowc(&w, "\xC3\xA9", 2) == 2 && w == 0xE9);
    v = v * 2u + (t_u64)(wctomb(buf, 0x20AC) == 3 &&
                         (unsigned char)buf[0] == 0xE2);
    v = v * 2u + (t_u64)(mbstowcs(wb, "a\xC3\xA9\xE2\x82\xAC", 8) == 3 &&
                         wb[0] == 'a' && wb[1] == 0xE9 && wb[2] == 0x20AC);
    v = v * 2u + (t_u64)(wcstombs(buf, L"\x20AC", 8) == 3);
    errno = 0;
    v = v * 2u + (t_u64)(mblen("\x80", 1) == -1 && errno == EILSEQ);
    T_CASE(37, v);
#ifdef __GLIBC__
    setlocale(LC_CTYPE, "C");
#endif
#else
    T_CASE(37, 0x3Fu);
#endif
}

/* ------------------------------------------------------------------ */
/* <wchar.h> wide string and memory functions (ASCII subset)           */
/* ------------------------------------------------------------------ */

static void test_wchar(void)
{
    wchar_t a[16];
    wchar_t b[16];
    wchar_t hay[16];
    wchar_t pat[16];
    char text[32];
    int i;
    t_u64 v = 0;

    v = v * 2u + (t_u64)(wcslen(L"hello") == 5);
    v = v * 2u + (t_u64)(wcslen(L"") == 0);

    wcscpy(a, L"ab");
    wcscat(a, L"cd");
    wtoa(a, text, sizeof(text));
    v = v * 2u + (t_u64)(strcmp(text, "abcd") == 0);
    for (i = 0; i < 8; i++)
        b[i] = (wchar_t)i;
    wcsncpy(b, L"abcdef", 3);
    wtoa(b, text, sizeof(text));
    v = v * 2u + (t_u64)(strcmp(text, "abc") == 0);
    wcscpy(a, L"ab");
    wcsncat(a, L"xyz", 2);
    wtoa(a, text, sizeof(text));
    v = v * 2u + (t_u64)(strcmp(text, "abxy") == 0);
    T_CASE(38, v);

    v = 0;
    v = v * 2u + (t_u64)(sgn((long)wcscmp(L"abc", L"abd")) == (t_u64)-1);
    v = v * 2u + (t_u64)(sgn((long)wcscmp(L"abd", L"abc")) == 1);
    v = v * 2u + (t_u64)(sgn((long)wcscmp(L"same", L"same")) == 0);
    v = v * 2u + (t_u64)(wcsncmp(L"abc", L"abd", 2) == 0);
    v = v * 2u + (t_u64)(sgn((long)wcsncmp(L"abc", L"abd", 3)) == (t_u64)-1);
    T_CASE(39, v);

    wcscpy(a, L"abc");
    wcscpy(b, L"abcabc");
    wcscpy(hay, L"abcb");
    wcscpy(pat, L"cab");
    v = 0;
    v = v * 2u + (t_u64)(wcschr(a, (wchar_t)'b') == a + 1);
    v = v * 2u + (t_u64)(wcschr(a, (wchar_t)'z') == 0);
    v = v * 2u + (t_u64)(wcsrchr(hay, (wchar_t)'b') == hay + 3);
    v = v * 2u + (t_u64)(wcsstr(b, pat) == b + 2);
    v = v * 2u + (t_u64)(wcsstr(a, L"") == a);
    v = v * 2u + (t_u64)(wcspbrk(a, L"xb") == a + 1);
    v = v * 2u + (t_u64)(wcspbrk(a, L"z") == 0);
    v = v * 2u + (t_u64)(wcsspn(L"aaab", L"a") == 3);
    v = v * 2u + (t_u64)(wcscspn(L"aaab", L"b") == 3);
    T_CASE(40, v);

    for (i = 0; i < 8; i++)
        a[i] = (wchar_t)(100 + i);
    wmemcpy(b, a, 3);
    v = 0;
    v = v * 2u + (t_u64)(b[0] == 100 && b[2] == 102);
    wmemmove(a + 1, a, 3);
    v = v * 2u + (t_u64)(a[1] == 100 && a[3] == 102);
    wmemset(b, (wchar_t)'q', 4);
    v = v * 2u + (t_u64)(b[0] == (wchar_t)'q' && b[3] == (wchar_t)'q');
    v = v * 2u + (t_u64)(wmemcmp(L"abc", L"abc", 3) == 0);
    v = v * 2u + (t_u64)(sgn((long)wmemcmp(L"abc", L"abd", 3)) == (t_u64)-1);
    {
        const wchar_t *p;
        const wchar_t *q;

        wcscpy(hay, L"abc");
        p = wmemchr(hay, (wchar_t)'c', 3);
        q = wmemchr(hay, (wchar_t)'z', 3);
        v = v * 2u + (t_u64)(p == hay + 2);
        v = v * 2u + (t_u64)(q == 0);
    }
    T_CASE(41, v);
}

/* ------------------------------------------------------------------ */
/* <math.h> ISO C23 additions                                          */
/* ------------------------------------------------------------------ */

static void test_math_minmax(void)
{
    t_u64 v = 0;

    v = v * 2u + (t_dbits(fmin(3.5, 2.5)) == t_dbits(2.5));
    v = v * 2u + (t_dbits(fmax(3.5, 2.5)) == t_dbits(3.5));
    v = v * 2u + (t_dbits(fmin(2.0, 3.0)) == t_dbits(2.0));
    v = v * 2u + (t_dbits(fmin(NAN, 4.0)) == t_dbits(4.0));
    v = v * 2u + (t_dbits(fmax(4.0, NAN)) == t_dbits(4.0));
    v = v * 2u + (t_u64)(t_isnan(fmin(NAN, NAN)));
    v = v * 2u + (t_dbits(fmin(-1.5, -2.5)) == t_dbits(-2.5));
    v = v * 2u + (t_dbits(fmax(-1.5, -2.5)) == t_dbits(-1.5));
    v = v * 2u + (t_dbits((double)fminf(1.5f, 2.5f)) == t_dbits(1.5));
    v = v * 2u + (t_dbits((double)fmaxf(1.5f, 2.5f)) == t_dbits(2.5));
    T_CASE(42, v);

    v = 0;
    v = v * 2u + (t_dbits(fdim(5.0, 2.0)) == t_dbits(3.0));
    v = v * 2u + (t_dbits(fdim(2.0, 5.0)) == t_dbits(0.0));
    v = v * 2u + (t_u64)(t_isinf(fdim(INFINITY, 1.0)));
    v = v * 2u + (t_u64)(fdim(1.0, INFINITY) == 0.0);
    v = v * 2u + (t_u64)(t_isnan(fdim(NAN, 1.0)));
    v = v * 2u + (t_dbits((double)fdimf(4.0f, 1.5f)) == t_dbits(2.5));
    T_CASE(43, v);

    v = 0;
    v = v * 2u + (t_dbits(fma(2.0, 3.0, 4.0)) == t_dbits(10.0));
    v = v * 2u + (t_dbits(fma(-2.0, 3.0, 1.0)) == t_dbits(-5.0));
    v = v * 2u + (t_dbits(fma(0.5, 8.0, -1.0)) == t_dbits(3.0));
    v = v * 2u + (t_u64)(fmaf(1.5f, 2.0f, 0.25f) == 3.25f);
    T_CASE(44, v);
}

static void test_math_transcendental(void)
{
    t_u64 v = 0;

    v = v * 2u + (t_u64)(fabs(cbrt(27.0) - 3.0) < 1e-12);
    v = v * 2u + (t_u64)(fabs(cbrt(-8.0) + 2.0) < 1e-12);
    v = v * 2u + (t_u64)(cbrt(0.0) == 0.0);
    v = v * 2u + (t_u64)(t_isinf(cbrt(INFINITY)));
    v = v * 2u + (t_u64)(t_isnan(cbrt(NAN)));
    v = v * 2u + (t_u64)(fabs((double)cbrtf(8.0f) - 2.0) < 1e-6);
    T_CASE(45, v);

    v = 0;
    v = v * 2u + (t_u64)(expm1(0.0) == 0.0);
    v = v * 2u + (t_u64)(fabs(expm1(1e-10) - 1e-10) < 1e-20);
    v = v * 2u + (t_u64)(fabs(expm1(1.0) - 1.71828182845904523536) < 1e-15);
    v = v * 2u + (t_u64)(expm1f(0.0f) == 0.0f);
    v = v * 2u + (t_u64)(log1p(0.0) == 0.0);
    v = v * 2u + (t_u64)(fabs(log1p(1.0) - 0.69314718055994530942) < 1e-15);
    v = v * 2u + (t_u64)(fabs(log1p(1e-10) - 1e-10) < 1e-20);
    v = v * 2u + (t_u64)(log1pf(0.0f) == 0.0f);
    T_CASE(46, v);

    v = 0;
    v = v * 2u + (t_u64)(asinh(0.0) == 0.0);
    v = v * 2u + (t_u64)(t_signbit(asinh(-0.0)));
    v = v * 2u + (t_u64)(fabs(asinh(1.0) - 0.88137358701954302523) < 1e-15);
    v = v * 2u + (t_u64)(asinhf(0.0f) == 0.0f);
    v = v * 2u + (t_u64)(acosh(1.0) == 0.0);
    v = v * 2u + (t_u64)(fabs(acosh(2.0) - 1.3169578969248167086) < 1e-15);
    v = v * 2u + (t_u64)(t_isnan(acosh(0.5)));
    v = v * 2u + (t_u64)(acoshf(1.0f) == 0.0f);
    v = v * 2u + (t_u64)(atanh(0.0) == 0.0);
    v = v * 2u + (t_u64)(fabs(atanh(0.5) - 0.54930614433405484570) < 1e-15);
    v = v * 2u + (t_u64)(t_isinf(atanh(1.0)));
    v = v * 2u + (t_u64)(t_isnan(atanh(2.0)));
    v = v * 2u + (t_u64)(atanhf(0.0f) == 0.0f);
    T_CASE(47, v);
}

static void test_math_rounding(void)
{
    t_u64 v = 0;

    v = v * 2u + (t_dbits(remainder(5.0, 2.0)) == t_dbits(1.0));
    v = v * 2u + (t_dbits(remainder(7.5, 2.0)) == t_dbits(-0.5));
    v = v * 2u + (t_dbits(remainder(-5.0, 2.0)) == t_dbits(-1.0));
    v = v * 2u + (t_dbits(remainder(6.0, 3.0)) == t_dbits(0.0));
    v = v * 2u + (t_dbits((double)remainderf(5.0f, 2.0f)) == t_dbits(1.0));
    v = v * 2u + (t_u64)(t_isnan(remainder(1.0, 0.0)));
    v = v * 2u + (t_dbits(rint(2.5)) == t_dbits(2.0));
    v = v * 2u + (t_dbits(rint(3.5)) == t_dbits(4.0));
    v = v * 2u + (t_dbits(rint(-2.5)) == t_dbits(-2.0));
    v = v * 2u + (t_dbits((double)rintf(3.5f)) == t_dbits(4.0));
    v = v * 2u + (t_dbits(nearbyint(2.5)) == t_dbits(2.0));
    v = v * 2u + (t_dbits(nearbyint(-2.5)) == t_dbits(-2.0));
    v = v * 2u + (t_dbits((double)nearbyintf(2.5f)) == t_dbits(2.0));
    T_CASE(48, v);

    v = 0;
    v = v * 2u + (t_u64)(lrint(2.5) == 2L);
    v = v * 2u + (t_u64)(lrint(3.5) == 4L);
    v = v * 2u + (t_u64)(lrintf(-2.5f) == -2L);
    v = v * 2u + (t_u64)(llrint(-3.5) == -4LL);
    v = v * 2u + (t_u64)(llrintf(3.5f) == 4LL);
    v = v * 2u + (t_u64)(lround(2.5) == 3L);
    v = v * 2u + (t_u64)(lround(-2.5) == -3L);
    v = v * 2u + (t_u64)(lroundf(2.5f) == 3L);
    v = v * 2u + (t_u64)(llround(2.5) == 3LL);
    v = v * 2u + (t_u64)(llround(-2.5) == -3LL);
    v = v * 2u + (t_u64)(llroundf(-2.5f) == -3LL);
    T_CASE(49, v);

    v = 0;
    v = v * 2u + (t_dbits(scalbn(1.5, 3)) == t_dbits(12.0));
    v = v * 2u + (t_dbits(scalbn(1.0, -3)) == t_dbits(0.125));
    v = v * 2u + (t_dbits(scalbn(3.0, 0)) == t_dbits(3.0));
    v = v * 2u + (t_dbits((double)scalbnf(1.5f, 2)) == t_dbits(6.0));
    T_CASE(50, v);
}

static void test_math_class(void)
{
    double sub = scalbn(1.0, -1074);
    t_u64 v = 0;

    v = v * 2u + (t_u64)(fpclassify(NAN) == FP_NAN);
    v = v * 2u + (t_u64)(fpclassify(INFINITY) == FP_INFINITE);
    v = v * 2u + (t_u64)(fpclassify(0.0) == FP_ZERO);
    v = v * 2u + (t_u64)(fpclassify(sub) == FP_SUBNORMAL);
    v = v * 2u + (t_u64)(fpclassify(1.0) == FP_NORMAL);
    v = v * 2u + (t_u64)(t_isnormal(1.0) != 0);
    v = v * 2u + (t_u64)(t_isnormal(0.0) == 0);
    v = v * 2u + (t_u64)(t_isnormal(INFINITY) == 0);
    v = v * 2u + (t_u64)(t_isnormal(sub) == 0);
    v = v * 2u + (t_u64)(t_isinf(HUGE_VALF) != 0);
    v = v * 2u + (t_u64)(t_isinf(HUGE_VALL) != 0);
    v = v * 2u + (t_u64)(t_isinf(HUGE_VAL) != 0);
    T_CASE(51, v);

    /* <tgmath.h> must dispatch the newly added functions too. */
    v = 0;
    v = v * 2u + (t_u64)(t_fbits(fmin(1.0f, 2.0f)) == t_fbits(1.0f));
    v = v * 2u + (t_u64)(t_fbits(fmax(1.0f, 2.0f)) == t_fbits(2.0f));
    v = v * 2u + (t_u64)(t_fbits(expm1(0.0f)) == t_fbits(0.0f));
    v = v * 2u + (t_u64)(t_fbits(rint(2.5f)) == t_fbits(2.0f));
    v = v * 2u + (t_u64)(t_fbits(fdim(5.0f, 2.0f)) == t_fbits(3.0f));
    v = v * 2u + (t_u64)(lround(2.5f) == 3L);
    v = v * 2u + (t_u64)(llround(-2.5f) == -3LL);
    v = v * 2u + (t_u64)(fabs(cbrt(27.0f) - 3.0f) < 1e-5f);
    v = v * 2u + (t_u64)(scalbn(1.5f, 2) == 6.0f);
    T_CASE(52, v);
}

/* ------------------------------------------------------------------ */
/* exact binary-to-decimal printf float formatting (Dragon4)            */
/* ------------------------------------------------------------------ */

/* IEEE-754 nextafter() for positive finite values, without relying on
 * the library: step the bit pattern by one unit in the last place. */
static double t_nextup(double x)
{
    union {
        double d;
        t_u64 u;
    } v;

    v.d = x;
    v.u += 1;
    return v.d;
}

static double t_nextdown(double x)
{
    union {
        double d;
        t_u64 u;
    } v;

    v.d = x;
    v.u -= 1;
    return v.d;
}

/* Positive quiet NaN from its bit pattern: the x87 0.0/0.0 behind the
 * <math.h> NAN macro carries the sign bit, so do not depend on it. */
static double t_qnan(void)
{
    union {
        double d;
        t_u64 u;
    } v;

    v.u = 0x7FF8000000000000ULL;
    return v.d;
}

static void test_float_formats(void)
{
    char buf[640];

    /* Exact dyadic ties: round-half-to-even at the last requested digit. */
    snprintf(buf, sizeof(buf), "%.0f|%.0f|%.0f|%.0f|%.1f|%.1f|%.2f|%.2f",
             0.5, 1.5, 2.5, 3.5, 0.25, 0.75, 0.125, 0.375);
    T_CASE_S(53, buf);
    snprintf(buf, sizeof(buf), "%.2f|%.2f|%.3f|%.6f|%.6f",
             0.625, 0.875, 24680.125, 98765.4375, 24680.125);
    T_CASE_S(54, buf);

    /* Values immediately around a decimal rounding boundary. */
    snprintf(buf, sizeof(buf), "%.4f|%.4f|%.4f|%.2e|%.2e",
             0.0005, t_nextdown(0.0005), t_nextup(0.0005),
             0.0005, t_nextdown(0.0005));
    T_CASE_S(55, buf);

    /* Wide-magnitude %f: every integer digit is exact (no 20-digit cap). */
    snprintf(buf, sizeof(buf), "%.3f", 1e19);
    T_CASE_S(56, buf);
    snprintf(buf, sizeof(buf), "%.0f|%.0f|%.0f", 1e25, 1e30,
             9007199254740992.0);
    T_CASE_S(57, buf);
    snprintf(buf, sizeof(buf), "%.0f", DBL_MAX);
    T_CASE_S(58, buf);
    snprintf(buf, sizeof(buf), "%.15e|%.15e", DBL_MAX,
             9007199254740992.0);
    T_CASE_S(59, buf);

    /* Tiny and subnormal values. */
    snprintf(buf, sizeof(buf), "%.15e|%.15e|%.15e|%.6g",
             DBL_MIN, DBL_TRUE_MIN, 1e-100, 1e-100);
    T_CASE_S(60, buf);
    snprintf(buf, sizeof(buf), "%.3f|%.2e|%.4g", 1e-100, 0.0005, 98765.4375);
    T_CASE_S(61, buf);

    /* %g exponent thresholds and alternate form. */
    snprintf(buf, sizeof(buf), "%g|%g|%g|%g", 1e-4, 1e-5, 1e5, 1e6);
    T_CASE_S(62, buf);
    snprintf(buf, sizeof(buf), "%#.0f|%#g|%.0f|%.0f|%.1f",
             1.0, 1.0, -0.0, 0.0, -0.0);
    T_CASE_S(63, buf);

    /* Carry chains across a whole trailing run of nines.  The double
     * nearest 9.9995 is just below the decimal tie, so "%.3f" correctly
     * yields 9.999 while 9.9996 carries all the way to 10.000. */
    snprintf(buf, sizeof(buf), "%.3f|%.2e|%.3e|%.3f|%.4g|%.3f|%.4g",
             99.9999, 99.9999, 99.9999, 9.9996, 9.9996, 9.9995, 9.9995);
    T_CASE_S(64, buf);

    /* High-precision exact expansion of a non-dyadic value. */
    snprintf(buf, sizeof(buf), "%.20f|%.20e|%.17g", 0.1, 0.1, 1.0 / 3.0);
    T_CASE_S(65, buf);

    /* Flags, width and special values (ucrt prints inf/nan lowercase). */
    snprintf(buf, sizeof(buf), "%+f|% f|%020.3f|%-12.3f|",
             0.0, 0.0, 1.5, 2.5);
    T_CASE_S(66, buf);
    snprintf(buf, sizeof(buf), "%f|%F|%f|%f|%e|%G",
             INFINITY, INFINITY, -INFINITY, t_qnan(), t_qnan(), t_qnan());
    T_CASE_S(67, buf);
}

/* ------------------------------------------------------------------ */
/* entry point                                                         */
/* ------------------------------------------------------------------ */

int main(void)
{
    test_ctype_errno();
    test_string();
    test_strtod_family();
    test_strtol_binary();
    test_rand();
    test_alloc();
    test_once_quick();
    test_streams();
    test_wn_formats();
    test_timespec_getres();
    test_uchar();
    test_mb_wc();
    test_wchar();
    test_math_minmax();
    test_math_transcendental();
    test_math_rounding();
    test_math_class();
    test_float_formats();
    t_done(10);
    return 0;
}
