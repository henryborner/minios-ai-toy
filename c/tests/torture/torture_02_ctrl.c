/* MiniCC M14a torture 02 - control flow, Duff's device and short-circuit
 * side effects.  100% original clean-room MIT test code.
 */
#include "tcommon.h"

static int duff_copy(char *to, const char *from, int count)
{
    int n = (count + 7) / 8;
    int copied = 0;
    switch (count % 8) {
    case 0:
        do {
            *to++ = *from++;
            copied++;
    case 7:
            *to++ = *from++;
            copied++;
    case 6:
            *to++ = *from++;
            copied++;
    case 5:
            *to++ = *from++;
            copied++;
    case 4:
            *to++ = *from++;
            copied++;
    case 3:
            *to++ = *from++;
            copied++;
    case 2:
            *to++ = *from++;
            copied++;
    case 1:
            *to++ = *from++;
            copied++;
        } while (--n > 0);
    }
    return copied;
}

static t_u64 c201(void)
{
    char src[40];
    char dst[40];
    t_u64 h = 0;
    int n;
    for (n = 0; n < 40; n++)
        src[n] = (char)('A' + (n % 26));
    for (n = 1; n <= 24; n++) {
        int i;
        int copied;
        for (i = 0; i < 40; i++)
            dst[i] = 0;
        copied = duff_copy(dst, src, n);
        T_MIX(h, copied);
        for (i = 0; i < n; i++)
            T_MIX(h, (unsigned char)dst[i]);
        T_MIX(h, (unsigned char)dst[n]);
    }
    return h;
}

static t_u64 c202(void)
{
    t_u64 h = 0;
    int i;
    for (i = 0; i < 10; i++) {
        switch (i % 4) {
        case 0:
            h += (t_u64)i;
            break;
        case 1:
            h -= 1;
            continue;
        case 2:
            h *= 2;
            break;
        default:
            h ^= (t_u64)i;
            break;
        }
        h += 100;
    }
    return h;
}

static t_u64 c203(void)
{
    t_u64 h = 0;
    long long x = -5;
    long long y = 0x100000000LL;
    int i;
    for (i = 0; i < 4; i++) {
        switch (x) {
        case -5:
            h += 1;
            break;
        default:
            h += 90;
            /* fall through */
        case 7:
            h += 2;
            break;
        case 0x100000000LL:
            h += 4;
            break;
        }
        switch (y) {
        case 0x100000000LL:
            h += 8;
            break;
        default:
            h += 16;
        }
        x++;
        y--;
    }
    switch ((long long)-1) {
    case -1:
        h += 32;
        break;
    default:
        h += 64;
    }
    return h;
}

static t_u64 c204(void)
{
    int a = 0, b = 0, c = 0;
    int r = 0;
    t_u64 h = 0;
    if (a++ && b++)
        c += 1;
    T_MIX(h, a);
    T_MIX(h, b);
    T_MIX(h, c);
    if (a && b++ && c++)
        r += 1;
    T_MIX(h, a);
    T_MIX(h, b);
    T_MIX(h, c);
    if (++a && ++b)
        r += 10;
    T_MIX(h, a);
    T_MIX(h, b);
    T_MIX(h, c);
    T_MIX(h, r);
    return h;
}

static t_u64 c205(void)
{
    long long a = 0, b = 0;
    t_u64 h = 0;
    int r = (a++ || b++);
    T_MIX(h, r);
    T_MIX(h, a);
    T_MIX(h, b);
    r = (a || b++ || a++);
    T_MIX(h, r);
    T_MIX(h, a);
    T_MIX(h, b);
    a = 0;
    r = (a++ || b++ || a++);
    T_MIX(h, r);
    T_MIX(h, a);
    T_MIX(h, b);
    return h;
}

static t_u64 c206(void)
{
    double d = 0.0;
    int r;
    t_u64 h = 0;
    r = (d > 1.0 ? (d += 1.5, 1) : (d += 2.5, 2));
    T_MIX(h, r);
    T_MIX(h, t_dbits(d));
    r = (d < 100.0 ? (d *= 2.0, 3) : (d -= 1.0, 4));
    T_MIX(h, r);
    T_MIX(h, t_dbits(d));
    return h;
}

static t_u64 c207(void)
{
    int arr[4];
    int *p = arr;
    int *q = 0;
    t_u64 h = 0;
    arr[0] = 1;
    arr[1] = 2;
    arr[2] = 3;
    arr[3] = 4;
    if (p && p[1] == 2)
        h |= 1;
    if (q && q[0])
        h |= 2;
    if (!q || q[0] == 7)
        h |= 4;
    if (p != 0 && *(p + 2) == 3)
        h |= 8;
    if (q == 0 ? 0 : *q)
        h |= 16;
    if (q == 0 ? 1 : *q)
        h |= 32;
    return h;
}

static int side_a, side_b, side_c;

static int bump(int which)
{
    if (which == 0)
        side_a++;
    else if (which == 1)
        side_b++;
    else
        side_c++;
    return which + 1;
}

