/* MiniCC M15a torture batch - ISO/IEC 9899:2024 N3220 core language,
 * lexer and preprocessor conformance closure.
 *
 * 100% original clean-room MIT test code.  Every CASE line is produced by
 * host Clang -std=c23, by WSL Ubuntu GCC 15.2.0 -std=c23 and by the
 * MiniCC-built UMP1 binary.  All three implementations must agree verbatim.
 */
#include "tcommon.h"

#include <stdarg.h>
#include <stddef.h>

%:define DG_VALUE 37
%:define DG_CAT(a, b) a %:%: b
#define DG_STRX(x) #x
#define DG_STR(x) DG_STRX(x)

static int DG_CAT(dg_, var) = 91;

static int digraph_sum(void)
{
    int a<:3:> = <% 1, 2, 3 %>;
    return a<:0:> + a<:1:> + a<:2:>;
}

static void digraph_strings(void)
{
    T_CASE_S(4, DG_STR(<:));
    T_CASE_S(5, DG_STR(%:%:));
}

/* ISO C23 6.10.10.2 __DATE__/__TIME__: only the shape and lengths are
 * comparable across two builds made at different times. */
static t_u64 date_shape(void)
{
    const char *d = __DATE__;
    return (t_u64)(sizeof(__DATE__) == 12) +
           (t_u64)(d[3] == ' ') * 2u +
           (t_u64)(d[6] == ' ') * 4u +
           (t_u64)(d[7] >= '0' && d[7] <= '9') * 8u +
           (t_u64)(d[8] >= '0' && d[8] <= '9') * 16u +
           (t_u64)(d[9] >= '0' && d[9] <= '9') * 32u +
           (t_u64)(d[10] >= '0' && d[10] <= '9') * 64u;
}

static t_u64 time_shape(void)
{
    const char *t = __TIME__;
    return (t_u64)(sizeof(__TIME__) == 9) +
           (t_u64)(t[2] == ':') * 2u +
           (t_u64)(t[5] == ':') * 4u +
           (t_u64)(t[0] >= '0' && t[0] <= '9') * 8u +
           (t_u64)(t[1] >= '0' && t[1] <= '9') * 16u +
           (t_u64)(t[3] >= '0' && t[3] <= '9') * 32u +
           (t_u64)(t[4] >= '0' && t[4] <= '9') * 64u +
           (t_u64)(t[6] >= '0' && t[6] <= '9') * 128u +
           (t_u64)(t[7] >= '0' && t[7] <= '9') * 256u;
}

/* _Pragma unary operator, including macro-generated # operands. */
#define PM(x) _Pragma(#x)

#define PRAGMA_M 1
PM(push_macro("PRAGMA_M"))
#undef PRAGMA_M
#define PRAGMA_M 2
static int pragma_pushed = PRAGMA_M;
PM(pop_macro("PRAGMA_M"))
static int pragma_popped = PRAGMA_M;
_Pragma("STDC FP_CONTRACT OFF")

/* ISO C23 6.5.3.6 storage-class specifiers on compound literals.  Clang
 * 22.1.7 does not implement the new grammar yet, so the Windows reference
 * branch uses an equivalent file-scope static object while MiniCC and
 * GCC >= 13 exercise the real `(static T){...}` / `(constexpr T){...}`
 * spelling. */
#if defined(__MINICC__) || (defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 13)
static int clit_loop(void)
{
    int i;
    int *p = &(static int){0};
    for (i = 0; i < 4; i++)
        *p += i + 1;
    return *p;
}

static const int *clit_array(void)
{
    return (static const int[]){10, 20, 30};
}

static int *clit_ret(void)
{
    return &(static int){42};
}

/* GCC 15.2 still rejects `constexpr int C = (constexpr int[]){...}[1];` as a
 * file-scope initializer ("initializer element is not constant"), so the
 * constexpr array subscript is evaluated in a return expression, which every
 * C23 compiler accepts and folds. */
static int clit_ce_array(void)
{
    return (constexpr int[]){7, 8, 9}[1];
}

static_assert((constexpr int){7} == 7, "constexpr compound literal");
#else
static int clit_static_obj;

static int clit_loop(void)
{
    int i;
    int *p = &clit_static_obj;
    for (i = 0; i < 4; i++)
        *p += i + 1;
    return *p;
}

static const int clit_equiv[3] = {10, 20, 30};

static const int *clit_array(void)
{
    return clit_equiv;
}

static int clit_ret_obj;

