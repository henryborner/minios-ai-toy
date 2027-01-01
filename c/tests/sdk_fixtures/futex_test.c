/* MiniOS futex + mutex/cond end-to-end fixture
 * (docs/futex-sync-design.zh-CN.md, F1-F25).
 *
 * Runs as `D:/FUTEX.MEX` from the separate FAT32 test disk and prints one
 * `[futex] <name> PASS|FAIL` line per check, then `[futex] ALL PASS`.
 * F17/F17b intentionally block until the Python driver injects Ctrl-C via
 * the QEMU monitor; the fixture prints `[futex] SIGINT READY 1` and
 * `... READY 2` immediately before blocking.
 *
 * 100% original MIT code.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdatomic.h>
#include <minios.h>

#define FSTACK_BYTES 8192
#define MAX_FSTACKS 64

static unsigned char g_stacks[MAX_FSTACKS][FSTACK_BYTES]
    __attribute__((aligned(16)));
static int failures;

/* Shared futex words.  C11 atomics are used when they are concurrently
 * visible; the kernel compares the raw 32-bit content directly. */
static _Atomic uint32_t g_word;
static _Atomic uint32_t g_word2;
static _Atomic uint32_t g_word3;

static void *stack_at(int i)
{
    return (void *)(g_stacks[i] + FSTACK_BYTES);
}

static uint32_t *wp(_Atomic uint32_t *p)
{
    return (uint32_t *)p;
}

static void say(const char *s)
{
    minios_serial_write(s, (uint32_t)strlen(s));
}

static void mark(const char *name, int ok)
{
    char line[128];
    snprintf(line, sizeof(line), "[futex] %-28s %s\n",
             name, ok ? "PASS" : "FAIL");
    say(line);
    if (!ok)
        failures++;
}

static int wait_int(_Atomic int *p, int want, uint32_t ms)
{
    uint32_t t0 = minios_ticks_ms();
    while ((uint32_t)(minios_ticks_ms() - t0) < ms) {
        if (atomic_load(p) == want)
            return 1;
        minios_sleep_ms(2);
    }
    return atomic_load(p) == want;
}

/* Wait until a particular task id is in TASK_BLOCKED (state 4).  The task
 * list is capped at 16 entries by the kernel; these checks run with only a
 * handful of threads, so the target is visible. */
static int tid_blocked(int tid, uint32_t ms)
{
    struct minios_taskinfo ti[16];
    uint32_t t0 = minios_ticks_ms();
    while ((uint32_t)(minios_ticks_ms() - t0) < ms) {
        int n = minios_task_list(ti, 16);
        for (int i = 0; i < n; i++) {
            if ((int)ti[i].pid == tid && ti[i].state == 4u)
                return 1;
        }
        minios_sleep_ms(2);
    }
    return 0;
}

struct wait_ctx {
    _Atomic int entered;
    _Atomic int result;
    _Atomic uint32_t seen;
    _Atomic uint32_t *addr;
    uint32_t expected;
    uint32_t timeout;
    _Atomic int *returned;
};

static void ctx_init(struct wait_ctx *c, _Atomic uint32_t *addr, uint32_t expected,
                     uint32_t timeout, _Atomic int *returned)
{
    memset(c, 0, sizeof(*c));
    c->addr = addr;
    c->expected = expected;
    c->timeout = timeout;
    c->returned = returned;
    atomic_store(&c->entered, 0);
    atomic_store(&c->result, -99);
    atomic_store(&c->seen, 0u);
}

static int wait_entered(struct wait_ctx *c, uint32_t ms)
{
    uint32_t t0 = minios_ticks_ms();
    while ((uint32_t)(minios_ticks_ms() - t0) < ms) {
        if (atomic_load(&c->entered))
            return 1;
        minios_sleep_ms(2);
    }
    return atomic_load(&c->entered) ? 1 : 0;
}

static int waiter_entry(void *arg)
{
    struct wait_ctx *c = (struct wait_ctx *)arg;
    atomic_store(&c->entered, 1);
    int r = minios_futex_wait((uint32_t *)c->addr, c->expected, c->timeout);
    atomic_store(&c->result, r);
    atomic_store(&c->seen, atomic_load(c->addr));
    if (c->returned)
        atomic_fetch_add(c->returned, 1);
    return 0;
}

static int spawn_self(const char *mode)
{
    const char *av[2];
    av[0] = "D:/FUTEX.MEX";
    av[1] = mode;
    return minios_spawn_args("D:/FUTEX.MEX", av, 2);
}

/* ---- F01: expected mismatch returns AGAIN without sleeping ---- */
static void f01_again(void)
{
    atomic_store(&g_word, 5u);
    uint32_t t0 = minios_ticks_ms();
    int r = minios_futex_wait(wp(&g_word), 4u, 500u);
    uint32_t dt = minios_ticks_ms() - t0;
    mark("f01_again", r == (int)MINIOS_FUTEX_AGAIN && dt < 400u &&
         minios_last_errno() == 0);
}

