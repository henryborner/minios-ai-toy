/* MiniCC M14a torture 01 - integer promotion, sign/zero extension,
 * bitwise and shift traps.  100% original clean-room MIT test code.
 */
#include <stdint.h>
#include <limits.h>
#include "tcommon.h"

#ifdef __MINICC__
/* MiniCC always targets ILP32 i386.  The run-time checks below stay portable
 * across ILP32/LLP64/LP64, so the exact ILP32 model is pinned here. */
static_assert(sizeof(long) == 4, "ILP32 long");
static_assert(sizeof(void *) == 4, "ILP32 pointers");
static_assert(sizeof('a') == sizeof(int), "C character constant is int");
static_assert(_Generic(2147483648, long long: 1, default: 0),
              "ILP32 2147483648 is long long");
static_assert(_Generic(0x80000000, unsigned int: 1, default: 0),
              "0x80000000 is unsigned int");
#endif

static t_u64 c101(void)
{
    unsigned char uc = 0x80;
    signed char sc = -3;
    short s = -5;
    unsigned short us = 0xFFF0;
    t_u64 h = 0;
    T_MIX(h, ~uc);
    T_MIX(h, -uc);
    T_MIX(h, +uc);
    T_MIX(h, uc * 3);
    T_MIX(h, sc / 2);
    T_MIX(h, ~sc);
    T_MIX(h, -s);
    T_MIX(h, us + 0x20);
    T_MIX(h, ~us);
    T_MIX(h, (unsigned char)~uc);
    return h;
}

static t_u64 c102(void)
{
    int neg = -1;
    unsigned int one_u = 1u;
    uint32_t umax = (uint32_t)-1;
    int32_t s32 = -5;
    uint32_t u32 = 0x80000000u;
    t_u64 h = 0;
    T_MIX(h, neg < one_u);
    T_MIX(h, neg > one_u);
    T_MIX(h, umax);
    T_MIX(h, (t_u64)(int64_t)s32);
    T_MIX(h, (t_u64)(int64_t)u32);
    T_MIX(h, s32 < u32);
    T_MIX(h, (int64_t)s32 < (int64_t)u32);
    T_MIX(h, (uint32_t)(s32 + u32));
    T_MIX(h, (t_u64)(uint32_t)s32);
    return h;
}

static t_u64 c103(void)
{
    int a = -17, b = 5;
    t_u64 h = 0;
    T_MIX(h, a / b);
    T_MIX(h, a % b);
    T_MIX(h, 17 / -5);
    T_MIX(h, 17 % -5);
    T_MIX(h, a / -b);
    T_MIX(h, a % -b);
    T_MIX(h, (-17) / (-5));
    T_MIX(h, (-17) % (-5));
    T_MIX(h, 3 / 5);
    T_MIX(h, -3 / 5);
    return h;
}

static t_u64 c104(void)
{
    long long la = -17, lb = 5;
    long long big = -1000000000000LL;
    t_u64 h = 0;
    T_MIX(h, la / lb);
    T_MIX(h, la % lb);
    T_MIX(h, 17LL / -5LL);
    T_MIX(h, 17LL % -5LL);
    T_MIX(h, big / 7);
    T_MIX(h, big % 7);
    T_MIX(h, (-9007199254740993LL) / 3);
    T_MIX(h, (-9007199254740993LL) % 3);
    return h;
}

static t_u64 c105(void)
{
    t_u64 h = 0;
    int i;
    for (i = 0; i < 32; i++) {
        T_MIX(h, (unsigned int)1u << i);
        T_MIX(h, 0x80000000u >> i);
        T_MIX(h, (unsigned int)-1 >> i);
        T_MIX(h, -1 >> i);
    }
    for (i = 0; i < 64; i++) {
        T_MIX(h, (t_u64)1 << i);
        T_MIX(h, 0x8000000000000000ULL >> i);
        T_MIX(h, (t_u64)-1LL >> i);
    }
    T_MIX(h, (long long)-1024 >> 3);
    return h;
}

static t_u64 c106(void)
{
    _Bool b;
    t_u64 h = 0;
    b = 2;
    T_MIX(h, b);
    b = 0x100;
    T_MIX(h, b);
    b = (_Bool)(1LL << 40);
    T_MIX(h, b);
    b = (_Bool)0.5;
    T_MIX(h, b);
    b = (_Bool)-0.0;
    T_MIX(h, b);
    b = (_Bool)0.0;
    T_MIX(h, b);
    b = 1;
    b++;
    T_MIX(h, b);
    b = 1;
    b += 2;
    T_MIX(h, b);
    b = 0;
    b--;
    T_MIX(h, b);
    b = (_Bool)3.25;
    T_MIX(h, b);
    return h;
}

