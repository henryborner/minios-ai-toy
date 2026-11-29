/* MiniCC M14a torture 04 - structs, unions, bit-fields and initializer
 * torture.  100% original clean-room MIT test code.
 */
#include <stdlib.h>
#include "tcommon.h"

static t_u64 hash_bytes(const void *p, int n)
{
    const unsigned char *b = (const unsigned char *)p;
    t_u64 h = 0;
    int i;
    for (i = 0; i < n; i++)
        T_MIX(h, b[i]);
    return h;
}

struct P { int x; int y; };

static struct P g_p(int v)
{
    struct P r;
    r.x = v * 10;
    r.y = v * 10 + 1;
    return r;
}

static int f_p(struct P a, struct P b)
{
    return a.x * 100 + a.y * 10 + b.y;
}

static t_u64 c401(void)
{
    struct P a;
    struct P b;
    struct P c;
    t_u64 h = 0;
    a.x = 1;
    a.y = 2;
    b.x = 3;
    b.y = 4;
    c.x = 5;
    c.y = 6;
    a = a;
    T_MIX(h, a.x);
    T_MIX(h, a.y);
    a = b = c;
    T_MIX(h, a.x);
    T_MIX(h, a.y);
    T_MIX(h, b.x);
    T_MIX(h, b.y);
    T_MIX(h, c.x);
    T_MIX(h, c.y);
    return h;
}

static t_u64 c402(void)
{
    struct P s1;
    struct P s2;
    t_u64 h = 0;
    int c;
    s1.x = 1;
    s1.y = 2;
    s2.x = 3;
    s2.y = 4;
    for (c = 0; c < 2; c++) {
        T_MIX(h, (c ? s1 : s2).x);
        T_MIX(h, (c ? s1 : s2).y);
    }
    T_MIX(h, (c ? s1 : s2).x + (c ? s2 : s1).y);
    return h;
}

struct R { int arr[4]; int n; };

static struct R make_r(int seed)
{
    struct R r;
    int i;
    for (i = 0; i < 4; i++)
        r.arr[i] = seed * 10 + i;
    r.n = seed + 100;
    return r;
}

static t_u64 c403(void)
{
    t_u64 h = 0;
    T_MIX(h, make_r(3).arr[1]);
    T_MIX(h, make_r(4).n);
    T_MIX(h, make_r(2).arr[0] + make_r(5).arr[3]);
    T_MIX(h, (make_r(7).n == 107));
    return h;
}

#define DEF_SV(TAG, N)                                                    \
    struct TAG { char b[N]; };                                            \
    static struct TAG TAG##_mut(struct TAG s)                             \
    {                                                                     \
        s.b[0] = (char)(s.b[0] + 1);                                      \
        s.b[(N) - 1] = (char)(s.b[(N) - 1] + 2);                          \
        return s;                                                         \
    }                                                                     \
    static struct TAG TAG##_id(struct TAG s)                              \
    {                                                                     \
        return TAG##_mut(s);                                              \
    }

DEF_SV(B1, 1)
DEF_SV(B3, 3)
DEF_SV(B5, 5)
DEF_SV(B7, 7)
DEF_SV(B8, 8)
DEF_SV(B12, 12)
DEF_SV(B17, 17)
DEF_SV(B64, 64)

#define INIT_BYTES(ps, N)                                                 \
    do {                                                                  \
        int q_;                                                           \
        for (q_ = 0; q_ < (N); q_++)                                      \
            (ps)->b[q_] = (char)(q_ * 7 + 3);                             \
    } while (0)

static t_u64 c404(void)
{
    t_u64 h = 0;
    struct B1 a1;
    struct B3 a3;
    struct B5 a5;
    struct B7 a7;
    struct B8 a8;
    struct B12 a12;
    struct B17 a17;
    struct B64 a64;
    INIT_BYTES(&a1, 1);
    INIT_BYTES(&a3, 3);
    INIT_BYTES(&a5, 5);
    INIT_BYTES(&a7, 7);
    INIT_BYTES(&a8, 8);
    INIT_BYTES(&a12, 12);
    INIT_BYTES(&a17, 17);
    INIT_BYTES(&a64, 64);
    T_MIX(h, sizeof(struct B1));
    T_MIX(h, sizeof(struct B3));
    T_MIX(h, sizeof(struct B5));
    T_MIX(h, sizeof(struct B7));
    T_MIX(h, sizeof(struct B8));
    T_MIX(h, sizeof(struct B12));
    T_MIX(h, sizeof(struct B17));
    T_MIX(h, sizeof(struct B64));
    a1 = B1_id(a1);
    a3 = B3_id(a3);
    a5 = B5_id(a5);
    a7 = B7_id(a7);
    a8 = B8_id(a8);
    a12 = B12_id(a12);
    a17 = B17_id(a17);
    a64 = B64_id(a64);
    T_MIX(h, hash_bytes(&a1, 1));
    T_MIX(h, hash_bytes(&a3, 3));
    T_MIX(h, hash_bytes(&a5, 5));
    T_MIX(h, hash_bytes(&a7, 7));
    T_MIX(h, hash_bytes(&a8, 8));
    T_MIX(h, hash_bytes(&a12, 12));
    T_MIX(h, hash_bytes(&a17, 17));
    T_MIX(h, hash_bytes(&a64, 64));
    return h;
}

