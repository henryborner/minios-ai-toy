/* M12b: grand cross-feature ISO C23 conformance audit.
 *
 * One integrated program that combines every language and library feature
 * shipped by MiniCC M9a..M11c plus the final optional-feature macros:
 * predefined macros, #embed/#elifdef/__VA_OPT__, literals, constexpr with a
 * fixed-underlying enum / anonymous union / bit-field, typeof/auto/nullptr/
 * _Generic/alignas, _BitInt(128), <stdckdint.h>, <stdbit.h>, unreachable(),
 * VLAs with the C23 empty initializer, flexible array members, attributes,
 * unnamed parameters, labels, _Atomic, setjmp/longjmp, <signal.h>,
 * <time.h>, <math.h>, %b/%lf formatting, strdup/memset_explicit/
 * memalignment and atexit().
 *
 * The PASS token is emitted from the atexit() handler, so it only appears
 * after main() returns and the whole runtime teardown succeeded.
 *
 * 100% original MIT test code.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdckdint.h>
#include <stdbit.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <stdatomic.h>
#include <signal.h>
#include <time.h>
#include <math.h>
#include <uchar.h>
#include <minios.h>

static int ok = 1;

static void ck(int cond)
{
    if (!cond)
        ok = 0;
}

#define CHECK(c) ck(!!(c))

/* ------------------------------------------------------------------ */
/* ISO C23 predefined / optional-feature macros                        */
/* ------------------------------------------------------------------ */

static_assert(__STDC_VERSION__ == 202311L, "ISO C23");
static_assert(__STDC_NO_THREADS__ == 1, "no threads");
#ifdef __STDC_NO_COMPLEX__
#error "_Complex is supported, __STDC_NO_COMPLEX__ must be undefined"
#endif
static_assert(__STDC_UTF_16__ == 1, "UTF-16 char16_t");
static_assert(__STDC_UTF_32__ == 1, "UTF-32 char32_t");
static_assert(__STDC_EMBED_NOT_FOUND__ == 0, "embed not found");
static_assert(__STDC_EMBED_FOUND__ == 1, "embed found");
static_assert(__STDC_EMBED_EMPTY__ == 2, "embed empty");

#if __has_include(<stdbit.h>) && __has_include(<stdckdint.h>) && \
    __has_embed("embed_fixture.bin") == __STDC_EMBED_FOUND__ && \
    __has_c_attribute(nodiscard) == 202311L
#define AUDIT_FEATURES 1
#else
#define AUDIT_FEATURES 0
#endif

#if AUDIT_FEATURES
#define AUDIT_OK
#endif

#ifdef AUDIT_NEVER_DEFINED
static const int g_elifdef = 0;
#elifdef AUDIT_OK
static const int g_elifdef = 1;
#else
static const int g_elifdef = 2;
#endif

static const int g_features = AUDIT_FEATURES;

/* ------------------------------------------------------------------ */
/* #embed + __VA_OPT__ + literals                                      */
/* ------------------------------------------------------------------ */

/* Fixture bytes: 00 01 02 03 0D 0A 1A 4D 43 7F 80 FE FF 20 7E 5A. */
static const unsigned char g_embed4[] = {
#embed "embed_fixture.bin" limit(4)
};

#define AUDIT_ARR(...) { 1 __VA_OPT__(,) __VA_ARGS__ }
static const int g_vaopt_empty[] = AUDIT_ARR();
static const int g_vaopt_args[] = AUDIT_ARR(2, 3);

static const unsigned int g_binary = 0b1100'0011u;   /* 195 */
static const int g_separator = 1'000'000;
static const unsigned char g_u8char = u8'A';
static const char16_t g_u16str[] = u"A\u4E2D";

/* ------------------------------------------------------------------ */
/* constexpr + enum : uint8_t + anonymous union + bit-field            */
/* ------------------------------------------------------------------ */

enum Mode : uint8_t { MODE_IDLE = 0, MODE_RUN = 1, MODE_LAST = 255 };

