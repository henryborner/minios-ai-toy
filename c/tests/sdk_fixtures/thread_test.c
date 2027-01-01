/* MiniOS user-thread test fixture (docs/user-threads-design.zh-CN.md).
 *
 * Runs as `D:/THREAD.MEX` from the separate FAT32 test disk and prints one
 * `[thread] <name> PASS|FAIL` line per check, then `[thread] ALL PASS`.
 * Stage-B checks only: create/join/self, shared address space, join states,
 * per-thread stacks/kernel stacks and argument validation.  Leader-exit /
 * kill group scenarios live in later stages.
 *
 * 100% original MIT code.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdatomic.h>
#include <minios.h>

#define TSTACK_BYTES 8192
#define MAX_TSTACKS 24

static unsigned char g_stacks[MAX_TSTACKS][TSTACK_BYTES]
    __attribute__((aligned(16)));
static int failures;

static void *stack_at(int i)
{
    return (void *)(g_stacks[i] + TSTACK_BYTES);
}

static void say(const char *s)
{
    minios_serial_write(s, (uint32_t)strlen(s));
}

static void mark(const char *name, int ok)
{
    char line[128];
    snprintf(line, sizeof(line), "[thread] %-28s %s\n",
             name, ok ? "PASS" : "FAIL");
    say(line);
    if (!ok)
        failures++;
}

static int raw_sys3(unsigned num, uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t ret;
    __asm__ __volatile__("int $0x80"
                         : "=a"(ret)
                         : "a"(num), "b"(a), "c"(b), "d"(c)
                         : "memory", "cc");
    return (int)ret;
}

/* ---- T1: basic create + join + return status ---- */
static volatile int t1_wrote;
static int t1_entry(void *arg)
{
    (void)arg;
    t1_wrote = 0x5A5A;
    return 7;
}

static void t1_basic(void)
{
    int st = -1;
    t1_wrote = 0;
    int tid = minios_thread_create(t1_entry, 0, stack_at(0));
    int rc = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("t1_create_join", tid > 0 && rc == 0 && st == 7 &&
         t1_wrote == 0x5A5A);
}

/* ---- T2: argument passing ---- */
struct t2_ctx {
    int a;
    int b;
    int result;
};

static int t2_entry(void *arg)
{
    struct t2_ctx *c = (struct t2_ctx *)arg;
    c->result = c->a * 1000 + c->b;
    return c->result;
}

static void t2_arg(void)
{
    struct t2_ctx c;
    int st = -1;
    c.a = 12;
    c.b = 34;
    c.result = 0;
    int tid = minios_thread_create(t2_entry, &c, stack_at(0));
    int rc = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("t2_arg_passing", rc == 0 && st == 12034 && c.result == 12034);
}

/* ---- T3: 4 threads atomic increment ---- */
static _Atomic int t3_counter;
static int t3_entry(void *arg)
{
    (void)arg;
    for (int i = 0; i < 10000; i++)
        atomic_fetch_add(&t3_counter, 1);
    return 0;
}

static void t3_atomic(void)
{
    int tids[4];
    int ok = 1;
    atomic_store(&t3_counter, 0);
    for (int i = 0; i < 4; i++) {
        tids[i] = minios_thread_create(t3_entry, 0, stack_at(i));
        if (tids[i] <= 0)
            ok = 0;
    }
    for (int i = 0; i < 4; i++) {
        int st = -1;
        if (tids[i] > 0 && minios_thread_join(tids[i], &st) != 0)
            ok = 0;
        if (st != 0)
            ok = 0;
    }
    mark("t3_atomic_40000", ok && atomic_load(&t3_counter) == 40000);
}

/* ---- T4: join blocks until the worker exits ---- */
static int t4_entry(void *arg)
{
    (void)arg;
    minios_sleep_ms(100);
    return 42;
}

static void t4_join_blocks(void)
{
    uint32_t start = minios_ticks_ms();
    int tid = minios_thread_create(t4_entry, 0, stack_at(0));
    int st = -1;
    int rc = tid > 0 ? minios_thread_join(tid, &st) : -1;
    uint32_t elapsed = minios_ticks_ms() - start;
    mark("t4_join_blocks", rc == 0 && st == 42 && elapsed >= 80);
}

/* ---- T5: userspace spinlock + yield (no kernel futex) ---- */
static _Atomic int t5_lock;
static _Atomic int t5_value;
static int t5_entry(void *arg)
{
    int n = (int)(uintptr_t)arg;
    for (int i = 0; i < n; i++) {
        while (atomic_exchange(&t5_lock, 1))
            minios_yield();
        atomic_fetch_add(&t5_value, 1);
        atomic_store(&t5_lock, 0);
        if ((i & 7) == 0)
            minios_yield();
    }
    return 0;
}

