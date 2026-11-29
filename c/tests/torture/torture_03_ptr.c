/* MiniCC M14a torture 03 - complex declarators, arrays and pointer
 * arithmetic.  100% original clean-room MIT test code.
 */
#include "tcommon.h"

struct S3 { char a[3]; };
struct S5 { char a[5]; };
struct S7 { char a[7]; };
struct S12 { int a; int b; char c[4]; };
struct S20 { int a; char b[16]; };

static int add(int a, int b) { return a + b; }
static int sub(int a, int b) { return a - b; }
static int mul(int a, int b) { return a * b; }
static int rem(int a, int b) { return a % b; }

static int (*pick_op(int which))(int, int)
{
    if (which == 0)
        return add;
    if (which == 1)
        return sub;
    if (which == 2)
        return mul;
    return rem;
}

static int rowbuf[4] = { 10, 20, 30, 40 };

static int (*get_row(void))[4]
{
    return &rowbuf;
}

static t_u64 c301(void)
{
    int arr[8];
    t_u64 h = 0;
    int i;
    for (i = 0; i < 8; i++)
        arr[i] = i * i + 1;
    T_MIX(h, 3[arr]);
    T_MIX(h, (i - 3)[arr]);
    T_MIX(h, arr[5]);
    T_MIX(h, 5[arr]);
    T_MIX(h, *(arr + 2));
    T_MIX(h, *(2 + arr));
    T_MIX(h, arr[1] + 1[arr]);
    return h;
}

static t_u64 c302(void)
{
    int arr[10];
    int *p = arr + 7;
    t_u64 h = 0;
    int i;
    for (i = 0; i < 10; i++)
        arr[i] = i * 11 + 3;
    T_MIX(h, p[-3]);
    T_MIX(h, p[-7]);
    T_MIX(h, p[2]);
    T_MIX(h, (-1)[p]);
    T_MIX(h, (-2)[p]);
    T_MIX(h, *(p - 5));
    return h;
}

static t_u64 c303(void)
{
    struct S3 a3[8];
    struct S5 a5[8];
    struct S7 a7[8];
    struct S12 a12[8];
    struct S20 a20[8];
    t_u64 h = 0;
    int i;
    for (i = 0; i < 8; i++) {
        a3[i].a[1] = (char)i;
        a5[i].a[2] = (char)i;
        a7[i].a[3] = (char)i;
        a12[i].a = i * 10;
        a12[i].b = i * 20;
        a20[i].a = i * 30;
    }
    T_MIX(h, sizeof(struct S3));
    T_MIX(h, sizeof(struct S5));
    T_MIX(h, sizeof(struct S7));
    T_MIX(h, sizeof(struct S12));
    T_MIX(h, sizeof(struct S20));
    T_MIX(h, &a3[6] - &a3[1]);
    T_MIX(h, &a5[6] - &a5[1]);
    T_MIX(h, &a7[6] - &a7[1]);
    T_MIX(h, &a12[6] - &a12[1]);
    T_MIX(h, &a20[6] - &a20[1]);
    T_MIX(h, (char *)&a3[6] - (char *)&a3[1]);
    T_MIX(h, (char *)&a7[6] - (char *)&a7[1]);
    T_MIX(h, a3[5].a[1]);
    T_MIX(h, a12[4].b);
    T_MIX(h, a20[7].a);
    return h;
}

static t_u64 c304(void)
{
    int m[3][5];
    int (*row)[5] = m;
    t_u64 h = 0;
    int i, j;
    for (i = 0; i < 3; i++)
        for (j = 0; j < 5; j++)
            m[i][j] = i * 10 + j;
    T_MIX(h, row[1][2]);
    T_MIX(h, *(*(row + 2) + 4));
    T_MIX(h, sizeof(*row));
    T_MIX(h, (*(row + 2))[1]);
    T_MIX(h, (&m[0][0])[7]);
    T_MIX(h, *(*row + 3));
    return h;
}

