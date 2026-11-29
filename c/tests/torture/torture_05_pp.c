/* MiniCC M14a torture 05 - preprocessor blue paint and expansion torture.
 * 100% original clean-room MIT test code.
 */
#include "tcommon.h"

/* --- 501/502/503: blue paint non-recursion ------------------------------ */
static int A = 5;
#define A A

static int F(int x)
{
    return x * 2;
}
#define F(x) (F(x) + 1)

#define X Y
#define Y X
static int X = 3;

static t_u64 c501(void)
{
    t_u64 h = 0;
    T_MIX(h, A);
    T_MIX(h, A + 1);
    return h;
}

static t_u64 c502(void)
{
    t_u64 h = 0;
    T_MIX(h, F(3));
    T_MIX(h, F(F(2)));
    return h;
}

static t_u64 c503(void)
{
    t_u64 h = 0;
    T_MIX(h, X);
    T_MIX(h, X + 1);
    return h;
}

/* --- 504: multi-level pasting ------------------------------------------- */
#define CAT(a, b) a##b
#define XCAT(a, b) CAT(a, b)
#define PASTE3(a, b, c) XCAT(XCAT(a, b), c)

static int var_7 = 70;
static int var_12 = 120;
static int var_3x = 300;
static int abc_1 = 11;

static t_u64 c504(void)
{
    t_u64 h = 0;
    T_MIX(h, CAT(var_, 7));
    T_MIX(h, XCAT(var_, 7));
    T_MIX(h, XCAT(var_, XCAT(1, 2)));
    T_MIX(h, CAT(var_, 3x));
    T_MIX(h, PASTE3(abc, _, 1));
    return h;
}

/* --- 505: stringification ----------------------------------------------- */
#define STR(x) #x
#define XSTR(x) STR(x)
#define VSTR(...) #__VA_ARGS__
#define VALUE 42

/* Exact ISO C 6.10.4.2 blue-paint forms: the inner name must survive
 * unexpanded and the result is only observable through stringification. */
#define PAINT_A PAINT_A + 1
#define PAINT_F(x) (PAINT_F(x) + 1)

static t_u64 c505(void)
{
    t_u64 h = 0;
    T_CASE_S(505001, STR( a  +   b ));
    T_CASE_S(505002, STR("q\n"));
    T_CASE_S(505003, STR(VALUE));
    T_CASE_S(505004, XSTR(VALUE));
    T_CASE_S(505005, VSTR(a,  b,   c));
    T_CASE_S(505006, XSTR(PAINT_A));
    T_CASE_S(505007, XSTR(PAINT_F(2)));
    T_MIX(h, sizeof(STR( a  +   b )));
    return h;
}

/* --- 506/507: empty and parenthesized macro arguments ------------------- */
#define PICK(a, b, c) ((a + 0) + (b + 0) + (c + 0))
#define ADD(a, b) ((a) + (b))
#define ID(x) (x)

static t_u64 c506(void)
{
    t_u64 h = 0;
    T_MIX(h, PICK(, 5, ));
    T_MIX(h, PICK(1, , 2));
    T_MIX(h, PICK(, , ));
    T_MIX(h, PICK(1, 2, 3));
    return h;
}

static t_u64 c507(void)
{
    t_u64 h = 0;
    T_MIX(h, ADD((1, 2), (3, 4)));
    T_MIX(h, ID((5, 6)));
    T_MIX(h, ADD(ID(1), ID(2)));
    return h;
}

/* --- 508/509/510: __VA_OPT__ -------------------------------------------- */
#define EMPTY
#define SHOW(a, ...) ((a) __VA_OPT__(+ (__VA_ARGS__)))
#define HAS(...) ((0) __VA_OPT__(+ 1))
#define VOPTSTR(a, ...) #a __VA_OPT__(VSTR(__VA_ARGS__))
#define JOIN(a, ...) a##__VA_OPT__(_suffix)

static int foo = 1;
static int bar_suffix = 2;

static t_u64 c508(void)
{
    t_u64 h = 0;
    T_MIX(h, SHOW(4));
    T_MIX(h, SHOW(4, 5));
    T_MIX(h, SHOW(1, 2 + 3));
    T_MIX(h, HAS());
    T_MIX(h, HAS(EMPTY));
    T_MIX(h, HAS(SHOW(1, 2)));
    return h;
}

