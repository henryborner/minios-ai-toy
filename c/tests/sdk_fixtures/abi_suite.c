/* Phase 2B end-to-end fixture: full MiniOS ABI v1 runtime API suite.
 *
 * Exercises, from a single Ring-3 `.MEX` task:
 *   - minios_abi_version(), minios_getpid()
 *   - minios_sysinfo(), minios_task_list()
 *   - minios_stat(), minios_readdir()
 *   - minios_pipe() + minios_spawn_ex() native MEX producer/consumer IPC
 *   - minios_kill() on a spinning child + clean reaping
 *   - minios_screen_size() and the complete Canvas API including blit and
 *     keyboard capture.
 *
 * Prints one `[abi-suite] <name> PASS|FAIL` line per check on COM1 and a final
 * `[abi-suite] PASS` marker.
 *
 * 100% original MIT code.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <minios.h>

static int failures;

static void serial(const char *text)
{
    minios_serial_write(text, (unsigned int)strlen(text));
}

static void mark(const char *name, int ok)
{
    char line[96];

    snprintf(line, sizeof(line), "[abi-suite] %-16s %s\n",
             name, ok ? "PASS" : "FAIL");
    serial(line);
    if (!ok)
        failures++;
}

static int spawn_mex(const char *name, const char **argv, int argc,
                     int pipe_out)
{
    struct minios_spawn_req req;

    memset(&req, 0, sizeof(req));
    req.name = name;
    req.argv = argv;
    req.argc = (unsigned int)argc;
    req.console_id = -1;
    req.pipe_in = -1;
    req.pipe_out = pipe_out;
    req.flags = 0;
    return minios_spawn_ex(&req);
}

int main(int argc, char **argv)
{
    struct minios_sysinfo si;
    struct minios_taskinfo tasks[8];
    struct minios_stat st;
    struct minios_dirent de;
    struct minios_spawn_req req;
    unsigned char pixels[16 * 16];
    char buf[64];
    const char *cargv[2];
    const char *sargv[1];
    int abi;
    int pid;
    int tasks_n;
    int files;
    int hello;
    int demo;
    int pipe_id;
    int child;
    int got;
    int status;
    int spin;
    int killed;
    int ws;
    int sw;
    int sh;
    int w;
    int h;
    int r;
    int i;
    int ok;

    (void)argc;
    (void)argv;
    serial("[abi-suite] start\n");

    abi = (int)minios_abi_version();
    mark("abi_version", abi == 1);
    pid = minios_getpid();
    mark("getpid", pid > 0);

    memset(&si, 0, sizeof(si));
    r = minios_sysinfo(&si);
    mark("sysinfo", r == 0 && si.total_frames > 0 && si.free_frames > 0);
    memset(tasks, 0, sizeof(tasks));
    tasks_n = minios_task_list(tasks, 8);
    mark("task_list", tasks_n >= 1);

    memset(&st, 0, sizeof(st));
    mark("stat", minios_stat("HELLO.C", &st) == 0 && st.size > 0);

    hello = 0;
    demo = 0;
    files = 0;
    for (i = 0; i < 128; i++) {
        if (minios_readdir((unsigned int)i, &de) != 1)
            break;
        files++;
        if (strcmp(de.name, "HELLO.C") == 0)
            hello = 1;
        if (strcmp(de.name, "DEMO.MEX") == 0)
            demo = 1;
    }
    mark("readdir", hello && demo && files > 0);

    /* ---- native MEX producer -> pipe -> parent consumer ---- */
    pipe_id = 2;
    r = minios_pipe(MINIOS_PIPE_RESET, pipe_id, NULL, 0);
    cargv[0] = "D:/PPROD.MEX";
    cargv[1] = "2";
    child = (r == 0) ? spawn_mex("D:/PPROD.MEX", cargv, 2, pipe_id) : -1;
    mark("spawn_ex", child > 0);

    memset(buf, 0, sizeof(buf));
    got = -1;
    for (i = 0; i < 200; i++) {
        got = minios_pipe(MINIOS_PIPE_READ, pipe_id, buf, sizeof(buf) - 1);
        if (got != 0)
            break;
        minios_sleep_ms(10);
    }
    if (got > 0)
        buf[got] = 0;
    mark("pipe_ipc", got > 0 && strcmp(buf, "PIPE-OK-42") == 0);
    minios_pipe(MINIOS_PIPE_CLOSE_READ, pipe_id, NULL, 0);
    status = (child > 0) ? minios_wait(child, 0) : -1;
    mark("pipe_status", status == 7);

    /* ---- kill a spinning child ---- */
    sargv[0] = "D:/SPINNY.MEX";
    spin = spawn_mex("D:/SPINNY.MEX", sargv, 1, -1);
    mark("kill_spawn", spin > 0);
    minios_sleep_ms(300);
    killed = (spin > 0) ? minios_kill(spin) : 0;
    mark("kill", killed == 1);
    ws = (spin > 0) ? minios_wait(spin, 0) : -1;
    mark("kill_wait", ws == 0xFFFF || ws == 65535);
    mark("kill_gone", spin > 0 && minios_kill(spin) == 0);

    /* ---- screen + canvas ---- */
    sw = 0;
    sh = 0;
    minios_screen_size(&sw, &sh);
    mark("screen_size", sw > 0 && sh > 0);

    w = 0;
    h = 0;
    r = minios_canvas_open("ABI Canvas");
    minios_canvas_size(&w, &h);
    mark("canvas_open", r == 0 && w > 0 && h > 0);

    for (i = 0; i < 16 * 16; i++)
        pixels[i] = minios_rgb((unsigned char)(i * 8),
                               (unsigned char)(255 - i * 8),
                               (unsigned char)(i * 4));
    memset(&req, 0, sizeof(req));
    minios_canvas_batch(1);
    minios_canvas_clear(minios_rgb(8, 16, 32));
    minios_canvas_rect(2, 2, 40, 20, minios_rgb(40, 80, 160));
    minios_canvas_line(2, 30, 60, 30, minios_gray(200));
    minios_canvas_circle(30, 30, 12, minios_rgb(240, 200, 64), 0);
    minios_canvas_blit(4, 4, 16, 16, pixels);
    minios_canvas_text(4, 24, "abi", minios_rgb(255, 255, 255));
    ok = minios_canvas_capture(1);
    minios_canvas_capture(0);
    minios_canvas_present();
    minios_canvas_batch(0);
    mark("canvas_draw", ok == 0 || ok == 1);
    mark("canvas_close", minios_canvas_close() == 0);

    if (failures == 0)
        serial("[abi-suite] PASS\n");
    else
        serial("[abi-suite] FAIL\n");
    return failures == 0 ? 0 : 1;
}
