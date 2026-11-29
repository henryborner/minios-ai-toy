/* M8c: C11 UTF-8 / UTF-16 / UTF-32 / wide string and character literals,
 * universal character names, adjacent literal concatenation, <stddef.h>
 * wchar_t and <uchar.h> char16_t/char32_t.  Executed inside MiniOS, so every
 * size, byte value, code unit and pointer alignment is checked at run time.
 * 100% original MIT code.
 */
#include <stddef.h>
#include <uchar.h>
#include <string.h>
#include <minios.h>

_Static_assert(sizeof(char16_t) == 2, "char16_t is 2 bytes");
_Static_assert(sizeof(char32_t) == 4, "char32_t is 4 bytes");
_Static_assert(sizeof(wchar_t) == 4, "wchar_t is 4 bytes");
_Static_assert(sizeof(u8"hi\u00E9") == 5, "u8 literal size");
_Static_assert(sizeof(u"A\u4E2D\U0001F600") == 10, "u literal size");
_Static_assert(sizeof(U"A\u4E2D\U0001F600") == 16, "U literal size");
_Static_assert(sizeof(L"OK\u03A9") == 16, "L literal size");

/* ------------------------------------------------------------------ */
/* Global initializers                                                 */
/* ------------------------------------------------------------------ */

static const char g8[] = u8"hi\u00E9";
static const char16_t g16[] = u"A\u4E2D\U0001F600";
static const char32_t g32[] = U"A\u4E2D\U0001F600";
static const wchar_t gw[] = L"OK\u03A9";

/* Unsized and sized arrays (sized ones must be zero padded). */
static const char16_t gp16[6] = u"hi";
static const char16_t gx16[3] = u"hi";
static const char32_t gp32[5] = U"hi";
static const wchar_t gpw[5] = L"hi";
static const char gp8[6] = u8"hi";

/* Inside an aggregate. */
struct WS {
    char16_t a[6];
    wchar_t b[4];
};

static const struct WS gws = { u"hi", L"OK" };

/* Adjacent string literal concatenation (C11 6.4.5p5). */
static const char gcat8[] = "hi" u8"!";
static const char16_t gcat16a[] = "A" u"B";
static const char16_t gcat16b[] = u"X" "Y";
static const char32_t gcat32[] = U"a" U"b";
static const wchar_t gcatw[] = L"1" "2";

/* String-literal expression addresses must honour the .rodata alignment. */
static const unsigned char *lit8 = u8"x";
static const char16_t *lit16 = u"x";
static const char32_t *lit32 = U"x";
static const wchar_t *litw = L"x";

/* ------------------------------------------------------------------ */
/* Checks                                                              */
/* ------------------------------------------------------------------ */

