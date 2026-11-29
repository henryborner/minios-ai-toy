/* MiniCC M7a struct/union pass-by-value and return-by-value regression.
 *
 * Exercises the i386 cdecl extension used by MiniCC: aggregate results are
 * built through a hidden sret pointer passed as argument 0, explicit
 * parameters shift by 4 bytes, and aggregate arguments are copied onto the
 * stack by value (1, 3, 4, 8, 24, 64 bytes).  Callee mutation of a by-value
 * parameter must never reach the caller's copy.  Also covers structs that
 * contain int / long long / double / arrays, unions, nested struct-returning
 * calls, rvalue member access, discarded calls, function pointers and
 * va_arg(ap, struct Pt).
 */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <minios.h>

static int fail;

#define CHK(x, id) if (!(x)) { if (!fail) fail = id; }

/* ------------------------------------------------------------------ */
/* Aggregates of every interesting size                                */
/* ------------------------------------------------------------------ */

struct S1 { char c; };
struct S3 { char a; char b; char c; };
struct S4 { int v; };
struct S8 { int a; int b; };
struct S24 { int v[3]; long long q; int n; };
struct S64 { int v[16]; };

struct Mixed {
    int i;
    long long q;
    double d;
    int arr[3];
    char tag;
};

union U8 { int i; unsigned int u; char c[8]; };

struct Pt { int x; int y; };

/* ------------------------------------------------------------------ */
/* 1-byte, 3-byte and 4-byte aggregates                                */
/* ------------------------------------------------------------------ */

static struct S1 mk1(char c) { struct S1 s; s.c = c; return s; }
static int take1(struct S1 s) { return (unsigned char)s.c; }
static struct S1 mut1(struct S1 s) { s.c = 'X'; return s; }

static struct S3 mk3(char a, char b, char c)
{
    struct S3 s;
    s.a = a;
    s.b = b;
    s.c = c;
    return s;
}
static int take3(struct S3 s) { return s.a + s.b + s.c; }
static struct S3 mut3(struct S3 s) { s.a = (char)(s.a + 10); return s; }

static struct S4 mk4(int v) { struct S4 s; s.v = v; return s; }
static int take4(struct S4 s) { return s.v; }
static struct S4 mut4(struct S4 s) { s.v += 1000; return s; }

/* ------------------------------------------------------------------ */
/* 8-byte, 24-byte and 64-byte aggregates                              */
/* ------------------------------------------------------------------ */

static struct S8 mk8(int a, int b) { struct S8 s; s.a = a; s.b = b; return s; }
static int take8(struct S8 s) { return s.a * 100 + s.b; }
static struct S8 mut8(struct S8 s) { s.a = -s.a; s.b = -s.b; return s; }
static int s8_first(struct S8 *q) { return q->a; }
static int via_addr(struct S8 s) { return s8_first(&s) + (int)sizeof(s); }

static struct S24 mk24(int seed)
{
    struct S24 s;
    s.v[0] = seed;
    s.v[1] = seed + 1;
    s.v[2] = seed + 2;
    s.q = ((long long)seed << 32) | 7LL;
    s.n = seed * 3;
    return s;
}
static int take24(struct S24 s) { return s.v[0] * 100 + s.v[2]; }
static struct S24 mut24(struct S24 s)
{
    s.v[0] += 100;
    s.q += 1LL;
    s.n += 10;
    return s;
}

static struct S64 mk64(int seed)
{
    struct S64 s;
    int i;
    for (i = 0; i < 16; i++)
        s.v[i] = seed + i;
    return s;
}
static int take64(struct S64 s)
{
    int i;
    int sum = 0;
    for (i = 0; i < 16; i++)
        sum += s.v[i];
    return sum;
}
static struct S64 mut64(struct S64 s)
{
    s.v[0] += 1000;
    s.v[15] -= 1000;
    return s;
}

/* ------------------------------------------------------------------ */
/* Mixed struct: int + long long + double + arrays                     */
/* ------------------------------------------------------------------ */

static struct Mixed mk_mixed(int i)
{
    struct Mixed m;
    m.i = i;
    m.q = 0x1122334455667788LL;
    m.d = 1.5;
    m.arr[0] = i;
    m.arr[1] = i + 1;
    m.arr[2] = i + 2;
    m.tag = 'z';
    return m;
}

static struct Mixed mut_mixed(struct Mixed m)
{
    m.i += 100;
    m.q += 1LL;
    m.d += 0.5;
    m.arr[0] = 99;
    m.arr[2] = -3;
    m.tag = '!';
    return m;
}