static t_u64 c305(void)
{
    int a[2][3][4];
    int (*p)[3][4] = a;
    t_u64 h = 0;
    int i, j, k;
    for (i = 0; i < 2; i++)
        for (j = 0; j < 3; j++)
            for (k = 0; k < 4; k++)
                a[i][j][k] = i * 100 + j * 10 + k;
    T_MIX(h, a[1][2][3]);
    T_MIX(h, *(*(*(a + 1) + 2) + 3));
    T_MIX(h, sizeof(a));
    T_MIX(h, sizeof(a[0]));
    T_MIX(h, sizeof(a[0][0]));
    T_MIX(h, p[1][0][1]);
    T_MIX(h, (**p)[2]);
    T_MIX(h, *(int *)p + 5);
    return h;
}

static t_u64 c306(void)
{
    int (*ops[4])(int, int) = { add, sub, mul, rem };
    t_u64 h = 0;
    int i;
    for (i = 0; i < 4; i++) {
        T_MIX(h, ops[i](9, 4));
        T_MIX(h, (*ops[i])(-9, 4));
    }
    T_MIX(h, (*ops[0])(1, 2));
    T_MIX(h, (*ops[1])(5, 6));
    return h;
}

static t_u64 c307(void)
{
    t_u64 h = 0;
    int (*fp)(int, int) = pick_op(0);
    T_MIX(h, fp(7, 3));
    fp = pick_op(1);
    T_MIX(h, fp(7, 3));
    T_MIX(h, pick_op(2)(7, 3));
    T_MIX(h, (*pick_op(3))(7, 3));
    return h;
}

static t_u64 c308(void)
{
    int (*(*pf)(void))[4] = get_row;
    t_u64 h = 0;
    T_MIX(h, (*pf())[2]);
    T_MIX(h, (*(*pf)())[3]);
    T_MIX(h, (*(*get_row)())[0]);
    T_MIX(h, sizeof(*pf()));
    return h;
}

static t_u64 c309(void)
{
    int i = 5;
    int arr[4] = { 1, 2, 3, 4 };
    t_u64 h = 0;
    T_MIX(h, sizeof(i++));
    T_MIX(h, i);
    T_MIX(h, sizeof(arr[0]++));
    T_MIX(h, arr[0]);
    T_MIX(h, sizeof(++i));
    T_MIX(h, i);
    T_MIX(h, sizeof(arr[2] + i));
    return h;
}

static t_u64 c310(void)
{
    int x = 1;
    int * const p = &x;
    const int y = 9;
    const int *q = &y;
    const int * const r = &y;
    t_u64 h = 0;
    *p = 5;
    q = &x;
    T_MIX(h, *p);
    T_MIX(h, *q);
    T_MIX(h, *r);
    x = 12;
    T_MIX(h, *p);
    T_MIX(h, *q);
    return h;
}

static t_u64 c311(void)
{
    int x = 0x1234;
    void *v = &x;
    int *ip = (int *)v;
    char *cp = (char *)v;
    struct S3 s;
    void *vs = &s;
    t_u64 h = 0;
    *ip += 1;
    T_MIX(h, x);
    T_MIX(h, (unsigned char)cp[0]);
    T_MIX(h, (unsigned char)cp[1]);
    cp[0] = 0x7F;
    T_MIX(h, x);
    ((struct S3 *)vs)->a[1] = 42;
    T_MIX(h, s.a[1]);
    T_MIX(h, (int *)(void *)0 == 0);
    return h;
}

static t_u64 c312(void)
{
    t_u64 h = 0;
    int (*fp)(int, int) = add;
    T_MIX(h, (&add)(2, 3));
    T_MIX(h, (*add)(4, 5));
    T_MIX(h, (***add)(6, 7));
    T_MIX(h, fp(8, 9));
    T_MIX(h, (**fp)(1, 2));
    T_MIX(h, (&*&*fp)(3, 4));
    return h;
}

