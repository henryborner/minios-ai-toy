/* MiniCC M10a runtime test: ISO C23 typeof / typeof_unqual, auto type
 * inference and fixed-underlying-type enums.  Emits M10A:TYPE:PASS on COM1.
 *
 * 100% original MIT code. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <minios.h>

struct S {
    int a;
    int b;
};

static auto g_auto = 42;
auto g_auto_d = 2.5;

enum U8 : uint8_t { U8_MAX = 255, U8_ONE = 1 };
enum I8 : int8_t { I8_MIN = -128, I8_MAX = 127 };
enum U16 : uint16_t { U16_MAX = 65535 };
enum I16 : int16_t { I16_MIN = -32768, I16_MAX = 32767 };
enum EB : bool { EB_FALSE = 0, EB_TRUE = 1 };
enum I64 : int64_t { I64_BIG = 1LL << 50, I64_NEG = -100000000000LL };
enum U64 : uint64_t { U64_BIG = 1ULL << 50,
                      U64_HIGH = 0x8000000000000000ULL };
enum Fwd : uint8_t;
enum Fwd { FWD_A = 7, FWD_B = 8 };

struct Packed {
    uint8_t a;
    enum U8 u8;
    uint16_t b;
    enum I16 i16;
    enum I64 i64;
};

typedef typeof(nullptr) my_np;

static int finish(int ok, const char *pass, const char *fail)
{
    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

static int fact(int n)
{
    return n < 2 ? 1 : n * fact(n - 1);
}

static struct S make_s(int a, int b)
{
    struct S s;
    s.a = a;
    s.b = b;
    return s;
}

static enum U8 u8_inc(enum U8 v)
{
    return (enum U8)(v + 1);
}

static enum I8 i8_neg(enum I8 v)
{
    return v;
}

static enum U16 u16_pick(enum U16 v)
{
    return v;
}

static enum I16 i16_pick(enum I16 v)
{
    return v;
}

static enum EB eb_flip(enum EB v)
{
    return v == EB_TRUE ? EB_FALSE : EB_TRUE;
}

static enum I64 i64_add(enum I64 a, enum I64 b)
{
    return a + b;
}

static enum U64 u64_add(enum U64 a, enum U64 b)
{
    return a + b;
}

int main(void)
{
    int ok = 1;
    const int cx = 9;
    int cy = 10;

    /* ---- typeof / typeof_unqual ---- */
    {
        int k = 0;
        typeof(k++) tx = 7;
        int arr[5] = { 1, 2, 3, 4, 5 };
        typeof(arr) arr2;
        const int * const pci = &cx;
        typeof_unqual(pci) pci2 = &cx;
        typeof(cx) same_const = 11;
        typeof_unqual(cx) mut = 12;
        typeof(int) *ip = &mut;
        typeof(typeof(mut) **) ipp = &ip;
        int gsel = _Generic((typeof(1))0, int: 10, default: 0);
        int gsel2 = _Generic((typeof_unqual(cx))0, int: 20, default: 0);
        my_np np = nullptr;

        arr2[0] = 11;
        arr2[4] = 15;

        ok &= (k == 0);                 /* typeof(k++) has no side effect */
        ok &= (tx == 7);
        ok &= (sizeof(typeof(arr)) == 20);
        ok &= (sizeof(typeof(int[5])) == 20);
        ok &= (sizeof(typeof_unqual(arr)) == 20); /* arrays never decay */
        ok &= (arr2[0] == 11 && arr2[4] == 15);
        ok &= (*pci == 9);
        pci2 = &cy;                     /* outer const really was stripped */
        ok &= (*pci2 == 10);
        ok &= (same_const == 11 && mut == 12);
        mut = 13;
        ok &= (*ip == 13);
        ok &= (**ipp == 13);
        ok &= (gsel == 10 && gsel2 == 20);
        ok &= (np == nullptr);
        ok &= (sizeof(typeof(np)) == sizeof(nullptr_t));
    }

    /* ---- C23 auto inference ---- */
    {
        int n = 3;
        int arr[4] = { 4, 5, 6, 7 };
        auto a = n + 1;
        auto b = 5LL;
        auto c = 2.5;
        auto d = (bool)1;
        auto np = nullptr;
        auto ap = arr;
        auto fp = fact;
        auto sv = make_s(3, 4);
        auto sv2 = (struct S){ 5, 6 };
        const auto ca = 5;
        auto br = { 42 };
        auto str = "abc";
        auto total = 0;
        int i;

        for (auto j = 0; j < 3; j++)
            total += j;

        ok &= (a == 4);
        ok &= (b == 5LL);
        ok &= (c > 2.49 && c < 2.51);
        ok &= (d == 1);
        ok &= (np == nullptr);
        ok &= (ap[2] == 6);
        ok &= (fp(5) == 120);
        ok &= (sv.a == 3 && sv.b == 4);
        ok &= (sv2.a == 5 && sv2.b == 6);
        ok &= (ca == 5);
        ok &= (br == 42);
        ok &= (str[0] == 'a' && str[2] == 'c');
        ok &= (total == 3);
        for (i = 0; i < 2; i++)
            total += i;
        ok &= (g_auto == 42);
        ok &= (g_auto_d > 2.49 && g_auto_d < 2.51);
    }

    /* ---- fixed underlying type enums ---- */
    {
        enum U8 u8 = U8_MAX;
        enum I8 i8 = I8_MIN;
        enum U16 u16 = U16_MAX;
        enum I16 i16 = I16_MIN;
        enum EB eb = (enum EB)5;        /* bool underlying normalizes to 1 */
        enum I64 i64 = I64_NEG;
        enum U64 u64 = U64_HIGH;
        enum Fwd fwd = FWD_A;
        enum U8 u8arr[3];
        struct Packed p;
        struct Packed parr[2];
        enum I64 sum;
        uint64_t usum;

        u8arr[0] = U8_ONE;
        u8arr[1] = U8_MAX;
        u8arr[2] = (enum U8)7;

        p.a = 1;
        p.u8 = U8_MAX;
        p.b = 2;
        p.i16 = I16_MIN;
        p.i64 = I64_BIG;

        parr[0] = p;
        parr[1].a = 9;
        parr[1].u8 = U8_ONE;
        parr[1].b = 10;
        parr[1].i16 = I16_MAX;
        parr[1].i64 = I64_NEG;

        ok &= (sizeof(enum U8) == 1 && sizeof(enum I8) == 1);
        ok &= (sizeof(enum U16) == 2 && sizeof(enum I16) == 2);
        ok &= (sizeof(enum EB) == 1);
        ok &= (sizeof(enum I64) == 8 && sizeof(enum U64) == 8);
        ok &= (alignof(enum U16) == 2 && alignof(enum I64) == 4);
        ok &= (sizeof(struct Packed) == 16);
        ok &= (offsetof(struct Packed, a) == 0);
        ok &= (offsetof(struct Packed, u8) == 1);
        ok &= (offsetof(struct Packed, b) == 2);
        ok &= (offsetof(struct Packed, i16) == 4);
        ok &= (offsetof(struct Packed, i64) == 8);

        ok &= (u8 == 255);
        ok &= ((int)u8 > 0);            /* zero-extended unsigned byte */
        ok &= (i8 == -128);
        ok &= (i8 < 0);                 /* sign-extended signed byte */
        ok &= (u16 == 65535);
        ok &= (i16 == -32768 && i16 < 0);
        ok &= (eb == EB_TRUE);          /* (enum EB)5 -> 1 */
        ok &= (i64 < 0);
        ok &= (i64 == -100000000000LL);
        ok &= (u64 > 0);                /* high bit is an unsigned value */
        ok &= ((uint64_t)u64 == 0x8000000000000000ULL);
        ok &= (fwd == 7);

        ok &= (u8arr[0] == 1 && u8arr[1] == 255 && u8arr[2] == 7);
        ok &= (p.a == 1 && p.u8 == 255 && p.b == 2);
        ok &= (p.i16 == -32768 && p.i64 == I64_BIG);
        ok &= (parr[1].a == 9 && parr[1].u8 == 1 && parr[1].b == 10);
        ok &= (parr[1].i16 == 32767 && parr[1].i64 == I64_NEG);

        ok &= (u8_inc(U8_ONE) == 2);
        ok &= (u8_inc(U8_MAX) == 0);    /* 1-byte truncation */
        ok &= (i8_neg(I8_MIN) == -128);
        ok &= (u16_pick(U16_MAX) == 65535);
        ok &= (i16_pick(I16_MIN) == -32768);
        ok &= (eb_flip(EB_TRUE) == EB_FALSE);
        ok &= (eb_flip(EB_FALSE) == EB_TRUE);

        sum = i64_add(I64_BIG, I64_NEG);
        ok &= (sum == (1LL << 50) - 100000000000LL);
        usum = (uint64_t)u64_add(U64_BIG, U64_BIG);
        ok &= (usum == (1ULL << 51));

        switch (u8) {
        case U8_MAX:
            ok &= 1;
            break;
        case U8_ONE:
            ok &= 0;
            break;
        default:
            ok &= 0;
            break;
        }
        switch (i8) {
        case I8_MIN:
            ok &= 1;
            break;
        default:
            ok &= 0;
            break;
        }
        switch (i16) {
        case I16_MIN:
            ok &= 1;
            break;
        default:
            ok &= 0;
            break;
        }
    }

    return finish(ok, "M10A:TYPE:PASS\n", "M10A:TYPE:FAIL\n");
}