/* ------------------------------------------------------------------ */
/* Unions                                                              */
/* ------------------------------------------------------------------ */

static union U8 mk_u(int v)
{
    union U8 u;
    u.i = v;
    return u;
}
static int take_u(union U8 u) { return u.i; }
static union U8 mut_u(union U8 u) { u.i += 7; return u; }

/* ------------------------------------------------------------------ */
/* struct Pt: nested calls, rvalue members, function pointers, va_arg  */
/* ------------------------------------------------------------------ */

static struct Pt mkpt(int x, int y)
{
    struct Pt p;
    p.x = x;
    p.y = y;
    return p;
}
static struct Pt addpt(struct Pt a, struct Pt b)
{
    struct Pt r;
    r.x = a.x + b.x;
    r.y = a.y + b.y;
    return r;
}
static struct Pt subpt(struct Pt a, struct Pt b)
{
    struct Pt r;
    r.x = a.x - b.x;
    r.y = a.y - b.y;
    return r;
}
static struct Pt bump_pt(struct Pt p)
{
    p.x += 1;
    p.y += 1;
    return p;
}
static int takept(struct Pt p) { return p.x * 100 + p.y; }

static struct Pt apply(struct Pt (*f)(struct Pt, struct Pt),
                       struct Pt a, struct Pt b)
{
    return f(a, b);
}

static struct Pt va_first(int n, ...)
{
    va_list ap;
    struct Pt p;

    va_start(ap, n);
    p = va_arg(ap, struct Pt);
    va_end(ap);
    return p;
}

static struct Pt (*g_mk)(int, int);
static struct Pt (*g_add)(struct Pt, struct Pt);

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

static int finish(int ok)
{
    if (ok) {
        minios_serial_write("M7A:SVAL:PASS\n", 14);
    } else {
        char buf[48];
        snprintf(buf, sizeof(buf), "M7A:SVAL:FAIL id %d\n", fail);
        minios_serial_write(buf, (unsigned int)strlen(buf));
    }
    return ok ? 0 : 1;
}

