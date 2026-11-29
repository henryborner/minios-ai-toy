/* MiniOS SDK v1 template - CLI system information (`cli_sysinfo`).
 *
 * Shows the classic console application shape:
 *   - argc/argv parsing and a `--selftest` mode for automated harnesses,
 *   - `minios_abi_version()` / `minios_getpid()` identity checks,
 *   - `minios_sysinfo()` and `minios_task_list()` system snapshots,
 *   - `minios_readdir()` / `minios_stat()` MiniFS + RAMFS browsing,
 *   - console output through the standard C library,
 *   - a deterministic COM1 marker so QEMU tests can assert success.
 *
 * 100% original MIT code.
 */
#include <stdio.h>
#include <string.h>
#include <minios.h>

#define MAX_LIST 64
#define MAX_TASKS 8

static int wants_selftest(int argc, char **argv)
{
    int i;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--selftest") == 0)
            return 1;
    }
    return 0;
}

static void serial_line(const char *text)
{
    minios_serial_write(text, (unsigned int)strlen(text));
}

int main(int argc, char **argv)
{
    struct minios_sysinfo si;
    struct minios_taskinfo tasks[MAX_TASKS];
    struct minios_stat st;
    struct minios_dirent de;
    char line[96];
    unsigned int abi;
    int pid;
    int tasks_n;
    int files_n;
    int hello_ok;
    int selftest;
    int ok = 1;
    int i;

    selftest = wants_selftest(argc, argv);
    abi = minios_abi_version();
    pid = minios_getpid();

    printf("MiniOS SDK v1 - cli_sysinfo\n");
    printf("argv[0] = %s (argc=%d)\n", argc > 0 ? argv[0] : "(none)", argc);
    printf("ABI version : %u\n", abi);
    printf("pid         : %d\n", pid);
    if (abi != 1u)
        ok = 0;
    if (pid <= 0)
        ok = 0;

    memset(&si, 0, sizeof(si));
    if (minios_sysinfo(&si) != 0) {
        printf("sysinfo     : unavailable\n");
        ok = 0;
    } else {
        printf("uptime      : %u s (%u ticks)\n", si.uptime_s, si.ticks);
        printf("frames      : %u free / %u total\n",
               si.free_frames, si.total_frames);
        printf("tasks       : %u\n", si.tasks);
        if (si.total_frames == 0 || si.free_frames == 0)
            ok = 0;
    }

    memset(tasks, 0, sizeof(tasks));
    tasks_n = minios_task_list(tasks, MAX_TASKS);
    if (tasks_n < 0)
        tasks_n = 0;
    printf("task list   : %d entr%s\n", tasks_n,
           tasks_n == 1 ? "y" : "ies");
    for (i = 0; i < tasks_n && i < MAX_TASKS; i++) {
        snprintf(line, sizeof(line), "  pid %-4d state %u pages %u %s\n",
                 (int)tasks[i].pid, tasks[i].state, tasks[i].pages,
                 tasks[i].name);
        printf("%s", line);
    }
    if (tasks_n < 1)
        ok = 0;

    hello_ok = 0;
    memset(&st, 0, sizeof(st));
    if (minios_stat("HELLO.C", &st) == 0 && st.size > 0) {
        printf("HELLO.C     : %u B (kind %u)\n", st.size, st.kind);
        hello_ok = 1;
    } else {
        printf("HELLO.C     : missing\n");
        ok = 0;
    }

    files_n = 0;
    printf("directory   :\n");
    for (i = 0; i < MAX_LIST; i++) {
        if (minios_readdir((unsigned int)i, &de) != 1)
            break;
        files_n++;
        snprintf(line, sizeof(line), "  %-15s %6u B\n",
                 de.name, de.size);
        printf("%s", line);
        if (strcmp(de.name, "HELLO.C") == 0)
            hello_ok = 1;
    }
    printf("files       : %d visible\n", files_n);
    if (hello_ok != 1 || files_n < 1)
        ok = 0;

    printf("result      : %s\n", ok ? "PASS" : "FAIL");
    if (selftest) {
        if (ok)
            serial_line("[cli_sysinfo] PASS\n");
        else
            serial_line("[cli_sysinfo] FAIL\n");
    }
    return ok ? 0 : 1;
}