static void t5_spinlock(void)
{
    int tids[2];
    int ok = 1;
    atomic_store(&t5_lock, 0);
    atomic_store(&t5_value, 0);
    tids[0] = minios_thread_create(t5_entry, (void *)(uintptr_t)1000,
                                   stack_at(0));
    tids[1] = minios_thread_create(t5_entry, (void *)(uintptr_t)1000,
                                   stack_at(1));
    for (int i = 0; i < 2; i++) {
        int st = -1;
        if (tids[i] <= 0)
            ok = 0;
        else if (minios_thread_join(tids[i], &st) != 0 || st != 0)
            ok = 0;
    }
    mark("t5_spinlock_yield", ok && atomic_load(&t5_value) == 2000);
}

/* ---- T6: each thread's stack is private ---- */
static int t6_entry(void *arg)
{
    int id = (int)(uintptr_t)arg;
    volatile unsigned char local[192];
    for (int i = 0; i < 192; i++)
        local[i] = (unsigned char)(id * 37 + i);
    for (int r = 0; r < 60; r++) {
        minios_yield();
        for (int i = 0; i < 192; i++)
            if (local[i] != (unsigned char)(id * 37 + i))
                return 1000 + id;
    }
    return id;
}

static void t6_stack_isolation(void)
{
    int tids[4];
    int ok = 1;
    for (int i = 0; i < 4; i++) {
        tids[i] = minios_thread_create(t6_entry,
                                       (void *)(uintptr_t)i, stack_at(i));
        if (tids[i] <= 0)
            ok = 0;
    }
    for (int i = 0; i < 4; i++) {
        int st = -1;
        if (tids[i] <= 0 || minios_thread_join(tids[i], &st) != 0)
            ok = 0;
        if (st != i)
            ok = 0;
    }
    mark("t6_stack_isolation", ok);
}

/* ---- T7: invalid CREATE arguments are rejected without leaks ---- */
static int try_bad_create(struct minios_thread_req *r)
{
    int tid = raw_sys3(47u, 0u, (uint32_t)(uintptr_t)r, 0u);
    if (tid > 0) {
        int st;
        minios_thread_join(tid, &st);
        return 0;
    }
    return tid < 0;
}

static void t7_invalid_create(void)
{
    struct minios_thread_req r;
    int ok = 1;
    memset(&r, 0, sizeof(r));
    r.entry = (uint32_t)(uintptr_t)&t1_entry;
    r.stack_top = (uint32_t)(uintptr_t)stack_at(0);
    r.trampoline = (uint32_t)(uintptr_t)&minios_thread_create;
    r.flags = 1u;
    if (!try_bad_create(&r))
        ok = 0;
    r.flags = 0;
    r.entry = 0;
    if (!try_bad_create(&r))
        ok = 0;
    r.entry = (uint32_t)(uintptr_t)&t1_entry;
    r.trampoline = 0;
    if (!try_bad_create(&r))
        ok = 0;
    r.trampoline = (uint32_t)(uintptr_t)&minios_thread_create;
    r.stack_top = (uint32_t)(uintptr_t)stack_at(0) + 1u;
    if (!try_bad_create(&r))
        ok = 0;
    r.stack_top = 16u;
    if (!try_bad_create(&r))
        ok = 0;
    r.stack_top = 0x20000000u;
    if (!try_bad_create(&r))
        ok = 0;
    if (raw_sys3(47u, 0u, 0u, 0u) >= 0)
        ok = 0;
    if (minios_thread_create(0, 0, stack_at(0)) >= 0)
        ok = 0;
    if (minios_thread_create(t1_entry, 0, 0) >= 0)
        ok = 0;
    if (minios_thread_create(t1_entry, 0, (void *)16) >= 0)
        ok = 0;
    if (minios_thread_create(t1_entry, 0, (char *)stack_at(0) + 1) >= 0)
        ok = 0;
    mark("t7_invalid_create", ok);
}

/* ---- T8: invalid JOIN calls ---- */
static int t8_entry(void *arg)
{
    (void)arg;
    return 3;
}