int main(void)
{
    int ok = 1;
    int i;
    int sum;
    struct S1 s1;
    struct S1 t1;
    struct S3 s3;
    struct S3 t3;
    struct S4 s4;
    struct S4 t4;
    struct S8 s8;
    struct S8 t8;
    struct S24 s24;
    struct S24 t24;
    struct S64 s64;
    struct S64 t64;
    struct Mixed m;
    struct Mixed mm;
    union U8 u;
    union U8 u2;
    struct Pt a;
    struct Pt b;
    struct Pt c;

    /* --- sizeof / layout ------------------------------------------ */
    CHK(sizeof(struct S1) == 1, 1);
    CHK(sizeof(struct S3) == 3, 2);
    CHK(sizeof(struct S4) == 4, 3);
    CHK(sizeof(struct S8) == 8, 4);
    CHK(sizeof(struct S24) == 24, 5);
    CHK(sizeof(struct S64) == 64, 6);
    CHK(sizeof(struct Mixed) == 36, 7);
    CHK(sizeof(union U8) == 8, 8);

    /* --- 1-byte by value ------------------------------------------ */
    s1 = mk1('A');
    CHK(s1.c == 'A', 10);
    CHK(take1(mk1('Q')) == 'Q', 11);
    t1 = mut1(s1);
    CHK(s1.c == 'A', 12);
    CHK(t1.c == 'X', 13);

    /* --- 3-byte by value (padded to 4 on the stack) ---------------- */
    s3 = mk3(1, 2, 3);
    CHK(s3.a == 1 && s3.b == 2 && s3.c == 3, 20);
    CHK(take3(mk3(10, 20, 30)) == 60, 21);
    t3 = mut3(s3);
    CHK(s3.a == 1, 22);
    CHK(t3.a == 11 && t3.b == 2 && t3.c == 3, 23);

    /* --- 4-byte by value ------------------------------------------ */
    s4 = mk4(41);
    CHK(s4.v == 41, 30);
    CHK(take4(mk4(42)) == 42, 31);
    t4 = mut4(s4);
    CHK(s4.v == 41, 32);
    CHK(t4.v == 1041, 33);

    /* --- 8-byte by value ------------------------------------------ */
    s8 = mk8(3, 4);
    CHK(s8.a == 3 && s8.b == 4, 40);
    CHK(take8(mk8(7, 9)) == 709, 41);
    t8 = mut8(s8);
    CHK(s8.a == 3 && s8.b == 4, 42);
    CHK(t8.a == -3 && t8.b == -4, 43);
    CHK(via_addr(mk8(12, 34)) == 20, 44);

    /* --- 24-byte by value ----------------------------------------- */
    s24 = mk24(5);
    CHK(s24.v[0] == 5 && s24.v[1] == 6 && s24.v[2] == 7, 50);
    CHK(s24.q == (((long long)5 << 32) | 7LL), 51);
    CHK(s24.n == 15, 52);
    CHK(take24(mk24(1)) == 103, 53);
    t24 = mut24(s24);
    CHK(s24.v[0] == 5 && s24.n == 15, 54);
    CHK(s24.q == (((long long)5 << 32) | 7LL), 55);
    CHK(t24.v[0] == 105 && t24.n == 25, 56);
    CHK(t24.q == ((((long long)5 << 32) | 7LL) + 1LL), 57);

    /* --- 64-byte by value ----------------------------------------- */
    s64 = mk64(0);
    sum = 0;
    for (i = 0; i < 16; i++)
        sum += i;
    CHK(take64(s64) == sum, 60);
    t64 = mut64(s64);
    CHK(t64.v[0] == 1000 && t64.v[15] == 15 - 1000, 61);
    CHK(s64.v[0] == 0 && s64.v[15] == 15, 62);

    /* --- mixed struct: int + long long + double + arrays ----------- */
    m = mk_mixed(8);
    CHK(m.i == 8, 70);
    CHK(m.q == 0x1122334455667788LL, 71);
    CHK(m.d == 1.5, 72);
    CHK(m.arr[0] == 8 && m.arr[1] == 9 && m.arr[2] == 10, 73);
    CHK(m.tag == 'z', 74);
    mm = mut_mixed(m);
    CHK(m.i == 8 && m.arr[0] == 8 && m.arr[2] == 10, 75);
    CHK(m.q == 0x1122334455667788LL && m.d == 1.5 && m.tag == 'z', 76);
    CHK(mm.i == 108, 77);
    CHK(mm.q == 0x1122334455667789LL, 78);
    CHK(mm.d == 2.0, 79);
    CHK(mm.arr[0] == 99 && mm.arr[2] == -3 && mm.tag == '!', 80);
    mm = mk_mixed(2);
    CHK(mm.d == 1.5 && mm.arr[1] == 3, 81);

    /* --- unions by value ------------------------------------------ */
    u = mk_u(1234);
    CHK(u.i == 1234, 90);
    CHK(take_u(mk_u(777)) == 777, 91);
    u2 = mut_u(u);
    CHK(u.i == 1234, 92);
    CHK(u2.i == 1241, 93);

    /* --- nested struct-returning calls ---------------------------- */
    a = mkpt(1, 2);
    b = mkpt(3, 4);
    c = addpt(a, b);
    CHK(c.x == 4 && c.y == 6, 100);
    c = addpt(mkpt(1, 2), mkpt(3, 4));
    CHK(c.x == 4 && c.y == 6, 101);
    CHK(addpt(a, b).y == 6, 102);
    CHK(mkpt(7, 8).x == 7, 103);
    CHK(addpt(mkpt(1, 2), mkpt(3, 4)).y == 6, 104);
    mkpt(9, 9);
    CHK(takept(mkpt(5, 6)) == 506, 105);
    CHK(apply(addpt, a, b).x == 4, 106);
    CHK(apply(subpt, b, a).y == 2, 107);

    /* --- struct-returning calls as by-value arguments -------------- */
    c = addpt(addpt(a, b), mkpt(10, 20));
    CHK(c.x == 14 && c.y == 26, 110);

    /* --- function pointers returning / accepting structs ----------- */
    g_mk = mkpt;
    g_add = addpt;
    c = g_mk(10, 20);
    CHK(c.x == 10 && c.y == 20, 120);
    c = g_add(c, mkpt(1, 1));
    CHK(c.x == 11 && c.y == 21, 121);
    c = g_add(g_mk(2, 3), mkpt(4, 5));
    CHK(c.x == 6 && c.y == 8, 122);
    CHK(g_mk(3, 4).x == 3, 123);

    /* --- callee mutation of a by-value parameter ------------------- */
    a = mkpt(1, 2);
    b = bump_pt(a);
    CHK(a.x == 1 && a.y == 2, 130);
    CHK(b.x == 2 && b.y == 3, 131);

    /* --- va_arg(ap, struct Pt) ------------------------------------- */
    c = va_first(3, mkpt(7, 8), mkpt(0, 0), mkpt(0, 0));
    CHK(c.x == 7 && c.y == 8, 140);
    c = va_first(1, mkpt(-4, 5));
    CHK(c.x == -4 && c.y == 5, 141);

    ok = (fail == 0) && ok;
    return finish(ok);
}
