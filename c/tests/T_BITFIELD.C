/* M7c: C99 bit-fields (layout, reads/writes, initializers, 64-bit). */
#include <string.h>
#include <stdint.h>
#include <minios.h>

/* All five fields fit one 4-byte storage unit: 1+3+5+12+11 = 32 bits. */
struct BF {
    unsigned a : 1;
    unsigned b : 3;
    unsigned c : 5;
    unsigned d : 12;
    unsigned e : 11;
};

struct SBF {
    int a : 1;
    int b : 3;
    int c : 5;
    int d : 12;
    int e : 11;
};

struct Wide {
    unsigned a : 31;
    unsigned b : 32;
    int c : 31;
};

struct Pad {
    unsigned char a : 4;
    unsigned b : 5;
    unsigned : 7;
    unsigned c : 12;
    int : 0;
    unsigned d : 4;
};

struct B64 {
    uint64_t a : 40;
    uint64_t b : 24;
};

struct SB64 {
    int64_t c : 40;
    uint64_t pad : 24;
};

union UBF {
    unsigned all : 32;
    int s : 32;
    unsigned char bytes[4];
};

struct BoolBF {
    _Bool f : 1;
};

struct CL {
    unsigned a : 5;
    int b : 3;
};

struct ZB {
    unsigned char a : 4;
    int : 0;
    unsigned int b : 4;
};

/* File-scope positional and designated initializers. */
struct BF gpos = { 1, 5, 17, 0xABC, 0x555 };
struct BF gdes = { .a = 1, .c = 9, .e = 0x7FF };
struct Pad gpad = { 5, 9, 0x123, 3 };
struct B64 g64 = { 0x123456789AULL, 0xABCDEF };
struct SB64 gs64 = { -1234567890LL, 0x112233 };
union UBF gu = { 0xDEADBEEF };
struct ZB gz = { 5, 9 };
struct BoolBF gb = { 1 };

