/* MiniCC M10d runtime test - ISO C23 unreachable(), <stdckdint.h> and
 * the complete <stdbit.h>.
 *
 * Compiled and executed inside MiniOS by c/tests/minicc_test.py.
 * 100% original MIT test code.
 */
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdckdint.h>
#include <stdbit.h>
#include <stdint.h>
#include <string.h>
#include <minios.h>

static int ok = 1;

static void ck(int cond)
{
    if (!cond)
        ok = 0;
}

#define CHECK(c) ck(!!(c))

/* ------------------------------------------------------------------ */
/* unreachable() in dead arms                                          */
/* ------------------------------------------------------------------ */

static int dead_arm(int v)
{
    switch (v) {
    case 1:
        return 11;
    default:
        unreachable();
    }
    return 0;
}

static int dead_else(int v)
{
    if (v == 3)
        return 33;
    else if (0)
        unreachable();
    return 99;
}

/* ------------------------------------------------------------------ */
/* <stdckdint.h>                                                       */
/* ------------------------------------------------------------------ */

static void test_ckd(void)
{
    signed char i8;
    unsigned char u8;
    short i16;
    unsigned short u16;
    int i32;
    unsigned int u32;
    long long i64;
    unsigned long long u64;
    bool ov;
    int r;

    CHECK(__STDC_VERSION_STDCKDINT_H__ == 202311L);
    CHECK(sizeof(ckd_add(&r, 1, 2)) == sizeof(bool));

    /* ---- the reference edge cases ---- */
    u8 = 0;
    ov = ckd_add(&u8, -5, 10);
    CHECK(!ov && u8 == 5);
    ov = ckd_add(&u8, -5, 2);
    CHECK(ov && u8 == 253);
    ov = ckd_add(&i8, 100, 100);
    CHECK(ov && i8 == -56);
    ov = ckd_sub(&u32, 0u, 1u);
    CHECK(ov && u32 == 0xFFFFFFFFu);
    ov = ckd_sub(&i32, -2147483648, 1);
    CHECK(ov && i32 == 2147483647);
    ov = ckd_mul(&i32, -2147483648, -1);
    CHECK(ov && i32 == (-2147483647 - 1));
    ov = ckd_mul(&i64, INT64_MIN, -1);
    CHECK(ov && i64 == INT64_MIN);
    ov = ckd_mul(&u64, 0x100000000ULL, 0x100000000ULL);
    CHECK(ov && u64 == 0);
    ov = ckd_add(&u64, 0xFFFFFFFFFFFFFFFFULL, 1ULL);
    CHECK(ov && u64 == 0);
    ov = ckd_mul(&u64, 0xFFFFFFFFFFFFFFFFULL, 0);
    CHECK(!ov && u64 == 0);

    /* -1 * 2^63 == -2^63 == INT64_MIN: exactly representable, no overflow */
    ov = ckd_mul(&i64, -1, 0x8000000000000000ULL);
    CHECK(!ov && i64 == INT64_MIN);

    /* ---- 8-bit boundaries ---- */
    ov = ckd_add(&i8, 127, 1);
    CHECK(ov && i8 == -128);
    ov = ckd_add(&i8, -128, -1);
    CHECK(ov && i8 == 127);
    ov = ckd_sub(&u8, 0, 1);
    CHECK(ov && u8 == 255);
    ov = ckd_add(&u8, 200, 100);
    CHECK(ov && u8 == 44);
    ov = ckd_add(&i8, -100, -100);
    CHECK(ov && i8 == 56);
    ov = ckd_mul(&u8, 16, 16);
    CHECK(ov && u8 == 0);
    ov = ckd_mul(&u8, 15, 17);
    CHECK(!ov && u8 == 255);
    ov = ckd_mul(&u8, 200, 2);
    CHECK(ov && u8 == 144);
    ov = ckd_mul(&i8, -16, 8);
    CHECK(!ov && i8 == -128);
    ov = ckd_mul(&i8, -16, 9);
    CHECK(ov && i8 == 112);

    /* ---- 16-bit boundaries ---- */
    ov = ckd_add(&i16, 32767, 1);
    CHECK(ov && i16 == -32768);
    ov = ckd_add(&i16, -32768, -1);
    CHECK(ov && i16 == 32767);
    ov = ckd_add(&u16, 65535u, 1);
    CHECK(ov && u16 == 0);
    ov = ckd_sub(&u16, 0, 1);
    CHECK(ov && u16 == 65535);
    ov = ckd_mul(&u16, 300, 300);
    CHECK(ov && u16 == 24464);
    ov = ckd_mul(&i16, -200, -200);
    CHECK(ov && i16 == -25536);
    ov = ckd_mul(&i16, 181, 181);
    CHECK(!ov && i16 == 32761);
    ov = ckd_mul(&i16, 182, 181);
    CHECK(ov && i16 == -32594);

    /* ---- 32-bit boundaries ---- */
    ov = ckd_add(&i32, 2147483646, 1);
    CHECK(!ov && i32 == 2147483647);
    ov = ckd_add(&i32, 2147483647, 1);
    CHECK(ov && i32 == (-2147483647 - 1));
    ov = ckd_add(&i32, -2147483647, -1);
    CHECK(!ov && i32 == (-2147483647 - 1));
    ov = ckd_add(&u32, 4294967294u, 1u);
    CHECK(!ov && u32 == 4294967295u);
    ov = ckd_add(&u32, 4294967295u, 1u);
    CHECK(ov && u32 == 0);
    ov = ckd_mul(&u32, 65535u, 65535u);
    CHECK(!ov && u32 == 0xFFFE0001u);
    ov = ckd_mul(&u32, 65536u, 65536u);
    CHECK(ov && u32 == 0);
    ov = ckd_mul(&i32, 46341, 46341);
    CHECK(ov && i32 == -2147479015);
    ov = ckd_sub(&i32, 0, 2147483647);
    CHECK(!ov && i32 == -2147483647);
    ov = ckd_sub(&i32, 0, (-2147483647 - 1));
    CHECK(ov && i32 == (-2147483647 - 1));

    /* ---- 64-bit boundaries ---- */
    ov = ckd_add(&i64, 0x7FFFFFFFFFFFFFFFLL, 1LL);
    CHECK(ov && i64 == INT64_MIN);
    ov = ckd_add(&i64, INT64_MIN, -1);
    CHECK(ov && i64 == INT64_MAX);
    ov = ckd_sub(&i64, INT64_MIN, 1);
    CHECK(ov && i64 == INT64_MAX);
    ov = ckd_sub(&u64, 0, 1u);
    CHECK(ov && u64 == 0xFFFFFFFFFFFFFFFFULL);
    ov = ckd_add(&u64, 0xFFFFFFFFFFFFFFFEULL, 1ULL);
    CHECK(!ov && u64 == 0xFFFFFFFFFFFFFFFFULL);
    ov = ckd_mul(&i64, 0x100000000LL, 0x100000000LL);
    CHECK(ov && i64 == 0);
    ov = ckd_mul(&i64, 0x4000000000000000LL, 2);
    CHECK(ov && i64 == INT64_MIN);
    ov = ckd_mul(&u64, 0xFFFFFFFFFFFFFFFFULL, 1ULL);
    CHECK(!ov && u64 == 0xFFFFFFFFFFFFFFFFULL);
    ov = ckd_mul(&u64, 0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL);
    CHECK(ov && u64 == 1);

    /* ---- mixed signedness: no usual arithmetic conversions ---- */
    ov = ckd_add(&i32, -1, 1u);
    CHECK(!ov && i32 == 0);
    ov = ckd_add(&u32, -1, 0u);
    CHECK(ov && u32 == 0xFFFFFFFFu);
    ov = ckd_mul(&u32, -1, -1);
    CHECK(!ov && u32 == 1);
    ov = ckd_mul(&u32, -1, 2u);
    CHECK(ov && u32 == 0xFFFFFFFEu);
    ov = ckd_add(&i64, -1, 0xFFFFFFFFFFFFFFFFULL);
    CHECK(ov && i64 == -2);
    ov = ckd_add(&u64, 0xFFFFFFFFFFFFFFFFULL, -1);
    CHECK(!ov && u64 == 0xFFFFFFFFFFFFFFFEULL);
    ov = ckd_sub(&i64, 5, 0xFFFFFFFFFFFFFFFFULL);
    CHECK(ov && i64 == 6);
    ov = ckd_sub(&u64, 0, 0x8000000000000000ULL);
    CHECK(ov && u64 == 0x8000000000000000ULL);
    ov = ckd_mul(&i64, -3, 0x4000000000000000LL);
    CHECK(ov && i64 == 0x4000000000000000LL);
    ov = ckd_mul(&i64, -1, 0x4000000000000000ULL);
    CHECK(!ov && i64 == (-0x4000000000000000LL));

    /* ---- mixed widths and aliasing ---- */
    {
        unsigned char a8 = 200;
        unsigned char b8 = 100;
        signed char s8 = -100;
        unsigned short w16 = 60000;

        ov = ckd_add(&i32, a8, b8);
        CHECK(!ov && i32 == 300);
        ov = ckd_add(&i32, s8, s8);
        CHECK(!ov && i32 == -200);
        ov = ckd_add(&i32, w16, w16);
        CHECK(!ov && i32 == 120000);
        ov = ckd_sub(&i32, a8, w16);
        CHECK(!ov && i32 == (200 - 60000));
    }
    r = 5;
    ov = ckd_add(&r, r, 7);
    CHECK(!ov && r == 12);
    i64 = 3;
    ov = ckd_mul(&i64, i64, i64);
    CHECK(!ov && i64 == 9);
}

