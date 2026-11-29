/* MiniCC milestone M7d: C99 VLAs, flexible array members, inline, restrict
 * and __func__.  Runs in the MiniOS guest and prints M7D:VLA:PASS. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <minios.h>

static int finish(int ok, const char *pass, const char *fail)
{
    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

/* ---- (1) inline / restrict / __func__ -------------------------------- */

static inline int add_inline(int a, int b)
{
    return a + b;
}

inline int mul_plain(int a, int b)
{
    return a * b;
}

static int rcopy(int *restrict dst, const int *restrict src, int n)
{
    int i;
    int sum = 0;
    for (i = 0; i < n; i++) {
        dst[i] = src[i];
        sum += dst[i];
    }
    return sum;
}

static int func_name_value(void)
{
    if (strcmp(__func__, "func_name_value") != 0)
        return 0;
    if (sizeof(__func__) != 16)
        return 0;
    if (sizeof(__func__) != strlen("func_name_value") + 1)
        return 0;
    return 1;
}

/* ---- (2) 1D VLAs ------------------------------------------------------ */

static int sum1d(int n)
{
    int a[n];
    int i;
    int s = 0;
    for (i = 0; i < n; i++)
        a[i] = i * 3;
    for (i = 0; i < n; i++)
        s += a[i];
    return s;
}

static int vla_1d(void)
{
    int n = 7;
    int a[n];
    int *p = a;
    int *q = &a[5];
    int i;

    if (sizeof(a) != n * (int)sizeof(int))
        return 0;
    if (sizeof(a) != 28)
        return 0;
    if (sizeof(int[n]) != 28)
        return 0;
    for (i = 0; i < n; i++)
        a[i] = i + 1;
    if (a[6] != 7)
        return 0;
    if (*(a + 2) != 3)
        return 0;
    if (q - p != 5)
        return 0;
    if (q[-1] != 5)
        return 0;
    p++;
    if (*p != 2)
        return 0;
    return 1;
}

/* 100 iterations x 2048 bytes = 200 KB of VLA traffic through a 64 KB stack.
 * This only survives if block exit restores ESP on every iteration. */
static int vla_loop(int n)
{
    int i;
    int guard = 0x13572468;
    int sum = 0;

    for (i = 0; i < 100; i++) {
        int a[n];
        int j;
        for (j = 0; j < n; j++)
            a[j] = j;
        sum += a[0] + a[n - 1];
        a[0] = i;
        if (a[0] != i)
            return 0;
    }
    if (guard != 0x13572468)
        return 0;
    return sum;
}

/* break, continue and goto must undo the dynamic allocation too. */
static int vla_control(int n)
{
    int i;
    int sum = 0;

    for (i = 0; i < 10; i++) {
        int a[n];
        a[0] = i;
        if (i == 4) {
            sum += a[0];
            continue;
        }
        if (i == 6) {
            sum += a[0];
            break;
        }
        sum += a[0] * 10;
    }

    {
        int a[n];
        a[n - 1] = 99;
        if (a[n - 1] == 99)
            goto after_vla;
        return 0;
    }
after_vla:
    sum += 1;
    {
        int b[n];
        b[0] = 7;
        sum += b[0];
    }
    return sum;
}

/* ---- (3) 2D VLAs and VLA parameters ----------------------------------- */

static int sum2d(int r, int c, int a[r][c])
{
    int i;
    int j;
    int s = 0;
    for (i = 0; i < r; i++)
        for (j = 0; j < c; j++)
            s += a[i][j];
    return s;
}

static int vla_2d(int r, int c)
{
    int m[r][c];
    int (*row)[c] = m;
    int i;
    int j;
    int s;
    int flat = 0;

    if (sizeof(m) != r * c * (int)sizeof(int))
        return 0;
    if (sizeof(m[0]) != c * (int)sizeof(int))
        return 0;
    if (sizeof(*row) != sizeof(m[0]))
        return 0;

    for (i = 0; i < r; i++)
        for (j = 0; j < c; j++)
            m[i][j] = i * 10 + j;

    if (r > 2 && c > 3 && m[2][3] != 23)
        return 0;
    if (r > 1 && c > 2 && row[1][2] != 12)
        return 0;
    if (row + 1 != m + 1)
        return 0;
    row++;
    if (row - m != 1)
        return 0;
    if (row[0][0] != 10)
        return 0;
    row--;
    if (row[0][1] != 1)
        return 0;

    for (i = 0; i < r; i++)
        for (j = 0; j < c; j++)
            flat += (&m[0][0])[i * c + j];
    s = sum2d(r, c, m);
    if (s != flat)
        return 0;
    if (s != 10 * c * (r * (r - 1) / 2) + r * (c * (c - 1) / 2))
        return 0;
    return 1;
}

/* A VLA declared once and reused across helper calls. */
static int vla_nested(int n)
{
    int a[n];
    int i;
    for (i = 0; i < n; i++)
        a[i] = i * i;
    {
        int b[n];
        for (i = 0; i < n; i++)
            b[i] = a[n - 1 - i];
        if (b[0] != a[n - 1])
            return 0;
        if (sizeof(b) != sizeof(a))
            return 0;
    }
    return a[n - 1] == (n - 1) * (n - 1);
}

/* ---- (4) Flexible array members --------------------------------------- */

struct Packet {
    int len;
    char data[];
};

static int fam_test(int n)
{
    struct Packet *p;
    int ok = 1;

    if (sizeof(struct Packet) != 4)
        ok = 0;
    p = (struct Packet *)malloc(sizeof(struct Packet) + (unsigned int)n);
    if (!p)
        return 0;
    p->len = n;
    memset(p->data, 'x', (size_t)n);
    p->data[0] = 'A';
    p->data[n - 1] = 'Z';
    if (p->len != n)
        ok = 0;
    if (p->data[0] != 'A' || p->data[n - 1] != 'Z')
        ok = 0;
    if (p->data[3] != 'x')
        ok = 0;
    if ((char *)p + 4 != p->data)
        ok = 0;
    free(p);
    return ok;
}

int main(void)
{
    int ok = 1;
    int src[4];
    int dst[4];
    int i;

    ok &= (add_inline(20, 22) == 42);
    ok &= (mul_plain(6, 7) == 42);
    ok &= func_name_value();

    for (i = 0; i < 4; i++)
        src[i] = i + 1;
    ok &= (rcopy(dst, src, 4) == 10);
    ok &= (dst[3] == 4);

    ok &= (sum1d(7) == 63);
    ok &= vla_1d();
    ok &= (vla_loop(512) == 100 * 511);
    ok &= (vla_control(256) == 128);
    ok &= vla_2d(3, 4);
    ok &= vla_2d(5, 2);
    ok &= vla_nested(64);
    ok &= fam_test(37);

    return finish(ok, "M7D:VLA:PASS\n", "M7D:VLA:FAIL\n");
}