/* ---- F02: basic wait/wake in the same vm ---- */
static void f02_basic_wake(void)
{
    atomic_store(&g_word, 1u);
    struct wait_ctx c;
    ctx_init(&c, &g_word, 1u, 0u, 0);
    int tid = minios_thread_create(waiter_entry, &c, stack_at(0));
    int ok = tid > 0;
    if (ok && (!wait_entered(&c, 1500) || !tid_blocked(tid, 1500)))
        ok = 0;
    atomic_store(&g_word, 2u);
    int n = minios_futex_wake(wp(&g_word), 1u);
    int st = -1;
    int jr = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("f02_basic_wake", ok && n == 1 && jr == 0 && st == 0 &&
         atomic_load(&c.result) == (int)MINIOS_FUTEX_WOKEN &&
         atomic_load(&c.seen) == 2u);
}

/* ---- F03: timeout returns TIMEDOUT after roughly the requested delay ---- */
static void f03_timeout(void)
{
    atomic_store(&g_word, 10u);
    uint32_t t0 = minios_ticks_ms();
    int r = minios_futex_wait(wp(&g_word), 10u, 80u);
    uint32_t dt = minios_ticks_ms() - t0;
    mark("f03_timeout", r == (int)MINIOS_FUTEX_TIMEDOUT && dt >= 50u &&
         dt < 1000u && minios_last_errno() == 0);
}

/* ---- F04: wake count 2 of 4, then wake-all for the remainder ---- */
static _Atomic int g_f4_returned;

static void f04_multi_wake_count(void)
{
    atomic_store(&g_word, 7u);
    struct wait_ctx c[4];
    int tid[4];
    int ok = 1;
    atomic_store(&g_f4_returned, 0);
    for (int i = 0; i < 4; i++) {
        ctx_init(&c[i], &g_word, 7u, 0u, &g_f4_returned);
        tid[i] = minios_thread_create(waiter_entry, &c[i], stack_at(i));
        if (tid[i] <= 0)
            ok = 0;
    }
    if (ok) {
        for (int i = 0; i < 4; i++) {
            if (!wait_entered(&c[i], 1500) ||
                !tid_blocked(tid[i], 1500))
                ok = 0;
        }
    }
    minios_sleep_ms(30);
    int n1 = minios_futex_wake(wp(&g_word), 2u);
    if (!wait_int(&g_f4_returned, 2, 1500))
        ok = 0;
    if (atomic_load(&g_f4_returned) != 2)
        ok = 0;
    int n2 = minios_futex_wake(wp(&g_word), 0xFFFFFFFFu);
    for (int i = 0; i < 4; i++) {
        if (tid[i] > 0) {
            int st = -1;
            if (minios_thread_join(tid[i], &st) != 0 || st != 0)
                ok = 0;
            if (atomic_load(&c[i].result) != 0)
                ok = 0;
        }
    }
    mark("f04_multi_wake_count", ok && n1 == 2 && n2 == 2 &&
         atomic_load(&g_f4_returned) == 4);
}

/* ---- F05: distinct futex addresses do not wake each other ---- */
static void f05_address_isolation(void)
{
    atomic_store(&g_word, 3u);
    atomic_store(&g_word2, 3u);
    struct wait_ctx a, b;
    ctx_init(&a, &g_word, 3u, 0u, 0);
    ctx_init(&b, &g_word2, 3u, 0u, 0);
    int ta = minios_thread_create(waiter_entry, &a, stack_at(0));
    int tb = minios_thread_create(waiter_entry, &b, stack_at(1));
    int ok = ta > 0 && tb > 0;
    if (ok) {
        if (!wait_entered(&a, 1500) || !tid_blocked(ta, 1500) ||
            !wait_entered(&b, 1500) || !tid_blocked(tb, 1500))
            ok = 0;
    }
    int n1 = minios_futex_wake(wp(&g_word), 0xFFFFFFFFu);
    if (!wait_int(&a.result, 0, 1500))
        ok = 0;
    int still_b = atomic_load(&b.result) == -99;
    int n2 = minios_futex_wake(wp(&g_word2), 0xFFFFFFFFu);
    int sa = -1, sb = -1;
    if (ta > 0 && minios_thread_join(ta, &sa) != 0)
        ok = 0;
    if (tb > 0 && minios_thread_join(tb, &sb) != 0)
        ok = 0;
    mark("f05_address_isolation", ok && n1 == 1 && still_b && n2 == 1 &&
         sa == 0 && sb == 0 && atomic_load(&a.result) == 0 &&
         atomic_load(&b.result) == 0);
}

/* ---- F06: the same virtual address in two vms is isolated ---- */
static void f06_cross_vm(void)
{
    atomic_store(&g_word, 11u);
    int pid = spawn_self("vmwait");
    int ok = pid > 0;
    int blocked = 0;
    if (ok)
        blocked = tid_blocked(pid, 3000);
    int n = minios_futex_wake(wp(&g_word), 0xFFFFFFFFu);
    int st = pid > 0 ? minios_wait(pid, 0) : -1;
    mark("f06_cross_vm", ok && blocked && n == 0 &&
         st == (int)MINIOS_FUTEX_TIMEDOUT);
}

