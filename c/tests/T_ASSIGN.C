/* MiniCC assignment-semantics regression (Phase 0 of the assignment refactor).
 *
 * Compiled with MiniCC and run inside MiniOS by c/tests/minicc_test.py; the
 * same source can be built with host GCC -DMINICC_HOST_TEST for the UBSan
 * pass.  Keep this file UB-free: no signed overflow, no out-of-range casts,
 * no division by zero.
 */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <complex.h>
#include <math.h>
#include <float.h>

#define MC_CMPLX(x, y) __builtin_complex((double)(x), (double)(y))
#define MC_CMPLXF(x, y) __builtin_complex((float)(x), (float)(y))

#ifdef MINICC_HOST_TEST
#include <stdio.h>
#else
#include <minios.h>
#endif

static int ok = 1;

static void ck(int cond, int id)
{
    if (!cond) {
        ok = 0;
#ifdef MINICC_HOST_TEST
        printf("FAIL:%d\n", id);
#else
        {
            char buf[16];
            int n = 0;
            int v = id;
            buf[n++] = 'F';
            buf[n++] = 'A';
            buf[n++] = 'I';
            buf[n++] = 'L';
            buf[n++] = ':';
            if (v == 0)
                buf[n++] = '0';
            else {
                char tmp[8];
                int k = 0;
                while (v > 0) { tmp[k++] = (char)('0' + v % 10); v /= 10; }
                while (k > 0) buf[n++] = tmp[--k];
            }
            buf[n++] = '\n';
            minios_serial_write(buf, (unsigned int)n);
        }
#endif
    }
}

#define CHECK(c, id) ck(!!(c), id)

static int finish(int good, const char *pass, const char *fail)
{
#ifdef MINICC_HOST_TEST
    printf("%s", good ? pass : fail);
    return good ? 0 : 1;
#else
    if (good)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return good ? 0 : 1;
#endif
}

struct B32 { int s : 8; unsigned int u : 8; };
struct B64 { long long w : 40; unsigned long long q : 40; };
struct S { int x; };

