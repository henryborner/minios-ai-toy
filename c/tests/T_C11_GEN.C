/* M8b: C11 _Alignof, _Alignas, <stdalign.h> and _Generic, executed inside
 * MiniOS.  Every alignment assertion is a run-time address check. */
#include <stddef.h>
#include <string.h>
#include <stdalign.h>
#include <minios.h>

/* ------------------------------------------------------------------ */
/* Over-aligned aggregates                                             */
/* ------------------------------------------------------------------ */

struct OS {
    char c;
    _Alignas(32) int x;
};

struct OS2 {
    char c;
    _Alignas(16) short s;
    int tail;
};

_Static_assert(_Alignof(struct OS) == 32, "OS alignment");
_Static_assert(_Alignof(struct OS2) == 16, "OS2 alignment");
_Static_assert(sizeof(struct OS) == 64, "OS size");
_Static_assert(sizeof(struct OS2) == 32, "OS2 size");
_Static_assert(offsetof(struct OS, x) == 32, "OS.x offset");
_Static_assert(offsetof(struct OS2, s) == 16, "OS2.s offset");

/* .data and .bss globals with explicit and type-derived over-alignment. */
_Alignas(16) int gd16 = 7;
_Alignas(32) int gd32 = 9;
_Alignas(64) char gd64[13] = "align";

_Alignas(16) int gb16;
_Alignas(32) int gb32;
_Alignas(64) char gb64[37];

_Alignas(64) struct OS gos = { 1, 2 };
struct OS2 gos2 = { 3, 4 };

/* ------------------------------------------------------------------ */
/* _Generic dispatch data                                              */
/* ------------------------------------------------------------------ */

struct G1 { int v; };
struct G2 { int v; };

static int gint = 5;
static double gdouble = 2.5;
static int *gptr = &gint;
static const int *gcptr = &gint;
static int garr[3] = { 1, 2, 3 };
static struct G1 g1 = { 1 };
static struct G2 g2 = { 2 };

static int fi(int x)
{
    return x + 10;
}

static double fd(double x)
{
    return x + 0.25;
}

/* ------------------------------------------------------------------ */
/* Checks                                                              */
/* ------------------------------------------------------------------ */

static int check_global_align(void)
{
    int ok = 1;

    ok &= (((unsigned int)&gd16 & 15u) == 0);
    ok &= (((unsigned int)&gd32 & 31u) == 0);
    ok &= (((unsigned int)&gd64 & 63u) == 0);
    ok &= (((unsigned int)&gb16 & 15u) == 0);
    ok &= (((unsigned int)&gb32 & 31u) == 0);
    ok &= (((unsigned int)&gb64 & 63u) == 0);
    ok &= (((unsigned int)&gos & 63u) == 0);
    ok &= (((unsigned int)&gos.x & 31u) == 0);
    ok &= (((unsigned int)&gos2 & 15u) == 0);
    ok &= (((unsigned int)&gos2.s & 15u) == 0);
    ok &= (gd16 == 7 && gd32 == 9);
    ok &= (strcmp(gd64, "align") == 0);
    ok &= (gos.c == 1 && gos.x == 2);
    ok &= (gos2.c == 3 && gos2.s == 4 && gos2.tail == 0);
    return ok;
}

static int check_struct_local(void)
{
    struct OS lo;
    struct OS2 lo2;
    int ok = 1;

    lo.c = 11;
    lo.x = 12;
    lo2.c = 13;
    lo2.s = 14;
    lo2.tail = 15;
    ok &= (((unsigned int)&lo & 31u) == 0);
    ok &= (((unsigned int)&lo.x & 31u) == 0);
    ok &= (((unsigned int)&lo2 & 15u) == 0);
    ok &= (((unsigned int)&lo2.s & 15u) == 0);
    ok &= (lo.c == 11 && lo.x == 12);
    ok &= (lo2.c == 13 && lo2.s == 14 && lo2.tail == 15);
    return ok;
}

static int check_static_locals(void)
{
    static _Alignas(32) int s1 = 21;
    static _Alignas(32) int s2;
    static _Alignas(64) char s3[5] = "abc";
    int ok = 1;

    s2 = 22;
    ok &= (((unsigned int)&s1 & 31u) == 0);
    ok &= (((unsigned int)&s2 & 31u) == 0);
    ok &= (((unsigned int)&s3 & 63u) == 0);
    ok &= (s1 == 21 && s2 == 22 && strcmp(s3, "abc") == 0);
    return ok;
}

static int check_auto_recursive(int depth)
{
    _Alignas(16) int a = 31;
    _Alignas(32) char b[9] = "xy";
    _Alignas(64) int c = 32;
    _Alignas(64) char pad[3];
    int ok = 1;

    pad[0] = (char)depth;
    pad[1] = (char)(depth + 1);
    pad[2] = (char)(depth + 2);

    ok &= (((unsigned int)&a & 15u) == 0);
    ok &= (((unsigned int)&b & 31u) == 0);
    ok &= (((unsigned int)&c & 63u) == 0);
    ok &= (((unsigned int)&pad & 63u) == 0);
    ok &= (a == 31 && c == 32);
    ok &= (b[0] == 'x' && b[1] == 'y' && b[2] == 0);

    if (depth > 0)
        ok &= check_auto_recursive(depth - 1);

    /* Recursive calls must not have clobbered this frame's objects. */
    ok &= (a == 31 && c == 32);
    ok &= (b[0] == 'x' && b[1] == 'y' && b[2] == 0);
    ok &= (pad[0] == (char)depth && pad[2] == (char)(depth + 2));
    return ok;
}

