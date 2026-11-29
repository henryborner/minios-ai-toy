/* M9a: ISO C23 native keywords (bool/true/false/alignas/alignof/
 * static_assert/thread_local), nullptr/nullptr_t, binary literals, digit
 * separators, u8 character/string literals and char8_t.  Executed inside
 * MiniOS so every value and type check is a runtime check.
 * 100% original MIT code.
 */
#include <stddef.h>
#include <uchar.h>
#include <string.h>
#include <minios.h>

static_assert(sizeof(bool) == 1);
static_assert(true == 1);
static_assert(false == 0);
static_assert(sizeof(nullptr) == 4);
static_assert(alignof(nullptr) == 4);
static_assert(sizeof(nullptr_t) == 4);
static_assert(nullptr == (void *)0);
static_assert(!nullptr);
static_assert(sizeof(char8_t) == 1);

alignas(16) static int galigned = 3;
thread_local int gtls = 4;
bool gtrue = true;
bool gfalse = false;

int *gip = nullptr;
void *gvp = nullptr;
nullptr_t gnp = nullptr;
void (*gfp)(void) = nullptr;
bool gbool = nullptr;

static int gbin = 0b1010;
static int gsep = 1'000'000;
static unsigned long long gb64 =
    0b1000000000000000000000000000000000000000000000000000000000000000ULL;
static char g8s[] = u8"hi";
static char8_t g8t[] = u8"hi";
static const unsigned char *gu8p = u8"hi";

#if 0b1010'0101 == 0xA5
static int gpp = 1;
#else
static int gpp = 0;
#endif

#if u8'A' == 65
static int gu8pp = 1;
#else
static int gu8pp = 0;
#endif

static int is_null(nullptr_t p)
{
    return p == nullptr;
}

static int takes_np(nullptr_t p)
{
    return p == (void *)0;
}

static int check_keywords(void)
{
    bool b = true;
    bool f = false;
    alignas(8) int a = 5;
    thread_local static int t = 6;
    int ok = 1;

    ok &= (b == 1 && f == 0);
    ok &= (sizeof(bool) == 1);
    ok &= (alignof(a) == 4);
    ok &= (((unsigned int)&a & 7u) == 0u);
    ok &= (t == 6);
    ok &= (_Generic(true, _Bool: 1, int: 2, default: 0) == 1);
    ok &= (_Generic(false, bool: 3, int: 2, default: 0) == 3);
    ok &= (gtrue && !gfalse);
    ok &= (galigned == 3 && gtls == 4);
    return ok;
}

static int check_nullptr(void)
{
    int marker = 1;
    int ok = 1;
    int *ip = nullptr;
    void *vp = nullptr;
    void (*fp)(void) = nullptr;
    bool b = nullptr;
    nullptr_t np = nullptr;
    int *p = &marker;

    ok &= (ip == nullptr && vp == nullptr && fp == nullptr);
    ok &= (!b && np == nullptr);
    ok &= (gip == nullptr && gvp == nullptr && gnp == nullptr);
    ok &= (gfp == nullptr && !gbool);
    ok &= (p != nullptr);
    ok &= (nullptr == nullptr);
    ok &= !(nullptr != nullptr);
    ok &= (nullptr == 0);
    ok &= (nullptr == (void *)0);
    ok &= (!nullptr);
    ok &= !(nullptr && 1);
    ok &= (nullptr || 1);
    ok &= ((int)nullptr == 0);
    ok &= ((bool)nullptr == false);
    ok &= ((void *)nullptr == (void *)0);
    ok &= (sizeof(nullptr) == 4 && alignof(nullptr) == 4);
    ok &= (_Generic(nullptr, nullptr_t: 1, void *: 2, int: 3,
                    default: 0) == 1);
    ok &= (_Generic(nullptr, void *: 2, int: 3, default: 0) == 0);
    ok &= (is_null(nullptr) == 1);
    ok &= (takes_np(nullptr) == 1);
    {
        int *q = p ? p : nullptr;
        int *r = p ? nullptr : p;
        nullptr_t n2 = p ? nullptr : nullptr;
        ok &= (q == p && r == nullptr && n2 == nullptr);
    }
    return ok;
}

static int check_literals(void)
{
    int ok = 1;

    ok &= (0b1010 == 10);
    ok &= (0B11110000 == 240);
    ok &= (0b1010'0101 == 0xA5);
    ok &= (0b11u == 3u);
    ok &= (0b1010ULL == 10ULL);
    ok &= (0B11111111 == 255);
    ok &= (1'000'000 == 1000000);
    ok &= (0xDEAD'BEEF == 3735928559u);
    ok &= (07'55 == 493);
    ok &= (gbin == 10 && gsep == 1000000 && gpp == 1);
    ok &= (gb64 == 0x8000000000000000ULL);
    ok &= (3.141'592 >= 3.141591 && 3.141'592 <= 3.141593);
    ok &= (1'000.5 == 1000.5);
    ok &= (0x1.8'0p+1'0 == 1536.0);
    return ok;
}

static int check_utf8(void)
{
    int ok = 1;
    char8_t c = u8'Z';

    ok &= (u8'Z' == 90);
    ok &= (sizeof(u8'Z') == 1);
    ok &= (_Generic(u8'Z', unsigned char: 1, char: 2, signed char: 3,
                    default: 0) == 1);
    ok &= (_Generic(u8'Z', char8_t: 1, default: 0) == 1);
    ok &= (_Generic(u8"hi", unsigned char *: 1, char *: 2,
                    default: 0) == 1);
    ok &= (_Generic(g8s, char *: 1, default: 0) == 1);
    ok &= (_Generic(g8t, unsigned char *: 1, default: 0) == 1);
    ok &= (c == 90);
    ok &= (gu8pp == 1);
    ok &= (sizeof(g8s) == 3 && sizeof(g8t) == 3);
    ok &= (g8s[0] == 'h' && g8s[1] == 'i' && g8s[2] == 0);
    ok &= (g8t[0] == u8'h' && g8t[1] == u8'i' && g8t[2] == 0);
    ok &= (g8t[0] == 'h' && g8t[1] == 'i');
    ok &= (gu8p[0] == 'h' && gu8p[1] == 'i' && gu8p[2] == 0);
    {
        char la[] = u8"hi";
        char8_t lb[] = u8"hi";
        unsigned char lc[] = u8"hi";

        ok &= (sizeof(la) == 3 && sizeof(lb) == 3 && sizeof(lc) == 3);
        ok &= (la[1] == 'i' && lb[1] == 'i' && lc[1] == 'i');
        ok &= (la[2] == 0 && lb[2] == 0 && lc[2] == 0);
    }
    return ok;
}

static int finish(int ok)
{
    const char *pass = "M9A:LEX:PASS\n";
    const char *fail = "M9A:LEX:FAIL\n";

    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

int main(void)
{
    int ok = 1;

    ok &= check_keywords();
    ok &= check_nullptr();
    ok &= check_literals();
    ok &= check_utf8();
    return finish(ok);
}