/* ------------------------------------------------------------------ */
/* <stdbit.h>                                                          */
/* ------------------------------------------------------------------ */

#define T5(fam, e8, e16, e32, e32l, e64) \
    do { \
        CHECK((unsigned int)fam(uc) == (unsigned int)(e8)); \
        CHECK((unsigned int)fam(us) == (unsigned int)(e16)); \
        CHECK((unsigned int)fam(ui) == (unsigned int)(e32)); \
        CHECK((unsigned int)fam(ul) == (unsigned int)(e32l)); \
        CHECK((unsigned int)fam(ull) == (unsigned int)(e64)); \
    } while (0)

#define T5LL(fam, e8, e16, e32, e32l, e64) \
    do { \
        CHECK((unsigned long long)fam(uc) == (unsigned long long)(e8)); \
        CHECK((unsigned long long)fam(us) == (unsigned long long)(e16)); \
        CHECK((unsigned long long)fam(ui) == (unsigned long long)(e32)); \
        CHECK((unsigned long long)fam(ul) == (unsigned long long)(e32l)); \
        CHECK((unsigned long long)fam(ull) == (unsigned long long)(e64)); \
    } while (0)

#define T5B(fam, e8, e16, e32, e32l, e64) \
    do { \
        CHECK((int)fam(uc) == (int)(e8)); \
        CHECK((int)fam(us) == (int)(e16)); \
        CHECK((int)fam(ui) == (int)(e32)); \
        CHECK((int)fam(ul) == (int)(e32l)); \
        CHECK((int)fam(ull) == (int)(e64)); \
    } while (0)

