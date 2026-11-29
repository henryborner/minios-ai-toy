/* MiniCC M14a torture corpus - shared helpers.
 *
 * 100% original clean-room MIT test code.
 *
 * Every torture batch prints deterministic `CASE <id>: <value>` lines.  The
 * exact same text must come out of the host Clang -std=c23 build and out of
 * the MiniCC-built UMP1 binary running inside MiniOS, so the helper never
 * uses printf: the compiler front end + integer/FP codegen is the thing under
 * test, not the host C library formatter.
 */
#ifndef TCOMMON_H
#define TCOMMON_H

#ifdef __MINICC__
#include <minios.h>
#else
#include <stdio.h>
#endif

typedef unsigned long long t_u64;

static char t_buf[256];
static unsigned int t_len;

static void t_flush(void)
{
#ifdef __MINICC__
    if (t_len)
        minios_serial_write(t_buf, t_len);
#else
    if (t_len)
        fwrite(t_buf, 1u, t_len, stdout);
    fflush(stdout);
#endif
    t_len = 0;
}

static void t_putc(char c)
{
    if (t_len + 1u >= sizeof(t_buf)) {
        t_flush();
    }
    t_buf[t_len++] = c;
}

static void t_puts(const char *s)
{
    while (*s)
        t_putc(*s++);
}

static void t_udec(t_u64 v)
{
    char tmp[24];
    int n = 0;
    if (v == 0) {
        t_putc('0');
        return;
    }
    while (v != 0) {
        tmp[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    while (n > 0)
        t_putc(tmp[--n]);
}

static void t_hex16(t_u64 v)
{
    static const char digits[] = "0123456789abcdef";
    int i;
    for (i = 15; i >= 0; i--) {
        t_putc(digits[(unsigned int)((v >> (i * 4)) & 15u)]);
    }
}

static void t_case(t_u64 id, t_u64 value)
{
    t_puts("CASE ");
    t_udec(id);
    t_puts(": ");
    t_hex16(value);
    t_putc('\n');
    t_flush();
}

static void t_case_s(t_u64 id, const char *s)
{
    t_puts("CASE ");
    t_udec(id);
    t_puts(": [");
    t_puts(s);
    t_puts("]\n");
    t_flush();
}

static void t_done(t_u64 n)
{
    t_puts("DONE ");
    t_udec(n);
    t_putc('\n');
    t_flush();
}

/* Deterministic 64-bit mix; unsigned wrapping is well defined. */
#define T_MIX(h, v) ((h) = ((h) ^ (t_u64)(v)) * 0x100000001B3ULL)
#define T_CASE(id, v) t_case((id), (v))
#define T_CASE_S(id, s) t_case_s((id), (s))

/* Exact IEEE-754 bit view (both targets are little-endian). */
static t_u64 t_dbits(double d)
{
    union {
        double d;
        t_u64 u;
    } v;
    v.d = d;
    return v.u;
}

static t_u64 t_fbits(float f)
{
    union {
        float f;
        unsigned int u;
    } v;
    v.f = f;
    return (t_u64)v.u;
}

#endif /* TCOMMON_H */
