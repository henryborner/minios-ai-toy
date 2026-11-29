/* M9b: ISO C23 preprocessor features -- #elifdef/#elifndef, #warning,
 * __VA_OPT__, #embed, __has_embed and __has_include.  The 16-byte binary
 * fixture deliberately contains 0x00, 0x1A, CR, LF, 0x7F, 0x80 and 0xFF so
 * this test proves the host reader opened it in binary mode.
 * 100% original MIT code.
 */
#include <string.h>
#include <minios.h>

#define M9B_FLAG

/* ---- #elifdef / #elifndef ---------------------------------------- */
#if 0
static int g_e1 = 0;
#elifdef M9B_FLAG
static int g_e1 = 1;
#else
static int g_e1 = 2;
#endif

#if 0
static int g_e2 = 0;
#elifndef M9B_FLAG
static int g_e2 = 1;
#elifdef M9B_FLAG
static int g_e2 = 2;
#else
static int g_e2 = 3;
#endif

/* Inactive outer #if 0 group: the inner chain stays skipped, no error. */
#if 0
#if 0
#elifdef M9B_FLAG
static int g_bad_nested = 1;
#endif
#endif

/* ---- #warning (must not fail the compilation) -------------------- */
#warning M9b C23 preprocessor warning path exercised

/* ---- __VA_OPT__ --------------------------------------------------- */
#define EMPTY
#define VA0(...) 1 __VA_OPT__(+ 2)
#define VA1(a, ...) a __VA_OPT__(+ 10)
#define VA2(...) 100 __VA_OPT__(- (1 + (2 * 3)))
#define VSTR(...) #__VA_OPT__(a b)
#define VSTRP(a, ...) #__VA_OPT__(a)
#define VPL(...) 12 ## __VA_OPT__(3)
#define VPR(...) __VA_OPT__(4) ## 5

static int g_va0 = VA0();
static int g_va1 = VA0(x);
static int g_va2 = VA1(5);
static int g_va3 = VA1(5, 0);
static int g_va4 = VA1(7, EMPTY);
static int g_va5 = VA2();
static int g_va6 = VA2(q);
static const char *g_vs0 = VSTR();
static const char *g_vs1 = VSTR(x);
static const char *g_vs2 = VSTRP(9, x);
static const char *g_vs3 = VSTRP();
static int g_vp0 = VPL();
static int g_vp1 = VPL(x);
static int g_vp2 = VPR();
static int g_vp3 = VPR(x);

/* ---- #embed ------------------------------------------------------- */
static const unsigned char g_full[] = {
#embed "embed_fixture.bin"
};

static const unsigned char g_limit[] = {
#embed "embed_fixture.bin" limit(4) prefix(0xAA,) suffix(, 0x55)
};

static const unsigned char g_empty[] = {
#embed "embed_empty.bin" if_empty(0x99)
};

static const unsigned char g_limit0[] = {
#embed "embed_fixture.bin" limit(0) if_empty(0x77)
};

#define M9B_FIXTURE "embed_fixture.bin"
static const unsigned char g_macro[] = {
#embed M9B_FIXTURE limit(2)
};

/* ---- __has_embed / __has_include ---------------------------------- */
#if __has_embed("embed_fixture.bin") == __STDC_EMBED_FOUND__
static int g_he_found = 1;
#else
static int g_he_found = 0;
#endif

#if __has_embed("embed_empty.bin") == __STDC_EMBED_EMPTY__
static int g_he_empty = 1;
#else
static int g_he_empty = 0;
#endif

#if __has_embed("embed_fixture.bin" limit(0)) == __STDC_EMBED_EMPTY__
static int g_he_limit0 = 1;
#else
static int g_he_limit0 = 0;
#endif

#if __has_embed("no_such_bin.dat") == __STDC_EMBED_NOT_FOUND__
static int g_he_missing = 1;
#else
static int g_he_missing = 0;
#endif

#if __has_include(<stdint.h>) == 1
static int g_hi_stdint = 1;
#else
static int g_hi_stdint = 0;
#endif

#if __has_include(<missing_c23_hdr.h>) == 0
static int g_hi_missing = 1;
#else
static int g_hi_missing = 0;
#endif

static int check_binary_embed(void)
{
    int ok = 1;

    ok &= (sizeof(g_full) == 16);
    ok &= (g_full[0] == 0x00);
    ok &= (g_full[1] == 0x01);
    ok &= (g_full[2] == 0x02);
    ok &= (g_full[3] == 0x03);
    ok &= (g_full[4] == 0x0D);
    ok &= (g_full[5] == 0x0A);
    ok &= (g_full[6] == 0x1A);
    ok &= (g_full[7] == 'M');
    ok &= (g_full[8] == 'C');
    ok &= (g_full[9] == 0x7F);
    ok &= (g_full[10] == 0x80);
    ok &= (g_full[11] == 0xFE);
    ok &= (g_full[12] == 0xFF);
    ok &= (g_full[13] == 0x20);
    ok &= (g_full[14] == 0x7E);
    ok &= (g_full[15] == 0x5A);

    ok &= (sizeof(g_limit) == 6);
    ok &= (g_limit[0] == 0xAA);
    ok &= (g_limit[1] == 0x00);
    ok &= (g_limit[2] == 0x01);
    ok &= (g_limit[3] == 0x02);
    ok &= (g_limit[4] == 0x03);
    ok &= (g_limit[5] == 0x55);

    ok &= (sizeof(g_empty) == 1 && g_empty[0] == 0x99);
    ok &= (sizeof(g_limit0) == 1 && g_limit0[0] == 0x77);
    ok &= (sizeof(g_macro) == 2 && g_macro[0] == 0x00 &&
           g_macro[1] == 0x01);
    return ok;
}

static int check_va_opt(void)
{
    int ok = 1;

    ok &= (g_va0 == 1);
    ok &= (g_va1 == 3);
    ok &= (g_va2 == 5);
    ok &= (g_va3 == 15);
    ok &= (g_va4 == 7);
    ok &= (g_va5 == 100);
    ok &= (g_va6 == 93);
    ok &= (strcmp(g_vs0, "") == 0);
    ok &= (strcmp(g_vs1, "a b") == 0);
    ok &= (strcmp(g_vs2, "9") == 0);
    ok &= (strcmp(g_vs3, "") == 0);
    ok &= (g_vp0 == 12);
    ok &= (g_vp1 == 123);
    ok &= (g_vp2 == 5);
    ok &= (g_vp3 == 45);
    return ok;
}

static int check_conditions(void)
{
    int ok = 1;

    ok &= (g_e1 == 1);
    ok &= (g_e2 == 2);
    ok &= (g_he_found == 1);
    ok &= (g_he_empty == 1);
    ok &= (g_he_limit0 == 1);
    ok &= (g_he_missing == 1);
    ok &= (g_hi_stdint == 1);
    ok &= (g_hi_missing == 1);
    return ok;
}

int main(void)
{
    int ok = 1;

    ok &= check_conditions();
    ok &= check_va_opt();
    ok &= check_binary_embed();

    if (ok)
        minios_serial_write("M9B:PP:PASS\n", 12);
    else
        minios_serial_write("M9B:PP:FAIL\n", 12);
    return ok ? 0 : 1;
}