static t_u64 c208(void)
{
    t_u64 h = 0;
    int x, y;
    for (x = -2; x <= 2; x++) {
        for (y = -2; y <= 2; y++) {
            side_a = side_b = side_c = 0;
            if ((x < 0 && bump(0)) || (y < 0 && bump(1)) ||
                (x + y == 0 && bump(2))) {
                h += 1;
            } else if (x > 0 ? (y > 0 ? bump(0) : bump(1)) : bump(2)) {
                h += 2;
            }
            T_MIX(h, side_a);
            T_MIX(h, side_b);
            T_MIX(h, side_c);
        }
    }
    return h;
}

static t_u64 c209(void)
{
    int i = 1;
    int a;
    t_u64 h = 0;
    a = (i++, i += 2, i * 3);
    T_MIX(h, a);
    T_MIX(h, i);
    a = (i = 5, i--, i > 3 ? 7 : 9);
    T_MIX(h, a);
    T_MIX(h, i);
    {
        int j;
        int s = 0;
        for (j = 0, i = 10; j < 3; j++, i--)
            s += j * i;
        T_MIX(h, s);
        T_MIX(h, i);
    }
    return h;
}

static t_u64 c210(void)
{
    int i = 99;
    int s = 0;
    t_u64 h = 0;
    for (int i = 0; i < 4; i++) {
        s += i;
    }
    T_MIX(h, s);
    T_MIX(h, i);
    {
        int i = 7;
        for (int i = 10; i < 13; i++)
            s += i;
        T_MIX(h, i);
    }
    T_MIX(h, s);
    return h;
}

static t_u64 c211(void)
{
    int h = 0;
    goto second;
first:
    h += 1;
    goto inner;
second:
    h += 10;
    {
        h += 100;
        goto first;
    }
inner:
    h += 1000;
    {
        int x = 5;
        if (x == 5)
            goto deep;
        h += 10000;
    deep:
        h += x;
    }
    return (t_u64)h;
}

static t_u64 c212(void)
{
    int i = 0;
    int h = 0;
loop:
    h += i;
    i++;
    if (i < 10)
        goto loop;
    h += 1000;
    return (t_u64)h;
}

static t_u64 c213(void)
{
    int total = 0;
    int i;
    t_u64 h = 0;
    for (i = 0; i < 6; i++) {
        int n = i + 1;
        int v[n];
        int j;
        for (j = 0; j < n; j++)
            v[j] = j * j;
        total += v[n - 1];
        if (i == 3)
            goto out;
    }
    total += 1000;
out:
    T_MIX(h, total);
    T_MIX(h, i);
    return h;
}

static t_u64 c214(void)
{
    int i = 0;
    int h = 0;
    while (i < 10) {
        i++;
        if (i == 2)
            continue;
        if (i == 8)
            break;
        h += i * 3;
        h ^= i;
    }
    T_MIX(h, i);
    return (t_u64)h;
}

static t_u64 c215(void)
{
    t_u64 h = 0;
    int i;
    for (i = 0; i < 5; i++) {
        switch (i) {
        case 0:
            h += 1;
        case 1:
            h += 2;
            break;
        case 2:
            h += 4;
        case 3:
            h += 8;
        default:
            h += 16;
        }
        h += 100;
    }
    return h;
}

static t_u64 c216(void)
{
    t_u64 h = 0;
    int i, j;
    for (i = 0; i < 4; i++) {
        for (j = 0; j < 4; j++) {
            if (i * j == 6)
                goto next_i;
            h += (t_u64)(i * 10 + j);
        }
    next_i:
        h += 1;
    }
    return h;
}

static t_u64 c217(void)
{
    int i = 0;
    int h = 0;
    do {
        i++;
        h += i;
    } while (i < 5 && (h += 100) > 0);
    for (;;) {
        h += 7;
        if (h > 500)
            break;
        if (h % 2 == 0)
            continue;
        h++;
    }
    return (t_u64)h;
}

static t_u64 c218(void)
{
    int x = 0, y = 0;
    int r;
    t_u64 h = 0;
    r = (x = 1) || (y = 1);
    T_MIX(h, r);
    T_MIX(h, x);
    T_MIX(h, y);
    r = 0 + ((x = 0) && (y = 2));
    T_MIX(h, r);
    T_MIX(h, x);
    T_MIX(h, y);
    r = x ? (y = 3) : (y = 4);
    T_MIX(h, r);
    T_MIX(h, y);
    r = (x || (y = 5)) + ((y = 6) ? 10 : 20);
    T_MIX(h, r);
    T_MIX(h, y);
    r = (x && y) ? ((y = 7), 30) : ((y = 8), 40);
    T_MIX(h, r);
    T_MIX(h, y);
    return h;
}

int main(void)
{
    T_CASE(201, c201());
    T_CASE(202, c202());
    T_CASE(203, c203());
    T_CASE(204, c204());
    T_CASE(205, c205());
    T_CASE(206, c206());
    T_CASE(207, c207());
    T_CASE(208, c208());
    T_CASE(209, c209());
    T_CASE(210, c210());
    T_CASE(211, c211());
    T_CASE(212, c212());
    T_CASE(213, c213());
    T_CASE(214, c214());
    T_CASE(215, c215());
    T_CASE(216, c216());
    T_CASE(217, c217());
    T_CASE(218, c218());
    t_done(2);
    return 0;
}
