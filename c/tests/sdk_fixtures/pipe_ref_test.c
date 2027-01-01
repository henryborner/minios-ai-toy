/* Kernel pipe endpoint reference counting, dup and multi reader/writer test.
 *
 * The parent (run as `piref`) drives the scenarios and prints one
 * `[piperef] <name> PASS|FAIL` line each; the last line is
 * `[piperef] ALL PASS` or `[piperef] ALL FAIL`.
 *
 * Children re-run the same MEX in a mode given by argv[1], e.g.
 *   PIREF.MEX w 2 BBB             write text to pipe 2 and close_write
 *   PIREF.MEX r 2                 read pipe 2 until EOF, exit code = bytes
 *   PIREF.MEX sleeps 400          just hold whatever spawn granted, then exit
 *
 * 100% original MIT code.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <minios.h>

static int failures;
static char bigbuf[5000];
static char rbuf[512];

static void say(const char *text)
{
    minios_serial_write(text, (unsigned int)strlen(text));
}

static void mark(const char *name, int ok)
{
    char line[128];

    snprintf(line, sizeof(line), "[piperef] %-26s %s\n",
             name, ok ? "PASS" : "FAIL");
    say(line);
    if (!ok)
        failures++;
}

static int spawn_mode(const char *mode, const char *a1, const char *a2,
                      const char *a3, int pipe_in, int pipe_out)
{
    const char *argv[6];
    struct minios_spawn_req req;
    int argc = 0;

    argv[argc++] = "D:/PIREF.MEX";
    argv[argc++] = mode;
    if (a1)
        argv[argc++] = a1;
    if (a2)
        argv[argc++] = a2;
    if (a3)
        argv[argc++] = a3;
    memset(&req, 0, sizeof(req));
    req.name = "D:/PIREF.MEX";
    req.argv = argv;
    req.argc = (unsigned int)argc;
    req.console_id = -1;
    req.pipe_in = pipe_in;
    req.pipe_out = pipe_out;
    req.flags = 0;
    return minios_spawn_ex(&req);
}

/* Read until the last writer is gone (-1), return the number of bytes. */
static int drain_pipe(int id, char *buf, int cap)
{
    int total = 0;

    for (;;) {
        int n;
        if (total >= cap - 1)
            break;
        n = minios_pipe(MINIOS_PIPE_READ, id, buf + total,
                        (unsigned int)(cap - 1 - total));
        if (n < 0)
            break;
        if (n == 0) {
            minios_sleep_ms(1);
            continue;
        }
        total += n;
    }
    buf[total] = 0;
    return total;
}

/* Reset (only succeeds for the owner / a free slot), then release both
 * floating ends so the slot is free once more. */
static void free_pipe(int id)
{
    if (minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) != 0)
        return;
    (void)minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0);
    (void)minios_pipe(MINIOS_PIPE_CLOSE_READ, id, NULL, 0);
}