static t_u64 c107(void)
{
    uint8_t c = 250;
    int8_t s = -120;
    uint16_t u = 1;
    uint8_t m = 200;
    int8_t d = -100;
    uint16_t q = 1000;
    uint8_t r = 0x0F;
    t_u64 h = 0;
    c += 10;
    T_MIX(h, c);
    s -= 20;
    T_MIX(h, s);
    u <<= 15;
    T_MIX(h, u);
    u >>= 15;
    T_MIX(h, u);
    m *= 3;
    T_MIX(h, m);
    d /= 3;
    T_MIX(h, d);
    q %= 7;
    T_MIX(h, q);
    r |= 0xF0;
    T_MIX(h, r);
    r ^= 0xFF;
    T_MIX(h, r);
    r &= 0x3C;
    T_MIX(h, r);
    return h;
}

static t_u64 c108(void)
{
    t_u64 h = 0;
    T_MIX(h, (unsigned char)-1 < 0);
    T_MIX(h, (signed char)-1 < 0);
    T_MIX(h, (unsigned short)0xFFFF < 0);
    T_MIX(h, (short)0x8000 < 0);
    T_MIX(h, (unsigned char)255 == 255);
    T_MIX(h, (signed char)200);
    T_MIX(h, (unsigned char)300);
    T_MIX(h, (short)0x12345);
    return h;
}

static t_u64 c109(void)
{
    unsigned int u = 0xFFFFFFFFu;
    unsigned short s = 0xFFFF;
    t_u64 w = 0xFFFFFFFFFFFFFFFFULL;
    t_u64 h = 0;
    u += 2;
    T_MIX(h, u);
    s += 2;
    T_MIX(h, s);
    w += 2;
    T_MIX(h, w);
    T_MIX(h, 0x80000000u + 0x80000000u);
    T_MIX(h, 0u - 1u);
    T_MIX(h, (unsigned short)(0u - 1u));
    return h;
}

static t_u64 c110(void)
{
    int c = 1;
    t_u64 h = 0;
    T_MIX(h, c ? -1 : 1u);
    T_MIX(h, !c ? -1 : 1u);
    T_MIX(h, c ? -1LL : 1u);
    T_MIX(h, !c ? -1LL : 0xFFFFFFFFu);
    T_MIX(h, c ? (unsigned char)200 : (signed char)-1);
    T_MIX(h, c ? (short)-1 : (unsigned short)1);
    T_MIX(h, c ? 1u : (unsigned long long)2);
    T_MIX(h, (c ? 1.0 : 2.0) == 1.0);
    return h;
}

static t_u64 c111(void)
{
    t_u64 h = 0;
    T_MIX(h, -1LL < 1u);
    T_MIX(h, -1LL < 1ULL);
    T_MIX(h, (unsigned long long)-1 / 3u);
    T_MIX(h, (unsigned long long)-1 % 1000u);
    T_MIX(h, (int)-1 == (unsigned)-1);
    T_MIX(h, (long long)-1 == (unsigned)-1);
    T_MIX(h, (unsigned)-1 == (unsigned long long)-1);
    return h;
}

static t_u64 c112(void)
{
    unsigned char x = 1;
    unsigned short y = 1;
    unsigned char z = 0x80;
    signed char n = -128;
    t_u64 h = 0;
    T_MIX(h, x << 9);
    T_MIX(h, y << 20);
    T_MIX(h, z >> 3);
    T_MIX(h, n >> 2);
    T_MIX(h, (unsigned char)(x << 9));
    T_MIX(h, (unsigned short)(y << 20));
    return h;
}

static t_u64 c113(void)
{
    t_u64 h = 0;
    T_MIX(h, -1 ^ 0xF0);
    T_MIX(h, -2 | 1);
    T_MIX(h, ~0u >> 31);
    T_MIX(h, ~0ULL >> 62);
    T_MIX(h, 0xF0F0F0F0u & 0x0FF00FF0u);
    T_MIX(h, 0xF0F0F0F0u | 0x0FF00FF0u);
    T_MIX(h, 0xF0F0F0F0u ^ 0xFFFFFFFFu);
    T_MIX(h, ~(unsigned char)0);
    return h;
}

static t_u64 c114(void)
{
    unsigned int a = 0x10000u;
    unsigned int b = 0xFFFFFFFFu;
    t_u64 c = 0x100000000ULL;
    t_u64 d = 0xFFFFFFFFFFFFFFFFULL;
    t_u64 h = 0;
    T_MIX(h, a * a);
    T_MIX(h, b * b);
    T_MIX(h, c * c);
    T_MIX(h, d * d);
    T_MIX(h, b * 3u);
    T_MIX(h, (unsigned long long)b * 3u);
    return h;
}