/* ---- F07: invalid arguments and non-dereferencing WAKE ---- */
static void f07_invalid_args(void)
{
    uint32_t *misaligned = (uint32_t *)((char *)&g_word + 1);
    uint32_t *low = (uint32_t *)0x10u;
    uint32_t *unmapped = (uint32_t *)0x30000000u;
    int r1 = minios_futex_wait(misaligned, 1u, 0u);
    int e1 = minios_last_errno();
    int r2 = minios_futex_wait(low, 1u, 0u);
    int e2 = minios_last_errno();
    int r3 = minios_futex_wait(unmapped, 1u, 0u);
    int e3 = minios_last_errno();
    int r4 = minios_futex_wake(unmapped, 1u);
    int r5 = minios_futex_wake(misaligned, 1u);
    int e5 = minios_last_errno();
    int r6 = minios_futex_wait(0, 1u, 0u);
    int e6 = minios_last_errno();
    int r7 = minios_futex_wake(0, 1u);
    int e7 = minios_last_errno();
    int r8 = minios_futex_wake(wp(&g_word3), 0u);
    mark("f07_invalid_args", r1 == -1 && e1 == 22 && r2 == -1 &&
         e2 == 22 && r3 == -1 && e3 == 14 && r4 == 0 && r5 == -1 &&
         e5 == 22 && r6 == -1 && e6 == 22 && r7 == -1 && e7 == 22 &&
         r8 == 0);
}

/* ---- F08: two consecutive waits on the same word, first times out ---- */
static void f08_consecutive(void)
{
    atomic_store(&g_word, 9u);
    int r1 = minios_futex_wait(wp(&g_word), 9u, 30u);
    struct wait_ctx c;
    ctx_init(&c, &g_word, 9u, 0u, 0);
    int tid = minios_thread_create(waiter_entry, &c, stack_at(0));
    int ok = tid > 0;
    if (ok && (!wait_entered(&c, 1500) || !tid_blocked(tid, 1500)))
        ok = 0;
    int n = minios_futex_wake(wp(&g_word), 1u);
    int st = -1;
    int jr = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("f08_consecutive", r1 == (int)MINIOS_FUTEX_TIMEDOUT && ok &&
         n == 1 && jr == 0 && st == 0 && atomic_load(&c.result) == 0);
}

/* ---- F09: a huge timeout value is treated as effectively infinite ---- */
static void f09_huge_timeout(void)
{
    atomic_store(&g_word, 0x1234u);
    struct wait_ctx c;
    ctx_init(&c, &g_word, 0x1234u, 0xFFFFFFFFu, 0);
    int tid = minios_thread_create(waiter_entry, &c, stack_at(0));
    int ok = tid > 0;
    if (ok && (!wait_entered(&c, 1500) || !tid_blocked(tid, 1500)))
        ok = 0;
    int n = minios_futex_wake(wp(&g_word), 1u);
    int st = -1;
    int jr = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("f09_huge_timeout", ok && n == 1 && jr == 0 && st == 0 &&
         atomic_load(&c.result) == 0);
}

/* ---- F10: a 1 ms timeout still times out promptly ---- */
static void f10_tiny_timeout(void)
{
    atomic_store(&g_word, 33u);
    uint32_t t0 = minios_ticks_ms();
    int r = minios_futex_wait(wp(&g_word), 33u, 1u);
    uint32_t dt = minios_ticks_ms() - t0;
    mark("f10_tiny_timeout", r == (int)MINIOS_FUTEX_TIMEDOUT && dt >= 1u &&
         dt < 200u);
}

/* ---- F11: timeout vs wake race (200 rounds) ---- */
static void f11_race(void)
{
    static const uint32_t delays[3] = { 0u, 30u, 80u };
    int ok = 1;
    int n_wake = 0, n_again = 0, n_timeout = 0;
    for (int i = 0; i < 200; i++) {
        uint32_t delay = delays[i % 3];
        atomic_store(&g_word, 42u);
        struct wait_ctx c;
        ctx_init(&c, &g_word, 42u, 50u, 0);
        int tid = minios_thread_create(waiter_entry, &c, stack_at(0));
        if (tid <= 0) {
            ok = 0;
            break;
        }
        if (delay != 0u)
            minios_sleep_ms(delay);
        atomic_store(&g_word, 43u);
        int n = minios_futex_wake(wp(&g_word), 1u);
        int st = -1;
        int jr = minios_thread_join(tid, &st);
        int r = atomic_load(&c.result);
        if (jr != 0 || st != 0)
            ok = 0;
        if (n == 1) {
            n_wake++;
            if (r != (int)MINIOS_FUTEX_WOKEN)
                ok = 0;
        } else if (n == 0) {
            if (r == (int)MINIOS_FUTEX_AGAIN)
                n_again++;
            else if (r == (int)MINIOS_FUTEX_TIMEDOUT)
                n_timeout++;
            else
                ok = 0;
        } else {
            ok = 0;
        }
        if (r == (int)MINIOS_FUTEX_WOKEN && n != 1)
            ok = 0;
    }
    mark("f11_race", ok && (n_wake + n_again + n_timeout) == 200 &&
         n_timeout > 0);
}

/* ---- F12: killing a futex waiter frees it and later wake counts zero ---- */
static void f12_kill_waiter(void)
{
    struct minios_sysinfo a, b;
    minios_sysinfo(&a);
    int ok = 1;
    for (int i = 0; i < 50; i++) {
        atomic_store(&g_word, 1u);
        struct wait_ctx c;
        ctx_init(&c, &g_word, 1u, 0u, 0);
        int tid = minios_thread_create(waiter_entry, &c, stack_at(0));
        if (tid <= 0) {
            ok = 0;
            break;
        }
        if (!wait_entered(&c, 1500) || !tid_blocked(tid, 1500))
            ok = 0;
        int k = minios_kill(tid);
        int st = -1;
        int jr = minios_thread_join(tid, &st);
        int n = minios_futex_wake(wp(&g_word), 0xFFFFFFFFu);
        if (k != 1 || jr != 0 || st != 0xFFFF || n != 0)
            ok = 0;
    }
    minios_sleep_ms(200);
    minios_sysinfo(&b);
    mark("f12_kill_waiter", ok && b.free_frames + 16u >= a.free_frames);
}