static int check_global_arrays(void)
{
    int ok = 1;

    /* u8"hi\u00E9" -> h i C3 A9 NUL. */
    ok &= (sizeof(g8) == 5);
    ok &= ((unsigned char)g8[0] == (unsigned char)'h');
    ok &= ((unsigned char)g8[1] == (unsigned char)'i');
    ok &= ((unsigned char)g8[2] == 0xC3);
    ok &= ((unsigned char)g8[3] == 0xA9);
    ok &= ((unsigned char)g8[4] == 0);

    /* u"A\u4E2D\U0001F600" -> 0041 4E2D D83D DE00 0000. */
    ok &= (sizeof(g16) == 10);
    ok &= (g16[0] == 0x0041);
    ok &= (g16[1] == 0x4E2D);
    ok &= (g16[2] == 0xD83D);
    ok &= (g16[3] == 0xDE00);
    ok &= (g16[4] == 0x0000);

    ok &= (sizeof(g32) == 16);
    ok &= (g32[0] == 0x41);
    ok &= (g32[1] == 0x4E2D);
    ok &= (g32[2] == 0x1F600);
    ok &= (g32[3] == 0);

    ok &= (sizeof(gw) == 16);
    ok &= (gw[0] == (wchar_t)'O');
    ok &= (gw[1] == (wchar_t)'K');
    ok &= (gw[2] == (wchar_t)0x03A9);
    ok &= (gw[3] == 0);

    /* Sized arrays: literal bytes copied, remaining elements zero. */
    ok &= (sizeof(gp16) == 12 && sizeof(gx16) == 6);
    ok &= (gp16[0] == 'h' && gp16[1] == 'i' && gp16[2] == 0);
    ok &= (gp16[3] == 0 && gp16[4] == 0 && gp16[5] == 0);
    ok &= (gx16[0] == 'h' && gx16[1] == 'i' && gx16[2] == 0);
    ok &= (sizeof(gp32) == 20);
    ok &= (gp32[0] == 'h' && gp32[1] == 'i' && gp32[2] == 0);
    ok &= (gp32[3] == 0 && gp32[4] == 0);
    ok &= (sizeof(gpw) == 20);
    ok &= (gpw[0] == 'h' && gpw[1] == 'i' && gpw[2] == 0);
    ok &= (sizeof(gp8) == 6);
    ok &= (gp8[0] == 'h' && gp8[1] == 'i' && gp8[2] == 0 && gp8[5] == 0);

    /* Struct members. */
    ok &= (sizeof(gws) == 28);
    ok &= (gws.a[0] == 'h' && gws.a[1] == 'i' && gws.a[2] == 0);
    ok &= (gws.a[5] == 0);
    ok &= (gws.b[0] == 'O' && gws.b[1] == 'K' && gws.b[2] == 0);
    ok &= (gws.b[3] == 0);

    /* Concatenation keeps the prefixed encoding. */
    ok &= (sizeof(gcat8) == 4);
    ok &= (gcat8[0] == 'h' && gcat8[1] == 'i' && gcat8[2] == '!' &&
           gcat8[3] == 0);
    ok &= (sizeof(gcat16a) == 6);
    ok &= (gcat16a[0] == 'A' && gcat16a[1] == 'B' && gcat16a[2] == 0);
    ok &= (sizeof(gcat16b) == 6);
    ok &= (gcat16b[0] == 'X' && gcat16b[1] == 'Y' && gcat16b[2] == 0);
    ok &= (sizeof(gcat32) == 12);
    ok &= (gcat32[0] == 'a' && gcat32[1] == 'b' && gcat32[2] == 0);
    ok &= (sizeof(gcatw) == 12);
    ok &= (gcatw[0] == '1' && gcatw[1] == '2' && gcatw[2] == 0);

    /* .rodata alignment of literal expression objects. */
    ok &= (((unsigned int)g16 & 1u) == 0u);
    ok &= (((unsigned int)g32 & 3u) == 0u);
    ok &= (((unsigned int)gw & 3u) == 0u);
    ok &= (((unsigned int)lit16 & 1u) == 0u);
    ok &= (((unsigned int)lit32 & 3u) == 0u);
    ok &= (((unsigned int)litw & 3u) == 0u);
    ok &= (lit8[0] == 'x');
    ok &= (lit16[0] == 'x');
    ok &= (lit32[0] == 'x');
    ok &= (litw[0] == 'x');
    return ok;
}

