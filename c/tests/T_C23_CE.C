/* MiniCC M10b runtime test: ISO C23 `constexpr` objects and the compile-time
 * constant evaluator.  Emits M10B:CE:PASS on COM1.
 *
 * 100% original MIT code. */
#include <stddef.h>
#include <stdint.h>
#include <uchar.h>
#include <string.h>
#include <minios.h>

/* ---- file-scope constexpr scalars ---- */
constexpr int G = 10;
constexpr unsigned GU = 4000000000u;
constexpr long long GLL = -5000000000LL;
constexpr double GPI = 3.141592653589793;
constexpr float GF = 1.5f;
constexpr bool GB = true;
constexpr auto GAI = 42;
constexpr auto GAD = 2.5;
constexpr int *GNP = nullptr;
constexpr nullptr_t GNULL = nullptr;

/* ---- constexpr aggregates ---- */
struct Pt {
    int x;
    int y;
};

constexpr struct Pt GP = { 3, 4 };
constexpr struct Pt GQ = GP;
constexpr int GTBL[4] = { 10, 20, 30, 40 };
constexpr char GMSG[] = "hello";
constexpr char16_t GU16[] = u"AB";
constexpr struct Pt GEMPTY = {};

struct Inner {
    int val;
};

struct Table {
    struct Inner inner;
    int arr[2];
};

struct Cfg {
    int n;
    struct Table table[3];
};

constexpr struct Cfg GCFG = {
    .n = 2,
    .table = { [1] = { .inner = { .val = 9 }, .arr = { 1, 2 } } }
};

struct BF {
    unsigned a:3;
    unsigned b:5;
    int c:6;
};

constexpr struct BF GBF = { 5, 17, -2 };

struct Anon {
    int k;
    union {
        int u;
        struct {
            short lo;
            short hi;
        };
    };
};

constexpr struct Anon GAN = { 1, { .u = 0x00070008 } };

/* ---- constant-expression contexts ---- */
constexpr double PI2 = 3.141592653589793;
static_assert(PI2 > 3.14 && PI2 < 3.15, "pi range");
constexpr int N = 5;
int GBUF[N];
enum { GEN = N + 1 };
constexpr int CASEN = 2;
constexpr int ALIGNN = 16;
alignas(ALIGNN) static constexpr int GALIGN = 5;

static int finish(int ok, const char *pass, const char *fail)
{
    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

static int sum_pt(struct Pt p)
{
    return p.x + p.y;
}

/* Every recursive frame has its own automatic block-scope constexpr object. */
static int rec(int depth, unsigned int *seen, int *count, int *ok)
{
    constexpr int local = 3;
    unsigned int addr = (unsigned int)&local;
    int i;

    for (i = 0; i < *count; i++) {
        if (seen[i] == addr)
            *ok = 0;
    }
    if (*count < 8)
        seen[(*count)++] = addr;
    if (local != 3)
        *ok = 0;
    if (depth > 0)
        return rec(depth - 1, seen, count, ok);
    return *ok;
}

int main(void)
{
    int ok = 1;
    int i;
    int nseen = 0;
    int recok = 1;
    unsigned int seen[8];

    /* ---- file-scope constexpr scalars ---- */
    ok &= (G == 10);
    ok &= (GU == 4000000000u);
    ok &= (GLL == -5000000000LL);
    ok &= (GPI > 3.14 && GPI < 3.15);
    ok &= (GF > 1.49f && GF < 1.51f);
    ok &= (GB == true);
    ok &= (GAI == 42);
    ok &= (GAD > 2.49 && GAD < 2.51);
    ok &= (GNP == nullptr);
    ok &= (GNULL == nullptr);

    /* ---- constexpr structs, arrays, strings, bit-fields, unions ---- */
    ok &= (GP.x == 3 && GP.y == 4);
    ok &= (GQ.x == 3 && GQ.y == 4);
    ok &= (sum_pt(GP) == 7);
    ok &= (GTBL[0] == 10 && GTBL[3] == 40);
    i = 2;
    ok &= (GTBL[i] == 30);
    ok &= (sizeof(GMSG) == 6);
    ok &= (GMSG[0] == 'h' && GMSG[4] == 'o' && GMSG[5] == 0);
    ok &= (sizeof(GU16) == 6);
    ok &= (GU16[0] == 'A' && GU16[1] == 'B' && GU16[2] == 0);
    ok &= (GEMPTY.x == 0 && GEMPTY.y == 0);
    ok &= (GCFG.n == 2);
    ok &= (GCFG.table[1].inner.val == 9);
    ok &= (GCFG.table[1].arr[1] == 2);
    ok &= (GCFG.table[2].inner.val == 0);
    i = 1;
    ok &= (GCFG.table[i].inner.val == 9);
    ok &= (GBF.a == 5 && GBF.b == 17 && GBF.c == -2);
    ok &= (GAN.k == 1 && GAN.lo == 8 && GAN.hi == 7);

    /* ---- constants in static_assert / array / enum / switch / alignas ---- */
    ok &= (sizeof(GBUF) == 20);
    ok &= (GEN == 6);
    switch (CASEN) {
    case 2:
        ok &= 1;
        break;
    default:
        ok &= 0;
        break;
    }
    ok &= (((unsigned int)&GALIGN % (unsigned int)ALIGNN) == 0);

    /* ---- automatic and static block-scope constexpr ---- */
    {
        constexpr int L = 7;
        static constexpr int SL = L + 1;
        constexpr auto LA = 3.5;
        constexpr struct Pt LP = { 8, 9 };
        constexpr struct Pt LQ = LP;
        constexpr char LMSG[] = "ok";
        constexpr int LARR[] = { 4, 5, 6 };
        constexpr double LPI = 3.14159;
        int runtime = 1;

        ok &= (L == 7 && SL == 8);
        ok &= (LA > 3.49 && LA < 3.51);
        ok &= (LP.x == 8 && LQ.y == 9);
        ok &= (LMSG[0] == 'o' && LMSG[1] == 'k' && LMSG[2] == 0);
        ok &= (LARR[runtime] == 5);
        ok &= (LPI > 3.14 && LPI < 3.15);
        ok &= (((unsigned int)&L & 3u) == 0);
    }

    /* ---- recursive automatic constexpr objects keep distinct addresses ---- */
    ok &= rec(4, seen, &nseen, &recok);
    ok &= (nseen == 5);
    ok &= recok;

    /* ---- static block-scope aggregate copy from a global constexpr ---- */
    {
        static constexpr struct Pt SP = GP;
        ok &= (SP.x == 3 && SP.y == 4);
    }

    return finish(ok, "M10B:CE:PASS\n", "M10B:CE:FAIL\n");
}