static int child_main(int argc, char **argv)
{
    const char *mode = argv[1];
    int id;

    if (argc < 3)
        return 99;
    if (strcmp(mode, "sleeps") == 0) {
        minios_sleep_ms((unsigned int)atoi(argv[2]));
        return 0;
    }
    id = atoi(argv[2]);
    if (strcmp(mode, "w") == 0) {
        const char *text = argv[3];
        int len = (int)strlen(text);
        if (minios_pipe(MINIOS_PIPE_WRITE, id, (void *)text, len) != len)
            return 10;
        if (minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0) != 0)
            return 11;
        return 0;
    }
    if (strcmp(mode, "wdelay") == 0) {
        const char *text = argv[3];
        int len = (int)strlen(text);
        if (minios_pipe(MINIOS_PIPE_WRITE, id, (void *)text, len) != len)
            return 12;
        minios_sleep_ms((unsigned int)atoi(argv[4]));
        return 0; /* exit releases the write reference */
    }
    if (strcmp(mode, "duptest") == 0) {
        if (minios_pipe(MINIOS_PIPE_WRITE, id, (void *)"A", 1) != 1)
            return 1;
        if (minios_pipe(MINIOS_PIPE_DUP_WRITE, id, NULL, 0) != 0)
            return 2;
        if (minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0) != 0)
            return 3;
        if (minios_pipe(MINIOS_PIPE_WRITE, id, (void *)"B", 1) != 1)
            return 4;
        if (minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0) != 0)
            return 5;
        if (minios_pipe(MINIOS_PIPE_WRITE, id, (void *)"C", 1) != -1)
            return 6;
        return 0;
    }
    if (strcmp(mode, "r") == 0) {
        int total = 0;
        for (;;) {
            int n = minios_pipe(MINIOS_PIPE_READ, id, rbuf, sizeof(rbuf));
            if (n < 0)
                break;
            if (n == 0) {
                minios_sleep_ms(1);
                continue;
            }
            total += n;
            if (total > 250)
                total = 250;
        }
        return total;
    }
    if (strcmp(mode, "rdup_hold") == 0) {
        if (minios_pipe(MINIOS_PIPE_DUP_READ, id, NULL, 0) != 0)
            return 1;
        minios_sleep_ms((unsigned int)atoi(argv[3]));
        return 0;
    }
    if (strcmp(mode, "bcloser") == 0) {
        if (minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0) != -1)
            return 1;
        if (minios_pipe(MINIOS_PIPE_CLOSE_READ, id, NULL, 0) != -1)
            return 2;
        return 0;
    }
    if (strcmp(mode, "breset") == 0) {
        if (minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) != -1)
            return 1;
        if (minios_pipe(MINIOS_PIPE_RESET, 4, NULL, 0) != -1)
            return 2;
        if (minios_pipe(MINIOS_PIPE_DUP_WRITE, id, NULL, 0) != -1)
            return 3;
        if (minios_pipe(MINIOS_PIPE_DUP_READ, id, NULL, 0) != -1)
            return 4;
        if (minios_pipe(MINIOS_PIPE_WRITE, id, (void *)"x", 1) != -1)
            return 5;
        if (minios_pipe(MINIOS_PIPE_READ, id, rbuf, 1) != -1)
            return 6;
        return 0;
    }
    if (strcmp(mode, "oldref") == 0) {
        minios_sleep_ms((unsigned int)atoi(argv[3]));
        if (minios_pipe(MINIOS_PIPE_READ, id, rbuf, 1) != -1)
            return 1;
        if (minios_pipe(MINIOS_PIPE_WRITE, id, (void *)"x", 1) != -1)
            return 2;
        return 0;
    }
    if (strcmp(mode, "writer_block") == 0) {
        int w1;
        memset(bigbuf, 'x', sizeof(bigbuf));
        w1 = minios_pipe(MINIOS_PIPE_WRITE, id, bigbuf, 4096);
        if (w1 != 4096)
            return 1;
        if (minios_pipe(MINIOS_PIPE_WRITE, id, bigbuf, 4096) != -1)
            return 2;
        return 0;
    }
    if (strcmp(mode, "stdotest") == 0) {
        int b = atoi(argv[3]);
        if (minios_pipe(MINIOS_PIPE_RESET, b, NULL, 0) != 0)
            return 1;
        if (minios_pipe(MINIOS_PIPE_WRITE, b, (void *)"BEE", 3) != 3)
            return 2;
        printf("OUTX\n");
        fflush(stdout);
        return 0;
    }
    if (strcmp(mode, "stdoclear") == 0) {
        if (minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0) != 0)
            return 1;
        printf("LEAK");
        fflush(stdout);
        return 0;
    }
    if (strcmp(mode, "echo1") == 0) {
        char ch = 0;
        int n = minios_pipe(MINIOS_PIPE_READ, id, &ch, 1);
        if (n != 1 || ch != 'Q')
            return 1;
        /* Stop reading before replying: the parent is the only reader for
         * the reply byte (two readers would race for it). */
        if (minios_pipe(MINIOS_PIPE_CLOSE_READ, id, NULL, 0) != 0)
            return 2;
        if (minios_pipe(MINIOS_PIPE_WRITE, id, (void *)"R", 1) != 1)
            return 3;
        if (minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0) != 0)
            return 4;
        return 0;
    }
    if (strcmp(mode, "owner_plain") == 0) {
        if (minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) != 0)
            return 1;
        return 0;
    }
    if (strcmp(mode, "owner_hold") == 0) {
        int c;
        if (minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) != 0)
            return 1;
        c = spawn_mode("sleeps", "400", NULL, NULL, id, -1);
        if (c <= 0)
            return 2;
        minios_sleep_ms(150);
        return 0;
    }
    return 98;
}

