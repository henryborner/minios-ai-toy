/* MiniCC M11a runtime test - ISO C23 <stdio.h> %b/%B + scanf family,
 * <stdlib.h> strtoll/strtoull/strtod/strtof/bsearch/atexit/memalignment/
 * div/lldiv and <string.h> strdup/strndup/memset_explicit/memccpy/strtok/
 * strpbrk/strspn/strcspn.
 *
 * Compiled and executed inside MiniOS by c/tests/minicc_test.py.  The final
 * PASS token is emitted from the last atexit handler, which proves that
 * handlers registered with atexit() really run on `return 0;` from main().
 * 100% original MIT test code.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <minios.h>

static int ok = 1;

static void ck(int cond)
{
    if (!cond)
        ok = 0;
}

#define CHECK(c) ck(!!(c))

/* ------------------------------------------------------------------ */
/* atexit: LIFO order, PASS token written by the last handler          */
/* ------------------------------------------------------------------ */

static int hook_state;

/* Registered first, therefore runs LAST (LIFO). */
static void hook_first(void)
{
    const char *pass = "M11A:LIB1:PASS\n";
    const char *fail = "M11A:LIB1:FAIL\n";

    if (hook_state == 1 && ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
}

/* Registered second, therefore runs FIRST (LIFO). */
static void hook_second(void)
{
    if (hook_state == 0)
        hook_state = 1;
    else
        hook_state = 99;
}

/* ------------------------------------------------------------------ */
/* C23 <stdio.h> printf %b / %B                                        */
/* ------------------------------------------------------------------ */

static void test_printf_b(void)
{
    char b[160];

    snprintf(b, sizeof(b), "%b", 5u);
    CHECK(strcmp(b, "101") == 0);
    snprintf(b, sizeof(b), "%#b", 5u);
    CHECK(strcmp(b, "0b101") == 0);
    snprintf(b, sizeof(b), "%#B", 5u);
    CHECK(strcmp(b, "0B101") == 0);
    snprintf(b, sizeof(b), "%08b", 5u);
    CHECK(strcmp(b, "00000101") == 0);
    snprintf(b, sizeof(b), "%#010b", 6u);
    CHECK(strcmp(b, "0b00000110") == 0);
    snprintf(b, sizeof(b), "%.8b", 5u);
    CHECK(strcmp(b, "00000101") == 0);
    snprintf(b, sizeof(b), "%-8b|", 5u);
    CHECK(strcmp(b, "101     |") == 0);
    snprintf(b, sizeof(b), "%B", 10u);
    CHECK(strcmp(b, "1010") == 0);

    /* C23: alternate form is omitted for a zero value. */
    snprintf(b, sizeof(b), "%#b", 0u);
    CHECK(strcmp(b, "0") == 0);
    snprintf(b, sizeof(b), "%#B", 0u);
    CHECK(strcmp(b, "0") == 0);

    /* Length modifiers. */
    snprintf(b, sizeof(b), "%hhb", 0x1FFu);
    CHECK(strcmp(b, "11111111") == 0);
    snprintf(b, sizeof(b), "%hb", 0x12345u);
    CHECK(strcmp(b, "10001101000101") == 0);
    snprintf(b, sizeof(b), "%llb", 0x8000000000000001ULL);
    CHECK(strlen(b) == 64 && b[0] == '1' && b[63] == '1');
    snprintf(b, sizeof(b), "%#llb", 3ULL);
    CHECK(strcmp(b, "0b11") == 0);
    snprintf(b, sizeof(b), "%#B", 255ULL);
    CHECK(strcmp(b, "0B11111111") == 0);
}

/* ------------------------------------------------------------------ */
/* scanf family: sscanf                                                */
/* ------------------------------------------------------------------ */

static void test_sscanf(void)
{
    int d = 0;
    int i = 0;
    int x = 0;
    int b = 0;
    int n = -1;
    long long ll = 0;
    unsigned long long ull = 0;
    double dd = 0.0;
    float ff = 0.0f;
    char s[32];
    char t[32];
    char c = '?';
    void *ptr = NULL;

    CHECK(sscanf("42 -7 0x1f 0B1011", "%d %i %x %b",
                 &d, &i, &x, &b) == 4);
    CHECK(d == 42 && i == -7 && x == 0x1f && b == 11);

    CHECK(sscanf("010", "%i", &i) == 1 && i == 8);
    CHECK(sscanf("0x1A", "%i", &i) == 1 && i == 26);
    CHECK(sscanf("0b101", "%i", &i) == 1 && i == 5);
    CHECK(sscanf("0b1011", "%B", &b) == 1 && b == 11);

    CHECK(sscanf("12 18446744073709551615", "%d %llu", &d, &ull) == 2);
    CHECK(d == 12 && ull == 18446744073709551615ULL);
    CHECK(sscanf("-1234567890123", "%lld", &ll) == 1);
    CHECK(ll == -1234567890123LL);

    CHECK(sscanf("3.25", "%lf", &dd) == 1 && dd == 3.25);
    CHECK(sscanf("2.5", "%f", &ff) == 1 && ff == 2.5f);
    CHECK(sscanf("0x1.8p+1", "%lf", &dd) == 1 && dd == 3.0);
    CHECK(sscanf("  3.5e2", "%lf", &dd) == 1 && dd == 350.0);
    CHECK(sscanf("-inf", "%lf", &dd) == 1 && dd < -1.0e300);

    CHECK(sscanf("abcdef", "%5s", s) == 1 && strcmp(s, "abcde") == 0);
    CHECK(sscanf("42 99 x", "%d %*d %c", &d, &c) == 2);
    CHECK(d == 42 && c == 'x');
    CHECK(sscanf(" x", "%c", &c) == 1 && c == ' ');

    CHECK(sscanf("abcXYZ", "%[a-z]", s) == 1 && strcmp(s, "abc") == 0);
    CHECK(sscanf("]abc", "%[]abc]", s) == 1 && strcmp(s, "]abc") == 0);
    CHECK(sscanf("hello,world", "%[^,],%s", s, t) == 2);
    CHECK(strcmp(s, "hello") == 0 && strcmp(t, "world") == 0);

    n = -1;
    CHECK(sscanf("12abc", "%d%n", &d, &n) == 1 && d == 12 && n == 2);

    CHECK(sscanf("0x1234", "%p", &ptr) == 1);
    CHECK((uintptr_t)ptr == 0x1234u);

    /* Return values: input failure -> EOF, matching failure -> 0. */
    CHECK(sscanf("", "%d", &d) == EOF);
    CHECK(sscanf("abc", "%d", &d) == 0);
    CHECK(sscanf("abc", "xyz", &d) == 0);
}

/* ------------------------------------------------------------------ */
/* scanf family: fscanf from a RAMFS file written with fprintf         */
/* ------------------------------------------------------------------ */

static void test_fscanf_file(void)
{
    FILE *fp;
    int a = 0;
    char word[16];
    double dv = 0.0;
    long long hx = 0;
    unsigned int bv = 0;

    fp = fopen("M11A.TMP", "w");
    if (!fp) {
        ok = 0;
        return;
    }
    fprintf(fp, "%d %s %.2f %llx %b\n", 7, "ram", 2.5, 0xABLL, 5u);
    fclose(fp);

    fp = fopen("M11A.TMP", "r");
    if (!fp) {
        ok = 0;
        return;
    }
    CHECK(fscanf(fp, "%d %15s %lf %llx %b",
                 &a, word, &dv, &hx, &bv) == 5);
    CHECK(a == 7 && strcmp(word, "ram") == 0);
    CHECK(dv == 2.5 && hx == 0xAB && bv == 5);
    CHECK(fscanf(fp, "%d", &a) == EOF);
    fclose(fp);
    unlink("M11A.TMP");
}

/* ------------------------------------------------------------------ */
/* <stdlib.h> string -> number conversions                             */
/* ------------------------------------------------------------------ */

static void test_strto(void)
{
    char *end = NULL;
    const char *s;

    errno = 0;
    CHECK(strtoll("12345", &end, 10) == 12345LL && *end == 0);
    CHECK(strtoll("  -42xyz", &end, 10) == -42LL &&
          strcmp(end, "xyz") == 0);
    CHECK(strtoll("0x1f", &end, 0) == 31LL && *end == 0);
    CHECK(strtoll("010", &end, 0) == 8LL && *end == 0);
    CHECK(strtoll("0b1011", &end, 0) == 11LL && *end == 0);
    CHECK(strtoll("0B111", &end, 2) == 7LL && *end == 0);
    CHECK(strtoll("zz", &end, 36) == (35LL * 36LL + 35LL) && *end == 0);

    CHECK(strtoull("18446744073709551615", &end, 10) ==
          18446744073709551615ULL);
    CHECK(strtoull("-1", &end, 0) == 18446744073709551615ULL);
    CHECK(strtoull("0b1111", &end, 0) == 15ULL && *end == 0);

    errno = 0;
    CHECK(strtoll("9223372036854775808", &end, 10) ==
          9223372036854775807LL);
    CHECK(errno == ERANGE);

    errno = 0;
    CHECK(strtoll("-9223372036854775809", &end, 10) ==
          (-9223372036854775807LL - 1LL));
    CHECK(errno == ERANGE);

    errno = 0;
    CHECK(strtoull("18446744073709551616", &end, 10) ==
          18446744073709551615ULL);
    CHECK(errno == ERANGE);

    errno = 0;
    CHECK(strtoll("0xzz", &end, 0) == 0LL && *end == 'x');
    CHECK(strtoll("", &end, 10) == 0LL && *end == 0);

    /* strtod / strtof */
    s = "3.5xyz";
    CHECK(strtod(s, &end) == 3.5 && strcmp(end, "xyz") == 0);
    CHECK(strtod("  -1.25e2", &end) == -125.0 && *end == 0);
    CHECK(strtod("0x1.8p+1", &end) == 3.0 && *end == 0);
    CHECK(strtod("0x1p-2", &end) == 0.25 && *end == 0);
    CHECK(strtod("1.5e-3", &end) == 0.0015 && *end == 0);
    CHECK(strtof("2.5", &end) == 2.5f && *end == 0);
    CHECK(strtod("inf", &end) > 1.0e300);
    CHECK(strtod("-INFINITY", &end) < -1.0e300);
    {
        double dn = strtod("nan", &end);
        CHECK(dn != dn && *end == 0);
    }
    s = "zzz";
    end = NULL;
    CHECK(strtod(s, &end) == 0.0 && end == (char *)s);
}

/* ------------------------------------------------------------------ */
/* <stdlib.h> bsearch / llabs / div / ldiv / lldiv / memalignment      */
/* ------------------------------------------------------------------ */

static int cmp_int(const void *a, const void *b)
{
    int x = *(const int *)a;
    int y = *(const int *)b;

    if (x < y)
        return -1;
    if (x > y)
        return 1;
    return 0;
}

static void test_stdlib_misc(void)
{
    int arr[7] = {1, 3, 5, 7, 9, 11, 13};
    int key = 7;
    int *hit;
    div_t q;
    ldiv_t lq;
    lldiv_t llq;
    int x = 0;
    size_t al;

    hit = (int *)bsearch(&key, arr, 7, sizeof(int), cmp_int);
    CHECK(hit != NULL && *hit == 7);
    key = 8;
    CHECK(bsearch(&key, arr, 7, sizeof(int), cmp_int) == NULL);
    key = 1;
    hit = (int *)bsearch(&key, arr, 7, sizeof(int), cmp_int);
    CHECK(hit != NULL && *hit == 1);

    CHECK(llabs(-9223372036854775807LL) == 9223372036854775807LL);
    CHECK(llabs(5LL) == 5LL);

    q = div(-17, 5);
    CHECK(q.quot == -3 && q.rem == -2);
    lq = ldiv(-17L, 5L);
    CHECK(lq.quot == -3L && lq.rem == -2L);
    llq = lldiv(-1234567890123LL, 1000LL);
    CHECK(llq.quot == -1234567890LL && llq.rem == -123LL);
    llq = lldiv(17LL, 5LL);
    CHECK(llq.quot == 3LL && llq.rem == 2LL);

    CHECK(memalignment(NULL) == 0);
    al = memalignment(&x);
    CHECK(al >= 4 && (al & (al - 1)) == 0 && (al % 4) == 0);
    CHECK(memalignment((const void *)0x1000) == 4096);
    CHECK(memalignment((const void *)0x1234) == 4);
    CHECK(memalignment((const void *)0x1230) == 16);
    CHECK(memalignment((const void *)0x1231) == 1);
}

/* ------------------------------------------------------------------ */
/* <string.h> C23 additions                                            */
/* ------------------------------------------------------------------ */

static void test_string_c23(void)
{
    char *d;
    char *e;
    char buf[16];
    char *r;
    char ts[] = "a,b;;c";
    char *tk;
    const char *h = "hello";

    d = strdup("hello");
    CHECK(d != NULL && strcmp(d, "hello") == 0);
    e = strndup("abcdef", 3);
    CHECK(e != NULL && strcmp(e, "abc") == 0);
    free(d);
    free(e);

    memset(buf, 'A', sizeof(buf));
    memset_explicit(buf, 'x', 4);
    CHECK(buf[0] == 'x' && buf[3] == 'x' && buf[4] == 'A');

    memset(buf, 0, sizeof(buf));
    r = (char *)memccpy(buf, "abcdef", 'd', 6);
    CHECK(r == buf + 4 && strncmp(buf, "abcd", 4) == 0 && buf[4] == 0);
    r = (char *)memccpy(buf, "abc", 'z', 3);
    CHECK(r == NULL);

    tk = strtok(ts, ",;");
    CHECK(tk != NULL && strcmp(tk, "a") == 0);
    tk = strtok(NULL, ",;");
    CHECK(tk != NULL && strcmp(tk, "b") == 0);
    tk = strtok(NULL, ",;");
    CHECK(tk != NULL && strcmp(tk, "c") == 0);
    CHECK(strtok(NULL, ",;") == NULL);

    CHECK(strpbrk(h, "xyzlo") == h + 2);
    CHECK(strpbrk(h, "xyz") == NULL);
    CHECK(strspn("abcde", "abc") == 3);
    CHECK(strspn("abcde", "") == 0);
    CHECK(strcspn("abcde", "xd") == 3);
    CHECK(strcspn("abc", "xyz") == 3);
}

int main(void)
{
    test_printf_b();
    test_sscanf();
    test_fscanf_file();
    test_strto();
    test_stdlib_misc();
    test_string_c23();

    /* Handlers must not have run yet. */
    CHECK(hook_state == 0);
    CHECK(atexit(hook_first) == 0);
    CHECK(atexit(hook_second) == 0);
    CHECK(hook_state == 0);

    return ok ? 0 : 1;
}