static void t8_invalid_join(void)
{
    int st = 0;
    int ok = 1;
    if (minios_thread_join(minios_thread_self(), &st) != -1)
        ok = 0;
    if (minios_thread_join(minios_getpid(), &st) != -1)
        ok = 0;
    if (minios_thread_join(0x7FFFFFFF, &st) != -1)
        ok = 0;
    if (minios_thread_join(0, &st) != -1)
        ok = 0;
    int tid = minios_thread_create(t8_entry, 0, stack_at(0));
    if (tid <= 0 || minios_thread_join(tid, &st) != 0 || st != 3)
        ok = 0;
    if (minios_thread_join(tid, &st) != -1)
        ok = 0;
    mark("t8_invalid_join", ok);
}

/* ---- T9: create/join churn does not leak frames ---- */
static int t9_entry(void *arg)
{
    (void)arg;
    return 0;
}

static void t9_cycles(void)
{
    struct minios_sysinfo a, b;
    int ok = 1;
    minios_sysinfo(&a);
    for (int i = 0; i < 100; i++) {
        int st = -1;
        int tid = minios_thread_create(t9_entry, 0, stack_at(0));
        if (tid <= 0 || minios_thread_join(tid, &st) != 0 || st != 0) {
            ok = 0;
            break;
        }
    }
    minios_sleep_ms(60);
    minios_sysinfo(&b);
    mark("t9_cycles_no_leak", ok && b.free_frames + 16u >= a.free_frames);
}

/* ---- T10: shared static memory ---- */
static int t10_entry(void *arg)
{
    int *p = (int *)arg;
    p[0] = 0x12345678;
    p[1] = p[0] ^ 0x00FF00FF;
    return 0;
}

static void t10_shared_memory(void)
{
    static int shared[4];
    int st = -1;
    shared[0] = shared[1] = 0;
    int tid = minios_thread_create(t10_entry, shared, stack_at(0));
    int rc = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("t10_shared_memory", rc == 0 && st == 0 &&
         shared[0] == 0x12345678 && shared[1] == (int)(0x12345678 ^ 0x00FF00FF));
}

/* ---- T15: worker serial output (single writer) ---- */
static const char t15_text[] = "[thread] from-worker\n";
static int t15_entry(void *arg)
{
    (void)arg;
    minios_serial_write(t15_text, (uint32_t)strlen(t15_text));
    return 0;
}

static void t15_worker_output(void)
{
    int st = -1;
    int tid = minios_thread_create(t15_entry, 0, stack_at(0));
    int rc = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("t15_worker_output", rc == 0 && st == 0);
}

/* ---- T17: pid vs tid semantics ---- */
static int t17_bad;
static int t17_entry(void *arg)
{
    (void)arg;
    int leader = minios_getpid();
    int self = minios_thread_self();
    if (leader <= 0 || self <= 0 || self == leader)
        t17_bad = 1;
    return 0;
}

static void t17_ids(void)
{
    int st = -1;
    int leader = minios_getpid();
    int self = minios_thread_self();
    t17_bad = 0;
    int tid = minios_thread_create(t17_entry, 0, stack_at(0));
    int rc = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("t17_pid_vs_tid", rc == 0 && st == 0 && !t17_bad &&
         self == leader && minios_thread_self() == leader);
}

/* ---- T18: explicit minios_thread_exit(status) ---- */
static int t18_entry(void *arg)
{
    (void)arg;
    minios_thread_exit(55);
    return 0;
}

static void t18_thread_exit(void)
{
    int st = -1;
    int tid = minios_thread_create(t18_entry, 0, stack_at(0));
    int rc = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("t18_thread_exit", rc == 0 && st == 55);
}

/* ---- T21: invalid status_out does not consume the target ---- */
static void t21_bad_status_out(void)
{
    int st = -1;
    int tid = minios_thread_create(t1_entry, 0, stack_at(0));
    int bad = tid > 0 ? minios_thread_join(tid, (int *)0x10) : 99;
    int rc = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("t21_bad_status_out", tid > 0 && bad == -1 && rc == 0 && st == 7);
}

/* ---- T22: unjoined zombie stays joinable after reaper runs ---- */
static int t22_entry(void *arg)
{
    (void)arg;
    return 99;
}

static void t22_zombie_retention(void)
{
    int st = -1;
    int tid = minios_thread_create(t22_entry, 0, stack_at(0));
    minios_sleep_ms(120);
    int rc = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("t22_zombie_retention", rc == 0 && st == 99);
}

/* ---- T25: many threads at once (grows task_cap past 16) ---- */
static int t25_entry(void *arg)
{
    int v = (int)(uintptr_t)arg;
    minios_yield();
    return v + 1;
}