/* ---- F13: leader exit with blocked futex waiters ---- */
static int child_mode(const char *mode)
{
    if (strcmp(mode, "vmwait") == 0) {
        atomic_store(&g_word, 11u);
        return minios_futex_wait(wp(&g_word), 11u, 150u);
    }
    if (strcmp(mode, "waitexit") == 0) {
        atomic_store(&g_word, 5u);
        struct wait_ctx c[2];
        for (int i = 0; i < 2; i++) {
            ctx_init(&c[i], &g_word, 5u, 0u, 0);
            if (minios_thread_create(waiter_entry, &c[i],
                                     stack_at(i)) <= 0)
                return 90;
        }
        minios_sleep_ms(60);
        return 0;       /* leader exit must kill the blocked workers */
    }
    return 99;
}

static void f13_leader_exit(void)
{
    struct minios_sysinfo a, b;
    minios_sysinfo(&a);
    int pid = spawn_self("waitexit");
    uint32_t t0 = minios_ticks_ms();
    int st = pid > 0 ? minios_wait(pid, 0) : -1;
    uint32_t dt = minios_ticks_ms() - t0;
    int n = minios_futex_wake(wp(&g_word), 0xFFFFFFFFu);
    minios_sleep_ms(250);
    minios_sysinfo(&b);
    mark("f13_leader_exit", pid > 0 && st == 0 && dt < 2000 && n == 0 &&
         b.free_frames + 64u >= a.free_frames);
}

/* ---- F14: a retired waiter's slot is clean for a new waiter ---- */
static void f14_slot_reuse(void)
{
    atomic_store(&g_word, 1u);
    struct wait_ctx c1;
    ctx_init(&c1, &g_word, 1u, 0u, 0);
    int t1 = minios_thread_create(waiter_entry, &c1, stack_at(0));
    int ok = t1 > 0;
    if (ok && (!wait_entered(&c1, 1500) || !tid_blocked(t1, 1500)))
        ok = 0;
    int k = t1 > 0 ? minios_kill(t1) : -1;
    int st1 = -1;
    int jr1 = t1 > 0 ? minios_thread_join(t1, &st1) : -1;
    int n0 = minios_futex_wake(wp(&g_word), 0xFFFFFFFFu);
    struct wait_ctx c2;
    ctx_init(&c2, &g_word, 1u, 60u, 0);
    int t2 = minios_thread_create(waiter_entry, &c2, stack_at(0));
    int st2 = -1;
    int jr2 = t2 > 0 ? minios_thread_join(t2, &st2) : -1;
    mark("f14_slot_reuse", ok && k == 1 && jr1 == 0 && st1 == 0xFFFF &&
         n0 == 0 && t2 > 0 && jr2 == 0 && st2 == 0 &&
         atomic_load(&c2.result) == (int)MINIOS_FUTEX_TIMEDOUT);
}

/* ---- F15: task-table growth while a waiter is blocked ---- */
static int grow_entry(void *arg)
{
    (void)arg;
    minios_sleep_ms(80);
    return 0;
}

static void f15_table_grow(void)
{
    atomic_store(&g_word, 3u);
    struct wait_ctx c;
    ctx_init(&c, &g_word, 3u, 0u, 0);
    int tid = minios_thread_create(waiter_entry, &c, stack_at(0));
    int ok = tid > 0;
    if (ok && (!wait_entered(&c, 1500) || !tid_blocked(tid, 1500)))
        ok = 0;
    int kids[20];
    for (int i = 0; i < 20; i++) {
        kids[i] = minios_thread_create(grow_entry, 0, stack_at(i + 1));
        if (kids[i] <= 0)
            ok = 0;
    }
    for (int i = 0; i < 20; i++) {
        if (kids[i] > 0) {
            int st = -1;
            if (minios_thread_join(kids[i], &st) != 0 || st != 0)
                ok = 0;
        }
    }
    int n = minios_futex_wake(wp(&g_word), 0xFFFFFFFFu);
    int st = -1;
    int jr = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("f15_table_grow", ok && n == 1 && jr == 0 && st == 0 &&
         atomic_load(&c.result) == 0);
}

/* ---- F16: STOP/CONT preserves the absolute timeout deadline ---- */
static void f16_stop_cont(void)
{
    atomic_store(&g_word, 8u);
    struct wait_ctx c;
    ctx_init(&c, &g_word, 8u, 100u, 0);
    int tid = minios_thread_create(waiter_entry, &c, stack_at(0));
    int ok = tid > 0;
    if (ok && (!wait_entered(&c, 1500) || !tid_blocked(tid, 1500)))
        ok = 0;
    int sp = tid > 0 ? minios_stop(tid) : -1;
    minios_sleep_ms(250);
    int cp = tid > 0 ? minios_cont(tid) : -1;
    int st = -1;
    int jr = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("f16_stop_cont", ok && sp == 1 && cp != 0 && jr == 0 && st == 0 &&
         atomic_load(&c.result) == (int)MINIOS_FUTEX_TIMEDOUT);
}