static int *clit_ret(void)
{
    clit_ret_obj = 42;
    return &clit_ret_obj;
}

static int clit_ce_array(void)
{
    static const int ce_equiv[3] = {7, 8, 9};

    return ce_equiv[1];
}
#endif

/* ISO C23 6.7.3.3: an ordinary enum may need a 64-bit representation. */
enum Big {
    BIG = 1LL << 40,
    BIG2 = (1LL << 40) + 5
};

enum U64 {
    UMAX = 0xFFFFFFFFFFFFFFFFULL
};

enum U32 {
    U32V = 0xFFFFFFFFu
};

enum Plain {
    PLAIN0 = 0,
    PLAIN1 = 7
};

static enum Big g_big = BIG;

static int enum_switch(enum Big e)
{
    switch (e) {
    case BIG:
        return 1;
    case BIG2:
        return 2;
    default:
        return 0;
    }
}

static int enum_switch_u(enum U64 e)
{
    switch (e) {
    case UMAX:
        return 9;
    default:
        return 0;
    }
}

/* ISO C23 6.7.7.4 / 7.16.1.4: one-argument va_start, including an
 * ellipsis-only function and the hidden sret pointer case. */
static int va_fixed(int a, double b, ...)
{
    va_list ap;
    int i;
    int sum = 0;
    va_start(ap);
    for (i = 0; i < 3; i++)
        sum += va_arg(ap, int);
    va_end(ap);
    return a + (int)b + sum;
}

static int va_only(...)
{
    va_list ap;
    int i;
    int sum = 0;
    va_start(ap);
    for (i = 0; i < 3; i++)
        sum += va_arg(ap, int);
    va_end(ap);
    return sum;
}

static int va_old(int a, ...)
{
    va_list ap;
    va_start(ap, a);
    a += va_arg(ap, int);
    va_end(ap);
    return a;
}

struct VaPair {
    int a;
    int b;
};

static struct VaPair va_pair(int a, ...)
{
    va_list ap;
    struct VaPair p;
    va_start(ap);
    p.a = a;
    p.b = va_arg(ap, int);
    va_end(ap);
    return p;
}

/* ISO C23 6.4.5 concatenation: narrow text adopts one encoding prefix. */
static const char *cat_a = "a" u8"b";
static const char *cat_b = u8"a" "b";

int main(void)
{
    enum Big local_big = BIG2;
    struct VaPair pair = va_pair(30, 12);

    T_CASE(1, (t_u64)digraph_sum());
    T_CASE(2, (t_u64)DG_VALUE);
    T_CASE(3, (t_u64)dg_var);
    digraph_strings();
    T_CASE(6, date_shape());
    T_CASE(7, time_shape());
    T_CASE(8, (t_u64)sizeof(__DATE__) * 100u +
                  (t_u64)sizeof(__TIME__));
    T_CASE(9, (t_u64)(pragma_pushed * 10 + pragma_popped));
    T_CASE(10, (t_u64)clit_loop());
    T_CASE(11, (t_u64)clit_array()[2]);
    T_CASE(12, (t_u64)*clit_ret());
    T_CASE(13, (t_u64)clit_ce_array());
    T_CASE(14, (t_u64)sizeof(enum Big));
    T_CASE(15, (t_u64)(BIG >> 32));
    T_CASE(16, (t_u64)BIG);
    T_CASE(17, (t_u64)UMAX);
    T_CASE(18, (t_u64)U32V);
    T_CASE(19, (t_u64)sizeof(enum U64) * 10u +
                   (t_u64)sizeof(enum Plain));
    T_CASE(20, (t_u64)enum_switch(local_big));
    T_CASE(21, (t_u64)enum_switch(BIG));
    T_CASE(22, (t_u64)enum_switch_u(UMAX));
    T_CASE(23, (t_u64)(g_big == BIG));
    T_CASE(24, (t_u64)(g_big >> 32));
    T_CASE(25, (t_u64)va_fixed(1, 2.0, 10, 20, 30));
    T_CASE(26, (t_u64)va_only(10, 20, 30));
    T_CASE(27, (t_u64)va_old(5, 8));
    T_CASE(28, (t_u64)(pair.a * 100 + pair.b));
    T_CASE_S(29, cat_a);
    T_CASE_S(30, cat_b);
    T_CASE(31, (t_u64)(cat_a[0] == 'a' && cat_a[1] == 'b' &&
                       cat_a[2] == 0));
    T_CASE(32, (t_u64)(PLAIN1 - PLAIN0));

    t_done(8);
    return 0;
}
