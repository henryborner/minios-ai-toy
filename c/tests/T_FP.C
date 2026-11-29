/* MiniCC M6e x87 hardware floating-point regression.
 *
 * Exercises float / double / long double (long double maps to double):
 * arithmetic, unary ops, ++/--, compound assignment, all comparisons
 * (including NaN and -0.0), truthiness, every integer <-> FP conversion
 * pair (truncation toward zero, values above 2^31 and 2^63), argument
 * passing/returns, printf %f/%e/%g variadic promotion, va_arg(double),
 * global/local/struct/array initializers and a deeply nested expression
 * that would overflow the 8-deep x87 stack if intermediates leaked.
 */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <minios.h>

static int fail;

#define CHK(x, id) if (!(x)) { if (!fail) fail = id; }

/* ------------------------------------------------------------------ */
/* Globals with .data / .bss floating-point initializers               */
/* ------------------------------------------------------------------ */

double g_d = 2.5;
float g_f = -1.25f;
double g_arr[4] = {1.5, -2.25, 3.0e2, 0.0};
float g_farr[3] = {0.5f, 2.0f, -8.0f};
double g_bss[3];
static double g_static = 1.0e10;

struct FPBox {
    char tag;
    double v;
    float w;
    int n;
};

struct FPBox g_box = {'z', 12.75, -0.5f, 7};

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

static int finish(int ok, const char *pass, const char *bad)
{
    if (ok) {
        minios_serial_write(pass, (unsigned int)strlen(pass));
    } else {
        char buf[48];
        snprintf(buf, sizeof(buf), "M6E:FP:FAIL id %d\n", fail);
        minios_serial_write(buf, (unsigned int)strlen(buf));
        minios_serial_write(bad, (unsigned int)strlen(bad));
    }
    return ok ? 0 : 1;
}

double dadd(double a, double b) { return a + b; }
double dsub(double a, double b) { return a - b; }
double dmul(double a, double b) { return a * b; }
double ddiv(double a, double b) { return a / b; }
float fmul2(float a, float b) { return a * b; }
double dscale(float f, int n) { return (double)f * n; }
float ffromll(long long x) { return (float)x; }
int i_from_d(double d) { return (int)d; }
double ret_d(void) { return 3.25; }
float ret_f(void) { return -0.75f; }

double va_sumd(int n, ...)
{
    va_list ap;
    double s = 0.0;
    int i;

    va_start(ap, n);
    for (i = 0; i < n; i++)
        s += va_arg(ap, double);
    va_end(ap);
    return s;
}

double va_mix(int n, ...)
{
    va_list ap;
    int x;
    double y;
    int z;

    va_start(ap, n);
    x = va_arg(ap, int);
    y = va_arg(ap, double);
    z = va_arg(ap, int);
    va_end(ap);
    return (double)x + y + (double)z;
}

double nest12(void)
{
    return 1.0 + (2.0 * (3.0 + (4.0 * (5.0 + (6.0 * (7.0 + (8.0 *
           (9.0 + (10.0 * (11.0 + (12.0 * 0.5)))))))))));
}