int main(void)
{
    /* assignment expression value / nesting */
    {
        int a = 1, b = 2;
        CHECK((a = 5) == 5 && a == 5, 1);
        CHECK((a += 3) == 8, 2);
        CHECK((b = a = 7) == 7 && b == 7, 3);
        CHECK((a /= 2) == 3 && a == 3, 4);
        CHECK((a %= 2) == 1 && a == 1, 5);
    }

    /* side-effecting lvalues are evaluated exactly once */
    {
        int arr[4] = {1, 2, 3, 4};
        int *p = arr;
        int i = 0;
        *p++ += 10;
        CHECK(arr[0] == 11 && p == arr + 1, 10);
        arr[i++] /= 2;
        CHECK(arr[0] == 5 && i == 1, 11);
    }

    /* volatile */
    {
        volatile int v = 10;
        v += 5;
        CHECK(v == 15, 20);
        v *= 2;
        CHECK(v == 30, 21);
    }

    /* _Bool / enum / pointer */
    {
        _Bool bb = 0;
        bb += 2;
        CHECK(bb == 1, 30);
        enum E : unsigned char { E0 = 250, E1 = 255 };
        enum E e = E0;
        e += 1;
        CHECK(e == 251, 31);
        {
            int a[3];
            int *p = a;
            p += 2;
            CHECK(p == a + 2, 32);
            p -= 2;
            CHECK(p == a, 33);
        }
    }

    /* bit-field: FP RHS and wide RHS */
    {
        struct B32 b;
        struct B64 q;
        b.s = 3; b.s += 1.5;    CHECK(b.s == 4, 40);
        b.u = 3; b.u *= 2.5;    CHECK(b.u == 7, 41);
        b.s = 3; b.s -= 0.5;    CHECK(b.s == 2, 42);
        b.u = 3; b.u /= 2.0;    CHECK(b.u == 1, 43);
        b.s = 3; b.s = 3.5;     CHECK(b.s == 3, 44);

        q.w = 10; q.w /= ((_BitInt(128))1wb << 70); CHECK(q.w == 0, 45);
        q.q = 10; q.q %= (unsigned _BitInt(128))3uwb; CHECK(q.q == 1, 46);
        q.w = 10; q.w %= ((_BitInt(128))1wb << 70); CHECK(q.w == 10, 47);
    }

    /* packed bit-field crossing a 32-bit unit boundary */
    {
        struct __attribute__((packed)) PB {
            unsigned int a : 20;
            unsigned int b : 20;
        } p;
        memset(&p, 0, sizeof p);
        p.a = 1; p.b = 2;
        p.b = 3.5f;
        CHECK(p.b == 3 && p.a == 1, 65);
        p.b = 4; p.b += 1.5f;
        CHECK(p.b == 5 && p.a == 1, 66);
        p.b = 8; p.b /= MC_CMPLX(2.0, 0.0);
        CHECK(p.b == 4 && p.a == 1, 67);
    }

    /* float _Complex RHS: the division must load 4-byte re/im, not 8+8 */
    {
        double dx = 10.0;
        int ix = 10;
        float _Complex fz = MC_CMPLXF(2.0f, 0.0f);
        dx /= fz;
        CHECK(fabs(dx - 5.0) < 1e-12, 68);
        ix /= fz;
        CHECK(ix == 5, 69);
    }

    /* wide _BitInt + complex RHS */
    {
        int i = 10;
        unsigned int u = 10;
        long long ll = 10;
        _BitInt(65) w = 10;

        i /= MC_CMPLX(1.5, 2.0);
        CHECK(i == 2, 50);
        u /= MC_CMPLX(1.5, 2.0);
        CHECK(u == 2, 51);
        ll /= MC_CMPLX(1.5, 2.0);
        CHECK(ll == 2, 52);

        w -= MC_CMPLX(1.5, 2.0);
        CHECK(w == 8, 53);
        w = 10; w *= MC_CMPLX(1.5, 2.0);
        CHECK(w == 15, 54);
        w = 10; w /= MC_CMPLX(1.5, 2.0);
        CHECK(w == 2, 55);
    }

    /* bit-field + complex RHS */
    {
        struct B32 b;
        b.s = 10; b.s /= MC_CMPLX(1.5, 2.0); CHECK(b.s == 2, 60);
        b.u = 10; b.u /= MC_CMPLX(1.5, 2.0); CHECK(b.u == 2, 61);
        b.s = 10; b.s = MC_CMPLX(3.5, 9.0);  CHECK(b.s == 3, 62);
    }

    /* FP LHS + integer/wide/complex RHS */
    {
        float f = 10.0f;
        double d = 10.0;
        f += (unsigned _BitInt(128))3uwb;
        CHECK(f == 13.0f, 70);
        d *= (_BitInt(128))3wb;
        CHECK(d == 30.0, 71);
        f = 10.0f; f /= MC_CMPLX(1.5, 2.0);
        CHECK(fabs((double)f - 2.4) < 1e-6, 72);
        d = 10.0; d /= MC_CMPLX(1.5, 2.0);
        CHECK(fabs(d - 2.4) < 1e-12, 73);
    }

    /* bitwise / shift */
    {
        unsigned int u = 0x80000000u;
        long long ll = -8;
        _BitInt(65) w = 1;
        struct B32 b;
        u >>= 4;
        CHECK(u == 0x08000000u, 80);
        ll >>= 1;
        CHECK(ll == -4, 81);
        w <<= 40;
        CHECK(w == ((_BitInt(65))1wb << 40), 82);
        b.u = 0x80;
        b.u >>= 4;
        CHECK(b.u == 8, 98);
    }

    /* FP LHS + complex RHS: simple assignment result must stay in ST0 */
    {
        double _Complex z = MC_CMPLX(2.5, 1.0);
        double d = 0.0;
        double r = (d = z) + 1.0;
        CHECK(r == 3.5 && d == 2.5, 85);
        float f = 0.0f;
        float rf = (f = z) + 1.0f;
        CHECK(rf == 3.5f && f == 2.5f, 86);
    }

    /* _BitInt(33..64) assignment-expression result normalization */
    {
        _BitInt(40) b = 0;
        long long r = (b = -1);
        CHECK(r == -1 && b == -1, 83);
        r = (b = 123);
        CHECK(r == 123 && b == 123, 84);
    }

    /* 64-bit divmod assignment-expression result, and narrow LHS + i64 RHS */
    {
        long long q = 10;
        long long r = 10;
        int n = 10;
        CHECK((q /= 3) == 3 && q == 3, 87);
        CHECK((r %= 3) == 1 && r == 1, 88);
        CHECK((n /= 3LL) == 3 && n == 3, 89);
    }

    /* VLA side-effecting index */
    {
        int n = 4;
        int va[n];
        int j = 2;
        va[0] = 0; va[1] = 0; va[2] = 10; va[3] = 0;
        va[j++] += 5;
        CHECK(va[2] == 15 && j == 3, 90);
    }

    /* narrow signed bit-field + 64-bit RHS: the divisor must not be truncated */
    {
        struct B32 b;
        b.s = 31;
        b.s /= (1LL << 32);
        CHECK(b.s == 0, 91);
    }

    /* genuine 32-bit bit-field with a 64-bit RHS (XF-ASSIGN-005 coverage) */
    {
        struct { unsigned int u : 32; } f;
        f.u = 0xFFFFFFFFu;
        f.u /= (1LL << 32);
        CHECK(f.u == 0, 110);
        f.u = 0xFFFFFFFFu;
        f.u %= (1LL << 32);
        CHECK(f.u == 0xFFFFFFFFu, 111);
    }

    /* long-running divmod loop: catches stack drift that one-shot cases miss */
    {
        long long q = 1000000;
        int i;
        for (i = 0; i < 100000; i++)
            q /= 3;
        CHECK(q == 0, 92);
    }

    /* signed 64-bit divmod result/EDX high half */
    {
        long long q = -10;
        CHECK((q /= 3) == -3 && q == -3, 93);
        q = -10;
        CHECK((q %= 3) == -1 && q == -1, 94);
    }

    /* signed 64-bit bit-field and packed 5-byte-unit %= */
    {
        struct { long long w : 40; } b;
        struct __attribute__((packed)) {
            unsigned int a : 20;
            int b : 20;
        } p;
        b.w = -7;
        CHECK((b.w %= 3) == -1 && b.w == -1, 95);
        p.a = 1;
        p.b = -7;
        CHECK((p.b %= 3) == -1 && p.b == -1 && p.a == 1, 96);
    }

    /* volatile RMW must not be optimized away at -O1 */
    {
        volatile int v = 5;
        v += 0;
        v ^= 0;
        CHECK(v == 5, 97);
    }

    /* FP LHS assignment-expression result stays in ST0 */
    {
        double d = 1.5;
        float f = 1.5f;
        CHECK((d += 2.25) == 3.75 && d == 3.75, 74);
        CHECK((f *= 2.0f) == 3.0f && f == 3.0f, 75);
    }

    /* FP special values through assignment operators */
    {
        double d = INFINITY;
        d += 1.0;
        CHECK(isinf(d), 76);
        d = NAN;
        d *= 2.0;
        CHECK(isnan(d), 77);
        CHECK(FLT_EVAL_METHOD == 0, 78);
    }

    /* non-direct-local char/short canary */
    {
        unsigned char box[4] = { 0x5A, 0x5A, 0x5A, 0x5A };
        unsigned char *q = &box[1];
        char *cp = (char *)&box[2];
        *q = 10;
        CHECK(box[0] == 0x5A && box[1] == 10 && box[2] == 0x5A, 79);
        *cp += 1;
        CHECK(box[2] == 0x5B && box[3] == 0x5A, 99);
    }

    /* aggregate assignment expression */
    {
        struct S s1 = {1};
        struct S s2 = {2};
        struct S s3;
        CHECK((s3 = s1).x == 1, 100);
        CHECK(s3.x == 1, 101);
        CHECK((s2 = s3 = s1).x == 1 && s2.x == 1, 102);
    }

    /* pointer compound assignment: element stride, RHS side effect once */
    {
        int arr[8];
        int *p = &arr[1];
        int calls = 0;
        for (int i = 0; i < 8; i++) arr[i] = i * 10;
        p += 2;
        CHECK(p == &arr[3] && *p == 30, 103);
        p -= 1;
        CHECK(p == &arr[2] && *p == 20, 104);
        p += (calls++, 2);
        CHECK(p == &arr[4] && calls == 1, 105);
        {
            char *cp = (char *)arr;
            cp += 1;
            CHECK((void *)cp == (void *)((char *)arr + 1), 106);
        }
        {
            int n = 6;
            int vla[n];
            int (*vp)[n] = &vla;
            int *before = &vla[0];
            vp += 1;                    /* stride comes from the VLA size slot */
            CHECK((char *)vp - (char *)before == n * (int)sizeof(int), 107);
            vp -= 2;
            CHECK((char *)vp - (char *)before == -(n * (int)sizeof(int)), 108);
        }
    }

    return finish(ok, "ASSIGN:PASS\n", "ASSIGN:FAIL\n");
}