static int finish(int ok, const char *pass, const char *fail)
{
    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

struct BF addbf(struct BF x, struct BF y)
{
    struct BF r;

    r.a = x.a + y.a;
    r.b = x.b + y.b;
    r.c = x.c + y.c;
    r.d = x.d + y.d;
    r.e = x.e + y.e;
    return r;
}

struct BF mkbf(unsigned a, unsigned b)
{
    struct BF r = { .a = a, .b = b };

    return r;
}

int main(void)
{
    int ok = 1;
    unsigned int raw;
    uint64_t raw64;
    struct BF s;
    struct SBF sb;
    struct Wide w;
    struct Pad p;
    struct ZB z;
    struct B64 q;
    struct SB64 sq;
    union UBF u;
    struct BoolBF bb;
    struct BF lpos = { 1, 5, 17, 0xABC, 0x555 };
    struct BF ldes = { .a = 1, .c = 9, .e = 0x7FF };
    struct Pad lpad = { 5, 9, 0x123, 3 };
    struct B64 l64 = { 0x123456789AULL, 0xABCDEF };
    struct BF cl = (struct BF){ .a = 1, .b = 2, .c = 3, .d = 4, .e = 5 };
    struct BF *cp = &(struct BF){ .a = 1, .b = -2 };
    struct CL cl2 = (struct CL){ .a = 6, .b = -2 };
    struct B64 cl64 = (struct B64){ .a = 0x123456789AULL, .b = 0xABCDEF };
    struct BF r1 = { 1, 2, 3, 4, 5 };
    struct BF r2 = { 0, 1, 1, 1, 1 };
    unsigned int x;

    /* ---- sizes / packing ---- */
    ok &= (sizeof(struct BF) == 4);
    ok &= (sizeof(struct SBF) == 4);
    ok &= (sizeof(struct Wide) == 12);
    ok &= (sizeof(struct Pad) == 12);
    ok &= (sizeof(struct ZB) == 8);
    ok &= (sizeof(struct B64) == 8);
    ok &= (sizeof(struct SB64) == 8);
    ok &= (sizeof(union UBF) == 4);
    ok &= (sizeof(struct BoolBF) == 1);

    /* ---- unsigned bit-field read/write and raw packing ---- */
    memset(&s, 0, sizeof(s));
    s.a = 1;
    s.b = 5;
    s.c = 17;
    s.d = 0xABC;
    s.e = 0x555;
    ok &= (s.a == 1);
    ok &= (s.b == 5);
    ok &= (s.c == 17);
    ok &= (s.d == 0xABC);
    ok &= (s.e == 0x555);
    memcpy(&raw, &s, 4);
    ok &= (raw == (1u | (5u << 1) | (17u << 4) | (0xABCu << 9) |
                   (0x555u << 21)));
    s.c = 0;
    ok &= (s.c == 0 && s.a == 1 && s.b == 5 && s.d == 0xABC &&
           s.e == 0x555);
    s.b = 11;                               /* 3 bits -> 3 */
    ok &= (s.b == 3);
    s.c = 0x25;                             /* 5 bits -> 5 */
    ok &= (s.c == 5);

    /* ---- signed bit-fields, including 1-bit 0/-1 ---- */
    memset(&sb, 0, sizeof(sb));
    sb.a = 0;
    ok &= (sb.a == 0);
    sb.a = -1;
    ok &= (sb.a == -1);
    sb.a = 1;
    ok &= (sb.a == -1);
    sb.b = 7;
    ok &= (sb.b == -1);
    sb.b = -2;
    ok &= (sb.b == -2);
    sb.c = -5;
    ok &= (sb.c == -5);
    sb.d = 2048;
    ok &= (sb.d == -2048);
    sb.e = 5;
    ok &= (sb.e == 5);

    /* ---- 31- and 32-bit widths ---- */
    memset(&w, 0, sizeof(w));
    w.a = 0x7FFFFFFFu;
    ok &= (w.a == 0x7FFFFFFFu);
    w.b = 0xFFFFFFFFu;
    ok &= (w.b == 0xFFFFFFFFu);
    w.c = -5;
    ok &= (w.c == -5);
    w.a = 0x80000000u;                      /* 31 bits -> 0 */
    ok &= (w.a == 0);
    w.b = 0x12345678u;
    ok &= (w.b == 0x12345678u);
    w.c = 0x123456;
    ok &= (w.c == 0x123456);

    /* ---- unnamed padding and :0 boundary ---- */
    memset(&p, 0, sizeof(p));
    p.a = 5;
    p.b = 17;
    p.c = 0x789;
    p.d = 9;
    ok &= (p.a == 5 && p.b == 17 && p.c == 0x789 && p.d == 9);
    memcpy(&raw, (unsigned char *)&p + 4, 4);
    ok &= (raw == (17u | (0x789u << 12)));
    ok &= (((unsigned char *)&p)[8] == 9);

    memset(&z, 0, sizeof(z));
    z.a = 5;
    z.b = 9;
    ok &= (z.a == 5 && z.b == 9);
    ok &= (((unsigned char *)&z)[0] == 5);
    ok &= (((unsigned char *)&z)[4] == 9);

    /* ---- union bit-fields overlay offset 0 ---- */
    u.all = 0x12345678u;
    ok &= (u.s == 0x12345678);
    ok &= (u.bytes[0] == 0x78 && u.bytes[3] == 0x12);
    u.s = -1;
    ok &= (u.all == 0xFFFFFFFFu);
    u.bytes[0] = 0;
    ok &= (u.all == 0xFFFFFF00u);

    /* ---- _Bool : 1 normalizes every store ---- */
    bb.f = 0;
    ok &= (bb.f == 0);
    bb.f = 1;
    ok &= (bb.f == 1);
    bb.f = 5;
    ok &= (bb.f == 1);
    bb.f++;
    ok &= (bb.f == 1);

    /* ---- 64-bit storage-unit bit-fields ---- */
    memset(&q, 0, sizeof(q));
    q.a = 0x123456789AULL;
    q.b = 0xABCDEF;
    ok &= (q.a == 0x123456789AULL);
    ok &= (q.b == 0xABCDEF);
    memcpy(&raw64, &q, 8);
    ok &= (raw64 == (0x123456789AULL | ((uint64_t)0xABCDEF << 40)));
    q.b = 0;
    ok &= (q.a == 0x123456789AULL && q.b == 0);
    q.a = 0xFFFFFFFFFFULL;                  /* 40 bits, all ones */
    ok &= (q.a == 0xFFFFFFFFFFULL);

    q.a = 100;
    q.a += 23;
    ok &= (q.a == 123);
    q.a -= 3;
    ok &= (q.a == 120);
    q.a *= 2;
    ok &= (q.a == 240);
    q.a /= 4;
    ok &= (q.a == 60);
    q.a %= 7;
    ok &= (q.a == 4);
    q.a |= 0x10;
    ok &= (q.a == 20);
    q.a ^= 3;
    ok &= (q.a == 23);
    q.a <<= 3;
    ok &= (q.a == 184);
    q.a >>= 2;
    ok &= (q.a == 46);

    q.a = 0xFFFFFFFFFFULL;
    q.a++;
    ok &= (q.a == 0);
    q.a--;
    ok &= (q.a == 0xFFFFFFFFFFULL);
    q.b = 5;
    raw64 = q.b++;
    ok &= (raw64 == 5 && q.b == 6);
    raw64 = ++q.b;
    ok &= (raw64 == 7 && q.b == 7);

    memset(&sq, 0, sizeof(sq));
    sq.c = -1234567890LL;
    ok &= (sq.c == -1234567890LL);
    sq.pad = 0xABCDEF;
    ok &= (sq.pad == 0xABCDEF && sq.c == -1234567890LL);
    sq.c = 123456789012LL;
    ok &= (sq.c == 123456789012LL);
    sq.c = -1;
    ok &= (sq.c == -1);
    sq.c += 5;
    ok &= (sq.c == 4);
    sq.c -= 10;
    ok &= (sq.c == -6);

    /* ---- 32-bit compound assignments with truncation ---- */
    memset(&s, 0, sizeof(s));
    s.c = 30;
    s.c += 5;                               /* 35 -> 3 */
    ok &= (s.c == 3);
    s.c = 9;
    s.c -= 12;                              /* -3 -> 29 in 5 bits */
    ok &= (s.c == 29);
    s.d = 0x800;
    s.d |= 0x001;
    ok &= (s.d == 0x801);
    s.d ^= 0xFFF;
    ok &= (s.d == 0x7FE);
    s.d &= 0x0F0;
    ok &= (s.d == 0x0F0);
    s.e = 0x200;
    s.e <<= 1;
    ok &= (s.e == 0x400);
    s.e >>= 2;
    ok &= (s.e == 0x100);
    s.b = 6;
    s.b %= 4;
    ok &= (s.b == 2);
    s.b *= 3;
    ok &= (s.b == 6);
    s.b /= 2;
    ok &= (s.b == 3);

    /* ---- pre/post ++/-- preserve neighbours ---- */
    memset(&s, 0, sizeof(s));
    s.a = 1;
    s.d = 0xABC;
    s.e = 0x555;
    s.c = 30;
    x = s.c++;
    ok &= (x == 30 && s.c == 31);
    x = ++s.c;                              /* 32 -> 0 */
    ok &= (x == 0 && s.c == 0 && s.a == 1 && s.d == 0xABC &&
           s.e == 0x555);
    x = s.c--;                              /* 0 -> 31 */
    ok &= (x == 0 && s.c == 31);
    x = --s.c;
    ok &= (x == 30 && s.c == 30);

    sb.b = 3;
    x = sb.b++;                             /* 4 fits 3 bits -> -4 */
    ok &= (x == 3 && sb.b == -4);
    x = --sb.b;                             /* -5 wraps to 3 */
    ok &= (x == 3 && sb.b == 3);

    /* ---- expressions reading adjacent fields ---- */
    memset(&s, 0, sizeof(s));
    s.a = 1;
    s.b = 2;
    s.c = 3;
    s.d = 4;
    s.e = 5;
    s.c = s.a + s.b + s.d + s.e;
    ok &= (s.c == 12 && s.a == 1 && s.b == 2 && s.d == 4 && s.e == 5);
    s.d = s.d + s.c;
    ok &= (s.d == 16 && s.c == 12);
    s.e = (s.a << 4) | s.b;
    ok &= (s.e == 18 && s.d == 16);

    /* ---- global initializers ---- */
    ok &= (gpos.a == 1 && gpos.b == 5 && gpos.c == 17 &&
           gpos.d == 0xABC && gpos.e == 0x555);
    ok &= (gdes.a == 1 && gdes.b == 0 && gdes.c == 9 && gdes.d == 0 &&
           gdes.e == 0x7FF);
    ok &= (gpad.a == 5 && gpad.b == 9 && gpad.c == 0x123 && gpad.d == 3);
    ok &= (g64.a == 0x123456789AULL && g64.b == 0xABCDEF);
    ok &= (gs64.c == -1234567890LL && gs64.pad == 0x112233);
    ok &= (gu.all == 0xDEADBEEFu);
    ok &= (gz.a == 5 && gz.b == 9);
    ok &= (gb.f == 1);

    /* ---- local initializers (positional and designated) ---- */
    ok &= (lpos.a == 1 && lpos.b == 5 && lpos.c == 17 &&
           lpos.d == 0xABC && lpos.e == 0x555);
    ok &= (ldes.a == 1 && ldes.b == 0 && ldes.c == 9 && ldes.d == 0 &&
           ldes.e == 0x7FF);
    ok &= (lpad.a == 5 && lpad.b == 9 && lpad.c == 0x123 && lpad.d == 3);
    ok &= (l64.a == 0x123456789AULL && l64.b == 0xABCDEF);

    /* ---- compound literals ---- */
    ok &= (cl.a == 1 && cl.b == 2 && cl.c == 3 && cl.d == 4 && cl.e == 5);
    ok &= (cp->a == 1 && cp->b == 6);
    ok &= (cp->c == 0 && cp->d == 0 && cp->e == 0);
    ok &= (cl2.a == 6 && cl2.b == -2);
    ok &= (cl64.a == 0x123456789AULL && cl64.b == 0xABCDEF);

    /* ---- pass and return bit-field structs by value ---- */
    {
        struct BF sum = addbf(r1, r2);
        struct BF made = mkbf(1, 7);

        ok &= (sum.a == 1 && sum.b == 3 && sum.c == 4 && sum.d == 5 &&
               sum.e == 6);
        ok &= (made.a == 1 && made.b == 7);
    }

    return finish(ok, "M7C:BFLD:PASS\n", "M7C:BFLD:FAIL\n");
}