static void t25_task_grow(void)
{
    int tids[20];
    int ok = 1;
    for (int i = 0; i < 20; i++) {
        tids[i] = minios_thread_create(t25_entry,
                                       (void *)(uintptr_t)i, stack_at(i));
        if (tids[i] <= 0)
            ok = 0;
    }
    for (int i = 0; i < 20; i++) {
        int st = -1;
        if (tids[i] <= 0 || minios_thread_join(tids[i], &st) != 0)
            ok = 0;
        if (st != i + 1)
            ok = 0;
    }
    mark("t25_task_table_grow", ok);
}

/* ---- T11: fds are per-thread (stage-B scope) ---- */
static volatile int t11_fd = -1;
static int t11_open_entry(void *arg)
{
    (void)arg;
    /* SYS_OPEN_RO = 12: EBX = name. */
    t11_fd = raw_sys3(12u, (uint32_t)(uintptr_t)"MPY.BIN", 0u, 0u);
    return t11_fd > 0 ? 0 : -1;
}

static int t11_read_entry(void *arg)
{
    (void)arg;
    int fd = t11_fd;
    char buf[8];
    if (fd <= 0)
        return -2;
    return raw_sys3(13u, (uint32_t)fd, (uint32_t)(uintptr_t)buf, 8u);
}

static void t11_per_thread_fds(void)
{
    int st = -1;
    int ok = 1;
    t11_fd = -1;
    int a = minios_thread_create(t11_open_entry, 0, stack_at(0));
    if (a <= 0 || minios_thread_join(a, &st) != 0 || st != 0 || t11_fd <= 0)
        ok = 0;
    if (ok) {
        /* The main thread's fd table is empty: same number must fail. */
        char buf[8];
        if (raw_sys3(13u, (uint32_t)t11_fd, (uint32_t)(uintptr_t)buf, 8u) >= 0)
            ok = 0;
        int st2 = -9;
        int b = minios_thread_create(t11_read_entry, 0, stack_at(1));
        if (b <= 0 || minios_thread_join(b, &st2) != 0 || st2 >= 0)
            ok = 0;
    }
    mark("t11_per_thread_fds", ok);
}

/* ---- stage C helpers: spawn this fixture in a child mode ---- */
static int long_sleeper(void *arg)
{
    (void)arg;
    for (int i = 0; i < 600; i++)
        minios_sleep_ms(100);
    return 0;
}

static int t14_victim(void *arg)
{
    (void)arg;
    minios_sleep_ms(5000);
    return 0;
}

static int child_join_target;
static int child_joiner(void *arg)
{
    (void)arg;
    int st = 0;
    minios_thread_join(child_join_target, &st);
    return 0;
}

static int spawn_self(const char *mode)
{
    const char *av[2];
    av[0] = "D:/THREAD.MEX";
    av[1] = mode;
    return minios_spawn_args("D:/THREAD.MEX", av, 2);
}

/* Child processes used by the leader-exit / group-kill scenarios. */
static int child_mode(const char *mode)
{
    if (strcmp(mode, "leader_exit") == 0) {
        if (minios_thread_create(long_sleeper, 0, stack_at(0)) <= 0)
            return 90;
        minios_sleep_ms(60);
        return 0;                    /* leader returns: group must die */
    }
    if (strcmp(mode, "hold_workers") == 0) {
        if (minios_thread_create(long_sleeper, 0, stack_at(0)) <= 0)
            return 91;
        for (;;)
            minios_sleep_ms(500);
    }
    if (strcmp(mode, "leader_join") == 0) {
        int a = minios_thread_create(long_sleeper, 0, stack_at(0));
        if (a <= 0)
            return 92;
        child_join_target = a;
        if (minios_thread_create(child_joiner, 0, stack_at(1)) <= 0)
            return 93;
        minios_sleep_ms(60);
        return 0;
    }
    if (strcmp(mode, "zombie_exit") == 0) {
        if (minios_thread_create(t22_entry, 0, stack_at(0)) <= 0)
            return 94;
        minios_sleep_ms(150);
        return 0;                    /* leaves that worker unjoined */
    }
    return 95;
}

/* ---- T12: leader exit kills its workers and wait() returns promptly ---- */
static void t12_leader_exit(void)
{
    struct minios_sysinfo a, b;
    minios_sysinfo(&a);
    int pid = spawn_self("leader_exit");
    uint32_t t0 = minios_ticks_ms();
    int st = pid > 0 ? minios_wait(pid, 0) : -1;
    uint32_t dt = minios_ticks_ms() - t0;
    minios_sleep_ms(200);
    minios_sysinfo(&b);
    mark("t12_leader_exit_kills", pid > 0 && st == 0 && dt < 2000 &&
         b.free_frames + 64u >= a.free_frames);
}