static int parent_main(void)
{
    int c, c2, st, t, r, w, n, total, id, i, ok;
    char buf[256];

    /* ---- T1: two writers; EOF only after the slower one is gone ---- */
    id = 0;
    ok = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0;
    c = ok ? spawn_mode("wdelay", "0", "AAA", "450", -1, id) : -1;
    c2 = (c > 0) ? spawn_mode("w", "0", "BBB", NULL, -1, id) : -1;
    if (c <= 0 || c2 <= 0) {
        ok = 0;
    } else {
        total = drain_pipe(id, buf, sizeof(buf));
        st = minios_wait(c, 0);
        n = minios_wait(c2, 0);
        ok = total == 6 && st == 0 && n == 0 &&
             ((memcmp(buf, "AAABBB", 6) == 0) ||
              (memcmp(buf, "BBBAAA", 6) == 0));
    }
    mark("t1_multi_writer", ok);
    free_pipe(id);

    /* ---- T2: two readers share the bytes, both see EOF ---- */
    id = 1;
    ok = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0;
    c = ok ? spawn_mode("r", "1", NULL, NULL, id, -1) : -1;
    c2 = (c > 0) ? spawn_mode("r", "1", NULL, NULL, id, -1) : -1;
    if (c <= 0 || c2 <= 0) {
        ok = 0;
    } else {
        minios_sleep_ms(60);
        for (i = 0; i < 200; i++)
            buf[i] = (char)('A' + i % 26);
        w = minios_pipe(MINIOS_PIPE_WRITE, id, buf, 200);
        minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0);
        st = minios_wait(c, 0);
        n = minios_wait(c2, 0);
        ok = w == 200 && st >= 0 && n >= 0 && st + n == 200;
    }
    mark("t2_multi_reader", ok);
    free_pipe(id);

    /* ---- T3: dup_write keeps the write end alive after one close ---- */
    id = 2;
    ok = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0;
    c = ok ? spawn_mode("duptest", "2", NULL, NULL, -1, id) : -1;
    if (c <= 0) {
        ok = 0;
    } else {
        total = drain_pipe(id, buf, sizeof(buf));
        st = minios_wait(c, 0);
        ok = total == 2 && memcmp(buf, "AB", 2) == 0 && st == 0;
    }
    mark("t3_dup_write", ok);
    free_pipe(id);

    /* ---- T4: exit drops both the primary and the dup read references ---- */
    id = 0;
    ok = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0;
    c = ok ? spawn_mode("rdup_hold", "0", "250", NULL, id, -1) : -1;
    if (c <= 0) {
        ok = 0;
    } else {
        w = minios_pipe(MINIOS_PIPE_WRITE, id, (void *)"hello", 5);
        st = minios_wait(c, 0);
        r = minios_pipe(MINIOS_PIPE_WRITE, id, (void *)"again", 5);
        ok = w == 5 && st == 0 && r == -1;
    }
    mark("t4_dup_read_exit", ok);
    free_pipe(id);

    /* ---- T5: at most 255 extra references per task and end ---- */
    id = 1;
    ok = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0;
    if (ok)
        ok = minios_pipe(MINIOS_PIPE_WRITE, id, (void *)"x", 1) == 1;
    for (i = 0; ok && i < 255; i++)
        if (minios_pipe(MINIOS_PIPE_DUP_WRITE, id, NULL, 0) != 0)
            ok = 0;
    if (ok && minios_pipe(MINIOS_PIPE_DUP_WRITE, id, NULL, 0) != -1)
        ok = 0;
    mark("t5_dup_limit", ok);
    free_pipe(id);

    /* ---- T6: a task that holds neither end cannot close them ---- */
    id = 2;
    ok = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0;
    c = ok ? spawn_mode("bcloser", "2", NULL, NULL, -1, -1) : -1;
    if (c <= 0) {
        ok = 0;
    } else {
        st = minios_wait(c, 0);
        w = ok ? minios_pipe(MINIOS_PIPE_WRITE, id, (void *)"ok", 2) : -1;
        n = (w == 2) ? minios_pipe(MINIOS_PIPE_READ, id, buf, 2) : -1;
        ok = st == 0 && w == 2 && n == 2 && memcmp(buf, "ok", 2) == 0;
    }
    mark("t6_non_holder_close", ok);
    free_pipe(id);

    /* ---- T7: non-owner reset / dup / write and out-of-range ids are EBADF */
    id = 3;
    ok = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0;
    c = ok ? spawn_mode("breset", "3", NULL, NULL, -1, -1) : -1;
    if (c <= 0) {
        ok = 0;
    } else {
        st = minios_wait(c, 0);
        w = ok ? minios_pipe(MINIOS_PIPE_WRITE, id, (void *)"z", 1) : -1;
        n = (w == 1) ? minios_pipe(MINIOS_PIPE_READ, id, buf, 1) : -1;
        ok = st == 0 && w == 1 && n == 1 && buf[0] == 'z';
    }
    mark("t7_permission", ok);
    free_pipe(id);

    /* ---- T8: reset invalidates references handed out before it ---- */
    id = 0;
    ok = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0;
    c = ok ? spawn_mode("oldref", "0", "350", NULL, id, -1) : -1;
    if (c <= 0) {
        ok = 0;
    } else {
        minios_sleep_ms(40);
        if (ok)
            ok = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0;
        w = ok ? minios_pipe(MINIOS_PIPE_WRITE, id, (void *)"Z", 1) : -1;
        if (w == 1)
            minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0);
        n = (w == 1) ? minios_pipe(MINIOS_PIPE_READ, id, buf, 1) : -1;
        r = (n == 1) ? minios_pipe(MINIOS_PIPE_READ, id, buf + 1, 1) : 0;
        st = minios_wait(c, 0);
        ok = w == 1 && n == 1 && buf[0] == 'Z' && r == -1 && st == 0;
    }
    mark("t8_reset_invalidates", ok);
    free_pipe(id);

    /* ---- T9: the last reader leaves while a writer is blocked ---- */
    id = 1;
    ok = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0;
    c = ok ? spawn_mode("sleeps", "200", NULL, NULL, id, -1) : -1;
    if (c <= 0) {
        ok = 0;
    } else {
        memset(bigbuf, 'x', 5000);
        w = minios_pipe(MINIOS_PIPE_WRITE, id, bigbuf, 4096);
        r = minios_pipe(MINIOS_PIPE_WRITE, id, bigbuf, 4096);
        st = minios_wait(c, 0);
        n = minios_pipe(MINIOS_PIPE_WRITE_NB, id, bigbuf, 1);
        ok = w == 4096 && r == -1 && st == 0 && n == -1;
    }
    mark("t9_writer_epipe", ok);
    free_pipe(id);

    /* ---- T10: 200 reset/write/dup/close rounds must not leak pages ---- */
    id = 2;
    free_pipe(id);
    {
        struct minios_sysinfo before, after;
        int loopok = 1;
        minios_sysinfo(&before);
        for (i = 0; i < 200; i++) {
            if (minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) != 0 ||
                minios_pipe(MINIOS_PIPE_WRITE, id, (void *)"q", 1) != 1 ||
                minios_pipe(MINIOS_PIPE_DUP_WRITE, id, NULL, 0) != 0 ||
                minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0) != 0 ||
                minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0) != 0 ||
                minios_pipe(MINIOS_PIPE_CLOSE_READ, id, NULL, 0) != 0) {
                loopok = 0;
                break;
            }
        }
        minios_sysinfo(&after);
        ok = loopok && before.free_frames >= after.free_frames &&
             before.free_frames - after.free_frames <= 16;
    }
    mark("t10_no_leak", ok);
    free_pipe(id);

    /* ---- T12: reset wakes a blocked writer without touching the new pipe */
    id = 3;
    ok = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0;
    c = ok ? spawn_mode("writer_block", "3", NULL, NULL, -1, id) : -1;
    if (c <= 0) {
        ok = 0;
    } else {
        minios_sleep_ms(100);
        if (minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) != 0)
            ok = 0;
        w = ok ? minios_pipe(MINIOS_PIPE_WRITE, id, (void *)"NEW", 3) : -1;
        if (w == 3)
            minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0);
        total = (w == 3) ? drain_pipe(id, buf, sizeof(buf)) : -1;
        st = minios_wait(c, 0);
        ok = w == 3 && total == 3 && memcmp(buf, "NEW", 3) == 0 && st == 0;
    }
    mark("t12_reset_wakes_waiter", ok);
    free_pipe(id);

    /* ---- T13: owner close with nothing held must not underflow ---- */
    id = 0;
    ok = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0;
    if (ok)
        ok = minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0) == 0;
    if (ok)
        ok = minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0) == 0;
    if (ok)
        ok = minios_pipe(MINIOS_PIPE_CLOSE_READ, id, NULL, 0) == 0;
    c = ok ? spawn_mode("owner_plain", "0", NULL, NULL, -1, -1) : -1;
    if (c <= 0) {
        ok = 0;
    } else {
        st = minios_wait(c, 0);
        r = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0);
        ok = st == 0 && r == 0;
    }
    mark("t13_owner_close_unheld", ok);
    free_pipe(id);

    /* ---- T14a: owner exits with only floating reset references ---- */
    id = 1;
    free_pipe(id);
    c = spawn_mode("owner_plain", "1", NULL, NULL, -1, -1);
    ok = c > 0;
    if (ok) {
        st = minios_wait(c, 0);
        r = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0);
        ok = st == 0 && r == 0;
    }
    mark("t14a_owner_exit_plain", ok);
    free_pipe(id);

    /* ---- T14b: owner exits while a child still holds the read end ---- */
    id = 2;
    free_pipe(id);
    c = spawn_mode("owner_hold", "2", NULL, NULL, -1, -1);
    ok = c > 0;
    if (ok) {
        unsigned int t0;
        int got = 0;
        st = minios_wait(c, 0);
        r = minios_pipe(MINIOS_PIPE_WRITE_NB, id, (void *)"z", 1);
        t0 = minios_ticks_ms();
        while ((unsigned int)(minios_ticks_ms() - t0) < 4000u) {
            if (minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0) {
                got = 1;
                break;
            }
            minios_sleep_ms(20);
        }
        ok = st == 0 && r == -1 && got;
    }
    mark("t14b_owner_exit_holder", ok);
    free_pipe(id);

    /* ---- T15: killing a task drops the references it held ---- */
    id = 3;
    ok = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0;
    c = ok ? spawn_mode("sleeps", "60000", NULL, NULL, -1, id) : -1;
    if (c <= 0) {
        ok = 0;
    } else {
        minios_sleep_ms(50);
        w = minios_kill(c);
        st = minios_wait(c, 0);
        n = minios_pipe(MINIOS_PIPE_READ_NB, id, buf, 8);
        ok = w == 1 && n == -1;
    }
    mark("t15_kill_holder", ok);
    free_pipe(id);

    /* ---- T16: ctx has stdout=A, claims B; stdout must stay on A and the
     *          displaced primary write reference must be released at exit ---- */
    id = 0;
    free_pipe(1);
    ok = minios_pipe(MINIOS_PIPE_RESET, 0, NULL, 0) == 0;
    c = ok ? spawn_mode("stdotest", "0", "1", NULL, -1, 0) : -1;
    if (c <= 0) {
        ok = 0;
    } else {
        total = drain_pipe(0, buf, sizeof(buf));
        st = minios_wait(c, 0);
        r = minios_pipe(MINIOS_PIPE_RESET, 1, NULL, 0); /* B was freed */
        ok = total == 5 && memcmp(buf, "OUTX\n", 5) == 0 && st == 0 && r == 0;
    }
    mark("t16_stdio_other_pipe", ok);
    free_pipe(0);
    free_pipe(1);

    /* ---- T17: after the last write ref is closed stdio must detach ---- */
    id = 2;
    free_pipe(id);
    ok = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0;
    if (ok)
        ok = minios_pipe(MINIOS_PIPE_WRITE, id, (void *)"P", 1) == 1;
    c = ok ? spawn_mode("stdoclear", "2", NULL, NULL, -1, id) : -1;
    if (c <= 0) {
        ok = 0;
    } else {
        st = minios_wait(c, 0);
        w = minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0);
        total = drain_pipe(id, buf, sizeof(buf));
        ok = st == 0 && w == 0 && total == 1 && buf[0] == 'P';
    }
    mark("t17_stdio_close", ok);
    free_pipe(id);

    /* ---- T18: dup on an end whose last reference is closed ---- */
    id = 0;
    ok = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0;
    if (ok)
        ok = minios_pipe(MINIOS_PIPE_WRITE, id, (void *)"x", 1) == 1;
    if (ok)
        ok = minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0) == 0;
    if (ok && minios_pipe(MINIOS_PIPE_DUP_WRITE, id, NULL, 0) != -1)
        ok = 0;
    mark("t18_dup_closed_end", ok);
    free_pipe(id);

    /* ---- T19a: one task reads and writes the same pipe ---- */
    id = 1;
    free_pipe(id);
    ok = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0;
    if (ok)
        ok = minios_pipe(MINIOS_PIPE_WRITE, id, (void *)"echo", 4) == 4;
    n = ok ? minios_pipe(MINIOS_PIPE_READ, id, buf, 4) : -1;
    if (n == 4)
        minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0);
    r = (n == 4) ? minios_pipe(MINIOS_PIPE_READ, id, buf + 4, 1) : 0;
    w = (n == 4) ? minios_pipe(MINIOS_PIPE_CLOSE_READ, id, NULL, 0) : -1;
    ok = n == 4 && memcmp(buf, "echo", 4) == 0 && r == -1 && w == 0;
    mark("t19a_same_task_both", ok);
    free_pipe(id);

    /* ---- T19b: one child is handed the same pipe as stdin and stdout ---- */
    id = 2;
    free_pipe(id);
    ok = minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0;
    c = ok ? spawn_mode("echo1", "2", NULL, NULL, id, id) : -1;
    if (c <= 0) {
        ok = 0;
    } else {
        /* A pipe has one shared buffer, so claim the read end with an empty
         * non-blocking read and wait until the child has finished before
         * reading: otherwise the parent could take its own "Q" back. */
        r = minios_pipe(MINIOS_PIPE_READ_NB, id, buf, 8);
        w = minios_pipe(MINIOS_PIPE_WRITE, id, (void *)"Q", 1);
        n = (w == 1) ? minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0) : -1;
        st = (n == 0) ? minios_wait(c, 0) : -1;
        t = (st == 0) ? minios_pipe(MINIOS_PIPE_READ, id, buf, 1) : -1;
        c2 = (t == 1) ? minios_pipe(MINIOS_PIPE_READ, id, buf + 1, 1) : 0;
        ok = r == 0 && w == 1 && n == 0 && st == 0 && t == 1 &&
             buf[0] == 'R' && c2 == -1;
    }
    mark("t19b_pipe_in_eq_out", ok);
    free_pipe(id);

    if (failures == 0)
        say("[piperef] ALL PASS\n");
    else
        say("[piperef] ALL FAIL\n");
    return failures == 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc > 1)
        return child_main(argc, argv);
    return parent_main();
}