/* ---- F26: CONT before the deadline returns to BLOCKED and still times out ---- */
static void f26_cont_before_deadline(void)
{
    atomic_store(&g_word, 12u);
    struct wait_ctx c;
    ctx_init(&c, &g_word, 12u, 200u, 0);
    int tid = minios_thread_create(waiter_entry, &c, stack_at(0));
    int ok = tid > 0;
    if (ok && (!wait_entered(&c, 1500) || !tid_blocked(tid, 1500)))
        ok = 0;
    int sp = tid > 0 ? minios_stop(tid) : -1;
    minios_sleep_ms(30);
    int cp = tid > 0 ? minios_cont(tid) : -1;
    int st = -1;
    int jr = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("f26_cont_before_deadline", ok && sp == 1 && cp != 0 && jr == 0 &&
         st == 0 && atomic_load(&c.result) == (int)MINIOS_FUTEX_TIMEDOUT);
}

/* ---- F27: CONT of an infinite waiter returns to BLOCKED, then WAKE works ---- */
static void f27_cont_infinite_wake(void)
{
    atomic_store(&g_word, 13u);
    struct wait_ctx c;
    ctx_init(&c, &g_word, 13u, 0u, 0);
    int tid = minios_thread_create(waiter_entry, &c, stack_at(0));
    int ok = tid > 0;
    if (ok && (!wait_entered(&c, 1500) || !tid_blocked(tid, 1500)))
        ok = 0;
    int sp = tid > 0 ? minios_stop(tid) : -1;
    minios_sleep_ms(30);
    int cp = tid > 0 ? minios_cont(tid) : -1;
    minios_sleep_ms(30);
    int n = minios_futex_wake(wp(&g_word), 1u);
    int st = -1;
    int jr = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("f27_cont_infinite_wake", ok && sp == 1 && cp != 0 && n == 1 &&
         jr == 0 && st == 0 && atomic_load(&c.result) == 0);
}

/* ---- F28: WAKE while STOPPED returns 0 and is not remembered ---- */
static void f28_wake_while_stopped(void)
{
    atomic_store(&g_word, 14u);
    struct wait_ctx c;
    ctx_init(&c, &g_word, 14u, 0u, 0);
    int tid = minios_thread_create(waiter_entry, &c, stack_at(0));
    int ok = tid > 0;
    if (ok && (!wait_entered(&c, 1500) || !tid_blocked(tid, 1500)))
        ok = 0;
    int sp = tid > 0 ? minios_stop(tid) : -1;
    int n0 = minios_futex_wake(wp(&g_word), 0xFFFFFFFFu);
    minios_sleep_ms(30);
    int cp = tid > 0 ? minios_cont(tid) : -1;
    minios_sleep_ms(30);
    int n1 = minios_futex_wake(wp(&g_word), 0xFFFFFFFFu);
    int st = -1;
    int jr = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("f28_wake_while_stopped", ok && sp == 1 && n0 == 0 && cp != 0 &&
         n1 == 1 && jr == 0 && st == 0 && atomic_load(&c.result) == 0);
}

/* ---- F17 / F17b: Ctrl-C interrupts mutex_lock and cond_wait ---- */
static minios_mutex_t g_sig_m;
static minios_cond_t g_sig_cv;
static _Atomic int g_sig_held;
static _Atomic int g_sig_release;

static int sig_holder_entry(void *arg)
{
    (void)arg;
    if (minios_mutex_lock(&g_sig_m) != 0)
        return 1;
    atomic_store(&g_sig_held, 1);
    while (!atomic_load(&g_sig_release))
        minios_sleep_ms(5);
    minios_mutex_unlock(&g_sig_m);
    return 0;
}

static void f17_sigint_mutex(void)
{
    minios_mutex_init(&g_sig_m);
    atomic_store(&g_sig_held, 0);
    atomic_store(&g_sig_release, 0);
    int tid = minios_thread_create(sig_holder_entry, 0, stack_at(0));
    int ok = tid > 0 && wait_int(&g_sig_held, 1, 1500);
    say("[futex] SIGINT READY 1\n");
    int r = minios_mutex_lock(&g_sig_m);
    int polled = minios_poll_ctrl_c();
    atomic_store(&g_sig_release, 1);
    int st = -1;
    int jr = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("f17_sigint_mutex", ok && r == -1 && polled && jr == 0 && st == 0);
}

static void f17b_sigint_cond(void)
{
    minios_mutex_init(&g_sig_m);
    minios_cond_init(&g_sig_cv);
    int lr = minios_mutex_lock(&g_sig_m);
    int wr = -99;
    int polled = 0;
    int held = 0;
    if (lr == 0) {
        say("[futex] SIGINT READY 2\n");
        wr = minios_cond_wait(&g_sig_cv, &g_sig_m);
        polled = minios_poll_ctrl_c();
        held = (g_sig_m.state == 1u);
        if (held)
            minios_mutex_unlock(&g_sig_m);
    }
    mark("f17b_sigint_cond", lr == 0 && wr == -1 && polled && held);
}

/* ---- F17c: SIGINT wins over an already expired timeout while STOPPED ---- */
static int f17c_helper(void *arg)
{
    int leader = (int)(uintptr_t)arg;
    minios_sleep_ms(50);
    int sp = minios_stop(leader);
    minios_sleep_ms(250);       /* the 150 ms timeout expires while stopped */
    say("[futex] SIGINT READY 3\n");
    minios_sleep_ms(1500);      /* driver injects Ctrl-C during this window */
    int cp = minios_cont(leader);
    return (sp == 1 && cp != 0) ? 0 : 1;
}