static int check_local_arrays(void)
{
    char l8[] = u8"hi\u00E9";
    char16_t l16[] = u"A\u4E2D\U0001F600";
    char16_t lpad[6] = u"hi";
    char32_t l32[] = U"A\u4E2D\U0001F600";
    char32_t lpad32[5] = U"hi";
    wchar_t lw[] = L"OK\u03A9";
    wchar_t lpadw[5] = L"hi";
    struct WS ls = { u"hi", L"OK" };
    const char16_t *p16 = u"x";
    const char32_t *p32 = U"x";
    const wchar_t *pw = L"x";
    const char16_t *cp = (const char16_t[]){ u"hi" };
    int ok = 1;

    ok &= (sizeof(l8) == 5);
    ok &= ((unsigned char)l8[0] == 'h' && (unsigned char)l8[1] == 'i' &&
           (unsigned char)l8[2] == 0xC3 && (unsigned char)l8[3] == 0xA9 &&
           (unsigned char)l8[4] == 0);

    ok &= (sizeof(l16) == 10);
    ok &= (l16[0] == 0x41 && l16[1] == 0x4E2D && l16[2] == 0xD83D &&
           l16[3] == 0xDE00 && l16[4] == 0);

    ok &= (sizeof(lpad) == 12);
    ok &= (lpad[0] == 'h' && lpad[1] == 'i' && lpad[2] == 0);
    ok &= (lpad[3] == 0 && lpad[4] == 0 && lpad[5] == 0);

    ok &= (sizeof(l32) == 16);
    ok &= (l32[0] == 0x41 && l32[1] == 0x4E2D && l32[2] == 0x1F600 &&
           l32[3] == 0);
    ok &= (sizeof(lpad32) == 20);
    ok &= (lpad32[0] == 'h' && lpad32[1] == 'i' && lpad32[2] == 0 &&
           lpad32[4] == 0);

    ok &= (sizeof(lw) == 16);
    ok &= (lw[0] == 'O' && lw[1] == 'K' && lw[2] == (wchar_t)0x03A9 &&
           lw[3] == 0);
    ok &= (sizeof(lpadw) == 20);
    ok &= (lpadw[0] == 'h' && lpadw[1] == 'i' && lpadw[2] == 0 &&
           lpadw[4] == 0);

    ok &= (sizeof(ls) == 28);
    ok &= (ls.a[0] == 'h' && ls.a[1] == 'i' && ls.a[5] == 0);
    ok &= (ls.b[0] == 'O' && ls.b[1] == 'K' && ls.b[2] == 0 && ls.b[3] == 0);

    ok &= (((unsigned int)p16 & 1u) == 0u);
    ok &= (((unsigned int)p32 & 3u) == 0u);
    ok &= (((unsigned int)pw & 3u) == 0u);
    ok &= (((unsigned int)l16 & 1u) == 0u);
    ok &= (((unsigned int)l32 & 3u) == 0u);
    ok &= (((unsigned int)lw & 3u) == 0u);
    ok &= (((unsigned int)cp & 1u) == 0u);
    ok &= (p16[0] == 'x' && p32[0] == 'x' && pw[0] == 'x');
    ok &= (cp[0] == 'h' && cp[1] == 'i' && cp[2] == 0);
    return ok;
}

static int check_char_literals(void)
{
    int ok = 1;

    ok &= (u'A' == 65);
    ok &= (U'A' == 65);
    ok &= (L'A' == 65);
    ok &= (u'\u4E2D' == 0x4E2D);
    ok &= (U'\u4E2D' == 0x4E2D);
    ok &= (U'\U0001F600' == 0x1F600);
    ok &= (L'\u03A9' == 0x03A9);
    ok &= (sizeof(u'A') == 2);
    ok &= (sizeof(U'A') == 4);
    ok &= (sizeof(L'A') == 4);

    /* C11 6.5.1.1: no integer promotions before _Generic matching. */
    ok &= (_Generic(u'A', char16_t: 1, default: 0) == 1);
    ok &= (_Generic(U'A', char32_t: 2, default: 0) == 2);
    ok &= (_Generic(L'A', wchar_t: 3, default: 0) == 3);
    ok &= (_Generic('A', char: 9, int: 4, default: 0) == 4);
    ok &= (_Generic(u"hi", char16_t *: 5, default: 0) == 5);
    ok &= (_Generic(U"hi", char32_t *: 6, default: 0) == 6);
    ok &= (_Generic(L"hi", wchar_t *: 7, default: 0) == 7);
    ok &= (_Generic(u8"hi", unsigned char *: 8, default: 0) == 8);

    ok &= (__STDC_UTF_16__ == 1);
    ok &= (__STDC_UTF_32__ == 1);
    return ok;
}

static int finish(int ok)
{
    const char *pass = "M8C:UTF:PASS\n";
    const char *fail = "M8C:UTF:FAIL\n";

    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

int main(void)
{
    int ok = 1;

    ok &= check_global_arrays();
    ok &= check_local_arrays();
    ok &= check_char_literals();
    return finish(ok);
}
