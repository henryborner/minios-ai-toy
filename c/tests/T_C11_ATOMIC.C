/* M8d: C11 <stdatomic.h> and _Atomic, executed inside MiniOS.
 *
 * Every operation is checked for both its return value and the resulting
 * memory value.  The same source exercises 1/2/4/8-byte i586 hardware
 * atomics (xchg / lock xadd / lock cmpxchg / lock cmpxchg8b). */
#include <stddef.h>
#include <string.h>
#include <stdatomic.h>
#include <minios.h>

/* File-scope atomic objects (initialized .data and zero .bss). */
static atomic_int g_init = 42;
static atomic_llong g_ll = 1234567890123LL;
static _Atomic(int *) g_ap;
static atomic_flag g_flag = ATOMIC_FLAG_INIT;

static int check_u8(void)
{
    atomic_uchar uc = 1;
    atomic_schar sc = -5;
    atomic_bool b = 0;
    unsigned char e;
    _Bool be;
    int ok = 1;

    ok &= (atomic_load(&uc) == 1);
    atomic_store(&uc, 200);
    ok &= (atomic_load(&uc) == 200);
    ok &= (atomic_exchange(&uc, 7) == 200);
    ok &= (atomic_load(&uc) == 7);

    e = 7;
    ok &= (atomic_compare_exchange_strong(&uc, &e, 9) == 1);
    ok &= (e == 7 && atomic_load(&uc) == 9);
    e = 1;
    ok &= (atomic_compare_exchange_strong(&uc, &e, 10) == 0);
    ok &= (e == 9 && atomic_load(&uc) == 9);
    e = 9;
    ok &= (atomic_compare_exchange_weak(&uc, &e, 11) == 1);
    ok &= (e == 9 && atomic_load(&uc) == 11);
    e = 0;
    ok &= (atomic_compare_exchange_weak(&uc, &e, 12) == 0);
    ok &= (e == 11 && atomic_load(&uc) == 11);

    ok &= (atomic_fetch_add(&uc, 10) == 11);
    ok &= (atomic_load(&uc) == 21);
    ok &= (atomic_fetch_sub(&uc, 1) == 21);
    ok &= (atomic_load(&uc) == 20);
    ok &= (atomic_fetch_or(&uc, 0x80) == 20);
    ok &= (atomic_load(&uc) == 0x94);
    ok &= (atomic_fetch_xor(&uc, 0x14) == 0x94);
    ok &= (atomic_load(&uc) == 0x80);
    ok &= (atomic_fetch_and(&uc, 0x3F) == 0x80);
    ok &= (atomic_load(&uc) == 0);

    uc = 5;
    ok &= (uc++ == 5);
    ok &= (uc == 6);
    ok &= (++uc == 7);
    ok &= (uc-- == 7);
    ok &= (uc == 6);
    ok &= (--uc == 5);
    uc = 100;
    uc += 50;
    ok &= (uc == 150);
    uc -= 30;
    ok &= (uc == 120);
    uc |= 0x0F;
    ok &= (uc == 0x7F);
    uc &= 0x3C;
    ok &= (uc == 0x3C);
    uc ^= 0x05;
    ok &= (uc == 0x39);

    ok &= (atomic_fetch_add(&sc, 3) == -5);
    ok &= (atomic_load(&sc) == -2);
    sc--;
    ok &= (sc == -3);
    sc += 1;
    ok &= (sc == -2);
    ok &= (atomic_fetch_or(&sc, 1) == -2);
    ok &= (atomic_load(&sc) == -1);

    ok &= (atomic_load(&b) == 0);
    atomic_store(&b, 1);
    ok &= (atomic_load(&b) == 1);
    ok &= (atomic_exchange(&b, 0) == 1);
    ok &= (atomic_load(&b) == 0);
    e = 0;
    be = 0;
    ok &= (atomic_compare_exchange_strong(&b, &be, 1) == 1);
    ok &= (atomic_load(&b) == 1);
    return ok;
}