static t_u64 c405(void)
{
    t_u64 h = 0;
    T_MIX(h, f_p(g_p(1), g_p(2)));
    T_MIX(h, f_p(g_p(3), g_p(4)) + f_p(g_p(5), g_p(6)));
    return h;
}

struct BF1 {
    unsigned a : 1;
    unsigned b : 3;
    unsigned c : 7;
    unsigned d : 13;
    unsigned e : 21;
};

static t_u64 c406(void)
{
    struct BF1 s;
    t_u64 h = 0;
    s.a = 1;
    s.b = 5;
    s.c = 100;
    s.d = 5000;
    s.e = 0x1ABCDE;
    T_MIX(h, s.a);
    T_MIX(h, s.b);
    T_MIX(h, s.c);
    T_MIX(h, s.d);
    T_MIX(h, s.e);
    s.b = 9;
    s.c = 200;
    T_MIX(h, s.b);
    T_MIX(h, s.c);
    T_MIX(h, s.d + s.e);
    return h;
}

struct BF2 {
    unsigned long long a : 33;
    unsigned long long b : 31;
};

struct BF3 {
    unsigned x : 3;
    unsigned : 0;
    unsigned y : 5;
};

static t_u64 c407(void)
{
    struct BF2 s;
    struct BF3 t;
    t_u64 h = 0;
    s.a = 0x1FFFFFFFFULL;
    s.b = 0x7FFFFFFFULL;
    T_MIX(h, (t_u64)s.a);
    T_MIX(h, (t_u64)s.b);
    s.a = 0x100000001ULL;
    s.b = 3;
    T_MIX(h, (t_u64)s.a);
    T_MIX(h, (t_u64)s.b);
    t.x = 5;
    t.y = 17;
    T_MIX(h, t.x);
    T_MIX(h, t.y);
    T_MIX(h, sizeof(t));
    return h;
}

struct BF4 {
    unsigned a : 3;
    unsigned : 2;
    unsigned b : 3;
    unsigned : 0;
    unsigned c : 4;
};

static t_u64 c408(void)
{
    struct BF4 s;
    t_u64 h = 0;
    s.a = 7;
    s.b = 6;
    s.c = 15;
    T_MIX(h, s.a);
    T_MIX(h, s.b);
    T_MIX(h, s.c);
    T_MIX(h, sizeof(s));
    return h;
}

struct SB {
    signed int a : 4;
    signed int b : 7;
    signed int c : 16;
};

static t_u64 c409(void)
{
    struct SB s;
    t_u64 h = 0;
    s.a = -3;
    s.b = -64;
    s.c = -30000;
    T_MIX(h, s.a);
    T_MIX(h, s.b);
    T_MIX(h, s.c);
    T_MIX(h, s.a < 0);
    T_MIX(h, s.b >> 1);
    s.c = 32767;
    T_MIX(h, s.c);
    s.c = s.c + 1;
    T_MIX(h, s.c);
    return h;
}

struct BF5 {
    unsigned v : 5;
    signed int w : 6;
};

static t_u64 c410(void)
{
    struct BF5 s;
    t_u64 h = 0;
    s.v = 30;
    s.v += 3;
    T_MIX(h, s.v);
    s.v++;
    T_MIX(h, s.v);
    ++s.v;
    T_MIX(h, s.v);
    s.v--;
    T_MIX(h, s.v);
    s.w = -20;
    s.w += 3;
    T_MIX(h, s.w);
    s.w--;
    T_MIX(h, s.w);
    return h;
}

union UB {
    struct {
        unsigned lo : 16;
        unsigned hi : 16;
    } h;
    unsigned int all;
};

static t_u64 c411(void)
{
    union UB u;
    t_u64 h = 0;
    u.all = 0x12345678u;
    T_MIX(h, u.h.lo);
    T_MIX(h, u.h.hi);
    u.h.lo = 0xABCD;
    T_MIX(h, u.all);
    u.h.hi += 1;
    T_MIX(h, u.all);
    return h;
}

struct D { int a; int b; int c; };

static t_u64 c412(void)
{
    struct D d = { .a = 1, .b = 2, .a = 99 };
    int arr[6] = { [0] = 1, [3] = 4, [0] = 7 };
    t_u64 h = 0;
    int i;
    T_MIX(h, d.a);
    T_MIX(h, d.b);
    T_MIX(h, d.c);
    for (i = 0; i < 6; i++)
        T_MIX(h, arr[i]);
    return h;
}

static t_u64 c413(void)
{
    int m[3][3] = { [2][1] = 9, [0][0] = 1, [2][1] = 8 };
    int v[5] = { [4] = 5, [1] = 2 };
    t_u64 h = 0;
    int i, j;
    for (i = 0; i < 3; i++)
        for (j = 0; j < 3; j++)
            T_MIX(h, m[i][j]);
    for (i = 0; i < 5; i++)
        T_MIX(h, v[i]);
    return h;
}