struct Bits {
    unsigned int hi : 4;
    unsigned int lo : 4;
};

struct Conf {
    enum Mode mode;
    union {
        int ival;
        unsigned uval;
    };
    struct Bits bits;
    unsigned char tag;
};

constexpr struct Conf GCONF = {
    .mode = MODE_RUN,
    .ival = 42,
    .bits = { .hi = 9, .lo = 5 },
    .tag = 7
};

static_assert(GCONF.mode == MODE_RUN, "constexpr enum member");
static_assert(GCONF.ival == 42, "constexpr anonymous union member");
static_assert(GCONF.bits.hi == 9 && GCONF.bits.lo == 5, "constexpr bits");
static_assert(GCONF.tag == 7, "constexpr tag");
static_assert(sizeof(enum Mode) == 1, "enum Mode is 1 byte");
static_assert(sizeof(struct Conf) == 16, "struct Conf is 16 bytes");
static_assert(offsetof(struct Conf, tag) == 12, "tag offset");

/* ------------------------------------------------------------------ */
/* typeof / auto / nullptr / _Generic / alignas                        */
/* ------------------------------------------------------------------ */

alignas(32) static int g_aligned32 = 5;

static int audit_types(void)
{
    const int cx = 7;
    typeof(cx) tc = cx;             /* const int */
    typeof_unqual(cx) tu = cx;      /* int */
    auto ai = 40 + 2;               /* int */
    auto ad = 2.5;                  /* double */
    auto anp = nullptr;             /* nullptr_t */
    alignas(32) int la = 9;
    int gen_i = _Generic(ai, int: 1, default: 0);
    int gen_d = _Generic(ad, double: 2, default: 0);
    int gen_np = _Generic(anp, nullptr_t: 3, default: 0);
    int gen_u = _Generic(tu, int: 4, default: 0);
    int gen_null = _Generic(nullptr, void *: 5, nullptr_t: 6, default: 0);
    int r = 1;

    tu += 3;                        /* typeof_unqual really dropped const */
    r &= (tc == 7 && tu == 10);
    r &= (ai == 42 && ad > 2.49 && ad < 2.51);
    r &= (anp == nullptr && sizeof(anp) == sizeof(nullptr_t));
    r &= (gen_i == 1 && gen_d == 2 && gen_np == 3 && gen_u == 4);
    r &= (gen_null == 6);
    /* alignof(object) yields the declared type's alignment (C23 6.5.3.1);
     * alignas(32) raises the object's address alignment instead. */
    r &= (alignof(la) == alignof(int));
    r &= (((unsigned int)&la & 31u) == 0u);
    r &= (((unsigned int)&g_aligned32 & 31u) == 0u);
    r &= (g_aligned32 == 5);
    return r;
}

/* ------------------------------------------------------------------ */
/* _BitInt(128), <stdckdint.h>, <stdbit.h>, unreachable()              */
/* ------------------------------------------------------------------ */

static int audit_dead(int v)
{
    switch (v) {
    case 1:
        return 11;
    default:
        unreachable();
    }
    return 0;
}

static int audit_integers(void)
{
    unsigned _BitInt(128) ub = (unsigned _BitInt(128))1uwb << 100;
    _BitInt(128) sb = -( _BitInt(128))5wb;
    int ci = 0;
    bool ov = false;
    int r = 1;

    ub += 0x1234uwb;
    r &= ((ub >> 100) == 1uwb);
    r &= ((ub & 0xFFFFuwb) == 0x1234uwb);
    r &= (sizeof(ub) == 16);
    r &= (sb == -5);

    ov = ckd_add(&ci, 40, 2);
    r &= (!ov && ci == 42);
    ov = ckd_add(&ci, 2147483647, 1);
    r &= (ov && ci == (-2147483647 - 1));
    ov = ckd_mul(&ci, 1000, 1000);
    r &= (!ov && ci == 1000000);
    ov = ckd_mul(&ci, 65536, 65536);
    r &= (ov && ci == 0);

    r &= (stdc_count_ones((unsigned int)g_binary) == 4);
    r &= (stdc_bit_ceil((unsigned int)5u) == 8u);
    r &= (stdc_has_single_bit((unsigned int)64u));
    r &= (!stdc_has_single_bit((unsigned int)g_binary));
    r &= (audit_dead(1) == 11);
    return r;
}