static void f17c_sigint_beats_timeout(void)
{
    atomic_store(&g_word, 21u);
    int leader = minios_getpid();
    int tid = minios_thread_create(f17c_helper,
                                   (void *)(uintptr_t)leader, stack_at(0));
    int ok = tid > 0;
    uint32_t t0 = minios_ticks_ms();
    int r = minios_futex_wait(wp(&g_word), 21u, 150u);
    uint32_t dt = minios_ticks_ms() - t0;
    int polled = minios_poll_ctrl_c();
    int st = -1;
    int jr = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("f17c_sigint_beats_timeout",
         ok && r == (int)MINIOS_FUTEX_INTR && polled && dt >= 300u &&
         jr == 0 && st == 0);
}

/* ---- F18: an expired waiter is not woken or counted later ---- */
static void f18_expired_not_woken(void)
{
    atomic_store(&g_word, 6u);
    struct wait_ctx c;
    ctx_init(&c, &g_word, 6u, 30u, 0);
    int tid = minios_thread_create(waiter_entry, &c, stack_at(0));
    int ok = tid > 0;
    if (ok && (!wait_entered(&c, 1500) || !tid_blocked(tid, 1500)))
        ok = 0;
    minios_sleep_ms(120);
    int st = -1;
    int jr = tid > 0 ? minios_thread_join(tid, &st) : -1;
    int n = minios_futex_wake(wp(&g_word), 0xFFFFFFFFu);
    mark("f18_expired_not_woken", ok && jr == 0 && st == 0 &&
         atomic_load(&c.result) == (int)MINIOS_FUTEX_TIMEDOUT && n == 0);
}

/* ---- F19: four threads x 20000 mutex-protected increments ---- */
static minios_mutex_t g_mx;
static int g_mx_counter;

static int mutex_worker(void *arg)
{
    int n = (int)(uintptr_t)arg;
    for (int i = 0; i < n; i++) {
        if (minios_mutex_lock(&g_mx) != 0)
            return 1;
        g_mx_counter++;
        minios_mutex_unlock(&g_mx);
    }
    return 0;
}

static void f19_mutex_exclusion(void)
{
    minios_mutex_init(&g_mx);
    g_mx_counter = 0;
    int tid[4];
    int ok = 1;
    for (int i = 0; i < 4; i++) {
        tid[i] = minios_thread_create(mutex_worker,
                                      (void *)(uintptr_t)20000,
                                      stack_at(i));
        if (tid[i] <= 0)
            ok = 0;
    }
    for (int i = 0; i < 4; i++) {
        if (tid[i] > 0) {
            int st = -1;
            if (minios_thread_join(tid[i], &st) != 0 || st != 0)
                ok = 0;
        }
    }
    mark("f19_mutex_exclusion", ok && g_mx_counter == 80000);
}

/* ---- F20: trylock semantics and a held-mutex handoff ---- */
static minios_mutex_t g_tm;
static _Atomic int g_tm_entered;
static _Atomic int g_tm_done;

static int tm_entry(void *arg)
{
    int n = (int)(uintptr_t)arg;
    atomic_fetch_add(&g_tm_entered, 1);
    for (int i = 0; i < n; i++) {
        if (minios_mutex_lock(&g_tm) != 0)
            return 1;
        atomic_fetch_add(&g_tm_done, 1);
        minios_mutex_unlock(&g_tm);
    }
    return 0;
}

static void f20_trylock_contention(void)
{
    minios_mutex_t m;
    minios_mutex_init(&m);
    int ok = minios_mutex_trylock(&m) == 1;
    if (minios_mutex_trylock(&m) != 0)
        ok = 0;
    minios_mutex_unlock(&m);
    if (minios_mutex_trylock(&m) != 1)
        ok = 0;
    minios_mutex_unlock(&m);
    minios_mutex_destroy(&m);

    minios_mutex_init(&g_tm);
    atomic_store(&g_tm_entered, 0);
    atomic_store(&g_tm_done, 0);
    if (minios_mutex_lock(&g_tm) != 0)
        ok = 0;
    int tid[2];
    for (int i = 0; i < 2; i++) {
        tid[i] = minios_thread_create(tm_entry,
                                      (void *)(uintptr_t)500, stack_at(i));
        if (tid[i] <= 0)
            ok = 0;
    }
    if (ok && !wait_int(&g_tm_entered, 2, 1500))
        ok = 0;
    minios_sleep_ms(40);
    minios_mutex_unlock(&g_tm);
    for (int i = 0; i < 2; i++) {
        if (tid[i] > 0) {
            int st = -1;
            if (minios_thread_join(tid[i], &st) != 0 || st != 0)
                ok = 0;
        }
    }
    mark("f20_trylock_contention", ok && atomic_load(&g_tm_done) == 1000);
}

/* ---- F21: one cond_signal wakes one waiter, broadcast wakes the rest ---- */
static minios_mutex_t g_cm;
static minios_cond_t g_cv;
static _Atomic int g_cready;
static _Atomic int g_cdone;
static _Atomic int g_cflag;

static int cond_worker(void *arg)
{
    (void)arg;
    if (minios_mutex_lock(&g_cm) != 0)
        return 1;
    atomic_fetch_add(&g_cready, 1);
    while (!atomic_load(&g_cflag)) {
        if (minios_cond_wait(&g_cv, &g_cm) != 0) {
            minios_mutex_unlock(&g_cm);
            return 1;
        }
    }
    minios_mutex_unlock(&g_cm);
    atomic_fetch_add(&g_cdone, 1);
    return 0;
}

