/* M7b: C99 designated initializers and compound literals. */
#include <string.h>
#include <minios.h>

typedef struct Pt {
    int x;
    int y;
} Pt;

struct Trip {
    int x;
    int y;
    int z;
};

struct Inner {
    int x;
    int y;
};

struct Chain {
    int v;
    struct Inner in[4];
};

struct E {
    int a;
    struct Inner inner;
};

struct Mix {
    char name[8];
    int vals[4];
    long long q;
    double d;
    union {
        int i;
        double d;
    } u;
};

union U {
    int i;
    double d;
};

/* File-scope designated initializers. */
struct Trip gt = { .y = 20, 30 };
int garr[] = { [5] = 42 };
int garr2[5] = { [2] = 10, 20 };
int gover[] = { 1, 2, [0] = 99 };
union U gu = { .d = 3.5 };
struct Chain gch = { .in[2].y = 7 };
struct E ges[3] = { [1].inner.x = 9 };
struct Mix gmix = { .name = "ok", .vals[1] = 5,
                    .q = 0x100000002LL, .d = 2.5, .u.d = 4.5 };

/* File-scope compound literals become anonymous statics. */
static Pt *gp = &(Pt){ .x = 7, .y = 8 };
static int *ga = (int[]){ 4, 5, 6 };

static int finish(int ok, const char *pass, const char *fail)
{
    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

Pt add_pt(Pt a, Pt b)
{
    Pt r;
    r.x = a.x + b.x;
    r.y = a.y + b.y;
    return r;
}

Pt mk_pt(void)
{
    return (Pt){ .x = 11, .y = 12 };
}

int main(void)
{
    int ok = 1;
    int i;
    int sum;
    Pt cadd;
    Pt r;
    Pt *cp;
    struct Trip lt = { .y = 20, 30 };
    int larr[5] = { [2] = 10, 20 };
    int luns[] = { [5] = 42 };
    int lov[] = { 1, 2, [0] = 99 };
    struct Mix lmix = { .name = "ok", .vals[1] = 5,
                        .q = 0x100000002LL, .d = 2.5, .u.d = 4.5 };

    /* ---- global designated initializers ---- */
    ok &= (gt.x == 0 && gt.y == 20 && gt.z == 30);
    ok &= (sizeof(garr) == 24);
    ok &= (garr[0] == 0 && garr[4] == 0 && garr[5] == 42);
    ok &= (garr2[0] == 0 && garr2[2] == 10 && garr2[3] == 20 &&
           garr2[4] == 0);
    ok &= (gover[0] == 99 && gover[1] == 2 && sizeof(gover) == 8);
    ok &= (gu.d == 3.5);
    ok &= (gch.v == 0 && gch.in[1].y == 0 && gch.in[2].x == 0 &&
           gch.in[2].y == 7);
    ok &= (ges[0].inner.x == 0 && ges[1].a == 0 && ges[1].inner.x == 9 &&
           ges[2].inner.y == 0);
    ok &= (strcmp(gmix.name, "ok") == 0 && gmix.name[2] == 0);
    ok &= (gmix.vals[0] == 0 && gmix.vals[1] == 5 && gmix.vals[2] == 0);
    ok &= (gmix.q == 0x100000002LL);
    ok &= (gmix.d == 2.5);
    ok &= (gmix.u.d == 4.5);

    /* ---- file-scope compound literals ---- */
    ok &= (gp->x == 7 && gp->y == 8);
    ok &= (ga[0] == 4 && ga[1] == 5 && ga[2] == 6);

    /* ---- local designated initializers ---- */
    ok &= (lt.x == 0 && lt.y == 20 && lt.z == 30);
    ok &= (larr[0] == 0 && larr[2] == 10 && larr[3] == 20 && larr[4] == 0);
    ok &= (sizeof(luns) == 24);
    ok &= (luns[0] == 0 && luns[5] == 42);
    ok &= (lov[0] == 99 && lov[1] == 2 && sizeof(lov) == 8);
    ok &= (strcmp(lmix.name, "ok") == 0 && lmix.name[2] == 0);
    ok &= (lmix.vals[0] == 0 && lmix.vals[1] == 5 && lmix.vals[3] == 0);
    ok &= (lmix.q == 0x100000002LL);
    ok &= (lmix.d == 2.5);
    ok &= (lmix.u.d == 4.5);

    /* ---- local compound literals ---- */
    ok &= ((Pt){ .y = 20, .x = 10 }.x == 10);
    cadd = add_pt((Pt){ 1, 2 }, (Pt){ .y = 4, .x = 3 });
    ok &= (cadd.x == 4 && cadd.y == 6);
    ok &= ((int[]){ 10, 20, 30 }[2] == 30);
    ok &= (sizeof((int[]){ 1, 2, 3 }) == 12);
    ok &= (sizeof((int[]){ [4] = 9 }) == 20);
    ok &= ((int[]){ [4] = 9 }[4] == 9);

    cp = &(Pt){ 5, 6 };
    cp->x = 9;
    ok &= (cp->x == 9 && cp->y == 6);

    r = mk_pt();
    ok &= (r.x == 11 && r.y == 12);

    sum = 0;
    for (i = 0; i < 3; i++) {
        Pt *q = &(Pt){ .x = i, .y = i * 2 };
        sum += q->x + q->y;
    }
    ok &= (sum == 9);

    return finish(ok, "M7B:INIT:PASS\n", "M7B:INIT:FAIL\n");
}
