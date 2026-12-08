/* MiniCC M10c runtime test - ISO C23 `_BitInt(N)` up to 256 bits.
 *
 * Compiled and executed inside MiniOS by c/tests/minicc_test.py.
 * 100% original MIT test code.
 */
#include <limits.h>
#include <string.h>
#include <complex.h>
#include <math.h>
#include <minios.h>

#define ONE128 ((unsigned _BitInt(128))1)
#define ONE256 ((unsigned _BitInt(256))1)

static int ok = 1;

static void ck(int cond)
{
    if (!cond)
        ok = 0;
}

#define CHECK(c) ck(!!(c))

struct Pack {
    unsigned _BitInt(5) a;
    unsigned _BitInt(12) b;
    unsigned _BitInt(24) c;
    unsigned _BitInt(48) d;
};

struct W {
    unsigned _BitInt(128) v;
    int tag;
};

static unsigned _BitInt(128) g_u128 = 0x123456789abcdef0uwb;
static _BitInt(128) g_s128 = -0x123456789abcdef0wb;
static unsigned _BitInt(256) g_u256 = (ONE256 << 200);
static _BitInt(256) g_neg256 = -1;
static struct W g_ws = { (ONE128 << 100), 7 };

static unsigned _BitInt(128) add128(unsigned _BitInt(128) a,
                                    unsigned _BitInt(128) b)
{
    return a + b;
}

static _BitInt(256) mul256(_BitInt(256) a, _BitInt(256) b)
{
    return a * b;
}

static _BitInt(128) make_neg128(int v)
{
    _BitInt(128) r = v;
    return r;
}