static int check_auto_structs(void)
{
    struct OS s1 = { 41, 42 };
    _Alignas(64) struct OS s2 = { 43, 44 };
    int ok = 1;

    ok &= (((unsigned int)&s1 & 31u) == 0);
    ok &= (((unsigned int)&s2 & 63u) == 0);
    ok &= (s1.c == 41 && s1.x == 42);
    ok &= (s2.c == 43 && s2.x == 44);
    s1.x = 45;
    s2.x = 46;
    ok &= (s1.x == 45 && s2.x == 46);
    return ok;
}

static int check_stdalign(void)
{
    alignas(32) int x = 51;
    alignas(64) char buf[7] = "std";
    int ok = 1;

    ok &= (((unsigned int)&x & 31u) == 0);
    ok &= (((unsigned int)&buf & 63u) == 0);
    ok &= (x == 51 && strcmp(buf, "std") == 0);
    ok &= (alignof(int) == 4);
    ok &= (alignof(double) == 4);
    ok &= (alignof(struct OS) == 32);
    ok &= (__alignas_is_defined == 1);
    ok &= (__alignof_is_defined == 1);
    return ok;
}

static int check_alignof_values(void)
{
    int ok = 1;

    ok &= (_Alignof(char) == 1);
    ok &= (_Alignof(short) == 2);
    ok &= (_Alignof(int) == 4);
    ok &= (_Alignof(long) == 4);
    ok &= (_Alignof(long long) == 4);
    ok &= (_Alignof(float) == 4);
    ok &= (_Alignof(double) == 4);
    ok &= (_Alignof(void *) == 4);
    ok &= (_Alignof(struct OS) == 32);
    ok &= (_Alignof(struct OS2) == 16);
    return ok;
}

static int check_generic_dispatch(void)
{
    _Bool b = 1;
    char c = 1;
    signed char sc = 1;
    unsigned char uc = 1;
    short sh = 1;
    unsigned short us = 1;
    int i = 1;
    unsigned int ui = 1;
    long l = 1;
    long long ll = 1;
    float f = 1.0f;
    double d = 1.0;
    int ok = 1;

    ok &= (_Generic(b, _Bool: 1, char: 2, default: 0) == 1);
    ok &= (_Generic(c, _Bool: 1, char: 2, default: 0) == 2);
    ok &= (_Generic(sc, char: 2, signed char: 3, default: 0) == 3);
    ok &= (_Generic(uc, char: 2, unsigned char: 4, default: 0) == 4);
    ok &= (_Generic(sh, short: 5, int: 6, default: 0) == 5);
    ok &= (_Generic(us, short: 5, unsigned short: 7, default: 0) == 7);
    ok &= (_Generic(i, int: 8, long: 9, default: 0) == 8);
    ok &= (_Generic(ui, int: 8, unsigned int: 10, default: 0) == 10);
    ok &= (_Generic(l, int: 8, long: 9, default: 0) == 9);
    ok &= (_Generic(ll, long: 9, long long: 11, default: 0) == 11);
    ok &= (_Generic(f, float: 12, double: 13, default: 0) == 12);
    ok &= (_Generic(d, float: 12, double: 13, default: 0) == 13);
    ok &= (_Generic(gint, int: 14, default: 0) == 14);
    ok &= (_Generic(gdouble, double: 15, default: 0) == 15);
    ok &= (_Generic(gptr, int *: 16, const int *: 17, default: 0) == 16);
    ok &= (_Generic(gcptr, int *: 16, const int *: 17, default: 0) == 17);
    ok &= (_Generic(garr, int *: 18, const int *: 19, default: 0) == 18);
    ok &= (_Generic(g1, struct G1: 20, struct G2: 21, default: 0) == 20);
    ok &= (_Generic(g2, struct G1: 20, struct G2: 21, default: 0) == 21);
    ok &= (_Generic(1, default: 22) == 22);
    ok &= (_Generic(1, int: _Generic(1.0, double: 23, default: 24),
                    default: 25) == 23);
    return ok;
}

static int check_generic_effects(void)
{
    int k = 0;
    int m = 0;
    int a = 0;
    int b = 0;
    int r;

    /* The controlling expression must never be evaluated. */
    r = _Generic(k++, int: 1, default: 0);
    if (k != 0 || r != 1)
        return 0;
    r = _Generic(++k, int: 2, default: 0);
    if (k != 0 || r != 2)
        return 0;

    /* Unselected associations must not be evaluated either. */
    r = _Generic(1, int: 5, double: (m = 99));
    if (m != 0 || r != 5)
        return 0;

    /* The selected association keeps lvalue-ness. */
    _Generic(1, int: a, default: b) = 42;
    if (a != 42 || b != 0)
        return 0;

    /* Function designators selected by _Generic can be called directly. */
    if (_Generic(1, int: fi, double: fd)(3) != 13)
        return 0;
    if (_Generic(1.0, int: fi, double: fd)(3.0) != 3.25)
        return 0;
    return 1;
}

static int finish(int ok)
{
    const char *pass = "M8B:GEN:PASS\n";
    const char *fail = "M8B:GEN:FAIL\n";

    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

int main(void)
{
    int ok = 1;

    ok &= check_global_align();
    ok &= check_struct_local();
    ok &= check_static_locals();
    ok &= check_static_locals();
    ok &= check_auto_recursive(6);
    ok &= check_auto_structs();
    ok &= check_stdalign();
    ok &= check_alignof_values();
    ok &= check_generic_dispatch();
    ok &= check_generic_effects();
    return finish(ok);
}