static int check_u16(void)
{
    atomic_ushort us = 0x0100;
    atomic_short ss = -100;
    unsigned short e;
    int ok = 1;

    ok &= (atomic_load(&us) == 0x0100);
    atomic_store(&us, 0x1234);
    ok &= (atomic_load(&us) == 0x1234);
    ok &= (atomic_exchange(&us, 0x00FF) == 0x1234);
    ok &= (atomic_load(&us) == 0x00FF);
    e = 0x00FF;
    ok &= (atomic_compare_exchange_strong(&us, &e, 0x2000) == 1);
    ok &= (atomic_load(&us) == 0x2000);
    e = 1;
    ok &= (atomic_compare_exchange_weak(&us, &e, 0x3000) == 0);
    ok &= (e == 0x2000 && atomic_load(&us) == 0x2000);
    ok &= (atomic_fetch_add(&us, 0x100) == 0x2000);
    ok &= (atomic_load(&us) == 0x2100);
    ok &= (atomic_fetch_sub(&us, 0x100) == 0x2100);
    ok &= (atomic_load(&us) == 0x2000);
    ok &= (atomic_fetch_or(&us, 0x00F0) == 0x2000);
    ok &= (atomic_load(&us) == 0x20F0);
    ok &= (atomic_fetch_xor(&us, 0x0030) == 0x20F0);
    ok &= (atomic_load(&us) == 0x20C0);
    ok &= (atomic_fetch_and(&us, 0x0FFF) == 0x20C0);
    ok &= (atomic_load(&us) == 0x00C0);

    us = 0xFFFF;
    us++;
    ok &= (us == 0);
    us--;
    ok &= (us == 0xFFFF);
    us += 2;
    ok &= (us == 1);
    us -= 3;
    ok &= (us == 0xFFFE);

    ok &= (atomic_fetch_add(&ss, 60) == -100);
    ok &= (atomic_load(&ss) == -40);
    ss += 10;
    ok &= (ss == -30);
    ss--;
    ok &= (ss == -31);
    return ok;
}

static int check_u32(void)
{
    atomic_int ai = 10;
    atomic_uint au = 0xFFFFFFFFu;
    int e;
    unsigned int ue;
    int ok = 1;

    ok &= (atomic_load(&ai) == 10);
    atomic_store(&ai, 20);
    ok &= (atomic_load(&ai) == 20);
    ok &= (atomic_exchange(&ai, 30) == 20);
    ok &= (atomic_load(&ai) == 30);

    e = 30;
    ok &= (atomic_compare_exchange_strong(&ai, &e, 40) == 1);
    ok &= (e == 30 && atomic_load(&ai) == 40);
    e = 7;
    ok &= (atomic_compare_exchange_strong(&ai, &e, 50) == 0);
    ok &= (e == 40 && atomic_load(&ai) == 40);
    e = 40;
    ok &= (atomic_compare_exchange_weak(&ai, &e, 50) == 1);
    ok &= (atomic_load(&ai) == 50);
    e = 0;
    ok &= (atomic_compare_exchange_weak(&ai, &e, 60) == 0);
    ok &= (e == 50 && atomic_load(&ai) == 50);

    ok &= (atomic_fetch_add(&ai, 5) == 50);
    ok &= (atomic_load(&ai) == 55);
    ok &= (atomic_fetch_sub(&ai, 5) == 55);
    ok &= (atomic_load(&ai) == 50);
    ok &= (atomic_fetch_or(&ai, 0x100) == 50);
    ok &= (atomic_load(&ai) == 0x132);
    ok &= (atomic_fetch_xor(&ai, 0x030) == 0x132);
    ok &= (atomic_load(&ai) == 0x102);
    ok &= (atomic_fetch_and(&ai, 0x0FF) == 0x102);
    ok &= (atomic_load(&ai) == 0x002);

    ai = 9;
    ok &= (ai++ == 9);
    ok &= (ai == 10);
    ok &= (++ai == 11);
    ok &= (ai-- == 11);
    ok &= (ai == 10);
    ok &= (--ai == 9);
    ai += 5;
    ok &= (ai == 14);
    ai -= 3;
    ok &= (ai == 11);
    ai |= 0xF0;
    ok &= (ai == 0xFB);
    ai &= 0x3F;
    ok &= (ai == 0x3B);
    ai ^= 0x05;
    ok &= (ai == 0x3E);

    ue = 0xFFFFFFFFu;
    ok &= (atomic_load(&au) == 0xFFFFFFFFu);
    ok &= (atomic_fetch_add(&au, 2) == 0xFFFFFFFFu);
    ok &= (atomic_load(&au) == 1);
    ok &= (atomic_fetch_sub(&au, 2) == 1);
    ok &= (atomic_load(&au) == 0xFFFFFFFFu);
    au += 1;
    ok &= (au == 0);
    au--;
    ok &= (au == 0xFFFFFFFFu);
    ok &= (atomic_exchange_explicit(&au, 7, memory_order_acq_rel) ==
           0xFFFFFFFFu);
    ok &= (atomic_load_explicit(&au, memory_order_acquire) == 7);
    atomic_store_explicit(&au, 9, memory_order_release);
    ok &= (atomic_load(&au) == 9);
    return ok;
}