int main(void)
{
    /* ---- narrow widths ---- */
    unsigned _BitInt(1) u1 = 0;
    u1++;
    CHECK(u1 == 1);
    u1++;
    CHECK(u1 == 0);

    {
        unsigned _BitInt(5) u5 = 31;
        u5 = u5 + 2;
        CHECK(u5 == 1);
        u5 = 17;
        CHECK((u5 << 2) == 4);
        CHECK((u5 / 3) == 5);
        CHECK((u5 % 3) == 2);
    }

    {
        _BitInt(5) s5 = 15;
        s5 = s5 + 1;
        CHECK(s5 == -16);
        s5 = s5 - 1;
        CHECK(s5 == 15);
        s5 = -16;
        CHECK(s5 < 0);
        CHECK((s5 >> 2) == -4);
        CHECK((s5 & 1) == 0);
    }

    {
        unsigned _BitInt(12) u12 = 4095;
        u12 = u12 + 1;
        CHECK(u12 == 0);
        u12 = 1234;
        CHECK((u12 * 3) == 3702);
    }

    {
        unsigned _BitInt(24) u24 = 0xFFFFFFuwb;
        u24 += 2;
        CHECK(u24 == 1);
        u24 = 0x123456uwb;
        CHECK((u24 >> 8) == 0x1234uwb);
    }

    {
        unsigned _BitInt(48) u48 = 0xFFFFFFFFFFFFuwb;
        CHECK(u48 == 0xFFFFFFFFFFFFuwb);
        u48 = u48 + 2;
        CHECK(u48 == 1);
        u48 = 0x800000000000uwb;
        u48 -= 1;
        CHECK(u48 == 0x7FFFFFFFFFFFuwb);
        CHECK((0x123456789ABuwb + 0x10000000001uwb) ==
              0x23456789ACuwb);
        CHECK((0x123456789ABuwb * 3uwb) == 0x169D0369D01uwb);
        CHECK((0x123456789ABuwb / 7uwb) == 0x299C335CCFuwb);
        CHECK((0x123456789ABuwb % 7uwb) == 2uwb);
    }

    /* ---- literal suffixes and type distinctness ---- */
    CHECK(5wb == 5);
    CHECK(5uwb == 5);
    CHECK(_Generic(0uwb, unsigned _BitInt(1): 1, default: 0) == 1);
    CHECK(_Generic(5uwb, unsigned _BitInt(3): 1, default: 0) == 1);
    CHECK(_Generic(255uwb, unsigned _BitInt(8): 1, default: 0) == 1);
    CHECK(_Generic(5wb, _BitInt(4): 1, default: 0) == 1);
    CHECK(_Generic(127wb, _BitInt(8): 1, default: 0) == 1);
    CHECK(_Generic((_BitInt(5))1 + (_BitInt(5))2,
                   _BitInt(5): 1, int: 2, default: 0) == 1);
    CHECK(_Generic((_BitInt(32))0, int: 1, default: 0) == 0);
    CHECK(_Generic((_BitInt(8))0, signed char: 1, default: 0) == 0);
    CHECK(_Generic((_BitInt(12))0, _BitInt(16): 1, default: 0) == 0);
    CHECK(_Generic((unsigned _BitInt(128))0,
                   unsigned _BitInt(128): 1, default: 0) == 1);
    CHECK(_Generic(0x10000000000000000uwb,
                   unsigned _BitInt(65): 1, default: 0) == 1);

    /* ---- packed struct layout ---- */
    CHECK(sizeof(struct Pack) == 16);
    {
        struct Pack p;
        p.a = 31;
        p.b = 4000;
        p.c = 0x123456uwb;
        p.d = 0x123456789ABuwb;
        CHECK(p.a == 31);
        CHECK(p.b == 4000);
        CHECK(p.c == 0x123456uwb);
        CHECK(p.d == 0x123456789ABuwb);
    }

    /* ---- 128-bit arithmetic and word-boundary carries ---- */
    {
        unsigned _BitInt(128) one = 1uwb;
        unsigned _BitInt(128) a = 0x123456789abcdef0uwb;
        unsigned _BitInt(128) x;

        CHECK((one << 100) == 0x10000000000000000000000000uwb);
        x = (one << 64) + 0xFFFFFFFFFFFFFFFFuwb;
        CHECK(x == 0x1FFFFFFFFFFFFFFFFuwb);
        x = (one << 100) + 0x123456789ABCDEF0123456789ABCDEF0uwb;
        CHECK(x ==
              0x123456789ABCDEF0123456789ABCDEF0uwb +
              (ONE128 << 100));
        CHECK((((unsigned _BitInt(128))0xFFFFFFFFFFFFFFFFuwb) *
               0xFFFFFFFFFFFFFFFFuwb) ==
              0xFFFFFFFFFFFFFFFE0000000000000001uwb);
        CHECK(((one << 100) / (one << 32)) ==
              0x100000000000000000uwb);
        CHECK(((one << 100) % (one << 32)) == 0uwb);
        CHECK((a - a) == 0uwb);
        CHECK((a + a) == 0x2468ACF13579BDE0uwb);
    }

    /* ---- signed wide division, modulo and arithmetic shifts ---- */
    {
        _BitInt(128) sa = -7;
        _BitInt(128) sb = 2;
        _BitInt(128) s = -0x10wb;

        CHECK((sa / sb) == -3);
        CHECK((sa % sb) == -1);
        CHECK((s >> 2) == -4);
        CHECK((-0x123456789ABCDEF0123456789ABCDEF0wb / 3) < 0);
    }

    /* ---- bitwise and shifts ---- */
    {
        unsigned _BitInt(128) p = 0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFuwb;
        unsigned _BitInt(128) q = 0x0F0F0F0F0F0F0F0Fuwb;
        unsigned _BitInt(128) top = 0x80000000000000000000000000000000uwb;

        CHECK((p & q) == q);
        CHECK((p | 0uwb) == p);
        CHECK((p ^ p) == 0uwb);
        CHECK((~p) == 0uwb);
        CHECK((top >> 127) == 1uwb);
        CHECK((q << 64) == 0x0F0F0F0F0F0F0F0F0000000000000000uwb);
    }

    /* ---- comparisons, truthiness ---- */
    {
        unsigned _BitInt(128) one = 1uwb;
        unsigned _BitInt(128) big = ONE128 << 100;
        _BitInt(128) neg = -1;
        unsigned _BitInt(128) umax = (unsigned _BitInt(128))-1;

        CHECK(one < big);
        CHECK(big > one);
        CHECK(one != big);
        CHECK(!(one == big));
        CHECK(neg < 0);
        CHECK(neg != 0);
        CHECK(umax > 0);
        CHECK(!(unsigned _BitInt(128))0);
        CHECK((ONE128 << 100) ? 1 : 0);
        if (big)
            ok &= 1;
        else
            ok = 0;
    }

    /* ---- compound assignment and increment/decrement ---- */
    {
        unsigned _BitInt(128) c = 0xFFFFFFFFFFFFFFFFuwb;
        c += 1uwb;
        CHECK(c == (ONE128 << 64));
        c <<= 1;
        CHECK(c == (ONE128 << 65));
        c -= 1uwb;
        CHECK(c == ((ONE128 << 65) - 1uwb));
        c = 1uwb;
        CHECK(c++ == 1uwb);
        CHECK(c == 2uwb);
        CHECK(++c == 3uwb);
        CHECK(--c == 2uwb);
        c *= 3uwb;
        CHECK(c == 6uwb);
    }

    /* ---- conversions ---- */
    {
        _BitInt(128) sv = -5;
        int i = (int)sv;
        long long ll = (long long)sv;
        unsigned _BitInt(256) w = (unsigned _BitInt(256))sv;
        _BitInt(96) n96 = (_BitInt(96))sv;
        bool bv = (bool)0uwb;

        CHECK(i == -5);
        CHECK(ll == -5);
        CHECK(w == (unsigned _BitInt(256))-5);
        CHECK(n96 == -5);
        CHECK(!bv);
        bv = (bool)(ONE128 << 127);
        CHECK(bv);
        CHECK((_BitInt(128))(-1) == -1);
        CHECK((unsigned _BitInt(128))0 == 0uwb);
    }

    /* ---- 96-bit arithmetic ---- */
    {
        _BitInt(96) s96 = -5;
        unsigned _BitInt(96) u96 = 0;

        CHECK((s96 + 5) == 0);
        CHECK((s96 >> 1) == -3);
        u96 = (unsigned _BitInt(96))-1 >> 95;
        CHECK(u96 == 1uwb);
    }

    /* ---- function pass/return by value ---- */
    CHECK(add128(ONE128 << 100, 5uwb) == ((ONE128 << 100) + 5uwb));
    CHECK(mul256(3, 4) == 12);
    CHECK(make_neg128(-9) == -9);
    CHECK(sizeof(mul256(1, 1)) == 32);

    /* ---- arrays and structs containing wide values ---- */
    {
        unsigned _BitInt(128) arr[2];
        struct W local = { (ONE128 << 100), 9 };
        struct W copy;

        arr[0] = 0x123456789ABCDEF0uwb;
        arr[1] = arr[0] + 1uwb;
        CHECK(arr[1] == 0x123456789ABCDEF1uwb);
        CHECK(local.v == (ONE128 << 100));
        CHECK(local.tag == 9);
        copy = local;
        CHECK(copy.v == local.v);
        CHECK(copy.tag == 9);
    }

    /* ---- compound assignment with a wider _BitInt RHS (C23 6.5.16.2) ----
     * The operation happens in the wide common type; the divisor must not be
     * truncated to the LHS width (2^40 / 2^70 would become 0 -> SIGFPE). */
    {
        int i = 10;
        long long ll = 10;

        i /= (ONE128 << 40);
        CHECK(i == 0);
        i = 10;
        i %= (ONE128 << 40);
        CHECK(i == 10);
        i = -10;
        i %= (unsigned _BitInt(128))3uwb; /* (2^128 - 10) % 3 == 0 */
        CHECK(i == 0);
        CHECK((i = 100, (i /= (ONE128 << 40))) == 0);

        ll /= (ONE128 << 70);
        CHECK(ll == 0);
        ll = 10;
        ll %= (ONE128 << 70);
        CHECK(ll == 10);
        ll = -10;
        ll %= (unsigned _BitInt(128))3uwb;
        CHECK(ll == 0);
    }

    {
        _BitInt(40) b40 = -10;
        unsigned int ui = 0xFFFFFFFFu;
        _Bool bv = 1;

        b40 %= (unsigned _BitInt(128))3uwb;
        CHECK(b40 == 0);
        ui /= (ONE128 << 40);
        CHECK(ui == 0);
        ui = 0xFFFFFFFFu;
        ui %= (ONE128 << 40);
        CHECK(ui == 0xFFFFFFFFu);
        bv /= (_BitInt(128))-1wb; /* 1 / -1 = -1 -> _Bool 1 */
        CHECK(bv == 1);
    }

    /* ---- bit-field lvalues with a wider _BitInt RHS (C23 6.5.16.2) ---- */
    {
        struct BF32 {
            unsigned int u : 5;
            int s : 5;
        } b;
        struct BF64 {
            unsigned long long w : 40;
            long long z : 40;
        } q;

        b.u = 10;
        b.u /= (ONE128 << 40);
        CHECK(b.u == 0);
        b.u = 10;
        b.u %= (ONE128 << 40);
        CHECK(b.u == 10);
        b.s = -10;
        b.s %= (unsigned _BitInt(128))3uwb;
        CHECK(b.s == 0);
        b.u = (unsigned _BitInt(128))7uwb;
        CHECK(b.u == 7);
        b.s = (_BitInt(128))-3wb;
        CHECK(b.s == -3);
        b.u += (unsigned _BitInt(128))3uwb;
        CHECK(b.u == 10);

        q.w = 10;
        q.w /= (ONE128 << 70);
        CHECK(q.w == 0);
        q.w = 10;
        q.w %= (ONE128 << 70);
        CHECK(q.w == 10);
        q.z = -10;
        q.z %= (unsigned _BitInt(128))3uwb;
        CHECK(q.z == 0);
        q.w = (unsigned _BitInt(128))7uwb;
        CHECK(q.w == 7);
        q.w += (unsigned _BitInt(128))3uwb;
        CHECK(q.w == 10);
    }

    /* ---- bit-field/real LHS with FP or _Complex RHS ---- */
    {
        struct {
            int s : 8;
            unsigned int u : 8;
        } b;
        int i = 10;
        unsigned int ui = 10;
        long long ll = 10;
        _BitInt(65) w = 10;
        float f = 10.0f;
        double d = 10.0;

        b.s = 3;
        b.s += 1.5;
        b.u = 3;
        b.u *= 2.5;
        CHECK(b.s == 4 && b.u == 7);
        b.s = 3;
        b.s -= 0.5;
        b.u = 3;
        b.u /= 2.0;
        CHECK(b.s == 2 && b.u == 1);
        b.s = 3;
        b.u = 3;
        b.s = 3.5;
        b.u = 3.5;
        CHECK(b.s == 3 && b.u == 3);

        i /= CMPLX(1.5, 2.0);
        ui /= CMPLX(1.5, 2.0);
        ll /= CMPLX(1.5, 2.0);
        CHECK(i == 2 && ui == 2 && ll == 2);

        b.s = 10;
        b.u = 10;
        b.s /= CMPLX(1.5, 2.0);
        b.u /= CMPLX(1.5, 2.0);
        CHECK(b.s == 2 && b.u == 2);

        w -= CMPLX(1.5, 2.0);
        CHECK(w == 8);
        w = 10;
        w *= CMPLX(1.5, 2.0);
        CHECK(w == 15);
        w = 10;
        w /= CMPLX(1.5, 2.0);
        CHECK(w == 2);

        f /= CMPLX(1.5, 2.0);
        d /= CMPLX(1.5, 2.0);
        CHECK(fabs((double)f - 2.4) < 1e-6);
        CHECK(fabs(d - 2.4) < 1e-12);
    }

    /* ---- global initializers ---- */
    CHECK(g_u128 == 0x123456789abcdef0uwb);
    CHECK(g_s128 == -0x123456789abcdef0wb);
    CHECK(g_u256 == (ONE256 << 200));
    CHECK(g_neg256 == -1);
    CHECK(g_ws.v == (ONE128 << 100));
    CHECK(g_ws.tag == 7);

    if (ok)
        minios_serial_write("M10C:BI:PASS\n", 13);
    else
        minios_serial_write("M10C:BI:FAIL\n", 13);
    return ok ? 0 : 1;
}
