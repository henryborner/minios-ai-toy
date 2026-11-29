/* MiniCC M11b runtime test - ISO C23 <setjmp.h>, <time.h> and <signal.h>.
 *
 * Compiled by MiniCC and executed inside MiniOS by c/tests/minicc_test.py.
 * Exercises setjmp/longjmp (including deep multi-function unwinding, volatile
 * locals and repeated jumps), the complete <time.h> calendar API and the
 * <signal.h> handler table including abort() interception via longjmp().
 * The final PASS token is emitted over COM1.
 * 100% original MIT test code.
 */
#include <setjmp.h>
#include <time.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <minios.h>

static int ok = 1;

static void ck(int cond)
{
    if (!cond)
        ok = 0;
}

#define CHECK(c) ck(!!(c))

/* ------------------------------------------------------------------ */
/* <setjmp.h>                                                          */
/* ------------------------------------------------------------------ */

static jmp_buf env;
static volatile int unwind_marker;
static volatile int handler_calls;

static int deep3(void)
{
    unwind_marker = 300;
    longjmp(env, 500);
    return -1;
}

static int deep2(void)
{
    unwind_marker = 200;
    return deep3() + 1;
}

static int deep1(void)
{
    unwind_marker = 100;
    return deep2() + 1;
}

static void test_setjmp(void)
{
    int r;

    /* ISO C 7.13.2.1: the initial return value is 0. */
    r = setjmp(env);
    CHECK(r == 0);

    /* longjmp(env, 42) resumes setjmp with 42. */
    r = setjmp(env);
    if (r == 0)
        longjmp(env, 42);
    CHECK(r == 42);

    /* longjmp(env, 0) must resume with 1, never 0. */
    r = setjmp(env);
    if (r == 0)
        longjmp(env, 0);
    CHECK(r == 1);

    /* Deep unwind through three frames: volatile locals in this frame keep
     * their values, the frame pointer / callee-saved registers and the stack
     * pointer are restored and execution continues normally afterwards. */
    {
        volatile int keep = 11;
        volatile int stage = 0;

        r = setjmp(env);
        if (r == 0) {
            stage = 1;
            keep = 22;
            (void)deep1();
            CHECK(0); /* deep1() never returns */
        } else {
            CHECK(r == 500);
            CHECK(keep == 22);
            CHECK(stage == 1);
            CHECK(unwind_marker == 300);
        }
        /* Another call proves esp/ebp/ebx/esi/edi survived the jump. */
        {
            int a[4] = {1, 2, 3, 4};
            int i;
            int sum = 0;
            for (i = 0; i < 4; i++)
                sum += a[i];
            CHECK(sum == 10);
        }
    }

    /* Scalar initializer form (M12a): `volatile int rv = setjmp(env);` must
     * behave exactly like the assignment form.  longjmp() restores ESP, so
     * the initializer may not leave its destination address on the stack. */
    {
        volatile int rv = setjmp(env);
        if (rv == 0)
            longjmp(env, 321);
        CHECK(rv == 321);
    }

    /* Repeated longjmps from a loop. */
    {
        volatile int i;
        for (i = 0; i < 5; i++) {
            r = setjmp(env);
            if (r == 0)
                longjmp(env, (int)i + 1);
            CHECK(r == (int)i + 1);
        }
    }
}

/* ------------------------------------------------------------------ */
/* <signal.h>                                                          */
/* ------------------------------------------------------------------ */

static void handler_abrt(int sig)
{
    handler_calls++;
    CHECK(sig == SIGABRT);
}

static void handler_jump(int sig)
{
    handler_calls++;
    longjmp(env, 7);
}