static t_u64 c313(void)
{
    char ca[10];
    short sa[10];
    int ia[10];
    long long la[10];
    t_u64 h = 0;
    char *cp = ca + 3;
    short *sp = sa + 3;
    int *ip = ia + 3;
    long long *lp = la + 3;
    T_MIX(h, cp - ca);
    T_MIX(h, sp - sa);
    T_MIX(h, ip - ia);
    T_MIX(h, lp - la);
    T_MIX(h, (char *)(sp + 2) - (char *)sp);
    T_MIX(h, (char *)(ip + 2) - (char *)ip);
    T_MIX(h, (char *)(lp + 2) - (char *)lp);
    T_MIX(h, &sa[5] - &sa[2]);
    T_MIX(h, &ia[7] - &ia[1]);
    return h;
}

static t_u64 c314(void)
{
    int a[6];
    int *p = &a[1];
    int *q = &a[4];
    t_u64 h = 0;
    T_MIX(h, p < q);
    T_MIX(h, q > p);
    T_MIX(h, p == q);
    T_MIX(h, p != q);
    T_MIX(h, p <= p);
    T_MIX(h, q >= q);
    T_MIX(h, p + 3 == q);
    T_MIX(h, p > q);
    return h;
}

static t_u64 c315(void)
{
    int x = 7;
    int *p = &x;
    int arr[3];
    t_u64 h = 0;
    arr[0] = 1;
    arr[1] = 2;
    arr[2] = 3;
    T_MIX(h, &x == p);
    T_MIX(h, &*p == p);
    T_MIX(h, *&x == x);
    T_MIX(h, arr == &arr[0]);
    T_MIX(h, &arr[1] - &arr[0]);
    T_MIX(h, &arr[2] == arr + 2);
    T_MIX(h, *p + arr[1]);
    return h;
}

static t_u64 c316(void)
{
    int x = 7;
    int *p = &x;
    int **pp = &p;
    int ***ppp = &pp;
    t_u64 h = 0;
    ***ppp = 9;
    T_MIX(h, x);
    **pp += 1;
    T_MIX(h, x);
    *p *= 2;
    T_MIX(h, x);
    T_MIX(h, ***ppp);
    T_MIX(h, **pp);
    T_MIX(h, *p);
    return h;
}

static t_u64 c317(void)
{
    int a = 1, b = 2, c = 3;
    int *v[3];
    int **w = v;
    int *tmp;
    t_u64 h = 0;
    v[0] = &a;
    v[1] = &b;
    v[2] = &c;
    T_MIX(h, *w[0]);
    T_MIX(h, *w[2]);
    tmp = w[0];
    w[0] = w[2];
    w[2] = tmp;
    T_MIX(h, *w[0]);
    T_MIX(h, *w[2]);
    T_MIX(h, **(w + 1));
    *v[1] = 22;
    T_MIX(h, b);
    return h;
}

static t_u64 c318(void)
{
    const char *s = "abc" "def";
    char buf[8] = "hi";
    char arr[] = "hello";
    t_u64 h = 0;
    int n = 0;
    T_MIX(h, sizeof("abc"));
    T_MIX(h, sizeof("abcdef"));
    T_MIX(h, sizeof(buf));
    T_MIX(h, sizeof(arr));
    T_MIX(h, s[2]);
    T_MIX(h, s[5]);
    T_MIX(h, buf[1]);
    T_MIX(h, arr[4]);
    while (s[n] != '\0')
        n++;
    T_MIX(h, n);
    T_MIX(h, arr == &arr[0]);
    return h;
}

int main(void)
{
    T_CASE(301, c301());
    T_CASE(302, c302());
    T_CASE(303, c303());
    T_CASE(304, c304());
    T_CASE(305, c305());
    T_CASE(306, c306());
    T_CASE(307, c307());
    T_CASE(308, c308());
    T_CASE(309, c309());
    T_CASE(310, c310());
    T_CASE(311, c311());
    T_CASE(312, c312());
    T_CASE(313, c313());
    T_CASE(314, c314());
    T_CASE(315, c315());
    T_CASE(316, c316());
    T_CASE(317, c317());
    T_CASE(318, c318());
    t_done(3);
    return 0;
}
