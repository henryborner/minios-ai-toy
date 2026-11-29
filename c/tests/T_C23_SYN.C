/* MiniCC M9c runtime test: ISO C23 attributes, empty initializer {},
 * labels before declarations / at block end, unnamed parameters and
 * () meaning (void).  Built by the host compiler and run in MiniOS. */
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
#include <minios.h>

#if __has_c_attribute(deprecated) == 202311L && \
    __has_c_attribute(__deprecated__) == 202311L && \
    __has_c_attribute(fallthrough) == 202311L && \
    __has_c_attribute(__fallthrough__) == 202311L && \
    __has_c_attribute(maybe_unused) == 202311L && \
    __has_c_attribute(__maybe_unused__) == 202311L && \
    __has_c_attribute(nodiscard) == 202311L && \
    __has_c_attribute(__nodiscard__) == 202311L && \
    __has_c_attribute(noreturn) == 202311L && \
    __has_c_attribute(__noreturn__) == 202311L && \
    __has_c_attribute(_Noreturn) == 202311L && \
    __has_c_attribute(reproducible) == 202311L && \
    __has_c_attribute(__reproducible__) == 202311L && \
    __has_c_attribute(unsequenced) == 202311L && \
    __has_c_attribute(__unsequenced__) == 202311L
static int ha_std = 1;
#else
static int ha_std = 0;
#endif

#if __has_c_attribute(gnu::nonexistent) == 0 && \
    __has_c_attribute(vendor::name) == 0 && \
    __has_c_attribute(not_a_real_attribute) == 0
static int ha_unknown = 1;
#else
static int ha_unknown = 0;
#endif

struct [[nodiscard]] Res { int err; };
union [[maybe_unused]] UU { int i; double d; };
enum [[deprecated]] Tag { OLD [[deprecated]] = 1, NEW = 2 };
struct M { int [[maybe_unused]] a; [[maybe_unused]] int b; };
struct Big { int a[4]; };

[[nodiscard]] static int nd_value(void) { return 5; }
[[nodiscard("must use")]] static int nd_msg(void) { return 9; }
[[deprecated("old value")]] static int old_value(void) { return 3; }
[[noreturn]] static void never_returns(void) { }
[[_Noreturn]] static void never2(void) { }
[[unsequenced]] static int unseq(int x) { return x + 1; }
[[reproducible]] static int repro(int x) { return x * 2; }
static struct Res make_res(void) { struct Res r = {}; r.err = 7; return r; }

static int g_i = {};
static double g_d = {};
static long long g_ll = {};
static bool g_b = {};
static int *g_p = {};
static nullptr_t g_np = {};
static struct Res g_r = {};
static union UU g_u = {};
static int g_a[4] = {};
static struct Res g_sa[2] = { {}, { .err = 8 } };
static [[maybe_unused]] int g_attr = 11;

/* Unnamed parameters must still consume their exact cdecl ABI bytes. */
static int pick(int, int b, double, struct Res, int e) { return b + e; }
static int pick_ll(int, long long q, double, int z) { return (int)q + z; }
static int pick_8b(int, long long, double, int z) { return z; }

static struct Big mk(int, int b, double d)
{
    struct Big r = {};
    r.a[0] = b;
    r.a[1] = (int)d;
    return r;
}

static int zero_args() { return 77; }

static int nested_index(void)
{
    int a[3][4];
    int b[3] = { 0, 1, 2 };
    int i = 1;

    a[b[i]][2] = 7;
    return a[1][2] == 7 && a[b[i]][2] == 7;
}

static int label_tests(void)
{
    int ok = 1;
    int r = 0;

    goto skip;
skip: int x = 123;
    r = x;
    ok &= (r == 123);

    switch (1) {
    case 1: int y = 7; ok &= (y == 7); break;
    default: ok = 0; break;
    }

    {
        if (1)
            goto done;
        r = 99;
    done:
    }
    ok &= (r == 123);

    {
    a: b:
    }
    return ok;
}

static int vla_label_test(int n)
{
    int ok = 1;
    int seen = 0;

    {
        int v[n] = {};
        ok &= (v[0] == 0 && v[n - 1] == 0);
        if (n > 0)
            goto end;
        v[0] = 5;
    end:
    }
    seen = 1;
    ok &= (seen == 1);
    {
        int w[n] = {};
        w[0] = 1;
        ok &= (w[0] == 1);
    }
    return ok;
}