static void test_signal(void)
{
    void (*prev)(int);
    int r;

    CHECK(sizeof(sig_atomic_t) == 4);
    CHECK(SIGINT == 2 && SIGILL == 4 && SIGABRT == 6 && SIGFPE == 8 &&
          SIGSEGV == 11 && SIGTERM == 15);

    /* A handler that returns: raise() returns 0 and the slot is reset to
     * SIG_DFL before the call (ISO C 7.14.1.1p3). */
    handler_calls = 0;
    prev = signal(SIGABRT, handler_abrt);
    CHECK(prev == SIG_DFL);
    CHECK(raise(SIGABRT) == 0);
    CHECK(handler_calls == 1);
    prev = signal(SIGABRT, SIG_IGN);
    CHECK(prev == SIG_DFL);

    /* SIG_IGN swallows the signal. */
    CHECK(signal(SIGTERM, SIG_IGN) == SIG_DFL);
    CHECK(raise(SIGTERM) == 0);
    CHECK(raise(SIGTERM) == 0);

    /* Restore the defaults used below. */
    CHECK(signal(SIGABRT, SIG_DFL) == SIG_IGN);
    CHECK(signal(SIGTERM, SIG_DFL) == SIG_IGN);

    /* A longjmp() out of a handler unwinds raise() completely. */
    handler_calls = 0;
    r = setjmp(env);
    if (r == 0) {
        prev = signal(SIGINT, handler_jump);
        CHECK(prev == SIG_DFL);
        CHECK(raise(SIGINT) == 0); /* longjmps back to setjmp */
        CHECK(0);
    } else {
        CHECK(r == 7);
        CHECK(handler_calls == 1);
    }
    /* raise() reset the SIGINT slot to SIG_DFL before entering the handler. */
    CHECK(signal(SIGINT, SIG_IGN) == SIG_DFL);
    CHECK(signal(SIGINT, SIG_DFL) == SIG_IGN);

    /* abort() raises SIGABRT first, so a handler may recover with longjmp
     * (ISO C 7.24.4.1); the slot is SIG_DFL again afterwards. */
    handler_calls = 0;
    r = setjmp(env);
    if (r == 0) {
        CHECK(signal(SIGABRT, handler_jump) == SIG_DFL);
        abort();
        CHECK(0); /* abort() never returned */
    } else {
        CHECK(r == 7);
        CHECK(handler_calls == 1);
    }
    CHECK(signal(SIGABRT, SIG_IGN) == SIG_DFL);
    CHECK(signal(SIGABRT, SIG_DFL) == SIG_IGN);

    /* Invalid signal numbers are rejected. */
    errno = 0;
    CHECK(signal(0, handler_abrt) == SIG_ERR);
    CHECK(errno == EINVAL);
    errno = 0;
    CHECK(signal(32, handler_abrt) == SIG_ERR);
    CHECK(errno == EINVAL);
    errno = 0;
    CHECK(signal(-1, handler_abrt) == SIG_ERR);
    CHECK(errno == EINVAL);
    CHECK(raise(0) == -1);
    CHECK(raise(-3) == -1);
    CHECK(raise(32) == -1);
    CHECK(raise(99) == -1);
}

/* ------------------------------------------------------------------ */
/* <time.h>                                                            */
/* ------------------------------------------------------------------ */

static void check_date(time_t t, int year, int mon, int mday, int hour,
                       int min, int sec, int wday, int yday)
{
    struct tm tm;
    struct tm *g = gmtime_r(&t, &tm);

    CHECK(g == &tm);
    CHECK(tm.tm_year == year - 1900);
    CHECK(tm.tm_mon == mon - 1);
    CHECK(tm.tm_mday == mday);
    CHECK(tm.tm_hour == hour);
    CHECK(tm.tm_min == min);
    CHECK(tm.tm_sec == sec);
    CHECK(tm.tm_wday == wday);
    CHECK(tm.tm_yday == yday);
    CHECK(tm.tm_isdst == 0);
    /* Round-trip through timegm() must reproduce the exact time_t. */
    CHECK(timegm(&tm) == t);
}