static void f21_cond_signal(void)
{
    minios_mutex_init(&g_cm);
    minios_cond_init(&g_cv);
    atomic_store(&g_cready, 0);
    atomic_store(&g_cdone, 0);
    atomic_store(&g_cflag, 0);
    int tid[2];
    int ok = 1;
    for (int i = 0; i < 2; i++) {
        tid[i] = minios_thread_create(cond_worker, 0, stack_at(i));
        if (tid[i] <= 0)
            ok = 0;
    }
    if (ok && !wait_int(&g_cready, 2, 1500))
        ok = 0;
    minios_sleep_ms(60);
    if (minios_mutex_lock(&g_cm) != 0)
        ok = 0;
    atomic_store(&g_cflag, 1);
    minios_cond_signal(&g_cv);
    minios_mutex_unlock(&g_cm);
    minios_sleep_ms(120);
    if (atomic_load(&g_cdone) != 1)
        ok = 0;
    minios_cond_broadcast(&g_cv);
    for (int i = 0; i < 2; i++) {
        if (tid[i] > 0) {
            int st = -1;
            if (minios_thread_join(tid[i], &st) != 0 || st != 0)
                ok = 0;
        }
    }
    mark("f21_cond_signal", ok && atomic_load(&g_cdone) == 2);
}

/* ---- F22: lost-wakeup stress, 300 fresh waiter rounds ---- */
static minios_mutex_t g_lm;
static minios_cond_t g_lc;
static int g_lflag;

static int lost_worker(void *arg)
{
    int round = (int)(uintptr_t)arg;
    if (minios_mutex_lock(&g_lm) != 0)
        return 1;
    while (g_lflag < round) {
        if (minios_cond_wait(&g_lc, &g_lm) != 0) {
            minios_mutex_unlock(&g_lm);
            return 1;
        }
    }
    minios_mutex_unlock(&g_lm);
    return 0;
}

static void f22_lost_wake(void)
{
    minios_mutex_init(&g_lm);
    minios_cond_init(&g_lc);
    g_lflag = 0;
    int ok = 1;
    for (int round = 1; round <= 300; round++) {
        int tid = minios_thread_create(lost_worker,
                                       (void *)(uintptr_t)round, stack_at(0));
        if (tid <= 0) {
            ok = 0;
            break;
        }
        /* Two thirds of the rounds wait until the waiter is blocked in the
         * condvar; every third round signals immediately to exercise the
         * predicate-vs-sequence race window. */
        if ((round % 3) != 0) {
            if (!tid_blocked(tid, 1500)) {
                ok = 0;
                minios_kill(tid);
            }
        } else {
            minios_yield();
        }
        if (minios_mutex_lock(&g_lm) != 0)
            ok = 0;
        g_lflag = round;
        minios_cond_signal(&g_lc);
        minios_mutex_unlock(&g_lm);
        int st = -1;
        if (minios_thread_join(tid, &st) != 0 || st != 0)
            ok = 0;
        if (!ok)
            break;
    }
    mark("f22_lost_wake", ok);
}

/* ---- F23: bounded queue, 2 producers + 2 consumers, 10000 items ---- */
#define QBUF_N 4
#define QPER 5000

static minios_mutex_t g_qm;
static minios_cond_t g_qne;
static minios_cond_t g_qnf;
static int g_q[QBUF_N];
static int g_qh, g_qt, g_qc;

struct qctx {
    long long sum;
    int ok;
};

static int q_producer(void *arg)
{
    int id = (int)(uintptr_t)arg;
    for (int i = 0; i < QPER; i++) {
        if (minios_mutex_lock(&g_qm) != 0)
            return 1;
        while (g_qc == QBUF_N) {
            if (minios_cond_wait(&g_qnf, &g_qm) != 0) {
                minios_mutex_unlock(&g_qm);
                return 1;
            }
        }
        g_q[g_qt] = id * QPER + i;
        g_qt = (g_qt + 1) % QBUF_N;
        g_qc++;
        minios_cond_signal(&g_qne);
        minios_mutex_unlock(&g_qm);
    }
    return 0;
}

static int q_consumer(void *arg)
{
    struct qctx *q = (struct qctx *)arg;
    long long sum = 0;
    for (int i = 0; i < QPER; i++) {
        if (minios_mutex_lock(&g_qm) != 0)
            return 1;
        while (g_qc == 0) {
            if (minios_cond_wait(&g_qne, &g_qm) != 0) {
                minios_mutex_unlock(&g_qm);
                return 1;
            }
        }
        sum += g_q[g_qh];
        g_qh = (g_qh + 1) % QBUF_N;
        g_qc--;
        minios_cond_signal(&g_qnf);
        minios_mutex_unlock(&g_qm);
    }
    q->sum = sum;
    q->ok = 1;
    return 0;
}