static void dirty_stack(int depth)
{
    volatile unsigned char buf[256];
    int i;

    for (i = 0; i < 256; i++)
        buf[i] = 0xA5;
    if (depth > 0)
        dirty_stack(depth - 1);
}

static int empty_init_tests(int n)
{
    int ok = 1;
    int li = {};
    double ld = {};
    long long lll = {};
    bool lb = {};
    int *lp = {};
    struct Res lr = {};
    union UU lu = {};
    int la[4] = {};
    struct Res lsa[2] = { {}, { .err = 5 } };
    int r = 2, c = 3;
    int v[n] = {};
    int m[r][c] = {};
    int i, j;

    dirty_stack(4);
    ok &= (li == 0 && ld == 0.0 && lll == 0 && !lb && lp == 0);
    ok &= (lr.err == 0 && lu.i == 0);
    ok &= (la[0] == 0 && la[3] == 0);
    ok &= (lsa[0].err == 0 && lsa[1].err == 5);

    for (i = 0; i < n; i++)
        ok &= (v[i] == 0);
    for (i = 0; i < r; i++)
        for (j = 0; j < c; j++)
            ok &= (m[i][j] == 0);
    return ok;
}

static int vla_zero_after_dirty(int n)
{
    int ok = 1;
    int i;

    dirty_stack(6);
    {
        int v[n] = {};
        int r = 3, c = 4;
        int m[r][c] = {};

        for (i = 0; i < n; i++)
            ok &= (v[i] == 0);
        for (i = 0; i < r; i++) {
            int j;
            for (j = 0; j < c; j++)
                ok &= (m[i][j] == 0);
        }
    }
    return ok;
}

static int attrs_misc(int v)
{
    struct M m = {};

    m.a = 1;
    m.b = 2;
    switch (v) {
    case 1:
        [[fallthrough]];
    case 2:
        return m.a + m.b;
    default:
        return 0;
    }
}

static int param_attrs([[maybe_unused]] int a, int [[maybe_unused]] b)
{
    return b;
}

int main(void)
{
    int ok = 1;
    struct Res cl = (struct Res){};
    int *cp = (int[4]){};
    int cz = (int){};
    struct Big bg;

    bg = mk(1, 42, 7.5);
    ok &= (cl.err == 0 && cp[0] == 0 && cp[3] == 0 && cz == 0);
    ok &= (bg.a[0] == 42 && bg.a[1] == 7);

    ok &= (ha_std == 1);
    ok &= (ha_unknown == 1);
    ok &= (g_attr == 11);

    ok &= (nd_value() == 5);
    ok &= (nd_msg() == 9);
    ok &= (old_value() == 3);
    ok &= (unseq(4) == 5);
    ok &= (repro(4) == 8);
    ok &= (OLD == 1 && NEW == 2);
    nd_value();
    (void)nd_msg();
    ok &= (make_res().err == 7);
    make_res();
    (void)make_res();

    ok &= (pick(1, 2, 3.0, (struct Res){}, 4) == 6);
    ok &= (pick_ll(1, 6LL, 2.0, 3) == 9);
    ok &= (pick_8b(1, 2LL, 3.0, 4) == 4);
    ok &= (zero_args() == 77);
    ok &= (param_attrs(1, 2) == 2);
    ok &= (attrs_misc(1) == 3 && attrs_misc(2) == 3);

    ok &= (g_i == 0 && g_d == 0.0 && g_ll == 0 && !g_b && g_p == 0);
    ok &= (g_np == nullptr);
    ok &= (g_r.err == 0 && g_u.i == 0);
    ok &= (g_a[0] == 0 && g_a[3] == 0);
    ok &= (g_sa[0].err == 0 && g_sa[1].err == 8);

    ok &= nested_index();
    ok &= label_tests();
    ok &= vla_label_test(9);
    ok &= empty_init_tests(37);
    ok &= vla_zero_after_dirty(41);

    if (ok)
        minios_serial_write("M9C:SYN:PASS\n", 13);
    else
        minios_serial_write("M9C:SYN:FAIL\n", 13);
    return ok ? 0 : 1;
}
