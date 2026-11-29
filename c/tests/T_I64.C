/* MiniCC M6c 64-bit integer regression (long long / unsigned long long). */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <minios.h>

long long g_data = 0x123456789ABCDEF0LL;
unsigned long long g_udata = 0xFFFFFFFFFFFFFFFFULL;
long long g_neg = -1000000000000LL;
long long g_arr[4] = {0x100000000LL, -1LL, 0x7FFFFFFFFFFFFFFFLL, 0LL};
unsigned long long g_uarr[3] =
    {0xFFFFFFFFFFFFFFFFULL, 0x8000000000000000ULL, 1ULL};
long long g_bss[4];
long long g_zero = 0;
static long long g_static = 0x100000000LL;

struct LLBox {
    char c;
    long long a;
    int n;
    long long b;
};

struct LLBox g_box = {'Q', 0x1122334455667788LL, 7,
                      -0x1122334455667788LL};

static int finish(int ok, const char *pass, const char *fail)
{
    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

long long addll(long long a, long long b)
{
    return a + b;
}

long long mixll(long long a, int b, long long c)
{
    return a - b + c;
}

unsigned long long mulull(unsigned long long a, unsigned long long b)
{
    return a * b;
}

int take_int(int x)
{
    return x;
}

long long from_int(int x)
{
    return x;
}

long long ret_big(void)
{
    return 0x100000000LL;
}

int is_big(long long x)
{
    return x == 0x100000000LL;
}

long long va_sum(int n, ...)
{
    va_list ap;
    long long s = 0;
    int i;

    va_start(ap, n);
    for (i = 0; i < n; i++)
        s += va_arg(ap, long long);
    va_end(ap);
    return s;
}

unsigned long long va_usum(int n, ...)
{
    va_list ap;
    unsigned long long s = 0;
    int i;

    va_start(ap, n);
    for (i = 0; i < n; i++)
        s += va_arg(ap, unsigned long long);
    va_end(ap);
    return s;
}

int main(void)
{
    int ok = 1;
    long long a = 0x123456789ABCDEF0LL;
    long long b = 0x1111111111111111LL;
    long long x;
    unsigned long long ux;
    long long y;
    long long z;
    long long s1 = 0x7FFFFFFFFFFFFFFFLL;
    long long s2 = -1LL;
    unsigned long long u1 = 0xFFFFFFFFFFFFFFFFULL;
    unsigned long long u2 = 0x8000000000000000ULL;
    long long e1 = 0x1234567800000001LL;
    long long e2 = 0x1234567800000002LL;
    long long n1 = 0xFFFFFFFF00000001LL;
    long long n2 = 0xFFFFFFFF00000002LL;
    long long la[3] = {0x100000000LL, -2LL, 3LL};
    struct LLBox lb = {'A', -5LL, 2, 0x200000000LL};
    long long pa[5] = {10LL, 20LL, 30LL, 40LL, 50LL};
    long long idx = 3;
    long long *pp;
    char buf[160];

    /* --- arithmetic, including full-width multiplication --- */
    ok &= (a + b == 0x23456789ABCDF001LL);
    ok &= (a - b == 0x0123456789ABCDDFLL);
    ok &= (0xFFFFFFFFLL * 0xFFFFFFFFLL == 0xFFFFFFFE00000001LL);
    ok &= (0x100000001ULL * 0x100000001ULL == 0x0000000200000001ULL);
    ok &= (-3LL * 0x100000000LL == -0x300000000LL);
    ok &= (1000000000000LL + 2000000000000LL == 3000000000000LL);

    /* --- signed and unsigned division / modulo --- */
    ok &= (1000000000000LL / 7LL == 142857142857LL);
    ok &= (1000000000000LL % 7LL == 1LL);
    ok &= (-1000000000000LL / 7LL == -142857142857LL);
    ok &= (-1000000000000LL % 7LL == -1LL);
    ok &= (1000000000000LL / -7LL == -142857142857LL);
    ok &= (1000000000000LL % -7LL == 1LL);
    ok &= (-1000000000000LL / -7LL == 142857142857LL);
    ok &= (-1000000000000LL % -7LL == -1LL);
    ok &= (10000000000000000000ULL / 10ULL == 1000000000000000000ULL);
    ok &= (10000000000000000000ULL % 10ULL == 0ULL);
    ok &= (0xFFFFFFFFFFFFFFFFULL / 0x100000000ULL == 0xFFFFFFFFULL);
    ok &= (0xFFFFFFFFFFFFFFFFULL % 0x100000000ULL == 0xFFFFFFFFULL);

    /* --- bitwise operations --- */
    ok &= ((a & 0xFFLL) == 0xF0LL);
    ok &= ((a | 0x0FLL) == (a + 0x0FLL));
    ok &= ((a ^ a) == 0LL);
    ok &= (~0LL == -1LL);
    ok &= (~0ULL == 0xFFFFFFFFFFFFFFFFULL);

    /* --- shifts --- */
    ok &= (1LL << 40 == 1099511627776LL);
    ok &= (-8LL >> 1 == -4LL);
    ok &= (0x8000000000000000ULL >> 63 == 1ULL);
    ok &= (0xFFFFFFFFFFFFFFFFULL >> 1 == 0x7FFFFFFFFFFFFFFFULL);
    ok &= ((0x123456789ABCDEF0ULL << 8) == 0x3456789ABCDEF000ULL);
    ok &= ((0x123456789ABCDEF0ULL >> 4) == 0x0123456789ABCDEFULL);

    /* --- signed and unsigned comparisons --- */
    ok &= (s2 < 1LL);
    ok &= (1LL > s2);
    ok &= (s1 > 0LL);
    ok &= (s2 < s1);
    ok &= (s1 >= s2);
    ok &= (u1 > 1ULL);
    ok &= (u2 > 1ULL);
    ok &= (u1 >= u2);
    ok &= (u2 <= u1);
    ok &= (0x8000000000000000ULL > 0x7FFFFFFFFFFFFFFFLL);
    ok &= (e1 < e2);
    ok &= (e1 <= e2);
    ok &= (e2 > e1);
    ok &= (e2 >= e1);
    ok &= (e1 != e2);
    ok &= (!(e1 == e2));
    ok &= (n1 < n2);
    ok &= (0x0000000100000001ULL < 0x0000000100000002ULL);
    ok &= (0x100000000LL == 0x100000000LL);

    /* --- 0x100000000LL is truthy in every condition context --- */
    if (0x100000000LL)
        ok &= 1;
    else
        ok &= 0;
    ok &= (0x100000000LL ? 7 : 9) == 7;
    ok &= (0LL ? 7 : 9) == 9;
    ok &= ((0x100000000LL && 1) == 1);
    ok &= ((0LL || 0x100000000LL) == 1);
    ok &= (!(0x100000000LL) == 0);
    ok &= (!!(0x100000000LL) == 1);
    {
        int n = 0;
        while (0x100000000LL) {
            n++;
            break;
        }
        ok &= (n == 1);
        n = 0;
        for (n = 0; 0x100000000LL; n++) {
            n++;
            break;
        }
        ok &= (n == 1);
        n = 0;
        do {
            n++;
            break;
        } while (0x100000000LL);
        ok &= (n == 1);
    }

    /* --- increments, decrements and compound assignments --- */
    x = 0xFFFFFFFFLL;
    x++;
    ok &= (x == 0x100000000LL);
    x--;
    ok &= (x == 0xFFFFFFFFLL);
    x = -1LL;
    x++;
    ok &= (x == 0LL);
    ux = 0xFFFFFFFFFFFFFFFFULL;
    ux++;
    ok &= (ux == 0ULL);
    ux--;
    ok &= (ux == 0xFFFFFFFFFFFFFFFFULL);

    y = 0xFFFFFFFFLL;
    z = y++;
    ok &= (z == 0xFFFFFFFFLL && y == 0x100000000LL);
    z = ++y;
    ok &= (z == 0x100000001LL);
    z = y--;
    ok &= (z == 0x100000001LL && y == 0x100000000LL);
    z = --y;
    ok &= (z == 0xFFFFFFFFLL);

    x = 0x100000000LL;
    x += 0x100000000LL;
    ok &= (x == 0x200000000LL);
    x -= 0x100000000LL;
    ok &= (x == 0x100000000LL);
    x *= 3LL;
    ok &= (x == 0x300000000LL);
    x /= 2LL;
    ok &= (x == 0x180000000LL);
    x %= 0x100000001LL;
    ok &= (x == 0x7FFFFFFFLL);
    x <<= 5;
    ok &= (x == 0xFFFFFFFE0LL);
    x >>= 3;
    ok &= (x == 0x1FFFFFFFCLL);
    x |= 0x100000000LL;
    ok &= (x == 0x1FFFFFFFCLL);
    x &= 0xFFFFFFFFLL;
    ok &= (x == 0xFFFFFFFCLL);
    x ^= 0xFFFFFFFFLL;
    ok &= (x == 0x3LL);

    ux = 0xFFFFFFFFFFFFFFFFULL;
    ux >>= 1;
    ok &= (ux == 0x7FFFFFFFFFFFFFFFULL);
    ux <<= 4;
    ok &= (ux == 0xFFFFFFFFFFFFFFF0ULL);

    /* --- conversions in both directions --- */
    x = -1LL;
    ok &= ((int)x == -1);
    ok &= ((unsigned int)x == 0xFFFFFFFFu);
    ok &= ((short)x == -1);
    ok &= ((unsigned short)x == 0xFFFF);
    ok &= ((char)x == -1);
    ok &= ((unsigned char)x == 0xFF);
    ok &= ((_Bool)x == 1);
    ok &= ((_Bool)0LL == 0);
    ok &= ((_Bool)0x100000000LL == 1);
    ok &= ((long long)(unsigned int)0xFFFFFFFFu == 0xFFFFFFFFLL);
    ok &= ((long long)(int)-1 == -1LL);
    ok &= ((unsigned long long)(int)-1 == 0xFFFFFFFFFFFFFFFFULL);
    ok &= ((long long)(char)-1 == -1LL);
    ok &= ((long long)(unsigned char)0xFF == 255LL);
    ok &= ((long long)(unsigned short)0xFFFF == 65535LL);

    /* --- calls, returns and parameters --- */
    ok &= (addll(1LL, 2LL) == 3LL);
    ok &= (addll(1, 2) == 3LL);
    ok &= (mixll(0x100000000LL, 5, 1LL) == 0xFFFFFFFCLL);
    ok &= (mulull(0xFFFFFFFFULL, 0xFFFFFFFFULL) ==
           0xFFFFFFFE00000001ULL);
    ok &= (take_int(0x100000001LL) == 1);
    ok &= (from_int(-1) == -1LL);
    ok &= (ret_big() == 0x100000000LL);
    ok &= (is_big(0x100000000LL) == 1);
    ok &= (is_big(0xFFFFFFFFLL) == 0);

    /* --- variadic long long via va_arg --- */
    ok &= (va_sum(3, 1LL, 0x100000000LL, -2LL) == 0xFFFFFFFFLL);
    ok &= (va_sum(0) == 0LL);
    ok &= (va_usum(2, 0xFFFFFFFFFFFFFFFFULL, 2ULL) == 1ULL);

    /* --- printf family with %lld / %llu / %llx --- */
    snprintf(buf, sizeof(buf), "%lld %llu 0x%llx",
             -1234567890123LL, 0xFFFFFFFFFFFFFFFFULL,
             0x123456789ABCDEF0ULL);
    ok &= (strcmp(buf, "-1234567890123 18446744073709551615 "
                       "0x123456789abcdef0") == 0);

    /* --- globals: .data, .bss, arrays, structs --- */
    ok &= (g_data == 0x123456789ABCDEF0LL);
    ok &= (g_udata == 0xFFFFFFFFFFFFFFFFULL);
    ok &= (g_neg == -1000000000000LL);
    ok &= (g_arr[0] == 0x100000000LL);
    ok &= (g_arr[1] == -1LL);
    ok &= (g_arr[2] == 0x7FFFFFFFFFFFFFFFLL);
    ok &= (g_arr[3] == 0LL);
    ok &= (g_uarr[0] == 0xFFFFFFFFFFFFFFFFULL);
    ok &= (g_uarr[1] == 0x8000000000000000ULL);
    ok &= (g_uarr[2] == 1ULL);
    ok &= (g_box.c == 'Q');
    ok &= (g_box.a == 0x1122334455667788LL);
    ok &= (g_box.n == 7);
    ok &= (g_box.b == -0x1122334455667788LL);
    ok &= (g_bss[0] == 0LL && g_bss[1] == 0LL);
    ok &= (g_bss[2] == 0LL && g_bss[3] == 0LL);
    ok &= (g_static == 0x100000000LL);
    ok &= (g_zero == 0LL);

    /* --- local aggregates with 64-bit initializers --- */
    ok &= (la[0] == 0x100000000LL && la[1] == -2LL && la[2] == 3LL);
    ok &= (lb.c == 'A' && lb.a == -5LL && lb.n == 2);
    ok &= (lb.b == 0x200000000LL);

    /* --- pointer arithmetic with a 64-bit index --- */
    ok &= (pa[idx] == 40LL);
    ok &= (*(pa + 1LL) == 20LL);
    pp = pa;
    pp += 2LL;
    ok &= (*pp == 30LL);
    pp -= 1LL;
    ok &= (*pp == 20LL);
    ok &= ((pa + idx) - pa == 3LL);

    /* --- 64-bit ternary result --- */
    x = (0x100000000LL ? 0x200000001LL : 0x300000002LL);
    ok &= (x == 0x200000001LL);

    ok &= (sizeof(long long) == 8);
    ok &= (sizeof(unsigned long long) == 8);
    ok &= (sizeof(g_arr) == 32);
    ok &= (sizeof(struct LLBox) == 24);

    return finish(ok, "M6C:I64:PASS\n", "M6C:I64:FAIL\n");
}