static unsigned int g_calls;

static unsigned char next_uc(void)
{
    g_calls++;
    return (unsigned char)0x0F;
}

static unsigned long long next_ull(void)
{
    g_calls++;
    return 0x0FULL;
}

static void test_stdbit(void)
{
    unsigned char uc;
    unsigned short us;
    unsigned int ui;
    unsigned long ul;
    unsigned long long ull;

    CHECK(__STDC_VERSION_STDBIT_H__ == 202311L);
    CHECK(__STDC_ENDIAN_LITTLE__ == 1234);
    CHECK(__STDC_ENDIAN_BIG__ == 4321);
    CHECK(__STDC_ENDIAN_NATIVE__ == __STDC_ENDIAN_LITTLE__);

    /* bit_floor / bit_ceil keep the argument type */
    uc = 5;
    us = 5;
    ui = 5;
    ul = 5;
    ull = 5;
    CHECK(sizeof(stdc_bit_floor(uc)) == 1);
    CHECK(sizeof(stdc_bit_floor(us)) == 2);
    CHECK(sizeof(stdc_bit_floor(ui)) == 4);
    CHECK(sizeof(stdc_bit_floor(ul)) == 4);
    CHECK(sizeof(stdc_bit_floor(ull)) == 8);
    CHECK(sizeof(stdc_bit_ceil(uc)) == 1);
    CHECK(sizeof(stdc_bit_ceil(us)) == 2);
    CHECK(sizeof(stdc_bit_ceil(ui)) == 4);
    CHECK(sizeof(stdc_bit_ceil(ul)) == 4);
    CHECK(sizeof(stdc_bit_ceil(ull)) == 8);
    CHECK(sizeof(stdc_has_single_bit(uc)) == sizeof(bool));
    CHECK(sizeof(stdc_leading_zeros(uc)) == sizeof(unsigned int));

    /* ---- pattern: all zero ---- */
    uc = 0;
    us = 0;
    ui = 0;
    ul = 0;
    ull = 0;
    T5(stdc_leading_zeros, 8, 16, 32, 32, 64);
    T5(stdc_leading_ones, 0, 0, 0, 0, 0);
    T5(stdc_trailing_zeros, 8, 16, 32, 32, 64);
    T5(stdc_trailing_ones, 0, 0, 0, 0, 0);
    T5(stdc_first_leading_zero, 1, 1, 1, 1, 1);
    T5(stdc_first_leading_one, 0, 0, 0, 0, 0);
    T5(stdc_first_trailing_zero, 1, 1, 1, 1, 1);
    T5(stdc_first_trailing_one, 0, 0, 0, 0, 0);
    T5(stdc_count_zeros, 8, 16, 32, 32, 64);
    T5(stdc_count_ones, 0, 0, 0, 0, 0);
    T5B(stdc_has_single_bit, 0, 0, 0, 0, 0);
    T5(stdc_bit_width, 0, 0, 0, 0, 0);
    T5LL(stdc_bit_floor, 0, 0, 0, 0, 0);
    T5LL(stdc_bit_ceil, 1, 1, 1, 1, 1);

    /* ---- pattern: all ones ---- */
    uc = (unsigned char)~0u;
    us = (unsigned short)~0u;
    ui = ~0u;
    ul = (unsigned long)~0u;
    ull = ~0ULL;
    T5(stdc_leading_zeros, 0, 0, 0, 0, 0);
    T5(stdc_leading_ones, 8, 16, 32, 32, 64);
    T5(stdc_trailing_zeros, 0, 0, 0, 0, 0);
    T5(stdc_trailing_ones, 8, 16, 32, 32, 64);
    T5(stdc_first_leading_zero, 0, 0, 0, 0, 0);
    T5(stdc_first_leading_one, 1, 1, 1, 1, 1);
    T5(stdc_first_trailing_zero, 0, 0, 0, 0, 0);
    T5(stdc_first_trailing_one, 1, 1, 1, 1, 1);
    T5(stdc_count_zeros, 0, 0, 0, 0, 0);
    T5(stdc_count_ones, 8, 16, 32, 32, 64);
    T5B(stdc_has_single_bit, 0, 0, 0, 0, 0);
    T5(stdc_bit_width, 8, 16, 32, 32, 64);
    T5LL(stdc_bit_floor, 0x80ULL, 0x8000ULL, 0x80000000ULL,
         0x80000000ULL, 0x8000000000000000ULL);

    /* ---- pattern: one (LSB set) ---- */
    uc = 1;
    us = 1;
    ui = 1;
    ul = 1;
    ull = 1;
    T5(stdc_leading_zeros, 7, 15, 31, 31, 63);
    T5(stdc_leading_ones, 0, 0, 0, 0, 0);
    T5(stdc_trailing_zeros, 0, 0, 0, 0, 0);
    T5(stdc_trailing_ones, 1, 1, 1, 1, 1);
    T5(stdc_first_leading_zero, 1, 1, 1, 1, 1);
    T5(stdc_first_leading_one, 8, 16, 32, 32, 64);
    T5(stdc_first_trailing_zero, 2, 2, 2, 2, 2);
    T5(stdc_first_trailing_one, 1, 1, 1, 1, 1);
    T5(stdc_count_zeros, 7, 15, 31, 31, 63);
    T5(stdc_count_ones, 1, 1, 1, 1, 1);
    T5B(stdc_has_single_bit, 1, 1, 1, 1, 1);
    T5(stdc_bit_width, 1, 1, 1, 1, 1);
    T5LL(stdc_bit_floor, 1, 1, 1, 1, 1);
    T5LL(stdc_bit_ceil, 1, 1, 1, 1, 1);

    /* ---- pattern: MSB set ---- */
    uc = 0x80;
    us = 0x8000;
    ui = 0x80000000u;
    ul = 0x80000000ul;
    ull = 0x8000000000000000ULL;
    T5(stdc_leading_zeros, 0, 0, 0, 0, 0);
    T5(stdc_leading_ones, 1, 1, 1, 1, 1);
    T5(stdc_trailing_zeros, 7, 15, 31, 31, 63);
    T5(stdc_trailing_ones, 0, 0, 0, 0, 0);
    T5(stdc_first_leading_zero, 2, 2, 2, 2, 2);
    T5(stdc_first_leading_one, 1, 1, 1, 1, 1);
    T5(stdc_first_trailing_zero, 1, 1, 1, 1, 1);
    T5(stdc_first_trailing_one, 8, 16, 32, 32, 64);
    T5(stdc_count_zeros, 7, 15, 31, 31, 63);
    T5(stdc_count_ones, 1, 1, 1, 1, 1);
    T5B(stdc_has_single_bit, 1, 1, 1, 1, 1);
    T5(stdc_bit_width, 8, 16, 32, 32, 64);
    T5LL(stdc_bit_floor, 0x80ULL, 0x8000ULL, 0x80000000ULL,
         0x80000000ULL, 0x8000000000000000ULL);
    T5LL(stdc_bit_ceil, 0x80ULL, 0x8000ULL, 0x80000000ULL,
         0x80000000ULL, 0x8000000000000000ULL);

    /* ---- pattern: alternating 0x55... ---- */
    uc = 0x55;
    us = 0x5555;
    ui = 0x55555555u;
    ul = 0x55555555ul;
    ull = 0x5555555555555555ULL;
    T5(stdc_leading_zeros, 1, 1, 1, 1, 1);
    T5(stdc_leading_ones, 0, 0, 0, 0, 0);
    T5(stdc_trailing_zeros, 0, 0, 0, 0, 0);
    T5(stdc_trailing_ones, 1, 1, 1, 1, 1);
    T5(stdc_first_leading_zero, 1, 1, 1, 1, 1);
    T5(stdc_first_leading_one, 2, 2, 2, 2, 2);
    T5(stdc_first_trailing_zero, 2, 2, 2, 2, 2);
    T5(stdc_first_trailing_one, 1, 1, 1, 1, 1);
    T5(stdc_count_zeros, 4, 8, 16, 16, 32);
    T5(stdc_count_ones, 4, 8, 16, 16, 32);
    T5B(stdc_has_single_bit, 0, 0, 0, 0, 0);
    T5(stdc_bit_width, 7, 15, 31, 31, 63);
    T5LL(stdc_bit_floor, 0x40ULL, 0x4000ULL, 0x40000000ULL,
         0x40000000ULL, 0x4000000000000000ULL);
    T5LL(stdc_bit_ceil, 0x80ULL, 0x8000ULL, 0x80000000ULL,
         0x80000000ULL, 0x8000000000000000ULL);

    /* ---- bit_ceil corner values ---- */
    CHECK(stdc_bit_ceil((unsigned int)0) == 1u);
    CHECK(stdc_bit_ceil((unsigned int)1) == 1u);
    CHECK(stdc_bit_ceil((unsigned int)2) == 2u);
    CHECK(stdc_bit_ceil((unsigned int)3) == 4u);
    CHECK(stdc_bit_ceil((unsigned int)5) == 8u);
    CHECK(stdc_bit_ceil((unsigned int)0x40000000u) == 0x40000000u);
    CHECK(stdc_bit_floor((unsigned int)1) == 1u);
    CHECK(stdc_bit_floor((unsigned int)3) == 2u);
    CHECK(stdc_bit_floor((unsigned int)0xFFFFFFFFu) == 0x80000000u);

    /* ---- the macro argument is evaluated exactly once ---- */
    g_calls = 0;
    CHECK(stdc_leading_zeros(next_uc()) == 4);
    CHECK(g_calls == 1);
    g_calls = 0;
    CHECK((unsigned long long)stdc_bit_ceil(next_ull()) == 16ULL);
    CHECK(g_calls == 1);
    g_calls = 0;
    CHECK(stdc_has_single_bit(next_uc()) == 0);
    CHECK(g_calls == 1);
}

int main(void)
{
    CHECK(dead_arm(1) == 11);
    CHECK(dead_else(3) == 33);
    CHECK(dead_else(4) == 99);

    test_ckd();
    test_stdbit();

    if (ok)
        minios_serial_write("M10D:UTIL:PASS\n", 15);
    else
        minios_serial_write("M10D:UTIL:FAIL\n", 15);
    return ok ? 0 : 1;
}