static int check_pointer(void)
{
    int arr[4] = { 10, 20, 30, 40 };
    _Atomic(int *) ap = arr;
    int *e;
    int ok = 1;

    ok &= (atomic_load(&ap) == arr);
    atomic_store(&ap, &arr[1]);
    ok &= (atomic_load(&ap) == &arr[1]);
    ok &= (atomic_exchange(&ap, &arr[2]) == &arr[1]);
    ok &= (atomic_load(&ap) == &arr[2]);

    e = &arr[2];
    ok &= (atomic_compare_exchange_strong(&ap, &e, &arr[3]) == 1);
    ok &= (atomic_load(&ap) == &arr[3]);
    e = &arr[0];
    ok &= (atomic_compare_exchange_weak(&ap, &e, &arr[1]) == 0);
    ok &= (e == &arr[3] && atomic_load(&ap) == &arr[3]);

    ap = arr;
    ok &= (atomic_fetch_add(&ap, 1) == arr);
    ok &= (atomic_load(&ap) == &arr[1]);
    ok &= (atomic_fetch_add(&ap, 2) == &arr[1]);
    ok &= (atomic_load(&ap) == &arr[3]);
    ok &= (atomic_fetch_sub(&ap, 1) == &arr[3]);
    ok &= (atomic_load(&ap) == &arr[2]);

    ap++;
    ok &= (atomic_load(&ap) == &arr[3]);
    ap--;
    ok &= (atomic_load(&ap) == &arr[2]);
    ap += 2;
    ok &= (atomic_load(&ap) == &arr[4]);
    ap -= 3;
    ok &= (atomic_load(&ap) == &arr[1]);

    ok &= (*atomic_load(&ap) == 20);
    return ok;
}

static int check_u64(void)
{
    atomic_llong all = 10000000000LL;
    atomic_ullong aull = 0xFFFFFFFFFFFFFF00ULL;
    long long e;
    unsigned long long ue;
    int ok = 1;

    ok &= (atomic_load(&all) == 10000000000LL);
    atomic_store(&all, 20000000000LL);
    ok &= (atomic_load(&all) == 20000000000LL);
    ok &= (atomic_exchange(&all, 30000000000LL) == 20000000000LL);
    ok &= (atomic_load(&all) == 30000000000LL);

    e = 30000000000LL;
    ok &= (atomic_compare_exchange_strong(&all, &e, 40000000000LL) == 1);
    ok &= (e == 30000000000LL && atomic_load(&all) == 40000000000LL);
    e = 1;
    ok &= (atomic_compare_exchange_strong(&all, &e, 50000000000LL) == 0);
    ok &= (e == 40000000000LL && atomic_load(&all) == 40000000000LL);
    e = 40000000000LL;
    ok &= (atomic_compare_exchange_weak(&all, &e, 50000000000LL) == 1);
    ok &= (e == 40000000000LL && atomic_load(&all) == 50000000000LL);

    ok &= (atomic_fetch_add(&all, 50000000000LL) == 50000000000LL);
    ok &= (atomic_load(&all) == 100000000000LL);
    ok &= (atomic_fetch_sub(&all, 50000000000LL) == 100000000000LL);
    ok &= (atomic_load(&all) == 50000000000LL);
    all = 0x2540BE400LL;
    ok &= (atomic_fetch_or(&all, 0x100000000LL) == 0x2540BE400LL);
    ok &= (atomic_load(&all) == 0x3540BE400LL);
    ok &= (atomic_fetch_xor(&all, 0x300000000LL) == 0x3540BE400LL);
    ok &= (atomic_load(&all) == 0x540BE400LL);
    ok &= (atomic_fetch_and(&all, 0xFFFFFFFFLL) == 0x540BE400LL);
    ok &= (atomic_load(&all) == 0x540BE400LL);

    all = 10;
    ok &= (all++ == 10);
    ok &= (all == 11);
    ok &= (++all == 12);
    ok &= (all-- == 12);
    ok &= (all == 11);
    ok &= (--all == 10);
    all += 5;
    ok &= (all == 15);
    all -= 3;
    ok &= (all == 12);
    all |= 0xF0;
    ok &= (all == 0xFC);
    all &= 0x3F;
    ok &= (all == 0x3C);
    all ^= 0x05;
    ok &= (all == 0x39);

    ue = 0xFFFFFFFFFFFFFF00ULL;
    ok &= (atomic_load(&aull) == 0xFFFFFFFFFFFFFF00ULL);
    ok &= (atomic_fetch_add(&aull, 0x200) == 0xFFFFFFFFFFFFFF00ULL);
    ok &= (atomic_load(&aull) == 0x100);
    ok &= (atomic_fetch_sub(&aull, 0x200) == 0x100);
    ok &= (atomic_load(&aull) == 0xFFFFFFFFFFFFFF00ULL);
    aull += 0x200;
    ok &= (aull == 0x100);
    aull--;
    ok &= (aull == 0xFF);
    aull = 1;
    aull--;
    ok &= (aull == 0);
    aull--;
    ok &= (aull == 0xFFFFFFFFFFFFFFFFULL);
    aull++;
    ok &= (aull == 0);

    return ok;
}

