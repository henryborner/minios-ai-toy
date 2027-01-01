/* MiniOS MiniCC shared runtime - futex-backed user-space synchronization.
 * 100% original MIT code.
 *
 * Public types live in <minios.h>.  The public structures are plain
 * uint32_t words so the header stays valid C and C++.  Internally we use
 * GCC/Clang __atomic_* builtins (the same mechanism rt_libc.c uses for
 * call_once); 32-bit atomics need no libatomic on i386.
 *
 * Limits (also documented in minios.h):
 *   - mutex: non-recursive, no owner recording, no fairness guarantee.
 *     Destroying while locked/waited, or unlocking while not owning, is UB.
 *   - If a thread dies (kill, exception) while holding a mutex, waiters are
 *     not rescued: robust mutexes are not supported in v1.
 *   - cond: callers must use a predicate loop (spurious wakeups are valid).
 *     A 32-bit sequence counter may wrap after 2^32 signals (ABA).
 */
#include <stdint.h>
#include <stddef.h>
#include <minios.h>
#include "rt_syscall.h"

int minios_futex_wait(uint32_t *addr, uint32_t expected, uint32_t timeout_ms)
{
    return sys_futex_wait((uint32_t)(uintptr_t)addr, expected, timeout_ms);
}

int minios_futex_wake(uint32_t *addr, uint32_t count)
{
    return sys_futex_wake((uint32_t)(uintptr_t)addr, count);
}

/* ------------------------------------------------------------------------- */
/* Mutex: 0 = free, 1 = held.  Exchange is the only acquisition path.          */
/* ------------------------------------------------------------------------- */

void minios_mutex_init(minios_mutex_t *m)
{
    if (m)
        __atomic_store_n(&m->state, 0u, __ATOMIC_RELEASE);
}

void minios_mutex_destroy(minios_mutex_t *m)
{
    /* No kernel resources to release.  Caller must ensure nobody uses it. */
    (void)m;
}

int minios_mutex_lock(minios_mutex_t *m)
{
    if (!m)
        return -1;
    for (;;) {
        if (__atomic_exchange_n(&m->state, 1u, __ATOMIC_ACQUIRE) == 0u)
            return 0;
        /* The lock is held.  If the value becomes 0 before we reach the
         * kernel, FUTEX_WAIT returns AGAIN immediately and we re-check. */
        int r = sys_futex_wait((uint32_t)(uintptr_t)&m->state, 1u, 0u);
        if (r == MINIOS_FUTEX_INTR || r < 0)
            return -1;      /* interrupted: the mutex was NOT acquired */
    }
}

int minios_mutex_trylock(minios_mutex_t *m)
{
    if (!m)
        return 0;
    /* state is only 0 or 1: replacing 1 by 1 is a no-op, so a failed
     * exchange never disturbs the current owner. */
    return __atomic_exchange_n(&m->state, 1u, __ATOMIC_ACQUIRE) == 0u ? 1 : 0;
}

void minios_mutex_unlock(minios_mutex_t *m)
{
    if (!m)
        return;
    __atomic_store_n(&m->state, 0u, __ATOMIC_RELEASE);
    (void)sys_futex_wake((uint32_t)(uintptr_t)&m->state, 1u);
}

/* ------------------------------------------------------------------------- */
/* Condvar: one 32-bit sequence word.  signal/broadcast bump the sequence     */
/* BEFORE waking, so a waiter that has not reached FUTEX_WAIT yet sees a      */
/* different word and returns AGAIN instead of sleeping.                      */
/* ------------------------------------------------------------------------- */

void minios_cond_init(minios_cond_t *c)
{
    if (c)
        __atomic_store_n(&c->seq, 0u, __ATOMIC_RELEASE);
}

void minios_cond_destroy(minios_cond_t *c)
{
    (void)c;
}

int minios_cond_wait(minios_cond_t *c, minios_mutex_t *m)
{
    if (!c || !m)
        return -1;
    uint32_t seq = __atomic_load_n(&c->seq, __ATOMIC_ACQUIRE);
    minios_mutex_unlock(m);
    int r = sys_futex_wait((uint32_t)(uintptr_t)&c->seq, seq, 0u);
    /* Always return holding the mutex, even when interrupted. */
    while (minios_mutex_lock(m) != 0) {
    }
    return (r == MINIOS_FUTEX_INTR || r < 0) ? -1 : 0;
}

void minios_cond_signal(minios_cond_t *c)
{
    if (!c)
        return;
    (void)__atomic_add_fetch(&c->seq, 1u, __ATOMIC_RELEASE);
    (void)sys_futex_wake((uint32_t)(uintptr_t)&c->seq, 1u);
}

void minios_cond_broadcast(minios_cond_t *c)
{
    if (!c)
        return;
    (void)__atomic_add_fetch(&c->seq, 1u, __ATOMIC_RELEASE);
    (void)sys_futex_wake((uint32_t)(uintptr_t)&c->seq, 0xFFFFFFFFu);
}