static t_u64 c115(void)
{
    t_u64 h = 0;
    T_MIX(h, sizeof(char));
    T_MIX(h, sizeof(short));
    T_MIX(h, sizeof(int));
    /* The width of long is ABI specific (4 on ILP32/LLP64, 8 on LP64); the
     * portable invariant is that it lies between int and long long.  The
     * exact MiniCC value is pinned by the static_assert above. */
    T_MIX(h, sizeof(long) >= sizeof(int) && sizeof(long) <= sizeof(long long));
    T_MIX(h, sizeof(long long));
    T_MIX(h, sizeof(float));
    T_MIX(h, sizeof(double));
    T_MIX(h, sizeof(1 + 1));
    T_MIX(h, sizeof('a'));
    T_MIX(h, sizeof((char)1));
    T_MIX(h, sizeof((short)1));
    T_MIX(h, sizeof(1u));
    T_MIX(h, sizeof(1ULL));
    T_MIX(h, sizeof(1.0f));
    T_MIX(h, sizeof((unsigned char)1 + (unsigned char)1));
    return h;
}

static t_u64 c116(void)
{
    t_u64 h = 0;
    T_MIX(h, _Generic(0x80000000, unsigned int:1, int:2, default:0));
    T_MIX(h, _Generic(0xFFFFFFFF, unsigned int:1, int:2, default:0));
    T_MIX(h, _Generic(1ULL, unsigned long long:1, default:0));
    /* The first of long / long long that can hold 2147483648 is ABI
     * dependent: long long on ILP32/LLP64, long on LP64.  Both associations
     * therefore yield the same portable result; the exact MiniCC answer is
     * pinned by the static_assert above. */
    T_MIX(h, _Generic(2147483648, long long:1, long:1, default:0));
    T_MIX(h, _Generic(1L, long:1, default:0));
    T_MIX(h, _Generic('a', int:1, char:2, default:0));
    return h;
}

static t_u64 c117(void)
{
    t_u64 h = 0;
    T_MIX(h, -(unsigned)1);
    T_MIX(h, -(unsigned long long)1);
    T_MIX(h, -(unsigned short)1);
    T_MIX(h, -(unsigned char)1);
    T_MIX(h, -0u);
    T_MIX(h, -0ULL);
    return h;
}

static t_u64 c118(void)
{
    unsigned char c = 255;
    signed char s = 127;
    uint16_t w = 0;
    int8_t q = -128;
    t_u64 h = 0;
    c++;
    T_MIX(h, c);
    c--;
    T_MIX(h, c);
    s++;
    T_MIX(h, s);
    s--;
    T_MIX(h, s);
    w--;
    T_MIX(h, w);
    q--;
    T_MIX(h, q);
    return h;
}

static t_u64 c119(void)
{
    t_u64 h = 0;
    T_MIX(h, (signed char)-8 >> 1);
    T_MIX(h, (short)-1 >> 15);
    T_MIX(h, ((unsigned int)(signed char)-1) << 24);
    T_MIX(h, (unsigned)(unsigned char)0x80 << 24);
    T_MIX(h, (signed char)0x40 << 1);
    return h;
}

static t_u64 c120(void)
{
    t_u64 h = 0;
    T_MIX(h, (unsigned char)200 % 7);
    T_MIX(h, (uint16_t)65535 % 10);
    T_MIX(h, (-7LL) % 3LL);
    T_MIX(h, 7LL % -3LL);
    T_MIX(h, (uint8_t)250 / 7);
    T_MIX(h, (int8_t)-100 % 3);
    T_MIX(h, (uint16_t)60000 / 7u);
    return h;
}

int main(void)
{
    T_CASE(101, c101());
    T_CASE(102, c102());
    T_CASE(103, c103());
    T_CASE(104, c104());
    T_CASE(105, c105());
    T_CASE(106, c106());
    T_CASE(107, c107());
    T_CASE(108, c108());
    T_CASE(109, c109());
    T_CASE(110, c110());
    T_CASE(111, c111());
    T_CASE(112, c112());
    T_CASE(113, c113());
    T_CASE(114, c114());
    T_CASE(115, c115());
    T_CASE(116, c116());
    T_CASE(117, c117());
    T_CASE(118, c118());
    T_CASE(119, c119());
    T_CASE(120, c120());
    t_done(1);
    return 0;
}