static void test_time(void)
{
    struct timespec ts;
    struct tm tm;
    struct tm *g;
    char buf[128];
    char tiny[8];
    time_t t;
    time_t tloc;

    CHECK(sizeof(time_t) == 8);
    CHECK(sizeof(clock_t) == 4);
    CHECK(sizeof(struct timespec) == 12);
    CHECK(sizeof(struct tm) == 36);
    CHECK(CLOCKS_PER_SEC == 1000L);
    CHECK(TIME_UTC == 1 && TIME_MONOTONIC == 2);

    /* clock() advances with the millisecond uptime counter. */
    {
        clock_t c0 = clock();
        clock_t c1;
        uint32_t now;

        minios_sleep_ms(20);
        c1 = clock();
        now = minios_ticks_ms();
        CHECK(c1 >= c0);
        CHECK(c1 - c0 >= 10);
        CHECK((uint32_t)c1 <= now);
        CHECK(now - (uint32_t)c1 < 100);
    }

    /* time() returns the anchored epoch and stores through tloc. */
    tloc = 0;
    t = time(&tloc);
    CHECK(t == tloc);
    CHECK(t >= 1700000000LL);
    CHECK(time(NULL) >= t);
    CHECK(time(NULL) - t < 10);

    /* timespec_get(): TIME_UTC and TIME_MONOTONIC (C23). */
    memset(&ts, 0, sizeof(ts));
    CHECK(timespec_get(&ts, TIME_UTC) == TIME_UTC);
    CHECK(ts.tv_sec >= 1700000000LL);
    CHECK(ts.tv_nsec >= 0 && ts.tv_nsec < 1000000000L);
    memset(&ts, 0, sizeof(ts));
    CHECK(timespec_get(&ts, TIME_MONOTONIC) == TIME_MONOTONIC);
    CHECK(ts.tv_sec >= 0 && ts.tv_sec < 1000000LL);
    CHECK(ts.tv_nsec >= 0 && ts.tv_nsec < 1000000000L);
    CHECK(timespec_get(&ts, 0) == 0);
    CHECK(timespec_get(&ts, 12345) == 0);

    /* difftime() returns exact whole seconds for integral inputs. */
    CHECK(difftime(1704067290LL, 1704067200LL) == 90.0);
    CHECK(difftime(0LL, 86400LL) == -86400.0);
    CHECK(difftime(1709164800LL, 951782400LL) == 757382400.0);

    /* Gregorian calendar: leap years 2000/2024, non-leap 1900/2100. */
    check_date(0LL, 1970, 1, 1, 0, 0, 0, 4, 0);          /* Thu */
    check_date(951782400LL, 2000, 2, 29, 0, 0, 0, 2, 59); /* Tue leap day */
    check_date(1709164800LL, 2024, 2, 29, 0, 0, 0, 4, 59);/* Thu leap day */
    check_date(1795737600LL, 2026, 11, 27, 0, 0, 0, 5, 330); /* Fri */
    check_date(-2208988800LL, 1900, 1, 1, 0, 0, 0, 1, 0); /* Mon pre-epoch */
    check_date(-1LL, 1969, 12, 31, 23, 59, 59, 3, 364);   /* Wed */
    check_date(4102444800LL, 2100, 1, 1, 0, 0, 0, 5, 0);
    check_date(4107542400LL, 2100, 3, 1, 0, 0, 0, 1, 59);

    /* gmtime()/localtime() return pointers to static storage. */
    t = 951782400LL;
    g = gmtime(&t);
    CHECK(g != NULL);
    CHECK(g->tm_year == 100 && g->tm_mon == 1 && g->tm_mday == 29);
    CHECK(g->tm_wday == 2);
    g = localtime(&t);
    CHECK(g != NULL);
    CHECK(g->tm_year == 100 && g->tm_mon == 1 && g->tm_mday == 29);
    CHECK(localtime_r(&t, &tm) == &tm);
    CHECK(tm.tm_year == 100 && tm.tm_mday == 29);
    CHECK(gmtime_r(NULL, &tm) == NULL);
    CHECK(localtime_r(&t, NULL) == NULL);

    /* mktime() normalisation: tm_sec = 90 adds exactly 1m30s. */
    tm.tm_year = 124;
    tm.tm_mon = 0;
    tm.tm_mday = 1;
    tm.tm_hour = 0;
    tm.tm_min = 0;
    tm.tm_sec = 0;
    tm.tm_wday = 0;
    tm.tm_yday = 0;
    tm.tm_isdst = 0;
    t = mktime(&tm);
    CHECK(t == 1704067200LL);
    CHECK(tm.tm_wday == 1); /* 2024-01-01 was a Monday */
    CHECK(tm.tm_yday == 0);

    tm.tm_sec = 90;
    CHECK(mktime(&tm) == t + 90LL);
    CHECK(tm.tm_min == 1);
    CHECK(tm.tm_sec == 30);

    /* tm_mday = 32 normalises to the following month. */
    tm.tm_year = 124;
    tm.tm_mon = 0;
    tm.tm_mday = 32;
    tm.tm_hour = 0;
    tm.tm_min = 0;
    tm.tm_sec = 0;
    CHECK(mktime(&tm) == 1706745600LL); /* 2024-02-01T00:00:00Z */
    CHECK(tm.tm_mon == 1);
    CHECK(tm.tm_mday == 1);
    CHECK(tm.tm_wday == 4); /* Thursday */
    CHECK(tm.tm_yday == 31);

    /* 2100 is not a leap year: Feb 29 normalises to Mar 1. */
    tm.tm_year = 200;
    tm.tm_mon = 1;
    tm.tm_mday = 29;
    tm.tm_hour = 0;
    tm.tm_min = 0;
    tm.tm_sec = 0;
    CHECK(timegm(&tm) == 4107542400LL);
    CHECK(tm.tm_mon == 2 && tm.tm_mday == 1 && tm.tm_yday == 59);

    /* Out-of-range month/day fields normalise as well: tm_mon = 13 is
     * February of the next year and tm_mday = 0 is the day before Feb 1. */
    tm.tm_year = 123;
    tm.tm_mon = 13;
    tm.tm_mday = 0;
    tm.tm_hour = 0;
    tm.tm_min = 0;
    tm.tm_sec = 0;
    CHECK(mktime(&tm) == 1706659200LL); /* 2024-01-31 */
    CHECK(tm.tm_year == 124 && tm.tm_mon == 0 && tm.tm_mday == 31);
    CHECK(tm.tm_wday == 3 && tm.tm_yday == 30);

    /* strftime() on 2024-02-29 12:34:56 (Thursday). */
    t = 1709210096LL;
    CHECK(gmtime_r(&t, &tm) == &tm);
    CHECK(tm.tm_hour == 12 && tm.tm_min == 34 && tm.tm_sec == 56);
    buf[0] = 0;
    CHECK(strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S %a %b %F %T", &tm) ==
          strlen("2024-02-29 12:34:56 Thu Feb 2024-02-29 12:34:56"));
    CHECK(strcmp(buf, "2024-02-29 12:34:56 Thu Feb 2024-02-29 12:34:56") == 0);
    CHECK(strftime(buf, sizeof(buf), "%A %B %y %j %w %u", &tm) ==
          strlen("Thursday February 24 060 4 4"));
    CHECK(strcmp(buf, "Thursday February 24 060 4 4") == 0);
    CHECK(strftime(buf, sizeof(buf), "%%|%n|%t|", &tm) == 6);
    CHECK(buf[0] == '%' && buf[1] == '|' && buf[2] == '\n' &&
          buf[3] == '|' && buf[4] == '\t' && buf[5] == '|');

    /* Sunday is %w 0 / %u 7. */
    t = 259200LL; /* 1970-01-04 */
    CHECK(gmtime_r(&t, &tm) == &tm);
    CHECK(tm.tm_wday == 0);
    CHECK(strftime(buf, sizeof(buf), "%w %u", &tm) == 3);
    CHECK(strcmp(buf, "0 7") == 0);

    /* Size limits: exactly enough room succeeds, one byte short fails. */
    memset(tiny, 'Z', sizeof(tiny));
    CHECK(strftime(tiny, 5, "%Y", &tm) == 4);
    CHECK(strcmp(tiny, "1970") == 0);
    tiny[0] = 'Z';
    CHECK(strftime(tiny, 4, "%Y", &tm) == 0);
    CHECK(strftime(tiny, sizeof(tiny), "%Y-%m-%d", &tm) == 0);
    CHECK(strftime(tiny, 0, "%Y", &tm) == 0);

    /* asctime()/ctime() use the ISO 26-character form. */
    t = 1709210096LL;
    CHECK(gmtime_r(&t, &tm) == &tm);
    {
        char *as = asctime(&tm);
        CHECK(as != NULL);
        CHECK(strcmp(as, "Thu Feb 29 12:34:56 2024\n") == 0);
        CHECK(strlen(as) == 25);
    }
    t = 951782400LL;
    {
        char *ct = ctime(&t);
        CHECK(ct != NULL);
        CHECK(strcmp(ct, "Tue Feb 29 00:00:00 2000\n") == 0);
        CHECK(strlen(ct) == 25);
    }
    {
        struct tm one;
        one.tm_year = 70;
        one.tm_mon = 0;
        one.tm_mday = 1;
        one.tm_hour = 0;
        one.tm_min = 0;
        one.tm_sec = 0;
        one.tm_wday = 4;
        one.tm_yday = 0;
        one.tm_isdst = 0;
        CHECK(strcmp(asctime(&one), "Thu Jan  1 00:00:00 1970\n") == 0);
    }
}

/* ------------------------------------------------------------------ */

int main(void)
{
    test_setjmp();
    test_signal();
    test_time();

    {
        const char *tok = ok ? "M11B:LIB2:PASS\n" : "M11B:LIB2:FAIL\n";
        minios_serial_write(tok, (unsigned int)strlen(tok));
    }
    return ok ? 0 : 1;
}
