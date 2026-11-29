/* M8a: C11 anonymous struct/union members, _Static_assert, _Noreturn,
 * <stdnoreturn.h> and _Thread_local, executed inside MiniOS. */
#include <stddef.h>
#include <string.h>
#include <stdnoreturn.h>
#include <minios.h>

struct A {
    int a;
    struct { int x; int y; };
    int b;
    _Static_assert(sizeof(int) == 4, "int is 4 bytes");
    _Static_assert(1);
};

struct N {
    char c;
    struct { short s; union { int i; struct { char p; char q; }; }; };
    int tail;
};

struct Bits {
    int pre;
    struct { unsigned lo : 4; unsigned hi : 4; };
    int post;
};

union UB {
    int all;
    struct { unsigned lo : 4; unsigned hi : 8; };
};

_Static_assert(sizeof(struct A) == 16, "A layout");
_Static_assert(sizeof(struct N) == 16, "N layout");
_Static_assert(sizeof(struct Bits) == 12, "Bits layout");
_Static_assert(sizeof(union UB) == 4, "UB layout");
_Static_assert(offsetof(struct A, x) == 4, "A.x offset");
_Static_assert(offsetof(struct A, y) == 8, "A.y offset");
_Static_assert(offsetof(struct A, b) == 12, "A.b offset");
_Static_assert(offsetof(struct N, s) == 4, "N.s offset");
_Static_assert(offsetof(struct N, i) == 8, "N.i offset");
_Static_assert(offsetof(struct N, p) == 8, "N.p offset");
_Static_assert(offsetof(struct N, q) == 9, "N.q offset");
_Static_assert(offsetof(struct Bits, hi) == 4, "Bits.hi offset");
_Static_assert(offsetof(union UB, hi) == 0, "UB.hi offset");
_Static_assert(1);
_Static_assert(2 + 2 == 4, "math" " works");

struct A ga = { 1, 2, 3, 4 };
struct A gd = { .y = 20, .a = 7 };
struct A gd2 = { .x = 5, .y = 6, 8 };
struct N gn = { 1, { 2, { 3 } }, 4 };
struct N gnd = { .q = 9, .tail = 5 };
struct Bits gbit = { 1, 2, 3 };
struct Bits gbd = { .hi = 9 };
union UB gub = { .hi = 5 };

_Thread_local int g_tls = 5;
static _Thread_local int g_tls2 = 1;

noreturn void hang(void);
noreturn void hang(void)
{
    for (;;) { }
}

static int sum_a(struct A v)
{
    return v.a + v.x + v.y + v.b;
}

static struct A make_a(int k)
{
    struct A r;
    r.a = k;
    r.x = k + 1;
    r.y = k + 2;
    r.b = k + 3;
    return r;
}

static int sum_ptr(struct A *p)
{
    return p->a + p->x + p->y + p->b;
}

static int tls_bump(void)
{
    static _Thread_local int n = 10;
    n++;
    return n;
}

static int tls_bare(void)
{
    _Thread_local int k = 3;
    k++;
    return k;
}

static int finish(int ok)
{
    const char *pass = "M8A:ANON:PASS\n";
    const char *fail = "M8A:ANON:FAIL\n";
    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

int main(void)
{
    int ok = 1;
    struct A la = { 1, 2, 3, 4 };
    struct A ld = { .y = 30, .b = 9 };
    struct A le = { 1, { 2, 3 }, 4 };
    struct A cl = (struct A){ .a = 1, .x = 5, .y = 6, .b = 9 };
    struct A mv;
    struct N ln = { 'x', { 2, { 3 } }, 4 };
    struct N lnd = { .q = 7, .tail = 1 };
    struct Bits lb = { 0, 3, 9, 0 };
    struct Bits lbd = { .lo = 5, .hi = 6, .post = 7 };
    union UB lu;
    struct A *pa = &la;

    _Static_assert(1, "block scope");
    _Static_assert(1);

    /* Anonymous struct members: positional + designated initializers. */
    if (la.x != 2 || la.y != 3 || la.b != 4)
        ok = 0;
    if (le.x != 2 || le.y != 3 || le.b != 4)
        ok = 0;
    if (ld.y != 30 || ld.b != 9)
        ok = 0;
    if (ga.a != 1 || ga.x != 2 || ga.y != 3 || ga.b != 4)
        ok = 0;
    if (gd.a != 7 || gd.y != 20)
        ok = 0;
    if (gd2.x != 5 || gd2.y != 6 || gd2.b != 8)
        ok = 0;
    if (cl.a != 1 || cl.x != 5 || cl.y != 6 || cl.b != 9)
        ok = 0;

    /* Nested anonymous structs and unions. */
    if (gn.c != 1 || gn.s != 2 || gn.i != 3 || gn.tail != 4)
        ok = 0;
    if (ln.c != 'x' || ln.s != 2 || ln.i != 3 || ln.tail != 4)
        ok = 0;
    if (gnd.q != 9 || gnd.tail != 5)
        ok = 0;
    if (lnd.q != 7 || lnd.tail != 1)
        ok = 0;

    /* Reads and writes through both . and ->. */
    la.x = 11;
    la.y = 12;
    pa->b = 13;
    if (la.x != 11 || pa->x != 11 || pa->y != 12 || pa->b != 13)
        ok = 0;
    if (sizeof(struct A) != 16 || sizeof(struct N) != 16)
        ok = 0;

    /* Bit-fields promoted from anonymous structs. */
    if (gbit.pre != 1 || gbit.lo != 2 || gbit.hi != 3 || gbit.post != 0)
        ok = 0;
    if (gbd.hi != 9)
        ok = 0;
    if (lb.pre != 0 || lb.lo != 3 || lb.hi != 9 || lb.post != 0)
        ok = 0;
    lb.lo = 7;
    lb.hi = 1;
    if (lb.lo != 7 || lb.hi != 1)
        ok = 0;
    if (lbd.lo != 5 || lbd.hi != 6 || lbd.post != 7)
        ok = 0;
    if (gub.hi != 5 || gub.lo != 0 || gub.all != 0x50)
        ok = 0;
    lu.all = 0;
    lu.lo = 3;
    lu.hi = 4;
    if (lu.lo != 3 || lu.hi != 4 || lu.all != 0x43)
        ok = 0;

    /* Pass and return aggregates with anonymous members by value. */
    mv = make_a(10);
    if (mv.a != 10 || mv.x != 11 || mv.y != 12 || mv.b != 13)
        ok = 0;
    if (sum_a(mv) != 46 || sum_ptr(&mv) != 46)
        ok = 0;

    /* _Thread_local objects keep static storage on single-threaded MiniOS. */
    if (g_tls != 5)
        ok = 0;
    g_tls += 10;
    if (g_tls != 15)
        ok = 0;
    if (g_tls2 != 1)
        ok = 0;
    if (tls_bump() != 11)
        ok = 0;
    if (tls_bump() != 12)
        ok = 0;
    if (tls_bare() != 4)
        ok = 0;
    if (tls_bare() != 5)
        ok = 0;

    (void)hang;
    return finish(ok);
}