static int check_flag_and_misc(void)
{
    atomic_flag fl = ATOMIC_FLAG_INIT;
    atomic_int ai = 5;
    static atomic_int s_local = 77;
    int ok = 1;

    ok &= (g_init == 42 || atomic_load(&g_init) == 42);
    ok &= (atomic_load(&g_init) == 42);
    ok &= (atomic_load(&g_ll) == 1234567890123LL);
    ok &= (atomic_load(&g_ap) == 0);
    ok &= (atomic_flag_test_and_set(&g_flag) == 0);
    ok &= (atomic_flag_test_and_set(&g_flag) == 1);
    atomic_flag_clear(&g_flag);
    ok &= (atomic_flag_test_and_set(&g_flag) == 0);

    ok &= (atomic_flag_test_and_set(&fl) == 0);
    ok &= (atomic_flag_test_and_set(&fl) == 1);
    atomic_flag_clear(&fl);
    ok &= (atomic_flag_test_and_set(&fl) == 0);
    atomic_flag_clear_explicit(&fl, memory_order_release);
    ok &= (atomic_flag_test_and_set_explicit(&fl, memory_order_acquire) == 0);

    ok &= (atomic_load(&s_local) == 77);
    s_local += 3;
    ok &= (s_local == 80);

    ok &= (ATOMIC_BOOL_LOCK_FREE == 2);
    ok &= (ATOMIC_CHAR_LOCK_FREE == 2);
    ok &= (ATOMIC_CHAR16_T_LOCK_FREE == 2);
    ok &= (ATOMIC_CHAR32_T_LOCK_FREE == 2);
    ok &= (ATOMIC_WCHAR_T_LOCK_FREE == 2);
    ok &= (ATOMIC_SHORT_LOCK_FREE == 2);
    ok &= (ATOMIC_INT_LOCK_FREE == 2);
    ok &= (ATOMIC_LONG_LOCK_FREE == 2);
    ok &= (ATOMIC_LLONG_LOCK_FREE == 2);
    ok &= (ATOMIC_POINTER_LOCK_FREE == 2);

    ok &= (atomic_is_lock_free(&ai) == 1);
    ok &= (__c11_atomic_is_lock_free(1) == 1);
    ok &= (__c11_atomic_is_lock_free(2) == 1);
    ok &= (__c11_atomic_is_lock_free(4) == 1);
    ok &= (__c11_atomic_is_lock_free(8) == 1);
    ok &= (__c11_atomic_is_lock_free(3) == 0);
    ok &= (__c11_atomic_is_lock_free(16) == 0);

    atomic_thread_fence(memory_order_seq_cst);
    atomic_thread_fence(memory_order_acq_rel);
    atomic_signal_fence(memory_order_acquire);
    ok &= (kill_dependency(ai) == atomic_load(&ai));

    /* Lvalue conversion strips the top-level _Atomic qualifier. */
    ok &= (_Generic(ai, int: 1, default: 0) == 1);
    ok &= (_Generic(g_ll, long long: 1, default: 0) == 1);
    ok &= (_Generic(g_ap, int *: 1, default: 0) == 1);
    return ok;
}

static int finish(int ok)
{
    const char *pass = "M8D:ATOM:PASS\n";
    const char *fail = "M8D:ATOM:FAIL\n";

    if (ok)
        minios_serial_write(pass, (unsigned int)strlen(pass));
    else
        minios_serial_write(fail, (unsigned int)strlen(fail));
    return ok ? 0 : 1;
}

int main(void)
{
    int ok = 1;

    ok &= check_u8();
    ok &= check_u16();
    ok &= check_u32();
    ok &= check_pointer();
    ok &= check_u64();
    ok &= check_flag_and_misc();
    return finish(ok);
}