static void f23_bounded_queue(void)
{
    minios_mutex_init(&g_qm);
    minios_cond_init(&g_qne);
    minios_cond_init(&g_qnf);
    g_qh = 0;
    g_qt = 0;
    g_qc = 0;
    struct qctx qc[2];
    memset(qc, 0, sizeof(qc));
    int tp[2], tc[2];
    int ok = 1;
    for (int i = 0; i < 2; i++) {
        tp[i] = minios_thread_create(q_producer, (void *)(uintptr_t)i,
                                     stack_at(i));
        tc[i] = minios_thread_create(q_consumer, &qc[i], stack_at(i + 2));
        if (tp[i] <= 0 || tc[i] <= 0)
            ok = 0;
    }
    for (int i = 0; i < 2; i++) {
        if (tp[i] > 0) {
            int st = -1;
            if (minios_thread_join(tp[i], &st) != 0 || st != 0)
                ok = 0;
        }
        if (tc[i] > 0) {
            int st = -1;
            if (minios_thread_join(tc[i], &st) != 0 || st != 0)
                ok = 0;
        }
    }
    long long expect = 0;
    for (int i = 0; i < 2 * QPER; i++)
        expect += i;
    long long total = qc[0].sum + qc[1].sum;
    mark("f23_bounded_queue", ok && qc[0].ok && qc[1].ok &&
         total == expect && g_qc == 0);
}

/* ---- F24: 64 waiters on one condvar, wake all via broadcast ---- */
#define BC_N 64
static minios_mutex_t g_bm;
static minios_cond_t g_bc;
static _Atomic int g_bready;
static _Atomic int g_bdone;
static _Atomic int g_bgo;

static int bc_worker(void *arg)
{
    (void)arg;
    if (minios_mutex_lock(&g_bm) != 0)
        return 1;
    atomic_fetch_add(&g_bready, 1);
    while (!atomic_load(&g_bgo)) {
        if (minios_cond_wait(&g_bc, &g_bm) != 0) {
            minios_mutex_unlock(&g_bm);
            return 1;
        }
    }
    minios_mutex_unlock(&g_bm);
    atomic_fetch_add(&g_bdone, 1);
    return 0;
}

static void f24_broadcast_64(void)
{
    minios_mutex_init(&g_bm);
    minios_cond_init(&g_bc);
    atomic_store(&g_bready, 0);
    atomic_store(&g_bdone, 0);
    atomic_store(&g_bgo, 0);
    int tid[BC_N];
    int ok = 1;
    for (int i = 0; i < BC_N; i++) {
        tid[i] = minios_thread_create(bc_worker, 0, stack_at(i));
        if (tid[i] <= 0)
            ok = 0;
    }
    if (ok && !wait_int(&g_bready, BC_N, 10000))
        ok = 0;
    minios_sleep_ms(300);
    if (minios_mutex_lock(&g_bm) != 0)
        ok = 0;
    atomic_store(&g_bgo, 1);
    minios_cond_broadcast(&g_bc);
    minios_mutex_unlock(&g_bm);
    for (int i = 0; i < BC_N; i++) {
        if (tid[i] > 0) {
            int st = -1;
            if (minios_thread_join(tid[i], &st) != 0 || st != 0)
                ok = 0;
        }
    }
    mark("f24_broadcast_64", ok && atomic_load(&g_bready) == BC_N &&
         atomic_load(&g_bdone) == BC_N);
}

/* ---- F25: lifecycle + frames after mutex/cond threads retire ---- */
static void f25_lifecycle(void)
{
    minios_mutex_t lm;
    minios_cond_t lc;
    minios_mutex_init(&lm);
    minios_mutex_destroy(&lm);
    minios_cond_init(&lc);
    minios_cond_destroy(&lc);

    struct minios_sysinfo a, b;
    minios_sysinfo(&a);
    minios_mutex_init(&g_mx);
    g_mx_counter = 0;
    int tid[8];
    int ok = 1;
    for (int i = 0; i < 8; i++) {
        tid[i] = minios_thread_create(mutex_worker,
                                      (void *)(uintptr_t)100, stack_at(i));
        if (tid[i] <= 0)
            ok = 0;
    }
    for (int i = 0; i < 8; i++) {
        if (tid[i] > 0) {
            int st = -1;
            if (minios_thread_join(tid[i], &st) != 0 || st != 0)
                ok = 0;
        }
    }
    minios_sleep_ms(200);
    minios_sysinfo(&b);
    mark("f25_lifecycle", ok && g_mx_counter == 800 &&
         b.free_frames + 64u >= a.free_frames);
}

int main(int argc, char **argv)
{
    if (argc > 1)
        return child_mode(argv[1]);
    say("[futex] fixture start\n");
    f01_again();
    f02_basic_wake();
    f03_timeout();
    f04_multi_wake_count();
    f05_address_isolation();
    f06_cross_vm();
    f07_invalid_args();
    f08_consecutive();
    f09_huge_timeout();
    f10_tiny_timeout();
    f11_race();
    f12_kill_waiter();
    f13_leader_exit();
    f14_slot_reuse();
    f15_table_grow();
    f16_stop_cont();
    f26_cont_before_deadline();
    f27_cont_infinite_wake();
    f28_wake_while_stopped();
    f17_sigint_mutex();
    f17b_sigint_cond();
    f17c_sigint_beats_timeout();
    f18_expired_not_woken();
    f19_mutex_exclusion();
    f20_trylock_contention();
    f21_cond_signal();
    f22_lost_wake();
    f23_bounded_queue();
    f24_broadcast_64();
    f25_lifecycle();
    if (failures == 0) {
        say("[futex] ALL PASS\n");
        return 0;
    }
    say("[futex] ALL FAIL\n");
    return 1;
}