/* ------------------------------------------------------------------ */
/* VLA + empty initializer + flexible array member                     */
/* ------------------------------------------------------------------ */

struct Flex {
    int n;
    int data[];
};

static int audit_vla(int rows, int cols)
{
    int m[rows][cols] = {};
    struct Flex *pf;
    int i, j;
    int r = 1;

    for (i = 0; i < rows; i++) {
        for (j = 0; j < cols; j++) {
            if (m[i][j] != 0)
                r = 0;
            m[i][j] = i * cols + j;
        }
    }
    r &= (m[0][0] == 0 && m[2][3] == 11);

    pf = (struct Flex *)malloc(sizeof(struct Flex) + 3 * sizeof(int));
    if (pf == nullptr) {
        r = 0;
    } else {
        pf->n = 3;
        pf->data[0] = 4;
        pf->data[1] = 5;
        pf->data[2] = 6;
        r &= (pf->n == 3 && pf->data[0] + pf->data[1] + pf->data[2] == 15);
        free(pf);
    }
    return r;
}

/* ------------------------------------------------------------------ */
/* attributes, unnamed parameters, labels                              */
/* ------------------------------------------------------------------ */

[[nodiscard]] static int audit_nodiscard(void)
{
    return 21;
}

[[maybe_unused]] static int g_maybe_unused = 3;

static int audit_named(int, int b, double)
{
    return b;
}

static int audit_fallthrough(int v)
{
    switch (v) {
    case 1:
        [[fallthrough]];
    case 2:
        return 2;
    default:
        return 0;
    }
}

static int audit_labels(void)
{
    int r = 1;
    int v = 0;

    goto skip;
skip: int declared = 123;
    v = declared;
    r &= (v == 123);

    switch (2) {
    case 2: int in_case = 7; r &= (in_case == 7); break;
    default: r = 0; break;
    }

    {
        if (1)
            goto block_end;
        r = 0;
    block_end:
    }

    {
    first: second:
    }
    return r;
}

/* ------------------------------------------------------------------ */
/* _Atomic + setjmp/longjmp + <signal.h>                               */
/* ------------------------------------------------------------------ */

static jmp_buf g_env;
static volatile int g_hits;

static void audit_on_sigint(int sig)
{
    g_hits++;
    (void)sig;
    longjmp(g_env, 7);
}

static int audit_atomic_jump(void)
{
    _Atomic int ai = 1;
    int expected = 42;
    int r = 1;

    atomic_fetch_add(&ai, 41);
    r &= (ai == 42);
    r &= (atomic_compare_exchange_strong(&ai, &expected, 99));
    r &= (ai == 99);
    expected = 42;
    r &= (!atomic_compare_exchange_strong(&ai, &expected, 7));
    r &= (expected == 99 && ai == 99);

    {
        volatile int rv = setjmp(g_env);
        if (rv == 0) {
            g_hits = 0;
            r &= (signal(SIGINT, audit_on_sigint) == SIG_DFL);
            r &= (raise(SIGINT) == 0);
            r = 0;              /* raise() must not return normally */
        } else {
            r &= (rv == 7 && g_hits == 1);
        }
    }
    return r;
}

/* ------------------------------------------------------------------ */
/* <time.h> + <math.h> + %b / %.4f / %lf                               */
/* ------------------------------------------------------------------ */