int main(void)
{
    int ok = 1;
    double x;
    double y;
    double z;
    double nan;
    double zero;
    double negz;
    float fa;
    float fb;
    double dbig;
    unsigned long long ubig;
    long double ld;
    char buf[128];

    /* --- basic arithmetic ------------------------------------------ */
    x = 7.0;
    y = 2.0;
    CHK(x + y == 9.0, 1);
    CHK(x - y == 5.0, 2);
    CHK(x * y == 14.0, 3);
    CHK(x / y == 3.5, 4);
    CHK(-x == -7.0, 5);
    CHK(+x == 7.0, 6);
    CHK(x + 1 == 8.0, 7);
    CHK(1 + x == 8.0, 8);

    fa = 7.0f;
    fb = 2.0f;
    CHK(fa + fb == 9.0f, 9);
    CHK(fa - fb == 5.0f, 10);
    CHK(fa * fb == 14.0f, 11);
    CHK(fa / fb == 3.5f, 12);
    CHK(-fa == -7.0f, 13);
    CHK(fa * 2 == 14.0f, 14);

    /* --- ++ / -- (pre and post) ----------------------------------- */
    x = 1.5;
    CHK(++x == 2.5, 20);
    CHK(x == 2.5, 21);
    CHK(x++ == 2.5, 22);
    CHK(x == 3.5, 23);
    CHK(--x == 2.5, 24);
    CHK(x == 2.5, 25);
    CHK(x-- == 2.5, 26);
    CHK(x == 1.5, 27);

    fa = 1.5f;
    CHK(++fa == 2.5f, 28);
    CHK(fa++ == 2.5f, 29);
    CHK(fa == 3.5f, 30);
    CHK(--fa == 2.5f, 31);
    CHK(fa-- == 2.5f, 32);
    CHK(fa == 1.5f, 33);

    /* --- compound assignment -------------------------------------- */
    x = 10.0;
    x += 2.5;
    CHK(x == 12.5, 40);
    x -= 0.5;
    CHK(x == 12.0, 41);
    x *= 3.0;
    CHK(x == 36.0, 42);
    x /= 4.0;
    CHK(x == 9.0, 43);
    x = 3.0;
    x += 4;
    CHK(x == 7.0, 44);

    fa = 5.0f;
    fa += 2.5f;
    CHK(fa == 7.5f, 45);
    fa *= 2.0f;
    CHK(fa == 15.0f, 46);
    fa /= 4.0f;
    CHK(fa == 3.75f, 47);
    fa -= 0.75f;
    CHK(fa == 3.0f, 48);

    /* --- comparisons, NaN and signed zero ------------------------- */
    zero = 0.0;
    negz = -0.0;
    nan = zero / zero;

    CHK(zero == negz, 50);
    CHK(!(zero != negz), 51);
    CHK(!(zero < negz), 52);
    CHK(zero <= negz, 53);
    CHK(!(zero > negz), 54);
    CHK(zero >= negz, 55);

    CHK(nan != nan, 56);
    CHK(!(nan == nan), 57);
    CHK(!(nan < 1.0), 58);
    CHK(!(nan > 1.0), 59);
    CHK(!(nan <= 1.0), 60);
    CHK(!(nan >= 1.0), 61);
    CHK(!(1.0 < nan), 62);
    CHK(!(1.0 > nan), 63);
    CHK(!(1.0 <= nan), 64);
    CHK(!(1.0 >= nan), 65);

    CHK(1.5 < 2.5, 66);
    CHK(2.5 > 1.5, 67);
    CHK(2.5 <= 2.5, 68);
    CHK(2.5 >= 2.5, 69);
    CHK(2.5 == 2.5, 70);
    CHK(2.5 != 1.5, 71);
    CHK(-1.5 < 0.0, 72);
    CHK(0.0 > -1.5, 73);
    fa = 1.5f;
    fb = 2.5f;
    CHK(fa < fb, 74);
    CHK(fb > fa, 75);

    /* --- truthiness ------------------------------------------------ */
    CHK((1.5 ? 7 : 9) == 7, 80);
    CHK((0.0 ? 7 : 9) == 9, 81);
    CHK((negz ? 7 : 9) == 9, 82);
    CHK((nan ? 7 : 9) == 7, 83);
    CHK((!0.0) == 1, 84);
    CHK((!nan) == 0, 85);
    CHK((_Bool)2.5 == 1, 86);
    CHK((_Bool)0.0 == 0, 87);
    CHK((_Bool)negz == 0, 88);
    CHK((_Bool)nan == 1, 89);
    CHK((1.5 && 2.5) == 1, 90);
    CHK((0.0 && 2.5) == 0, 91);
    CHK((0.0 || 2.5) == 1, 92);
    CHK((0.0 || 0.0) == 0, 93);
    if (1.5)
        ok &= 1;
    else
        ok &= 0;
    if (0.0)
        ok &= 0;
    if (nan)
        ok &= 1;
    {
        int n = 0;
        while (1.5) {
            n++;
            break;
        }
        CHK(n == 1, 94);
        n = 0;
        for (n = 0; 2.5; n++) {
            n++;
            break;
        }
        CHK(n == 1, 95);
        n = 0;
        do {
            n++;
            break;
        } while (0.5);
        CHK(n == 1, 96);
        n = 0;
        while (0.0) {
            n++;
            break;
        }
        CHK(n == 0, 97);
    }

    /* --- FP -> integer (truncate toward zero) ---------------------- */
    z = 3.9;
    CHK((int)z == 3, 100);
    z = -3.9;
    CHK((int)z == -3, 101);
    CHK((int)0.99 == 0, 102);
    CHK((int)-0.99 == 0, 103);
    CHK((unsigned)4000000000.0 == 4000000000u, 104);
    CHK((unsigned)-1.5 == 4294967295u, 105);
    CHK((long long)(double)3000000000ULL == 3000000000LL, 106);
    z = (double)1234567890123LL;
    CHK((long long)z == 1234567890123LL, 107);
    z = (double)-1234567890123LL;
    CHK((long long)z == -1234567890123LL, 108);

    CHK((_Bool)0.5 == 1, 109);
    CHK((_Bool)-0.5 == 1, 110);
    CHK((_Bool)nan == 1, 111);
    CHK((_Bool)-0.0 == 0, 112);

    /* values above 2^63 need the subtract-2^63 path */
    dbig = (double)(9223372036854775808ULL);
    CHK((unsigned long long)dbig == 9223372036854775808ULL, 113);
    ubig = 9223372036854775808ULL + 1048576ULL;
    dbig = (double)ubig;
    CHK((unsigned long long)dbig == ubig, 114);
    ubig = 10000000000000000000ULL;
    dbig = (double)ubig;
    CHK((unsigned long long)dbig == ubig, 115);
    CHK((unsigned long long)1.0e19 == 10000000000000000000ULL, 116);

    /* --- integer -> FP --------------------------------------------- */
    {
        int iv = -7;
        unsigned int uv = 4000000000u;
        long long lv = -1234567890123LL;
        unsigned long long ulv = 10000000000000000000ULL;

        CHK((double)iv == -7.0, 120);
        CHK((float)iv == -7.0f, 121);
        CHK((double)uv == 4000000000.0, 122);
        CHK((double)lv == -1234567890123.0, 123);
        CHK((double)ulv == 1.0e19, 124);
        CHK((double)0xFFFFFFFFFFFFFFFFULL > 1.8e19, 125);
        CHK((float)16777216u == 16777216.0f, 126);
        CHK((float)16777217u == 16777216.0f, 127);
    }

    /* --- explicit float <-> double casts --------------------------- */
    CHK((double)1.5f == 1.5, 130);
    CHK((float)0.1 == 0.1f, 131);
    CHK((float)(double)16777217u == 16777216.0f, 132);
    ld = 2.5L;
    CHK((double)ld == 2.5, 133);
    CHK((float)ld == 2.5f, 134);
    CHK(sizeof(float) == 4, 135);
    CHK(sizeof(double) == 8, 136);
    CHK(sizeof(long double) == 8, 137);

    /* --- calls, parameters and returns ----------------------------- */
    CHK(dadd(1.25, 2.5) == 3.75, 140);
    CHK(dsub(5.5, 1.25) == 4.25, 141);
    CHK(dmul(-2.5, 4.0) == -10.0, 142);
    CHK(ddiv(7.0, 2.0) == 3.5, 143);
    CHK(fmul2(1.5f, -2.0f) == -3.0f, 144);
    CHK(dscale(1.5f, 4) == 6.0, 145);
    CHK(ffromll(16777216LL) == 16777216.0f, 146);
    CHK(i_from_d(-2.75) == -2, 147);
    CHK(ret_d() == 3.25, 148);
    CHK(ret_f() == -0.75f, 149);
    CHK(dadd(dmul(2.0, 3.0), ddiv(8.0, 4.0)) == 8.0, 150);

    /* --- printf %f / %e / %g (variadic float -> double promotion) -- */
    snprintf(buf, sizeof(buf), "%.4f %.2e %g", 3.14159, 1234.5, 0.000125);
    CHK(strcmp(buf, "3.1416 1.23e+03 0.000125") == 0, 151);
    snprintf(buf, sizeof(buf), "%f", 1.5f);
    CHK(strcmp(buf, "1.500000") == 0, 152);
    fa = 3.0f;
    fb = 2.0f;
    snprintf(buf, sizeof(buf), "%.3f/%.1f", (double)fa, (double)fb);
    CHK(strcmp(buf, "3.000/2.0") == 0, 153);
    printf("M6E printf: %.4f %.2e %g\n", 3.14159, 1234.5, 0.000125);

    /* --- va_arg(ap, double) ---------------------------------------- */
    CHK(va_sumd(3, 1.5, 2.25, -0.75) == 3.0, 160);
    CHK(va_sumd(0) == 0.0, 161);
    CHK(va_mix(3, 1, 2.5, 4) == 7.5, 162);

    /* --- global / static / array / struct initializers ------------ */
    CHK(g_d == 2.5, 170);
    CHK(g_f == -1.25f, 171);
    CHK(g_arr[0] == 1.5, 172);
    CHK(g_arr[1] == -2.25, 173);
    CHK(g_arr[2] == 300.0, 174);
    CHK(g_arr[3] == 0.0, 175);
    CHK(g_farr[0] == 0.5f, 176);
    CHK(g_farr[1] == 2.0f, 177);
    CHK(g_farr[2] == -8.0f, 178);
    CHK(g_bss[0] == 0.0 && g_bss[1] == 0.0 && g_bss[2] == 0.0, 179);
    CHK(g_static == 1.0e10, 180);
    CHK(g_box.tag == 'z', 181);
    CHK(g_box.v == 12.75, 182);
    CHK(g_box.w == -0.5f, 183);
    CHK(g_box.n == 7, 184);

    {
        double la[3] = {4.5, -3.5, 0.25};
        float lf[2] = {1.5f, -2.5f};
        struct FPBox lb = {'a', -7.25, 1.25f, 3};

        CHK(la[0] == 4.5 && la[1] == -3.5 && la[2] == 0.25, 185);
        CHK(lf[0] == 1.5f && lf[1] == -2.5f, 186);
        CHK(lb.tag == 'a', 187);
        CHK(lb.v == -7.25, 188);
        CHK(lb.w == 1.25f, 189);
        CHK(lb.n == 3, 190);
    }

    /* --- 12-level nested expression (no x87 stack overflow) ------- */
    CHK(nest12() == 69119.0, 200);
    x = 1.0 + (2.0 * (3.0 + (4.0 * (5.0 + (6.0 * (7.0 + (8.0 *
        (9.0 + (10.0 * (11.0 + (12.0 * 0.5)))))))))));
    CHK(x == 69119.0, 201);
    z = 1.0 * (2.0 + (3.0 * (4.0 + (5.0 * (6.0 + (7.0 * (8.0 + (9.0 *
        (10.0 + (11.0 * (12.0 - 13.0)))))))))));
    CHK(z == -1.0, 202);
    z = 1.0 + (2.0 + (3.0 + (4.0 + (5.0 + (6.0 + (7.0 + (8.0 + (9.0 +
        (10.0 + (11.0 + (12.0 + 13.0)))))))))));
    CHK(z == 91.0, 203);

    /* --- ternary with floating-point results ---------------------- */
    x = 5.0;
    y = 2.0;
    CHK((x > y ? x : y) == 5.0, 210);
    CHK((x < y ? x : y) == 2.0, 211);
    z = (x > y ? x + 1.0 : y * 2.0);
    CHK(z == 6.0, 212);
    z = (x > y ? 1 : 2.5);
    CHK(z == 1.0, 213);

    ok = (fail == 0) && ok;
    return finish(ok, "M6E:FP:PASS\n", "M6E:FP:FAIL\n");
}