static t_u64 c509(void)
{
    t_u64 h = 0;
    T_CASE_S(509001, VOPTSTR(alpha));
    T_CASE_S(509002, VOPTSTR(beta, gamma));
    T_MIX(h, sizeof(VOPTSTR(x, y)));
    return h;
}

static t_u64 c510(void)
{
    t_u64 h = 0;
    T_MIX(h, JOIN(foo));
    T_MIX(h, JOIN(bar, x));
    T_MIX(h, CAT(bar, _suffix));
    return h;
}

/* --- 511: #elifdef / #elifndef ------------------------------------------ */
#define HAVE_A 1

static t_u64 c511(void)
{
    int v = 0;
    t_u64 h = 0;
#ifdef HAVE_A
    v += 1;
#endif
#if 0
    v += 9;
#elifdef HAVE_A
    v += 10;
#elifndef HAVE_A
    v += 20;
#endif
#ifndef HAVE_B
    v += 100;
#endif
#if 0
    v += 900;
#elifndef HAVE_B
    v += 200;
#endif
    T_MIX(h, v);
    return h;
}

/* --- 512: 64-bit #if arithmetic ----------------------------------------- */
#if (-1U > 0) && (~0ULL >> 60) == 15
#define PP512_A 1
#else
#define PP512_A 0
#endif
#if (0xFFFFFFFFFFFFFFFFULL + 1) == 0
#define PP512_B 1
#else
#define PP512_B 0
#endif
#if (0x8000000000000000ULL >> 63) == 1
#define PP512_C 1
#else
#define PP512_C 0
#endif

static t_u64 c512(void)
{
    t_u64 h = 0;
    T_MIX(h, PP512_A);
    T_MIX(h, PP512_B);
    T_MIX(h, PP512_C);
    return h;
}

/* --- 513: argument prescan and rescanning ------------------------------- */
#define DOUBLE(x) ((x) + (x))
#define SQUARE(x) ((x) * (x))
#define SUM3(a, b, c) ((a) + (b) + (c))

static t_u64 c513(void)
{
    t_u64 h = 0;
    T_MIX(h, DOUBLE(3));
    T_MIX(h, DOUBLE(DOUBLE(1)));
    T_MIX(h, SQUARE(DOUBLE(2)));
    T_MIX(h, SUM3(DOUBLE(1), SQUARE(2), SUM3(1, 2, 3)));
    return h;
}

/* --- 514: #undef and object/function-like redefinition ------------------ */
#define M 1
#undef M
#define M 2

#define G(x) ((x) + 1)
#undef G
#define G 5

static t_u64 c514(void)
{
    t_u64 h = 0;
    T_MIX(h, M);
    T_MIX(h, G);
    T_MIX(h, M + G);
    return h;
}

/* --- 515: pasted numbers, defined() and conditional selection ----------- */
#define GLUE(a, b) a##b
#define YES 1
#define NO 0
#define SELECT(c, a, b) ((c) ? (a) : (b))

#if defined(YES) && !defined(NOPE)
#define PP515 7
#else
#define PP515 9
#endif

static t_u64 c515(void)
{
    t_u64 h = 0;
    T_MIX(h, GLUE(0x, FF));
    T_MIX(h, GLUE(1, 2));
    T_MIX(h, GLUE(1, 2) + GLUE(3, 4));
    T_MIX(h, SELECT(YES, 10, 20));
    T_MIX(h, SELECT(NO, 10, 20));
    T_MIX(h, PP515);
    return h;
}

int main(void)
{
    T_CASE(501, c501());
    T_CASE(502, c502());
    T_CASE(503, c503());
    T_CASE(504, c504());
    T_CASE(505, c505());
    T_CASE(506, c506());
    T_CASE(507, c507());
    T_CASE(508, c508());
    T_CASE(509, c509());
    T_CASE(510, c510());
    T_CASE(511, c511());
    T_CASE(512, c512());
    T_CASE(513, c513());
    T_CASE(514, c514());
    T_CASE(515, c515());
    t_done(5);
    return 0;
}