/* ---- T13: external kill(leader) kills the whole group ---- */
static void t13_kill_leader_group(void)
{
    struct minios_sysinfo a, b;
    minios_sysinfo(&a);
    int pid = spawn_self("hold_workers");
    int ok = pid > 0;
    if (ok) {
        minios_sleep_ms(150);
        int k = minios_kill(pid);
        uint32_t t0 = minios_ticks_ms();
        int st = minios_wait(pid, 0);
        uint32_t dt = minios_ticks_ms() - t0;
        ok = (k == 1 && st == 0xFFFF && dt < 2000);
    }
    minios_sleep_ms(200);
    minios_sysinfo(&b);
    mark("t13_kill_leader_group", ok && b.free_frames + 64u >= a.free_frames);
}

/* ---- T14: kill(worker_tid) kills only that worker, join sees 0xFFFF ---- */
static void t14_kill_worker_only(void)
{
    int st = -1;
    int tid = minios_thread_create(t14_victim, 0, stack_at(0));
    int ok = tid > 0;
    int k = -1;
    if (ok) {
        minios_sleep_ms(20);
        k = minios_kill(tid);
        if (k != 1) {
            ok = 0;
        } else if (minios_thread_join(tid, &st) != 0 || st != 0xFFFF) {
            ok = 0;
        }
    }
    mark("t14_kill_worker_only", ok && k == 1);
}

/* ---- T20: a worker may not kill its own leader (returns 0, both live) ---- */
static volatile int t20_rc = -99;
static int t20_entry(void *arg)
{
    (void)arg;
    t20_rc = minios_kill(minios_getpid());
    return 0;
}

static void t20_worker_kill_leader_refused(void)
{
    int st = -1;
    t20_rc = -99;
    int tid = minios_thread_create(t20_entry, 0, stack_at(0));
    int rc = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("t20_worker_kill_leader", rc == 0 && st == 0 && t20_rc == 0 &&
         minios_getpid() > 0);
}

/* ---- T24: leader exits while another worker is blocked in join ---- */
static void t24_leader_exit_joiner(void)
{
    int pid = spawn_self("leader_join");
    uint32_t t0 = minios_ticks_ms();
    int st = pid > 0 ? minios_wait(pid, 0) : -1;
    uint32_t dt = minios_ticks_ms() - t0;
    minios_sleep_ms(200);
    mark("t24_leader_exit_joiner", pid > 0 && st == 0 && dt < 2000);
}

/* ---- T26: worker calling legacy SYS_EXIT_STATUS only ends itself ---- */
static int t26_entry(void *arg)
{
    (void)arg;
    raw_sys3(11u, 7u, 0u, 0u);
    return 0;
}

static void t26_worker_sys_exit(void)
{
    int st = -1;
    int tid = minios_thread_create(t26_entry, 0, stack_at(0));
    int rc = tid > 0 ? minios_thread_join(tid, &st) : -1;
    mark("t26_worker_sys_exit", rc == 0 && st == 7);
}

/* ---- T27: leader exit abandons a DONE worker zombie (reaped but unjoined) ---- */
static void t27_leader_exit_zombie(void)
{
    struct minios_sysinfo a, b;
    minios_sysinfo(&a);
    int pid = spawn_self("zombie_exit");
    int st = pid > 0 ? minios_wait(pid, 0) : -1;
    minios_sleep_ms(200);
    minios_sysinfo(&b);
    mark("t27_leader_exit_zombie", pid > 0 && st == 0 &&
         b.free_frames + 64u >= a.free_frames);
}

int main(int argc, char **argv)
{
    if (argc > 1)
        return child_mode(argv[1]);
    say("[thread] fixture start\n");
    t1_basic();
    t2_arg();
    t3_atomic();
    t4_join_blocks();
    t5_spinlock();
    t6_stack_isolation();
    t7_invalid_create();
    t8_invalid_join();
    t9_cycles();
    t10_shared_memory();
    t11_per_thread_fds();
    t12_leader_exit();
    t13_kill_leader_group();
    t14_kill_worker_only();
    t15_worker_output();
    t17_ids();
    t18_thread_exit();
    t20_worker_kill_leader_refused();
    t21_bad_status_out();
    t22_zombie_retention();
    t24_leader_exit_joiner();
    t25_task_grow();
    t26_worker_sys_exit();
    t27_leader_exit_zombie();
    if (failures == 0) {
        say("[thread] ALL PASS\n");
        return 0;
    }
    say("[thread] ALL FAIL\n");
    return 1;
}