struct Inner { int x; int y; };
struct Outer { struct Inner in[2]; int z; };

static t_u64 c414(void)
{
    int m[2][3] = { 1, 2, 3, 4, 5, 6 };
    struct Inner in[2] = { 1, 2, 3, 4 };
    struct Outer o = { 10, 11, 12, 13, 14 };
    t_u64 h = 0;
    int i, j;
    for (i = 0; i < 2; i++)
        for (j = 0; j < 3; j++)
            T_MIX(h, m[i][j]);
    T_MIX(h, in[0].x);
    T_MIX(h, in[0].y);
    T_MIX(h, in[1].x);
    T_MIX(h, in[1].y);
    T_MIX(h, o.in[0].x);
    T_MIX(h, o.in[0].y);
    T_MIX(h, o.in[1].x);
    T_MIX(h, o.in[1].y);
    T_MIX(h, o.z);
    return h;
}

static t_u64 c415(void)
{
    t_u64 h = 0;
    int i;
    for (i = 0; i < 3; i++) {
        int *p = (int[]){ 1, 2, 3 };
        struct P *sp = &(struct P){ .x = i, .y = i * 2 };
        p[0] += i;
        p[2] += 10;
        T_MIX(h, p[0]);
        T_MIX(h, p[1]);
        T_MIX(h, p[2]);
        T_MIX(h, sp->x);
        T_MIX(h, sp->y);
        sp->x += 100;
        T_MIX(h, sp->x);
    }
    return h;
}

union FU {
    float f;
    unsigned int u;
};

static t_u64 c416(void)
{
    union FU v;
    t_u64 h = 0;
    v.f = 1.5f;
    T_MIX(h, v.u);
    v.u = 0x40490FDBu;
    T_MIX(h, t_fbits(v.f));
    v.f = -0.0f;
    T_MIX(h, v.u);
    v.f = 0.0f;
    T_MIX(h, v.u);
    return h;
}

union DU {
    double d;
    t_u64 u;
};

static t_u64 c417(void)
{
    union DU v;
    t_u64 h = 0;
    v.d = 0.1;
    T_MIX(h, v.u);
    v.u = 0x3FF0000000000000ULL;
    T_MIX(h, v.d == 1.0);
    v.d = -2.5;
    T_MIX(h, v.u);
    return h;
}

struct Big { int a; char b[5]; int c; };

static t_u64 c418(void)
{
    struct Big x;
    struct Big y;
    t_u64 h = 0;
    int i;
    x.a = 11;
    x.c = 22;
    for (i = 0; i < 5; i++)
        x.b[i] = (char)('a' + i);
    y = x;
    T_MIX(h, sizeof(struct Big));
    T_MIX(h, y.a);
    T_MIX(h, y.c);
    for (i = 0; i < 5; i++)
        T_MIX(h, y.b[i]);
    y.b[0] = 'z';
    T_MIX(h, x.b[0]);
    T_MIX(h, y.b[0]);
    return h;
}

struct A {
    int tag;
    union {
        int i;
        double d;
    };
    struct {
        int x;
        int y;
    };
};

static t_u64 c419(void)
{
    struct A a;
    t_u64 h = 0;
    a.tag = 1;
    a.i = 5;
    a.x = 6;
    a.y = 7;
    T_MIX(h, a.tag);
    T_MIX(h, a.i);
    T_MIX(h, a.x);
    T_MIX(h, a.y);
    a.d = 1.5;
    T_MIX(h, a.d == 1.5);
    a.i = 9;
    T_MIX(h, a.i);
    return h;
}

struct F {
    int n;
    int a[];
};

static t_u64 c420(void)
{
    struct F *p = (struct F *)malloc(sizeof(struct F) + 5 * sizeof(int));
    t_u64 h = 0;
    int i;
    T_MIX(h, sizeof(struct F));
    if (p == 0)
        return 0xDEADBEEFULL;
    p->n = 5;
    for (i = 0; i < 5; i++)
        p->a[i] = i * i + 1;
    for (i = 0; i < 5; i++)
        T_MIX(h, p->a[i]);
    T_MIX(h, p->n);
    free(p);
    return h;
}

int main(void)
{
    T_CASE(401, c401());
    T_CASE(402, c402());
    T_CASE(403, c403());
    T_CASE(404, c404());
    T_CASE(405, c405());
    T_CASE(406, c406());
    T_CASE(407, c407());
    T_CASE(408, c408());
    T_CASE(409, c409());
    T_CASE(410, c410());
    T_CASE(411, c411());
    T_CASE(412, c412());
    T_CASE(413, c413());
    T_CASE(414, c414());
    T_CASE(415, c415());
    T_CASE(416, c416());
    T_CASE(417, c417());
    T_CASE(418, c418());
    T_CASE(419, c419());
    T_CASE(420, c420());
    t_done(4);
    return 0;
}