static int audit_time_libc(void)
{
    struct tm tm;
    time_t t = 951782400LL;         /* 2000-02-29T00:00:00Z */
    char buf[64];
    int bv = 0;
    double dv = 0.0;
    char *dup;
    int r = 1;

    memset(&tm, 0, sizeof(tm));
    r &= (gmtime_r(&t, &tm) == &tm);
    r &= (tm.tm_year == 100 && tm.tm_mon == 1 && tm.tm_mday == 29);
    r &= (mktime(&tm) == t);
    r &= (strftime(buf, sizeof(buf), "%Y-%m-%d", &tm) == 10);
    r &= (strcmp(buf, "2000-02-29") == 0);

    r &= (sin(0.0) == 0.0);
    r &= (fabs(cos(0.0) - 1.0) < 1e-9);
    r &= (sqrt(16.0) == 4.0);

    snprintf(buf, sizeof(buf), "%#b", (unsigned int)g_binary);
    r &= (strcmp(buf, "0b11000011") == 0);
    snprintf(buf, sizeof(buf), "%.4f", 3.14159);
    r &= (strcmp(buf, "3.1416") == 0);
    r &= (sscanf("0b11000011 2.5", "%b %lf", &bv, &dv) == 2);
    r &= (bv == 195 && dv == 2.5);

    dup = strdup("audit");
    r &= (dup != nullptr && strcmp(dup, "audit") == 0);
    free(dup);

    memset(buf, 'Z', sizeof(buf));
    memset_explicit(buf, 'x', 3);
    r &= (buf[0] == 'x' && buf[2] == 'x' && buf[3] == 'Z');

    r &= (memalignment((const void *)0x1230) == 16);
    return r;
}

/* ------------------------------------------------------------------ */
/* atexit PASS token                                                   */
/* ------------------------------------------------------------------ */

static void audit_on_exit(void)
{
    const char *p = ok ? "M12:C23:PASS\n" : "M12:C23:FAIL\n";

    minios_serial_write(p, (unsigned int)strlen(p));
}

int main(void)
{
    CHECK(atexit(audit_on_exit) == 0);

    /* ---- preprocessor / literal cross-checks ---- */
    CHECK(g_features == 1);
    CHECK(g_elifdef == 1);
    CHECK(sizeof(g_embed4) == 4);
    CHECK(g_embed4[0] == 0x00 && g_embed4[1] == 0x01 &&
          g_embed4[2] == 0x02 && g_embed4[3] == 0x03);
    CHECK(sizeof(g_vaopt_empty) == sizeof(int) && g_vaopt_empty[0] == 1);
    CHECK(sizeof(g_vaopt_args) == 3 * sizeof(int));
    CHECK(g_vaopt_args[0] == 1 && g_vaopt_args[1] == 2 &&
          g_vaopt_args[2] == 3);
    CHECK(g_binary == 195u);
    CHECK(g_separator == 1000000);
    CHECK(g_u8char == 65u && sizeof(g_u8char) == 1);
    CHECK(sizeof(g_u16str) == 6);
    CHECK(g_u16str[0] == 0x0041 && g_u16str[1] == 0x4E2D &&
          g_u16str[2] == 0);

    /* ---- constexpr object ---- */
    CHECK(GCONF.mode == MODE_RUN);
    CHECK(GCONF.ival == 42);
    CHECK(GCONF.bits.hi == 9 && GCONF.bits.lo == 5);
    CHECK(GCONF.tag == 7);
    CHECK(MODE_LAST == 255);

    CHECK(audit_types());
    CHECK(audit_integers());
    CHECK(audit_vla(3, 4));
    CHECK(audit_nodiscard() == 21);
    CHECK(g_maybe_unused == 3);
    CHECK(audit_named(1, 2, 3.0) == 2);
    CHECK(audit_fallthrough(1) == 2 && audit_fallthrough(2) == 2);
    CHECK(audit_fallthrough(3) == 0);
    CHECK(audit_labels());
    CHECK(audit_atomic_jump());
    CHECK(audit_time_libc());

    return 0;
}
