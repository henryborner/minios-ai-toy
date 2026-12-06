/* MiniOS 2.0 Ring-3 Interactive Shell (SHELL.MEX)
 * 100% original MIT code. Built with MiniOS SDK v1 (--slim -O1 --mex).
 *
 * Features:
 *   - Classic C:\> prompt with VT100/ANSI line editing, 16-entry history,
 *     and Tab command/filename completion (static buffers, zero heap growth)
 *   - General pipelines (cmd1 | cmd2 [| cmd3]), file redirection (<, >, >>),
 *     command chaining (;), background jobs (&), and $? exit-status expansion
 *   - Fast native built-ins (ls, cat, grep, head, wc, cp, rm, touch, ps, jobs,
 *     kill, stop, bg, fg, mem, uptime, sync, clear, echo, sh, help, ver, ...)
 *   - Automatic bare <CMD>.MEX / .PY / .SH resolution + Python/MiniCC shortcuts
 *   - Pass-through to kernel diagnostics (SYS_KDIAG) for hardware/smoke tests
 */
#include <ctype.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <minios.h>

#define LINE_MAX        384
#define HIST_MAX        16
#define JOBS_MAX        16
#define ARGV_MAX        32
#define STAGE_MAX       4
#define MEM_PIPE_CAP    8192
#define PIPE_DEPTH_MAX  6

struct bg_job {
    int pid;
    int active;
    char cmd[48];
};

struct stage {
    char *argv[ARGV_MAX];
    int argc;
    char *in_file;
    char *out_file;
    int out_append;
    char raw[LINE_MAX];
    char tokbuf[LINE_MAX * 2];
};

/* Output sink abstraction so built-ins can write to stdout, a kernel pipe,
 * an in-memory staging buffer (built-in | built-in), or directly to a file. */
enum sink_kind {
    SINK_STDOUT = 0,
    SINK_KPIPE  = 1,
    SINK_MEM    = 2,
    SINK_FILE   = 3,
};

struct out_sink {
    enum sink_kind kind;
    int pipe_id;
    FILE *fp;
    char *mem;
    int mem_len;
    int mem_cap;
    int is_tty;
};

enum src_kind {
    SRC_NONE  = 0,
    SRC_KPIPE = 1,
    SRC_MEM   = 2,
    SRC_FILE  = 3,
};

struct in_src {
    enum src_kind kind;
    int pipe_id;
    FILE *fp;
    const char *mem;
    int mem_pos;
    int mem_len;
};

/* Static buffers: zero malloc calls in the interactive REPL loop -> 0 leak. */
static char g_hist[HIST_MAX][LINE_MAX];
static int g_hist_count;
static int g_hist_next;
static struct bg_job g_jobs[JOBS_MAX];
static int g_last_status;
static int g_should_exit;
static int g_exit_code;
static char g_cwd[256] = "C:/";

static char g_mem_pipe_a[PIPE_DEPTH_MAX][MEM_PIPE_CAP];
static char g_mem_pipe_b[PIPE_DEPTH_MAX][MEM_PIPE_CAP];
static char g_io_buf[512];
static struct stage g_stages[PIPE_DEPTH_MAX][STAGE_MAX];

/* Forward declarations */
static int run_line(const char *raw_line, int depth);
static int run_script(const char *path, int depth, struct out_sink *out);

/* ------------------------------------------------------------------------- */
/* String / case helpers                                                     */
/* ------------------------------------------------------------------------- */

static int ci_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static int ci_prefix(const char *s, const char *pre) {
    while (*pre) {
        if (tolower((unsigned char)*s) != tolower((unsigned char)*pre))
            return 0;
        s++;
        pre++;
    }
    return 1;
}

static int ci_has_ext(const char *s, const char *ext) {
    size_t sl = strlen(s);
    size_t el = strlen(ext);
    if (sl < el)
        return 0;
    return ci_eq(s + sl - el, ext);
}

static void upper_name(const char *in, char out[16]) {
    int n = 0;
    while (in[n] && n < 15) {
        out[n] = (char)toupper((unsigned char)in[n]);
        n++;
    }
    out[n] = 0;
}

static void copy_lfn_comp(const char *in, char *out, int cap) {
    int n = 0;
    while (in[n] && n < cap - 1) {
        out[n] = in[n];
        n++;
    }
    out[n] = 0;
}

static const char *shell_path_base(const char *s) {
    if (!s)
        return "";
    const char *base = s;
    for (const char *p = s; *p; p++) {
        if (*p == '/' || *p == '\\' || *p == ':')
            base = p + 1;
    }
    return base;
}

static void shell_format_prompt(char *out, int cap) {
    if (strcmp(g_cwd, "C:/") == 0) {
        snprintf(out, (size_t)cap, "C:\\> ");
        return;
    }
    int o = 0;
    for (int i = 0; g_cwd[i] && o < cap - 3; i++)
        out[o++] = (g_cwd[i] == '/') ? '\\' : g_cwd[i];
    out[o++] = '>';
    out[o++] = ' ';
    out[o] = 0;
}

static void shell_resolve_path(const char *arg, char out[256]) {
    if (!arg || !arg[0]) {
        strncpy(out, g_cwd, 255);
        out[255] = 0;
        return;
    }

    int is_c = ((arg[0] == 'C' || arg[0] == 'c') && arg[1] == ':');
    int is_d = (((arg[0] >= 'D' && arg[0] <= 'G') || (arg[0] >= 'd' && arg[0] <= 'g')) && arg[1] == ':');
    char hd_drv = (g_cwd[0] >= 'D' && g_cwd[0] <= 'G') ? g_cwd[0] : 'D';
    if (is_d) {
        hd_drv = arg[0];
        if (hd_drv >= 'a' && hd_drv <= 'z')
            hd_drv = (char)(hd_drv - 'a' + 'A');
    }

    if (is_c) {
        const char *p = arg + 2;
        while (*p == '/' || *p == '\\')
            p++;
        if (!*p || strcmp(p, ".") == 0 || strcmp(p, "..") == 0) {
            strcpy(out, "C:/");
            return;
        }
        const char *b = p;
        for (const char *q = p; *q; q++) {
            if (*q == '/' || *q == '\\')
                b = q + 1;
        }
        upper_name(b, out);
        return;
    }

    if (!is_d && g_cwd[0] == 'C') {
        if (strcmp(arg, "/") == 0 || strcmp(arg, "\\") == 0 ||
            strcmp(arg, ".") == 0 || strcmp(arg, "..") == 0) {
            strcpy(out, "C:/");
            return;
        }
        while (arg[0] == '.' && (arg[1] == '/' || arg[1] == '\\'))
            arg += 2;
        const char *b = arg;
        for (const char *q = arg; *q; q++) {
            if (*q == '/' || *q == '\\')
                b = q + 1;
        }
        upper_name(b, out);
        return;
    }

    static char segs[24][128];
    int nseg = 0;
    const char *p = arg;

    if (!is_d && arg[0] != '/' && arg[0] != '\\') {
        const char *cur = g_cwd + 3;
        while (*cur && nseg < 24) {
            while (*cur == '/')
                cur++;
            if (!*cur)
                break;
            int k = 0;
            while (*cur && *cur != '/') {
                if (k < 127)
                    segs[nseg][k++] = *cur;
                cur++;
            }
            segs[nseg][k] = 0;
            if (k > 0)
                nseg++;
        }
    } else if (is_d) {
        p = arg + 2;
    }

    while (*p) {
        while (*p == '/' || *p == '\\')
            p++;
        if (!*p)
            break;
        char tok[128];
        int k = 0;
        while (*p && *p != '/' && *p != '\\') {
            if (k < 127)
                tok[k++] = *p;
            p++;
        }
        tok[k] = 0;
        if (strcmp(tok, ".") == 0)
            continue;
        if (strcmp(tok, "..") == 0) {
            if (nseg > 0)
                nseg--;
            continue;
        }
        if (nseg < 24) {
            copy_lfn_comp(tok, segs[nseg], 128);
            nseg++;
        }
    }

    int o = 0;
    out[o++] = hd_drv;
    out[o++] = ':';
    out[o++] = '/';
    for (int i = 0; i < nseg; i++) {
        int sl = (int)strlen(segs[i]);
        if (o + (i > 0 ? 1 : 0) + sl >= 255)
            break;
        if (i > 0)
            out[o++] = '/';
        memcpy(out + o, segs[i], (size_t)sl);
        o += sl;
    }
    out[o] = 0;
}

static FILE *shell_fopen(const char *path, const char *mode) {
    char rpath[256];
    shell_resolve_path(path, rpath);
    return fopen(rpath, mode);
}

static int is_hd_drv_letter(char c) {
    return (c >= 'D' && c <= 'G') || (c >= 'd' && c <= 'g');
}

static int is_hd_resolved(const char *s) {
    return s && s[0] >= 'D' && s[0] <= 'G' && s[1] == ':' && s[2] == '/';
}

static int is_hd_root(const char *s) {
    return is_hd_resolved(s) && s[3] == '\0';
}

static int shell_is_dir_path(const char *resolved) {
    if (!resolved || !resolved[0])
        return 0;
    if (strcmp(resolved, "C:/") == 0)
        return 1;
    if (is_hd_root(resolved)) {
        struct minios_diskinfo di;
        return minios_disk_info_vol((uint32_t)(resolved[0] - 'D'), &di) == 0 && di.mounted != 0u;
    }
    if (is_hd_resolved(resolved)) {
        struct minios_stat st;
        return minios_stat(resolved, &st) == 0 && st.kind == MINIOS_FS_FAT32_DIR;
    }
    return 0;
}

static int shell_join_dir_base(const char *dir, const char *base, char out[256]) {
    if (strcmp(dir, "C:/") == 0) {
        upper_name(base, out);
        return out[0] != 0;
    }
    char lbase[128];
    copy_lfn_comp(base, lbase, sizeof(lbase));
    if (!lbase[0])
        return 0;
    if (dir[0] >= 'D' && dir[0] <= 'G' && strcmp(dir + 1, ":/") == 0)
        snprintf(out, 256, "%c:/%s", dir[0], lbase);
    else
        snprintf(out, 256, "%s/%s", dir, lbase);
    return 1;
}

static char *trim_inplace(char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
        s++;
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' ||
                     s[n - 1] == '\r' || s[n - 1] == '\n'))
        s[--n] = 0;
    return s;
}

/* ------------------------------------------------------------------------- */
/* Sink / source I/O                                                         */
/* ------------------------------------------------------------------------- */

static void sink_write(struct out_sink *o, const void *buf, int len) {
    if (!o || !buf || len <= 0)
        return;
    if (o->kind == SINK_STDOUT) {
        (void)fwrite(buf, 1, (size_t)len, stdout);
    } else if (o->kind == SINK_FILE) {
        if (o->fp)
            (void)fwrite(buf, 1, (size_t)len, o->fp);
    } else if (o->kind == SINK_KPIPE) {
        const uint8_t *p = (const uint8_t *)buf;
        int sent = 0;
        while (sent < len) {
            int w = minios_pipe(MINIOS_PIPE_WRITE, o->pipe_id,
                                (void *)(p + sent), (uint32_t)(len - sent));
            if (w <= 0)
                break;
            sent += w;
        }
    } else if (o->kind == SINK_MEM) {
        int avail = o->mem_cap - o->mem_len;
        if (avail > 0) {
            int n = len < avail ? len : avail;
            memcpy(o->mem + o->mem_len, buf, (size_t)n);
            o->mem_len += n;
        }
    }
}

static void sink_puts(struct out_sink *o, const char *s) {
    if (s)
        sink_write(o, s, (int)strlen(s));
}

static void sink_printf(struct out_sink *o, const char *fmt, ...) {
    char tmp[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n > 0) {
        if (n >= (int)sizeof(tmp))
            n = (int)sizeof(tmp) - 1;
        sink_write(o, tmp, n);
    }
}

static void sink_flush(struct out_sink *o) {
    if (o && o->kind == SINK_STDOUT)
        (void)fflush(stdout);
    else if (o && o->kind == SINK_FILE && o->fp)
        (void)fflush(o->fp);
}

static int src_read(struct in_src *in, void *buf, int max) {
    if (!in || !buf || max <= 0)
        return 0;
    if (in->kind == SRC_KPIPE) {
        int r = minios_pipe(MINIOS_PIPE_READ, in->pipe_id, buf, (uint32_t)max);
        return r > 0 ? r : 0;
    }
    if (in->kind == SRC_MEM) {
        int rem = in->mem_len - in->mem_pos;
        if (rem <= 0)
            return 0;
        int n = max < rem ? max : rem;
        memcpy(buf, in->mem + in->mem_pos, (size_t)n);
        in->mem_pos += n;
        return n;
    }
    if (in->kind == SRC_FILE && in->fp) {
        return (int)fread(buf, 1, (size_t)max, in->fp);
    }
    return 0;
}

static int src_readline(struct in_src *in, char *line, int cap) {
    int n = 0;
    while (n < cap - 1) {
        char ch = 0;
        if (src_read(in, &ch, 1) <= 0)
            return n > 0 ? n : -1;
        if (ch == '\r')
            continue;
        if (ch == '\n') {
            line[n] = 0;
            return n;
        }
        line[n++] = ch;
    }
    line[n] = 0;
    return n;
}

/* ------------------------------------------------------------------------- */
/* Background job tracking                                                   */
/* ------------------------------------------------------------------------- */

static void jobs_add(int pid, const char *cmd) {
    for (int i = 0; i < JOBS_MAX; i++) {
        if (!g_jobs[i].active) {
            g_jobs[i].active = 1;
            g_jobs[i].pid = pid;
            strncpy(g_jobs[i].cmd, cmd, sizeof(g_jobs[i].cmd) - 1);
            g_jobs[i].cmd[sizeof(g_jobs[i].cmd) - 1] = 0;
            printf("[%d] %d %s\n", i + 1, pid, g_jobs[i].cmd);
            fflush(stdout);
            return;
        }
    }
}

static void jobs_reap(int quiet) {
    for (int i = 0; i < JOBS_MAX; i++) {
        if (!g_jobs[i].active)
            continue;
        int st = minios_wait(g_jobs[i].pid, 1);
        if (st == -2)
            continue; /* still running */
        if (!quiet) {
            if (st < 0)
                printf("[%d] done  pid %d (%s)\n", i + 1, g_jobs[i].pid, g_jobs[i].cmd);
            else
                printf("[%d] done  pid %d exit=%d (%s)\n", i + 1, g_jobs[i].pid, st, g_jobs[i].cmd);
            fflush(stdout);
        }
        g_jobs[i].active = 0;
    }
}

static int jobs_remove_pid(int pid) {
    for (int i = 0; i < JOBS_MAX; i++) {
        if (g_jobs[i].active && g_jobs[i].pid == pid) {
            g_jobs[i].active = 0;
            return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* History & Tab completion                                                  */
/* ------------------------------------------------------------------------- */

static const char *const k_builtin_names[] = {
    "help", "ver", "clear", "cls", "echo", "ls", "dir", "cd", "pwd", "mkdir",
    "rmdir", "mv", "hdinfo", "cat", "grep",
    "head", "wc", "cp", "rm", "touch", "ps", "jobs", "kill", "stop", "bg",
    "fg", "mem", "uptime", "sync", "files", "sysinfo", "about", "newcon",
    "dmesg", "time", "theme", "reboot", "halt", "shutdown", "poweroff", "sh", "exec", "exit", "cc", "py", "python",
    "calc", "clock", "top", "snake", "life", "games", "paint", "bench", "demos",
    "plot", "futil", "df", "xxd", "edit", "selftest", "metrics", "regress",
    "upload", "uploadb", "download", "keymap", "cpu", "date", "net", "web", "play", "vol", NULL
};

static void hist_push(const char *line) {
    if (!line || !*line)
        return;
    if (g_hist_count > 0) {
        int prev = (g_hist_next - 1 + HIST_MAX) % HIST_MAX;
        if (strcmp(g_hist[prev], line) == 0)
            return;
    }
    strncpy(g_hist[g_hist_next], line, LINE_MAX - 1);
    g_hist[g_hist_next][LINE_MAX - 1] = 0;
    g_hist_next = (g_hist_next + 1) % HIST_MAX;
    if (g_hist_count < HIST_MAX)
        g_hist_count++;
}

static const char *hist_get_back(int back_idx) {
    if (back_idx < 0 || back_idx >= g_hist_count)
        return NULL;
    int slot = (g_hist_next - 1 - back_idx + HIST_MAX * 4) % HIST_MAX;
    return g_hist[slot];
}

static int get_console_cols(void) {
    int cols = 0, rows = 0;
    if (minios_console_size(&cols, &rows) == 0 && cols >= 20 && cols <= 120)
        return cols;
    return 76;
}

static void redraw_prompt_line(const char *buf, int len, int pos,
                               int prev_len, int prev_pos) {
    char prompt[136];
    shell_format_prompt(prompt, (int)sizeof(prompt));
    int plen = (int)strlen(prompt);
    int cols = get_console_cols();
    int old_row = (plen + prev_pos) / cols;
    int end_row = (plen + len) / cols;
    int new_row = (plen + pos) / cols;
    int new_col = (plen + pos) % cols;

    if (old_row > 0)
        printf("\x1b[%dA", old_row);
    printf("\r%s", prompt);
    if (len > 0)
        (void)fwrite(buf, 1, (size_t)len, stdout);
    printf("\x1b[K");
    /* Clear extra wrapped lines left over from a longer previous line. */
    int prev_end_row = (plen + prev_len) / cols;
    if (prev_end_row > end_row) {
        int extra = prev_end_row - end_row;
        for (int i = 0; i < extra; i++)
            printf("\n\r\x1b[K");
        printf("\x1b[%dA", extra);
    }
    if (end_row > new_row)
        printf("\x1b[%dA", end_row - new_row);
    printf("\x1b[%dG", new_col + 1);
    fflush(stdout);
}

static void tab_complete(char *buf, int *len_p, int *pos_p) {
    int len = *len_p;
    int pos = *pos_p;
    int start = pos;
    int quoted = 0;
    int qcount = 0;
    for (int i = 0; i < pos; i++)
        if (buf[i] == '"')
            qcount++;
    if (qcount & 1) {
        quoted = 1;
        while (start > 0 && buf[start - 1] != '"')
            start--;
        if (start > 0)
            start--;
    } else {
        while (start > 0 && buf[start - 1] != ' ' && buf[start - 1] != '|' &&
               buf[start - 1] != ';')
            start--;
    }
    const char *tok_src = buf + start + (quoted ? 1 : 0);
    int tok_len = pos - start - (quoted ? 1 : 0);
    char prefix[128];
    if (tok_len >= (int)sizeof(prefix))
        return;
    memcpy(prefix, tok_src, (size_t)tok_len);
    prefix[tok_len] = 0;

    int is_first = 1;
    for (int i = 0; i < start; i++) {
        if (buf[i] != ' ' && buf[i] != '\t') {
            is_first = 0;
            break;
        }
    }

    static char matches[24][128];
    int nmatch = 0;

    if (is_first) {
        for (int i = 0; k_builtin_names[i] && nmatch < 24; i++) {
            if (ci_prefix(k_builtin_names[i], prefix)) {
                strncpy(matches[nmatch], k_builtin_names[i], 127);
                matches[nmatch][127] = 0;
                nmatch++;
            }
        }
    }

    struct minios_dirent de;
    for (uint32_t idx = 0; minios_readdir_path(g_cwd, idx, &de) > 0 && nmatch < 24; idx++) {
        if (ci_prefix(de.name, prefix)) {
            int dup = 0;
            for (int j = 0; j < nmatch; j++) {
                if (ci_eq(matches[j], de.name)) {
                    dup = 1;
                    break;
                }
            }
            if (!dup) {
                strncpy(matches[nmatch], de.name, 127);
                matches[nmatch][127] = 0;
                nmatch++;
            }
        }
    }

    if (nmatch == 0)
        return;

    /* Compute longest common prefix across matches. */
    int lcp = (int)strlen(matches[0]);
    for (int i = 1; i < nmatch; i++) {
        int j = 0;
        while (j < lcp && matches[i][j] &&
               tolower((unsigned char)matches[0][j]) ==
               tolower((unsigned char)matches[i][j]))
            j++;
        lcp = j;
    }

    if (nmatch == 1 || lcp > tok_len) {
        char repl[144];
        int lcp_has_space = 0;
        for (int i = 0; i < lcp; i++)
            if (matches[0][i] == ' ') { lcp_has_space = 1; break; }
        int need_quote = quoted || lcp_has_space;
        int rep_len = 0;
        if (need_quote)
            repl[rep_len++] = '"';
        for (int i = 0; i < lcp && rep_len < 138; i++)
            repl[rep_len++] = matches[0][i];
        if (nmatch == 1 && need_quote && buf[pos] != '"')
            repl[rep_len++] = '"';
        if (nmatch == 1 && pos == len)
            repl[rep_len++] = ' ';
        int old_span = pos - start;
        int delta = rep_len - old_span;
        if (len + delta < LINE_MAX - 1) {
            int old_len = len, old_pos = pos;
            memmove(buf + start + rep_len, buf + pos, (size_t)(len - pos + 1));
            memcpy(buf + start, repl, (size_t)rep_len);
            len += delta;
            pos = start + rep_len;
            *len_p = len;
            *pos_p = pos;
            redraw_prompt_line(buf, len, pos, old_len, old_pos);
        }
        return;
    }

    /* Show candidate list on next line, then restore prompt. */
    char prompt[264];
    shell_format_prompt(prompt, (int)sizeof(prompt));
    int plen = (int)strlen(prompt);
    printf("\n");
    for (int i = 0; i < nmatch; i++)
        printf("%s%s", i ? "  " : "", matches[i]);
    printf("\n%s", prompt);
    if (len > 0)
        (void)fwrite(buf, 1, (size_t)len, stdout);
    int cols = get_console_cols();
    int end_row = (plen + len) / cols;
    int new_row = (plen + pos) / cols;
    int new_col = (plen + pos) % cols;
    if (end_row > new_row)
        printf("\x1b[%dA", end_row - new_row);
    printf("\x1b[%dG", new_col + 1);
    fflush(stdout);
}

static int read_interactive_line(char *out, int cap) {
    char saved[LINE_MAX];
    char prompt[136];
    int len = 0, pos = 0;
    int hpos = -1;
    out[0] = 0;
    saved[0] = 0;

    shell_format_prompt(prompt, (int)sizeof(prompt));
    int plen = (int)strlen(prompt);
    printf("%s", prompt);
    fflush(stdout);

    for (;;) {
        int c = getchar();
        if (c < 0)
            return -1;
        if (c == '\r' || c == '\n') {
            int cols = get_console_cols();
            int cur_row = (plen + pos) / cols;
            int end_row = (plen + len) / cols;
            if (end_row > cur_row)
                printf("\x1b[%dB", end_row - cur_row);
            printf("\n");
            fflush(stdout);
            out[len] = 0;
            return len;
        }
        if (c == 3) { /* Ctrl-C */
            printf("^C\n");
            fflush(stdout);
            out[0] = 0;
            return 0;
        }
        if (c == 4) { /* Ctrl-D on empty line exits shell */
            if (len == 0) {
                printf("\n");
                fflush(stdout);
                return -1;
            }
            continue;
        }
        if (c == 12) { /* Ctrl-L */
            printf("\x1b[2J\x1b[H");
            redraw_prompt_line(out, len, pos, 0, 0);
            continue;
        }
        if (c == 21) { /* Ctrl-U */
            int old_len = len, old_pos = pos;
            len = 0;
            pos = 0;
            out[0] = 0;
            redraw_prompt_line(out, len, pos, old_len, old_pos);
            continue;
        }
        if (c == 1) { /* Ctrl-A / Home */
            int old_pos = pos;
            pos = 0;
            redraw_prompt_line(out, len, pos, len, old_pos);
            continue;
        }
        if (c == 5) { /* Ctrl-E / End */
            int old_pos = pos;
            pos = len;
            redraw_prompt_line(out, len, pos, len, old_pos);
            continue;
        }
        if (c == '\t') {
            tab_complete(out, &len, &pos);
            continue;
        }
        if (c == 8 || c == 127) { /* Backspace */
            if (pos > 0) {
                int old_len = len, old_pos = pos;
                memmove(out + pos - 1, out + pos, (size_t)(len - pos + 1));
                pos--;
                len--;
                redraw_prompt_line(out, len, pos, old_len, old_pos);
            }
            continue;
        }
        if (c == 27) { /* ANSI ESC sequence from module_getchar */
            int c1 = getchar();
            if (c1 != '[')
                continue;
            int c2 = getchar();
            if (c2 == 'D') { /* Left */
                if (pos > 0) {
                    int old_pos = pos--;
                    redraw_prompt_line(out, len, pos, len, old_pos);
                }
            } else if (c2 == 'C') { /* Right */
                if (pos < len) {
                    int old_pos = pos++;
                    redraw_prompt_line(out, len, pos, len, old_pos);
                }
            } else if (c2 == 'H') { /* Home */
                int old_pos = pos;
                pos = 0;
                redraw_prompt_line(out, len, pos, len, old_pos);
            } else if (c2 == 'F') { /* End */
                int old_pos = pos;
                pos = len;
                redraw_prompt_line(out, len, pos, len, old_pos);
            } else if (c2 == '3') { /* Delete: ESC [ 3 ~ */
                int c3 = getchar();
                if (c3 == '~' && pos < len) {
                    int old_len = len, old_pos = pos;
                    memmove(out + pos, out + pos + 1, (size_t)(len - pos));
                    len--;
                    redraw_prompt_line(out, len, pos, old_len, old_pos);
                }
            } else if (c2 == 'A' || c2 == 'B') { /* Up / Down history */
                if (g_hist_count == 0)
                    continue;
                int old_len = len, old_pos = pos;
                if (c2 == 'A') {
                    if (hpos < 0) {
                        memcpy(saved, out, (size_t)(len + 1));
                        hpos = 0;
                    } else if (hpos + 1 < g_hist_count) {
                        hpos++;
                    }
                    const char *h = hist_get_back(hpos);
                    if (h) {
                        strncpy(out, h, (size_t)(cap - 1));
                        out[cap - 1] = 0;
                        len = (int)strlen(out);
                        pos = len;
                        redraw_prompt_line(out, len, pos, old_len, old_pos);
                    }
                } else {
                    if (hpos > 0) {
                        hpos--;
                        const char *h = hist_get_back(hpos);
                        if (h) {
                            strncpy(out, h, (size_t)(cap - 1));
                            out[cap - 1] = 0;
                            len = (int)strlen(out);
                            pos = len;
                            redraw_prompt_line(out, len, pos, old_len, old_pos);
                        }
                    } else if (hpos == 0) {
                        hpos = -1;
                        strncpy(out, saved, (size_t)(cap - 1));
                        out[cap - 1] = 0;
                        len = (int)strlen(out);
                        pos = len;
                        redraw_prompt_line(out, len, pos, old_len, old_pos);
                    }
                }
            }
            continue;
        }
        if (c >= 32 && c <= 126 && len < cap - 1) {
            int old_len = len, old_pos = pos;
            if (pos == len && plen + len + 1 < get_console_cols()) {
                out[len++] = (char)c;
                out[len] = 0;
                pos = len;
                putchar(c);
                fflush(stdout);
            } else {
                memmove(out + pos + 1, out + pos, (size_t)(len - pos + 1));
                out[pos++] = (char)c;
                len++;
                redraw_prompt_line(out, len, pos, old_len, old_pos);
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Built-in commands                                                         */
/* ------------------------------------------------------------------------- */

static int is_builtin_cmd(const char *cmd) {
    if ((cmd[0] == 'C' || cmd[0] == 'c' || is_hd_drv_letter(cmd[0])) &&
        cmd[1] == ':' && cmd[2] == 0)
        return 1;
    static const char *const list[] = {
        "help", "ver", "clear", "cls", "echo", "ls", "dir", "cd", "pwd",
        "mkdir", "rmdir", "mv", "hdinfo", "cat", "grep",
        "head", "wc", "cp", "rm", "touch", "ps", "jobs", "kill", "stop", "bg",
        "fg", "mem", "uptime", "sync", "files", "sysinfo", "about", "newcon",
        "dmesg", "time", "theme", "vol", "reboot", "halt", "shutdown", "poweroff", "sh", "exit", NULL
    };
    for (int i = 0; list[i]; i++)
        if (ci_eq(cmd, list[i]))
            return 1;
    return 0;
}

static int ci_strstr(const char *hay, const char *needle, int nocase) {
    if (!*needle)
        return 1;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i]) {
            char a = p[i];
            char b = needle[i];
            if (nocase) {
                a = (char)tolower((unsigned char)a);
                b = (char)tolower((unsigned char)b);
            }
            if (a != b)
                break;
            i++;
        }
        if (i == nl)
            return 1;
    }
    return 0;
}

static int builtin_cat_src(struct in_src *in, struct out_sink *out) {
    int n;
    while ((n = src_read(in, g_io_buf, (int)sizeof(g_io_buf))) > 0)
        sink_write(out, g_io_buf, n);
    return 0;
}

static int builtin_grep_src(struct in_src *in, struct out_sink *out,
                            const char *pat, int nocase, const char *prefix) {
    char line[256];
    int found = 0;
    while (src_readline(in, line, (int)sizeof(line)) >= 0) {
        if (ci_strstr(line, pat, nocase)) {
            if (prefix)
                sink_printf(out, "%s:", prefix);
            sink_puts(out, line);
            sink_puts(out, "\n");
            found = 1;
        }
    }
    return found ? 0 : 1;
}

static int builtin_head_src(struct in_src *in, struct out_sink *out, int max_lines) {
    char line[256];
    int shown = 0;
    while (shown < max_lines && src_readline(in, line, (int)sizeof(line)) >= 0) {
        sink_puts(out, line);
        sink_puts(out, "\n");
        shown++;
    }
    return 0;
}

static int builtin_wc_src(struct in_src *in, struct out_sink *out, const char *label) {
    uint32_t lines = 0, words = 0, bytes = 0;
    int in_word = 0;
    int n;
    while ((n = src_read(in, g_io_buf, (int)sizeof(g_io_buf))) > 0) {
        for (int i = 0; i < n; i++) {
            unsigned char ch = (unsigned char)g_io_buf[i];
            bytes++;
            if (ch == '\n')
                lines++;
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
                in_word = 0;
            } else if (!in_word) {
                in_word = 1;
                words++;
            }
        }
    }
    if (label)
        sink_printf(out, "%6u %6u %6u %s\n", lines, words, bytes, label);
    else
        sink_printf(out, "%6u %6u %6u\n", lines, words, bytes);
    return 0;
}

static int run_single_external(struct stage *st, int bg);

static int run_builtin(struct stage *st, struct in_src *in, struct out_sink *out,
                       int depth) {
    const char *cmd = st->argv[0];
    int argc = st->argc;
    char **argv = st->argv;

    if (ci_eq(cmd, "help")) {
        sink_puts(out, "MiniOS 2.0 Ring-3 Shell (SHELL.MEX)\n");
        sink_puts(out, "Files:  ls cd pwd mkdir rmdir cp mv rm touch cat grep head wc sh edit xxd df hdinfo\n");
        sink_puts(out, "Drives: C: (MiniFS/RAMFS)  D:-G: (FAT32)\n");
        sink_puts(out, "Apps:   py [= EXPR] calc clock cc exec NAME.MEX demo top paint snake life net web play\n");
        sink_puts(out, "Proc:   ps jobs kill stop bg fg newcon mem uptime time sync\n");
        sink_puts(out, "System: files sysinfo about vol [0..100|mute|unmute] theme [dark|light|...] clear ver\n");
        sink_puts(out, "Serial: upload NAME | uploadb NAME SIZE | download NAME\n");
        sink_puts(out, "Syntax: cmd1 | cmd2 | cmd > FILE | cmd >> FILE | cmd < FILE | cmd & | a ; b | $?\n");
        sink_puts(out, "Keys:   Tab=complete  Up/Down=history  Ctrl-C=break  Ctrl-\\=force kill  Ctrl-L=clear\n");
        return 0;
    }
    if ((cmd[0] == 'C' || cmd[0] == 'c' || is_hd_drv_letter(cmd[0])) &&
        cmd[1] == ':' && cmd[2] == 0) {
        if (cmd[0] == 'C' || cmd[0] == 'c') {
            strcpy(g_cwd, "C:/");
            return 0;
        }
        char drv = (cmd[0] >= 'a' && cmd[0] <= 'z') ? (char)(cmd[0] - 'a' + 'A') : cmd[0];
        struct minios_diskinfo di;
        if (minios_disk_info_vol((uint32_t)(drv - 'D'), &di) == 0 && di.mounted) {
            g_cwd[0] = drv;
            g_cwd[1] = ':';
            g_cwd[2] = '/';
            g_cwd[3] = 0;
            return 0;
        }
        sink_printf(out, "%c: drive not ready.\n", drv);
        return 1;
    }
    if (ci_eq(cmd, "pwd")) {
        sink_printf(out, "%s\n", g_cwd);
        return 0;
    }
    if (ci_eq(cmd, "cd")) {
        if (argc < 2) {
            sink_printf(out, "%s\n", g_cwd);
            return 0;
        }
        char target[256];
        shell_resolve_path(argv[1], target);
        if (!shell_is_dir_path(target)) {
            sink_printf(out, "cd: %s: no such directory\n", argv[1]);
            return 1;
        }
        strcpy(g_cwd, target);
        return 0;
    }
    if (ci_eq(cmd, "mkdir")) {
        if (argc < 2) {
            sink_puts(out, "usage: mkdir DIR...\n");
            return 1;
        }
        int rc = 0;
        for (int i = 1; i < argc; i++) {
            char target[256];
            shell_resolve_path(argv[i], target);
            if (!is_hd_resolved(target) || is_hd_root(target) ||
                minios_mkdir(target) != 0) {
                sink_printf(out, "mkdir: failed to create %s\n", argv[i]);
                rc = 1;
            }
        }
        return rc;
    }
    if (ci_eq(cmd, "rmdir")) {
        if (argc < 2) {
            sink_puts(out, "usage: rmdir DIR...\n");
            return 1;
        }
        int rc = 0;
        for (int i = 1; i < argc; i++) {
            char target[256];
            shell_resolve_path(argv[i], target);
            if (!is_hd_resolved(target) || is_hd_root(target) ||
                minios_rmdir(target) != 0) {
                sink_printf(out, "rmdir: failed to remove %s\n", argv[i]);
                rc = 1;
            }
        }
        return rc;
    }
    if (ci_eq(cmd, "mv")) {
        if (argc < 3) {
            sink_puts(out, "usage: mv SRC DST\n");
            return 1;
        }
        char src[256], dst[256];
        shell_resolve_path(argv[1], src);
        shell_resolve_path(argv[2], dst);
        if (strcmp(src, "C:/") == 0 || is_hd_root(src)) {
            sink_puts(out, "mv: invalid source\n");
            return 1;
        }
        if (shell_is_dir_path(dst)) {
            char joined[256];
            if (!shell_join_dir_base(dst, shell_path_base(src), joined)) {
                sink_puts(out, "mv: invalid destination\n");
                return 1;
            }
            strcpy(dst, joined);
        }
        if (rename(src, dst) != 0) {
            sink_printf(out, "mv: cannot move %s to %s\n", argv[1], argv[2]);
            return 1;
        }
        return 0;
    }
    if (ci_eq(cmd, "hdinfo")) {
        struct minios_diskinfo di;
        if (minios_disk_info_vol(0u, &di) != 0 || !di.present) {
            /* D: itself is absent - say so, but still report whichever of
             * E:-G: did mount instead of returning early. */
            sink_puts(out, "ATA disk: none\n");
        } else {
            sink_printf(out, "ATA disk: %s (%u sectors, %u MB)\n",
                        di.model[0] ? di.model : "(unknown)",
                        (unsigned)di.total_sectors,
                        (unsigned)(di.total_sectors / 2048u));
            if (!di.mounted) {
                sink_puts(out, "FAT32 D: not mounted\n");
            } else {
                sink_printf(out, "FAT32 D: mounted, label='%s', cluster=%u B, %u / %u KiB free\n",
                            di.label[0] ? di.label : "(none)",
                            (unsigned)di.cluster_bytes,
                            (unsigned)di.free_kb,
                            (unsigned)di.total_kb);
            }
        }
        for (uint32_t v = 1u; v < 4u; v++) {
            if (minios_disk_info_vol(v, &di) == 0 && di.mounted) {
                char drv = (char)('D' + v);
                sink_printf(out, "Disk %c: %s (%u sectors, %u MB)\n",
                            drv, di.model[0] ? di.model : "(unknown)",
                            (unsigned)di.total_sectors,
                            (unsigned)(di.total_sectors / 2048u));
                sink_printf(out, "FAT32 %c: mounted, label='%s', cluster=%u B, %u / %u KiB free\n",
                            drv, di.label[0] ? di.label : "(none)",
                            (unsigned)di.cluster_bytes,
                            (unsigned)di.free_kb,
                            (unsigned)di.total_kb);
            }
        }
        return 0;
    }
    if (ci_eq(cmd, "ver")) {
        sink_printf(out, "MiniOS 2.0 C GUI (Ring-3 SHELL.MEX, ABI v%u)\n",
                    (unsigned)minios_abi_version());
        return 0;
    }
    if (ci_eq(cmd, "clear") || ci_eq(cmd, "cls")) {
        sink_puts(out, "\x1b[2J\x1b[H");
        return 0;
    }
    if (ci_eq(cmd, "echo")) {
        for (int i = 1; i < argc; i++) {
            if (i > 1)
                sink_puts(out, " ");
            sink_puts(out, argv[i]);
        }
        sink_puts(out, "\n");
        return 0;
    }
    if (ci_eq(cmd, "ls") || ci_eq(cmd, "dir")) {
        char target[256];
        if (argc >= 2)
            shell_resolve_path(argv[1], target);
        else
            strcpy(target, g_cwd);

        struct minios_dirent de;
        if (!shell_is_dir_path(target)) {
            struct minios_stat st_f;
            if (is_hd_resolved(target) && minios_stat(target, &st_f) == 0) {
                if (!out->is_tty) {
                    sink_printf(out, "%s\n", shell_path_base(target));
                } else {
                    sink_printf(out, "  [\x1b[33mFAT\x1b[0m] \x1b[97m%-20s\x1b[0m %8u B\n",
                                shell_path_base(target), (unsigned)st_f.size);
                }
                return 0;
            }
            sink_printf(out, "ls: cannot access %s\n", argc >= 2 ? argv[1] : target);
            return 1;
        }
        uint32_t count = 0;
        if (!out->is_tty) {
            for (uint32_t i = 0; minios_readdir_path(target, i, &de) > 0; i++) {
                sink_puts(out, de.name);
                sink_puts(out, "\n");
            }
            return 0;
        }
        uint32_t ram_n = 0, rom_n = 0, fat_n = 0, dir_n = 0;
        for (uint32_t i = 0; minios_readdir_path(target, i, &de) > 0; i++) {
            const char *tag = "\x1b[32mROM\x1b[0m";
            const char *col = ci_has_ext(de.name, ".MEX") ? "\x1b[93m" : "\x1b[37m";
            if (de.kind == MINIOS_FS_RAMFS) {
                ram_n++;
                tag = "\x1b[36mRAM\x1b[0m";
                col = "\x1b[96m";
            } else if (de.kind == MINIOS_FS_FAT32_FILE) {
                fat_n++;
                tag = "\x1b[33mFAT\x1b[0m";
                col = ci_has_ext(de.name, ".MEX") ? "\x1b[93m" : "\x1b[37m";
            } else if (de.kind == MINIOS_FS_FAT32_DIR) {
                dir_n++;
                tag = "\x1b[34mDIR\x1b[0m";
                col = "\x1b[94m";
            } else {
                rom_n++;
            }
            if (de.kind == MINIOS_FS_FAT32_DIR)
                sink_printf(out, "  [%s] %s%-20s\x1b[0m    <DIR>\n", tag, col, de.name);
            else
                sink_printf(out, "  [%s] %s%-20s\x1b[0m %8u B\n",
                            tag, col, de.name, (unsigned)de.size);
            count++;
        }
        if (is_hd_resolved(target))
            sink_printf(out, "\x1b[90mTotal: %u entries (%u dirs, %u files)\x1b[0m\n",
                        (unsigned)count, (unsigned)dir_n, (unsigned)fat_n);
        else
            sink_printf(out, "\x1b[90mTotal: %u files (%u RAMFS, %u MiniFS)\x1b[0m\n",
                        (unsigned)count, (unsigned)ram_n, (unsigned)rom_n);
        return 0;
    }
    if (ci_eq(cmd, "cat")) {
        if (argc < 2) {
            if (in && in->kind != SRC_NONE)
                return builtin_cat_src(in, out);
            sink_puts(out, "usage: cat FILE...\n");
            return 1;
        }
        int rc = 0;
        for (int i = 1; i < argc; i++) {
            FILE *fp = shell_fopen(argv[i], "rb");
            if (!fp) {
                sink_printf(out, "cat: cannot open %s\n", argv[i]);
                rc = 1;
                continue;
            }
            struct in_src fsrc;
            memset(&fsrc, 0, sizeof(fsrc));
            fsrc.kind = SRC_FILE;
            fsrc.fp = fp;
            builtin_cat_src(&fsrc, out);
            fclose(fp);
        }
        return rc;
    }
    if (ci_eq(cmd, "grep")) {
        int nocase = 0;
        int idx = 1;
        if (idx < argc && strcmp(argv[idx], "-i") == 0) {
            nocase = 1;
            idx++;
        }
        if (idx >= argc) {
            sink_puts(out, "usage: grep [-i] PATTERN [FILE...]\n");
            return 1;
        }
        const char *pat = argv[idx++];
        if (idx >= argc) {
            if (in && in->kind != SRC_NONE)
                return builtin_grep_src(in, out, pat, nocase, NULL);
            sink_puts(out, "usage: grep [-i] PATTERN FILE...\n");
            return 1;
        }
        int any_hit = 0;
        int multi = (argc - idx > 1);
        for (; idx < argc; idx++) {
            FILE *fp = shell_fopen(argv[idx], "rb");
            if (!fp) {
                sink_printf(out, "grep: cannot open %s\n", argv[idx]);
                continue;
            }
            struct in_src fsrc;
            memset(&fsrc, 0, sizeof(fsrc));
            fsrc.kind = SRC_FILE;
            fsrc.fp = fp;
            if (builtin_grep_src(&fsrc, out, pat, nocase, multi ? argv[idx] : NULL) == 0)
                any_hit = 1;
            fclose(fp);
        }
        return any_hit ? 0 : 1;
    }
    if (ci_eq(cmd, "head")) {
        int max_lines = 10;
        int idx = 1;
        if (idx + 1 < argc && strcmp(argv[idx], "-n") == 0) {
            max_lines = atoi(argv[idx + 1]);
            if (max_lines < 1)
                max_lines = 1;
            idx += 2;
        }
        if (idx >= argc) {
            if (in && in->kind != SRC_NONE)
                return builtin_head_src(in, out, max_lines);
            sink_puts(out, "usage: head [-n N] [FILE]\n");
            return 1;
        }
        FILE *fp = shell_fopen(argv[idx], "rb");
        if (!fp) {
            sink_printf(out, "head: cannot open %s\n", argv[idx]);
            return 1;
        }
        struct in_src fsrc;
        memset(&fsrc, 0, sizeof(fsrc));
        fsrc.kind = SRC_FILE;
        fsrc.fp = fp;
        builtin_head_src(&fsrc, out, max_lines);
        fclose(fp);
        return 0;
    }
    if (ci_eq(cmd, "wc")) {
        if (argc < 2) {
            if (in && in->kind != SRC_NONE)
                return builtin_wc_src(in, out, NULL);
            sink_puts(out, "usage: wc [FILE]\n");
            return 1;
        }
        FILE *fp = shell_fopen(argv[1], "rb");
        if (!fp) {
            sink_printf(out, "wc: cannot open %s\n", argv[1]);
            return 1;
        }
        struct in_src fsrc;
        memset(&fsrc, 0, sizeof(fsrc));
        fsrc.kind = SRC_FILE;
        fsrc.fp = fp;
        builtin_wc_src(&fsrc, out, argv[1]);
        fclose(fp);
        return 0;
    }
    if (ci_eq(cmd, "cp")) {
        if (argc < 3) {
            sink_puts(out, "usage: cp SRC DST\n");
            return 1;
        }
        char spath[256], dpath[256];
        shell_resolve_path(argv[1], spath);
        shell_resolve_path(argv[2], dpath);
        if (shell_is_dir_path(dpath)) {
            char joined[256];
            if (!shell_join_dir_base(dpath, shell_path_base(spath), joined)) {
                sink_puts(out, "cp: invalid destination\n");
                return 1;
            }
            strcpy(dpath, joined);
        }
        if (ci_eq(spath, dpath)) {
            sink_puts(out, "cp: source and destination are the same file\n");
            return 1;
        }
        FILE *src = fopen(spath, "rb");
        if (!src) {
            sink_printf(out, "cp: cannot open %s\n", argv[1]);
            return 1;
        }
        FILE *dst = fopen(dpath, "wb");
        if (!dst) {
            fclose(src);
            sink_printf(out, "cp: cannot write %s\n", argv[2]);
            return 1;
        }
        size_t n;
        while ((n = fread(g_io_buf, 1, sizeof(g_io_buf), src)) > 0)
            (void)fwrite(g_io_buf, 1, n, dst);
        fclose(src);
        fclose(dst);
        return 0;
    }
    if (ci_eq(cmd, "rm")) {
        if (argc < 2) {
            sink_puts(out, "usage: rm FILE...\n");
            return 1;
        }
        int rc = 0;
        for (int i = 1; i < argc; i++) {
            char rpath[256];
            shell_resolve_path(argv[i], rpath);
            if (remove(rpath) != 0) {
                sink_printf(out, "rm: failed to remove %s\n", argv[i]);
                rc = 1;
            }
        }
        return rc;
    }
    if (ci_eq(cmd, "touch")) {
        if (argc < 2) {
            sink_puts(out, "usage: touch FILE...\n");
            return 1;
        }
        for (int i = 1; i < argc; i++) {
            char rpath[256];
            shell_resolve_path(argv[i], rpath);
            struct minios_stat st_f;
            if (minios_stat(rpath, &st_f) == 0)
                continue;
            FILE *fp = fopen(rpath, "wb");
            if (fp)
                fclose(fp);
            else
                sink_printf(out, "touch: cannot create %s\n", argv[i]);
        }
        return 0;
    }
    if (ci_eq(cmd, "ps")) {
        struct minios_taskinfo ti[16];
        int n = minios_task_list(ti, 16);
        sink_puts(out, "PID  CON  STATE  PAGES  NAME\n");
        for (int i = 0; i < n; i++) {
            const char *st_s = "S";
            if (ti[i].state == 2) st_s = "R";
            else if (ti[i].state == 4) st_s = "B";
            else if (ti[i].state == 5) st_s = "T";
            sink_printf(out, "%-4u %-4u %-6s %-6u %s\n",
                        (unsigned)ti[i].pid, (unsigned)ti[i].console,
                        st_s, (unsigned)ti[i].pages, ti[i].name);
        }
        return 0;
    }
    if (ci_eq(cmd, "jobs")) {
        jobs_reap(0);
        int any = 0;
        for (int i = 0; i < JOBS_MAX; i++) {
            if (!g_jobs[i].active)
                continue;
            sink_printf(out, "[%d] pid %-4d %s\n", i + 1, g_jobs[i].pid, g_jobs[i].cmd);
            any = 1;
        }
        struct minios_taskinfo ti[16];
        int n = minios_task_list(ti, 16);
        if (!any) {
            sink_puts(out, "PID  CON  STATE  PAGES  NAME\n");
            for (int i = 0; i < n; i++) {
                const char *st_s = (ti[i].state == 2) ? "R" :
                                   (ti[i].state == 4) ? "B" :
                                   (ti[i].state == 5) ? "T" : "S";
                sink_printf(out, "%-4u %-4u %-6s %-6u %s\n",
                            (unsigned)ti[i].pid, (unsigned)ti[i].console,
                            st_s, (unsigned)ti[i].pages, ti[i].name);
            }
        }
        if (out->is_tty) {
            /* Mirror live task table to COM1 for automated test harnesses. */
            const char *hdr = "JOBS\r\nPID  CON  STATE  PAGES  NAME\r\n";
            minios_serial_write(hdr, (uint32_t)strlen(hdr));
            for (int i = 0; i < n; i++) {
                char sbuf[64];
                const char *st_s = (ti[i].state == 2) ? "R" :
                                   (ti[i].state == 4) ? "B" :
                                   (ti[i].state == 5) ? "T" : "S";
                int sn = snprintf(sbuf, sizeof(sbuf), "%-4u %-4u %-6s %-6u %s\r\n",
                                  (unsigned)ti[i].pid, (unsigned)ti[i].console,
                                  st_s, (unsigned)ti[i].pages, ti[i].name);
                if (sn > 0)
                    minios_serial_write(sbuf, (uint32_t)sn);
            }
        }
        return 0;
    }
    if (ci_eq(cmd, "kill")) {
        int idx = 1;
        int op = 0; /* 0 = kill, 1 = stop, 2 = cont */
        if (idx < argc && argv[idx][0] == '-') {
            const char *fl = argv[idx] + 1;
            if (ci_eq(fl, "STOP")) op = 1;
            else if (ci_eq(fl, "CONT")) op = 2;
            else if (ci_eq(fl, "KILL") || ci_eq(fl, "TERM") || strcmp(fl, "9") == 0) op = 0;
            else {
                sink_puts(out, "usage: kill [-STOP|-CONT|-TERM|-KILL|-9] PID\n");
                return 1;
            }
            idx++;
        }
        if (idx >= argc) {
            sink_puts(out, "usage: kill [-STOP|-CONT|-KILL] PID\n");
            return 1;
        }
        int pid = atoi(argv[idx]);
        if (pid <= 0 || pid == minios_getpid()) {
            sink_puts(out, "kill: invalid pid\n");
            return 1;
        }
        int r = (op == 1) ? minios_stop(pid) :
                (op == 2) ? minios_cont(pid) : minios_kill(pid);
        if (!r) {
            sink_puts(out, "no such task.\n");
            return 1;
        }
        if (op == 0) {
            jobs_remove_pid(pid);
            sink_printf(out, "terminated pid %d\n", pid);
        } else if (op == 1) {
            sink_printf(out, "stopped pid %d\n", pid);
        } else {
            sink_printf(out, "continued pid %d\n", pid);
        }
        return 0;
    }
    if (ci_eq(cmd, "stop") || ci_eq(cmd, "bg")) {
        if (argc < 2) {
            sink_printf(out, "usage: %s PID\n", cmd);
            return 1;
        }
        int pid = atoi(argv[1]);
        int r = ci_eq(cmd, "stop") ? minios_stop(pid) : minios_cont(pid);
        if (!r) {
            sink_printf(out, "%s: pid not found %d\n", cmd, pid);
            return 1;
        }
        sink_printf(out, "%s pid %d\n", ci_eq(cmd, "stop") ? "stopped" : "resumed", pid);
        return 0;
    }
    if (ci_eq(cmd, "fg")) {
        int pid = (argc >= 2) ? atoi(argv[1]) : 0;
        if (pid == 0) {
            for (int i = JOBS_MAX - 1; i >= 0; i--) {
                if (g_jobs[i].active) {
                    pid = g_jobs[i].pid;
                    break;
                }
            }
        }
        if (pid <= 0) {
            sink_puts(out, "fg: no job\n");
            return 1;
        }
        (void)minios_cont(pid);
        if (jobs_remove_pid(pid)) {
            int st_code = minios_wait(pid, 0);
            return st_code < 0 ? 0 : st_code;
        }
        char kbuf[32];
        snprintf(kbuf, sizeof(kbuf), "fg %d", pid);
        return minios_kdiag(kbuf) == 0 ? 0 : 1;
    }
    if (ci_eq(cmd, "mem")) {
        struct minios_sysinfo si;
        if (minios_sysinfo(&si) == 0) {
            uint32_t free_kb = si.free_frames * 4u;
            uint32_t tot_kb = si.total_frames * 4u;
            sink_printf(out, "RAM:  %u KB free / %u KB total (%u / %u frames)\n",
                        (unsigned)free_kb, (unsigned)tot_kb,
                        (unsigned)si.free_frames, (unsigned)si.total_frames);
            sink_printf(out, "Heap: %u / 65536 bytes, tasks: %u\n",
                        (unsigned)si.heap_used, (unsigned)si.tasks);
        }
        return 0;
    }
    if (ci_eq(cmd, "uptime")) {
        struct minios_sysinfo si;
        if (minios_sysinfo(&si) == 0) {
            uint32_t s = si.uptime_s;
            uint32_t h = s / 3600u;
            uint32_t m = (s % 3600u) / 60u;
            uint32_t sec = s % 60u;
            uint64_t us = 0;
            uint32_t khz = minios_tsc_khz();
            uint32_t sub_ms = 0;
            if (minios_uptime_us(&us) == 0) {
                uint32_t lo_ms = (uint32_t)(us / 1000ULL);
                sub_ms = lo_ms % 1000u;
            }
            if (khz > 0u) {
                uint32_t mhz = (khz + 500u) / 1000u;
                sink_printf(out, "Uptime: %02u:%02u:%02u.%03u (%u ticks, TSC %u MHz)\n",
                            (unsigned)h, (unsigned)m, (unsigned)sec, (unsigned)sub_ms,
                            (unsigned)si.ticks, (unsigned)(mhz ? mhz : khz));
            } else {
                sink_printf(out, "Uptime: %02u:%02u:%02u.%03u (%u ticks, PIT)\n",
                            (unsigned)h, (unsigned)m, (unsigned)sec, (unsigned)sub_ms,
                            (unsigned)si.ticks);
            }
        }
        return 0;
    }
    if (ci_eq(cmd, "time")) {
        if (argc < 2) {
            sink_puts(out, "usage: time <command> [args...]\n");
            return 1;
        }
        struct stage sub;
        memset(&sub, 0, sizeof(sub));
        for (int i = 1; i < argc && sub.argc < ARGV_MAX - 1; i++)
            sub.argv[sub.argc++] = argv[i];
        sub.argv[sub.argc] = NULL;
        size_t rpos = 0;
        for (int i = 0; i < sub.argc; i++) {
            if (i > 0 && rpos + 1 < sizeof(sub.raw))
                sub.raw[rpos++] = ' ';
            const char *a = sub.argv[i];
            while (*a && rpos + 1 < sizeof(sub.raw))
                sub.raw[rpos++] = *a++;
        }
        sub.raw[rpos] = '\0';
        uint64_t t0 = 0, t1 = 0;
        (void)minios_uptime_us(&t0);
        int rc;
        if (is_builtin_cmd(sub.argv[0]))
            rc = run_builtin(&sub, in, out, depth + 1);
        else
            rc = run_single_external(&sub, 0);
        (void)minios_uptime_us(&t1);
        uint64_t dt = (t1 >= t0) ? (t1 - t0) : 0ULL;
        uint32_t ms = (uint32_t)(dt / 1000ULL);
        uint32_t rem_us = (uint32_t)(dt % 1000ULL);
        sink_printf(out, "elapsed: %u.%03u ms\n", (unsigned)ms, (unsigned)rem_us);
        return rc;
    }
    if (ci_eq(cmd, "sync")) {
        sink_puts(out, "Saving RAMFS to floppy...\n");
        sink_flush(out);
        if (minios_sync() == 0) {
            sink_puts(out, "[savefs] snapshot written.\n");
            return 0;
        }
        sink_puts(out, "[savefs] snapshot FAILED.\n");
        return 1;
    }
    if (ci_eq(cmd, "files")) {
        /* The kernel Files window was replaced by FILES.MEX.  Spawn it
         * directly: calling minios_open_win(0) would shell-exec "files"
         * again and recurse through this builtin. */
        const char *fargv[MINIOS_SPAWN_ARGS_MAX];
        int fargc = 0;
        fargv[fargc++] = "FILES.MEX";
        for (int i = 1; i < argc && fargc < MINIOS_SPAWN_ARGS_MAX; i++)
            fargv[fargc++] = argv[i];
        struct minios_spawn_req req;
        memset(&req, 0, sizeof(req));
        req.name = "FILES.MEX";
        req.argv = fargv;
        req.argc = (uint32_t)fargc;
        req.console_id = -1;
        req.pipe_in = -1;
        req.pipe_out = -1;
        int pid = minios_spawn_ex(&req);
        sink_puts(out, pid >= 0 ? "Files opened.\n" : "Files failed to start.\n");
        return 0;
    }
    if (ci_eq(cmd, "sysinfo")) {
        if (argc >= 2 && ci_eq(argv[1], "tasks")) {
            (void)minios_kdiag("sysinfo tasks");
            return 0;
        }
        minios_open_win(1);
        sink_puts(out, "System window opened.\n");
        return 0;
    }
    if (ci_eq(cmd, "about")) {
        minios_open_win(2);
        sink_puts(out, "About window opened.\n");
        return 0;
    }
    if (ci_eq(cmd, "newcon")) {
        int id = minios_new_console();
        if (id >= 0) {
            sink_printf(out, "new console %d created.\n", id + 1);
            return 0;
        }
        sink_puts(out, "console limit reached.\n");
        return 1;
    }
    if (ci_eq(cmd, "dmesg")) {
        char *kb = (char *)malloc(16384u);
        if (!kb) {
            sink_puts(out, "dmesg: out of memory\n");
            return 1;
        }
        int n = minios_klog_read(kb, 16383u);
        if (n < 0) {
            free(kb);
            sink_puts(out, "dmesg: read failed\n");
            return 1;
        }
        kb[n] = '\0';
        int max_lines = 0;
        if (argc >= 2) {
            for (const char *q = argv[1]; *q >= '0' && *q <= '9'; q++)
                max_lines = max_lines * 10 + (*q - '0');
        }
        const char *start = kb;
        if (max_lines > 0 && n > 0) {
            int seen = 0;
            int idx = n - 1;
            if (kb[idx] == '\n') idx--;
            while (idx >= 0) {
                if (kb[idx] == '\n') {
                    seen++;
                    if (seen >= max_lines) {
                        start = kb + idx + 1;
                        break;
                    }
                }
                idx--;
            }
        }
        if (*start)
            sink_puts(out, start);
        if (n > 0 && kb[n - 1] != '\n')
            sink_puts(out, "\n");
        free(kb);
        return 0;
    }
    if (ci_eq(cmd, "theme")) {
        if (argc < 2) {
            sink_puts(out, "usage: theme dark|light|classic|midnight|amber\n");
            return 1;
        }
        char kbuf[32];
        snprintf(kbuf, sizeof(kbuf), "theme %s", argv[1]);
        if (minios_kdiag(kbuf) == 0)
            return 0;
        if (ci_eq(argv[1], "dark")) {
            minios_theme(1);
            sink_puts(out, "Theme: dark\n");
            return 0;
        }
        if (ci_eq(argv[1], "light")) {
            minios_theme(0);
            sink_puts(out, "Theme: light\n");
            return 0;
        }
        sink_puts(out, "usage: theme dark|light|classic|midnight|amber\n");
        return 1;
    }
    if (ci_eq(cmd, "vol")) {
        struct minios_audio_info ai;
        memset(&ai, 0, sizeof(ai));
        if (minios_audio_info(&ai) != 0 || !ai.present) {
            sink_puts(out, "vol: no Sound Blaster 16 audio device detected\n");
            return 1;
        }
        if (argc < 2) {
            uint32_t pct = (ai.volume * 100u + 127u) / 255u;
            char vbuf[80];
            snprintf(vbuf, sizeof(vbuf), "Volume: %u%% (%s)  [SB16 DSP v%u.%u, IRQs=%u]\n",
                     pct, ai.muted ? "muted" : "active",
                     ai.dsp_major, ai.dsp_minor, ai.irq_count);
            sink_puts(out, vbuf);
            return 0;
        }
        if (ci_eq(argv[1], "mute")) {
            (void)minios_audio_ctl(4u, 1u);
            sink_puts(out, "Volume: muted\n");
            return 0;
        }
        if (ci_eq(argv[1], "unmute")) {
            (void)minios_audio_ctl(4u, 0u);
            sink_puts(out, "Volume: unmuted\n");
            return 0;
        }
        if (ci_eq(argv[1], "toggle")) {
            (void)minios_audio_ctl(4u, 2u);
            (void)minios_audio_info(&ai);
            sink_puts(out, ai.muted ? "Volume: muted\n" : "Volume: unmuted\n");
            return 0;
        }
        int pct = atoi(argv[1]);
        if (argv[1][0] < '0' || argv[1][0] > '9' || pct < 0 || pct > 100) {
            sink_puts(out, "usage: vol [0..100|mute|unmute|toggle]\n");
            return 1;
        }
        uint32_t raw = ((uint32_t)pct * 255u + 50u) / 100u;
        (void)minios_audio_ctl(4u, 0u);
        (void)minios_audio_ctl(3u, raw);
        char vbuf[40];
        snprintf(vbuf, sizeof(vbuf), "Volume: %d%%\n", pct);
        sink_puts(out, vbuf);
        return 0;
    }
    if (ci_eq(cmd, "reboot")) {
        sink_puts(out, "Rebooting...\n");
        sink_flush(out);
        minios_reboot();
        return 0;
    }
    if (ci_eq(cmd, "halt")) {
        sink_puts(out, "CPU halted.\n");
        sink_flush(out);
        minios_halt();
        return 0;
    }
    if (ci_eq(cmd, "shutdown") || ci_eq(cmd, "poweroff")) {
        sink_puts(out, "Shutting down...\n");
        sink_flush(out);
        minios_shutdown();
        return 0;
    }
    if (ci_eq(cmd, "sh")) {
        if (argc < 2) {
            sink_puts(out, "usage: sh SCRIPT.SH\n");
            return 1;
        }
        char spath[256];
        shell_resolve_path(argv[1], spath);
        return run_script(spath, depth + 1, out);
    }
    if (ci_eq(cmd, "exit")) {
        g_should_exit = 1;
        g_exit_code = (argc >= 2) ? atoi(argv[1]) : 0;
        return g_exit_code;
    }
    return 127;
}

/* ------------------------------------------------------------------------- */
/* External command resolution & spawn                                       */
/* ------------------------------------------------------------------------- */

struct resolved_exec {
    int is_script;
    char bin_name[256];
    const char *argv[ARGV_MAX];
    int argc;
    char expr_buf[LINE_MAX];
};

static int resolve_external(struct stage *st, struct resolved_exec *rx) {
    memset(rx, 0, sizeof(*rx));
    const char *cmd = st->argv[0];
    int argc = st->argc;
    char **argv = st->argv;

    /* = <expr> shorthand for Python evaluation */
    if (cmd[0] == '=') {
        const char *p = st->raw;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '=')
            p++;
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p) {
            printf("usage: = <expression>\n");
            return 0;
        }
        strncpy(rx->expr_buf, p, sizeof(rx->expr_buf) - 1);
        strcpy(rx->bin_name, "MPY.BIN");
        rx->argv[0] = "py";
        rx->argv[1] = "-e";
        rx->argv[2] = rx->expr_buf;
        rx->argc = 3;
        return 1;
    }

    if (ci_eq(cmd, "py") || ci_eq(cmd, "python")) {
        strcpy(rx->bin_name, "MPY.BIN");
        rx->argv[0] = "py";
        rx->argc = 1;
        for (int i = 1; i < argc && rx->argc < ARGV_MAX; i++)
            rx->argv[rx->argc++] = argv[i];
        return 1;
    }

    if (ci_eq(cmd, "cc")) {
        struct minios_stat st;
        if (minios_stat("CC.BIN", &st) == 0)
            strcpy(rx->bin_name, "CC.BIN");
        else
            strcpy(rx->bin_name, "CC.MEX");
        rx->argv[0] = "cc";
        rx->argc = 1;
        for (int i = 1; i < argc && rx->argc < ARGV_MAX; i++)
            rx->argv[rx->argc++] = argv[i];
        return 1;
    }

    /* Native .MEX shortcuts that need an implicit subcommand */
    if (ci_eq(cmd, "snake")) {
        strcpy(rx->bin_name, "GAMES.MEX");
        rx->argv[0] = "games";
        rx->argv[1] = "snake";
        rx->argc = 2;
        for (int i = 1; i < argc && rx->argc < ARGV_MAX; i++)
            rx->argv[rx->argc++] = argv[i];
        return 1;
    }
    if (ci_eq(cmd, "life")) {
        strcpy(rx->bin_name, "GAMES.MEX");
        rx->argv[0] = "games";
        rx->argv[1] = "life";
        rx->argc = 2;
        for (int i = 1; i < argc && rx->argc < ARGV_MAX; i++)
            rx->argv[rx->argc++] = argv[i];
        return 1;
    }

    /* MicroPython frozen tool shortcuts (migrated tools auto-resolve to .MEX) */
    const char *mod = NULL;
    const char *sub = NULL;
    if (ci_eq(cmd, "calc") && argc > 1) { mod = "calc"; }
    else if (ci_eq(cmd, "demos") || ci_eq(cmd, "plot")) { mod = "demos"; }
    else if (ci_eq(cmd, "futil")) { mod = "futil"; }
    else if (ci_eq(cmd, "df")) { mod = "futil"; sub = "df"; }

    if (mod) {
        strcpy(rx->bin_name, "MPY.BIN");
        rx->argv[0] = "py";
        rx->argv[1] = "-m";
        rx->argv[2] = mod;
        rx->argc = 3;
        if (sub && rx->argc < ARGV_MAX)
            rx->argv[rx->argc++] = sub;
        for (int i = 1; i < argc && rx->argc < ARGV_MAX; i++)
            rx->argv[rx->argc++] = argv[i];
        return 1;
    }

    if (ci_eq(cmd, "exec")) {
        if (argc < 2) {
            printf("usage: exec NAME [args...]\n");
            return 0;
        }
        shell_resolve_path(argv[1], rx->bin_name);
        if (is_hd_drv_letter(g_cwd[0]) && !strchr(argv[1], ':') && !strchr(argv[1], '/') &&
            !strchr(argv[1], '\\')) {
            struct minios_stat est;
            if (minios_stat(rx->bin_name, &est) != 0)
                upper_name(argv[1], rx->bin_name);
        }
        if (ci_has_ext(rx->bin_name, ".PY")) {
            strncpy(rx->expr_buf, rx->bin_name, sizeof(rx->expr_buf) - 1);
            rx->expr_buf[sizeof(rx->expr_buf) - 1] = 0;
            strcpy(rx->bin_name, "MPY.BIN");
            rx->argv[0] = "py";
            rx->argv[1] = rx->expr_buf;
            rx->argc = 2;
            for (int i = 2; i < argc && rx->argc < ARGV_MAX; i++)
                rx->argv[rx->argc++] = argv[i];
            return 1;
        }
        rx->argc = 0;
        for (int i = 1; i < argc && rx->argc < ARGV_MAX; i++)
            rx->argv[rx->argc++] = argv[i];
        return 1;
    }

    /* Command probe: explicit D:/path or g_cwd first, then C: flat fallback. */
    static const char *const exts[] = { "", ".MEX", ".BIN", ".PY", ".SH", NULL };
    struct minios_stat fst;
    int explicit_path = (strchr(cmd, ':') || strchr(cmd, '/') || strchr(cmd, '\\'));
    char bases[2][256];
    int nbases = 0;
    if (explicit_path) {
        shell_resolve_path(cmd, bases[nbases++]);
    } else if (g_cwd[0] >= 'D' && g_cwd[0] <= 'G') {
        shell_resolve_path(cmd, bases[nbases++]);
        upper_name(cmd, bases[nbases++]);
    } else {
        upper_name(cmd, bases[nbases++]);
    }
    for (int bi = 0; bi < nbases; bi++) {
        for (int e = 0; exts[e]; e++) {
            char cand[264];
            snprintf(cand, sizeof(cand), "%s%s", bases[bi], exts[e]);
            if (!is_hd_resolved(cand) && strlen(cand) > 15)
                continue;
            if (strlen(cand) >= 255)
                continue;
            if (minios_stat(cand, &fst) == 0 && fst.kind != MINIOS_FS_FAT32_DIR) {
                if (ci_has_ext(cand, ".SH")) {
                    rx->is_script = 1;
                    strcpy(rx->bin_name, cand);
                    return 1;
                }
                if (ci_has_ext(cand, ".PY")) {
                    strcpy(rx->bin_name, "MPY.BIN");
                    rx->argv[0] = "py";
                    strncpy(rx->expr_buf, cand, sizeof(rx->expr_buf) - 1);
                    rx->expr_buf[sizeof(rx->expr_buf) - 1] = 0;
                    rx->argv[1] = rx->expr_buf;
                    rx->argc = 2;
                    for (int i = 1; i < argc && rx->argc < ARGV_MAX; i++)
                        rx->argv[rx->argc++] = argv[i];
                    return 1;
                }
                strcpy(rx->bin_name, cand);
                rx->argv[0] = rx->bin_name;
                rx->argc = 1;
                for (int i = 1; i < argc && rx->argc < ARGV_MAX; i++)
                    rx->argv[rx->argc++] = argv[i];
                return 1;
            }
        }
    }
    return -1;
}

static int spawn_resolved(const struct resolved_exec *rx, int pipe_in,
                          int pipe_out, int bg) {
    struct minios_spawn_req req;
    memset(&req, 0, sizeof(req));
    req.name = rx->bin_name;
    req.argv = rx->argv;
    req.argc = (uint32_t)rx->argc;
    req.console_id = -1;
    req.pipe_in = pipe_in;
    req.pipe_out = pipe_out;
    req.flags = bg ? MINIOS_SPAWN_BG : 0u;
    return minios_spawn_ex(&req);
}

/* ------------------------------------------------------------------------- */
/* Parsing: $? expansion, ; split, | split, redirections, quotes             */
/* ------------------------------------------------------------------------- */

static void expand_vars(const char *src, char *dst, int cap) {
    int out = 0;
    char q = 0;
    for (int i = 0; src[i] && out < cap - 1; i++) {
        if (q != '\'' && src[i] == '\\' && src[i + 1]) {
            dst[out++] = src[i++];
            if (out < cap - 1)
                dst[out++] = src[i];
            continue;
        }
        if (src[i] == '\'' || src[i] == '"') {
            if (!q) q = src[i];
            else if (q == src[i]) q = 0;
            dst[out++] = src[i];
            continue;
        }
        if (q != '\'' && src[i] == '$' && src[i + 1] == '?') {
            char num[16];
            snprintf(num, sizeof(num), "%d", g_last_status);
            for (int k = 0; num[k] && out < cap - 1; k++)
                dst[out++] = num[k];
            i++;
            continue;
        }
        dst[out++] = src[i];
    }
    dst[out] = 0;
}

static int parse_stage(const char *text, struct stage *st) {
    memset(st, 0, sizeof(*st));
    strncpy(st->raw, text, sizeof(st->raw) - 1);
    st->raw[sizeof(st->raw) - 1] = 0;

    const char *p = text;
    char *tb = st->tokbuf;
    char *tb_end = st->tokbuf + sizeof(st->tokbuf) - 1;
    int expect_in = 0, expect_out = 0, expect_app = 0;

    while (*p) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;

        if (*p == '<') {
            expect_in = 1;
            p++;
            continue;
        }
        if (*p == '>') {
            if (p[1] == '>') {
                expect_app = 1;
                p += 2;
            } else {
                expect_out = 1;
                p++;
            }
            continue;
        }

        char *tok = tb;
        while (*p && *p != ' ' && *p != '\t' && *p != '<' && *p != '>') {
            if (*p == '"' || *p == '\'') {
                char q = *p++;
                while (*p && *p != q) {
                    if (q == '"' && *p == '\\' &&
                        (p[1] == '"' || p[1] == '\\' || p[1] == '$' || p[1] == '`'))
                        p++;
                    if (tb < tb_end)
                        *tb++ = *p;
                    p++;
                }
                if (*p == q)
                    p++;
                else {
                    printf("shell: unclosed quote\n");
                    return -1;
                }
            } else {
                if (*p == '\\' && p[1])
                    p++;
                if (tb < tb_end)
                    *tb++ = *p;
                p++;
            }
        }
        if (tb < tb_end)
            *tb++ = 0;
        else
            *(tb_end) = 0;

        if (expect_in) {
            st->in_file = tok;
            expect_in = 0;
        } else if (expect_out || expect_app) {
            st->out_file = tok;
            st->out_append = expect_app;
            expect_out = 0;
            expect_app = 0;
        } else if (st->argc < ARGV_MAX - 1) {
            st->argv[st->argc++] = tok;
        }
    }
    st->argv[st->argc] = NULL;
    return st->argc;
}

/* ------------------------------------------------------------------------- */
/* Single command & pipeline execution                                       */
/* ------------------------------------------------------------------------- */

#define SHELL_PIPE_WRITE_NB 5
#define SHELL_PIPE_READ_NB  6

static int shell_alloc_pipe(const int *used, int nused) {
    for (int id = 0; id < 4; id++) {
        int skip = 0;
        for (int k = 0; k < nused; k++) {
            if (used[k] == id) { skip = 1; break; }
        }
        if (skip) continue;
        if (minios_pipe(MINIOS_PIPE_RESET, id, NULL, 0) == 0)
            return id;
    }
    return -1;
}

static void shell_close_pipe_both(int id) {
    if (id >= 0) {
        (void)minios_pipe(MINIOS_PIPE_CLOSE_WRITE, id, NULL, 0);
        (void)minios_pipe(MINIOS_PIPE_CLOSE_READ, id, NULL, 0);
    }
}

static int run_single_external(struct stage *st, int bg) {
    struct resolved_exec rx;
    int r = resolve_external(st, &rx);
    if (r == 0)
        return 1;
    if (r < 0) {
        /* Fallback to kernel diagnostic dispatcher (selftest/metrics/etc.). */
        if (!st->in_file && !st->out_file && !bg && minios_kdiag(st->raw) == 0)
            return 0;
        printf("\x1b[31mBad command or file name\x1b[0m: %s\n", st->argv[0]);
        fflush(stdout);
        return 127;
    }
    if (rx.is_script) {
        struct out_sink sout;
        memset(&sout, 0, sizeof(sout));
        sout.kind = SINK_STDOUT;
        sout.is_tty = 1;
        return run_script(rx.bin_name, 1, &sout);
    }

    int pin = -1, pout = -1;
    int used_p[2] = { -1, -1 };
    int nused_p = 0;
    FILE *fin = NULL, *fout = NULL;
    if (st->in_file) {
        fin = shell_fopen(st->in_file, "rb");
        if (!fin) {
            printf("shell: cannot open %s\n", st->in_file);
            return 1;
        }
        pin = shell_alloc_pipe(used_p, nused_p);
        if (pin < 0) {
            fclose(fin);
            printf("shell: no free kernel pipes\n");
            return 1;
        }
        used_p[nused_p++] = pin;
    }
    if (st->out_file) {
        fout = shell_fopen(st->out_file, st->out_append ? "ab" : "wb");
        if (!fout) {
            if (fin) { fclose(fin); shell_close_pipe_both(pin); }
            printf("shell: cannot write %s\n", st->out_file);
            return 1;
        }
        pout = shell_alloc_pipe(used_p, nused_p);
        if (pout < 0) {
            fclose(fout);
            if (fin) { fclose(fin); shell_close_pipe_both(pin); }
            printf("shell: no free kernel pipes\n");
            return 1;
        }
        used_p[nused_p++] = pout;
    }

    int pid = spawn_resolved(&rx, pin, pout, bg);
    if (pid <= 0) {
        if (fin) { fclose(fin); shell_close_pipe_both(pin); }
        if (fout) { fclose(fout); shell_close_pipe_both(pout); }
        printf("Exec failed: %s\n", rx.bin_name);
        fflush(stdout);
        return 126;
    }

    if (fin && fout) {
        /* Interleave non-blocking writes to pin and reads from pout so
         * simultaneous `< in > out` > 4 KiB never deadlocks. */
        static uint8_t in_buf[512];
        size_t in_off = 0, in_len = 0;
        int in_done = 0, out_done = 0;
        while (!in_done || !out_done) {
            int progress = 0;
            if (!in_done) {
                if (in_off >= in_len) {
                    in_len = fread(in_buf, 1, sizeof(in_buf), fin);
                    in_off = 0;
                    if (in_len == 0) {
                        in_done = 1;
                        (void)minios_pipe(MINIOS_PIPE_CLOSE_WRITE, pin, NULL, 0);
                        progress = 1;
                    }
                }
                if (!in_done && in_off < in_len) {
                    int w = minios_pipe(SHELL_PIPE_WRITE_NB, pin, in_buf + in_off,
                                        (uint32_t)(in_len - in_off));
                    if (w < 0) {
                        in_done = 1;
                        (void)minios_pipe(MINIOS_PIPE_CLOSE_WRITE, pin, NULL, 0);
                        progress = 1;
                    } else if (w > 0) {
                        in_off += (size_t)w;
                        progress = 1;
                    }
                }
            }
            if (!out_done) {
                int n = minios_pipe(SHELL_PIPE_READ_NB, pout, g_io_buf, sizeof(g_io_buf));
                if (n < 0) {
                    out_done = 1;
                    progress = 1;
                } else if (n > 0) {
                    (void)fwrite(g_io_buf, 1, (size_t)n, fout);
                    progress = 1;
                }
            }
            if (!progress)
                minios_sleep_ms(5u);
        }
        fclose(fin);
        fclose(fout);
        (void)minios_pipe(MINIOS_PIPE_CLOSE_READ, pout, NULL, 0);
    } else if (fin) {
        size_t n;
        while ((n = fread(g_io_buf, 1, sizeof(g_io_buf), fin)) > 0) {
            size_t sent = 0;
            while (sent < n) {
                int w = minios_pipe(MINIOS_PIPE_WRITE, pin, g_io_buf + sent,
                                    (uint32_t)(n - sent));
                if (w <= 0)
                    break;
                sent += (size_t)w;
            }
        }
        fclose(fin);
        minios_pipe(MINIOS_PIPE_CLOSE_WRITE, pin, NULL, 0);
    } else if (fout) {
        for (;;) {
            int n = minios_pipe(MINIOS_PIPE_READ, pout, g_io_buf, sizeof(g_io_buf));
            if (n <= 0)
                break;
            (void)fwrite(g_io_buf, 1, (size_t)n, fout);
        }
        fclose(fout);
        minios_pipe(MINIOS_PIPE_CLOSE_READ, pout, NULL, 0);
    }

    if (bg) {
        jobs_add(pid, st->raw);
        return 0;
    }
    int status = minios_wait(pid, 0);
    return status < 0 ? 0 : status;
}

static int run_pipeline(char *seg, int depth, struct out_sink *script_out) {
    int d = (depth < 0) ? 0 : (depth >= PIPE_DEPTH_MAX ? PIPE_DEPTH_MAX - 1 : depth);
    struct stage *stages = g_stages[d];
    char *pipe_a = g_mem_pipe_a[d];
    char *pipe_b = g_mem_pipe_b[d];
    char *s = trim_inplace(seg);
    if (!*s || *s == '#')
        return 0;

    /* Check trailing '&' (outside quotes). */
    int bg = 0;
    {
        int slen = (int)strlen(s);
        int in_q = 0, last_esc = 0;
        for (int i = 0; i < slen; i++) {
            last_esc = 0;
            if (in_q != '\'' && s[i] == '\\' && i + 1 < slen) {
                if (i + 1 == slen - 1) last_esc = 1;
                i++;
                continue;
            }
            if (s[i] == '\'' || s[i] == '"') {
                if (!in_q) in_q = s[i];
                else if (in_q == s[i]) in_q = 0;
            }
        }
        if (!in_q && !last_esc && slen > 0 && s[slen - 1] == '&') {
            bg = 1;
            s[--slen] = 0;
            s = trim_inplace(s);
        }
    }
    if (!*s)
        return 0;

    /* Split by unquoted '|' into stages. */
    char *parts[STAGE_MAX];
    int nstages = 0;
    {
        char *p = s;
        char q = 0;
        parts[nstages++] = p;
        while (*p) {
            if (q != '\'' && *p == '\\' && p[1]) {
                p += 2;
                continue;
            }
            if (*p == '\'' || *p == '"') {
                if (!q) q = *p;
                else if (q == *p) q = 0;
            } else if (!q && *p == '|') {
                *p = 0;
                if (nstages < STAGE_MAX)
                    parts[nstages++] = p + 1;
            }
            p++;
        }
    }

    for (int i = 0; i < nstages; i++) {
        char *pt = trim_inplace(parts[i]);
        int n = parse_stage(pt, &stages[i]);
        if (n <= 0) {
            if (n == 0)
                printf("shell: empty command in pipeline\n");
            return 2;
        }
    }

    /* Fast path: single stage (no '|'). */
    if (nstages == 1) {
        struct stage *st = &stages[0];
        if (is_builtin_cmd(st->argv[0])) {
            struct in_src isrc;
            struct out_sink osink;
            memset(&isrc, 0, sizeof(isrc));
            memset(&osink, 0, sizeof(osink));
            if (script_out && !st->out_file) {
                osink = *script_out;
            } else {
                osink.kind = SINK_STDOUT;
                osink.is_tty = 1;
            }
            if (st->in_file) {
                isrc.fp = shell_fopen(st->in_file, "rb");
                if (!isrc.fp) {
                    printf("shell: cannot open %s\n", st->in_file);
                    return 1;
                }
                isrc.kind = SRC_FILE;
            }
            if (st->out_file) {
                osink.fp = shell_fopen(st->out_file, st->out_append ? "ab" : "wb");
                if (!osink.fp) {
                    if (isrc.fp) fclose(isrc.fp);
                    printf("shell: cannot write %s\n", st->out_file);
                    return 1;
                }
                osink.kind = SINK_FILE;
                osink.is_tty = 0;
            }
            int rc = run_builtin(st, &isrc, &osink, depth);
            sink_flush(&osink);
            if (isrc.fp) fclose(isrc.fp);
            if (osink.kind == SINK_FILE && osink.fp) fclose(osink.fp);
            return rc;
        }
        return run_single_external(st, bg);
    }

    /* Multi-stage pipeline: handle all combinations of built-ins & externals!
     * Case A: all stages are built-ins -> zero-deadlock in-memory staging! */
    int all_builtin = 1;
    for (int i = 0; i < nstages; i++) {
        if (!is_builtin_cmd(stages[i].argv[0])) {
            all_builtin = 0;
            break;
        }
    }
    if (all_builtin) {
        char *cur_in = NULL;
        int cur_in_len = 0;
        int rc = 0;
        for (int i = 0; i < nstages; i++) {
            struct stage *st = &stages[i];
            struct in_src isrc;
            struct out_sink osink;
            memset(&isrc, 0, sizeof(isrc));
            memset(&osink, 0, sizeof(osink));

            if (i == 0 && st->in_file) {
                isrc.fp = shell_fopen(st->in_file, "rb");
                if (!isrc.fp) {
                    printf("shell: cannot open %s\n", st->in_file);
                    return 1;
                }
                isrc.kind = SRC_FILE;
            } else if (cur_in) {
                isrc.kind = SRC_MEM;
                isrc.mem = cur_in;
                isrc.mem_len = cur_in_len;
            }

            if (i < nstages - 1) {
                osink.kind = SINK_MEM;
                osink.mem = (i & 1) ? pipe_b : pipe_a;
                osink.mem_cap = MEM_PIPE_CAP;
                osink.is_tty = 0;
            } else if (st->out_file) {
                osink.fp = shell_fopen(st->out_file, st->out_append ? "ab" : "wb");
                if (!osink.fp) {
                    if (isrc.fp) fclose(isrc.fp);
                    printf("shell: cannot write %s\n", st->out_file);
                    return 1;
                }
                osink.kind = SINK_FILE;
                osink.is_tty = 0;
            } else if (script_out) {
                osink = *script_out;
            } else {
                osink.kind = SINK_STDOUT;
                osink.is_tty = 1;
            }

            rc = run_builtin(st, &isrc, &osink, depth);
            sink_flush(&osink);
            if (isrc.fp) fclose(isrc.fp);
            if (osink.kind == SINK_FILE && osink.fp) fclose(osink.fp);
            if (i < nstages - 1) {
                cur_in = osink.mem;
                cur_in_len = osink.mem_len;
            }
        }
        return rc;
    }

    /* Case B: 2-stage mixed built-in <-> external (e.g. `echo ... | py` or
     * `cliinfo | grep ABI`) or N-stage external pipeline (`A.MEX | B.MEX`)! */
    if (nstages == 2 && is_builtin_cmd(stages[0].argv[0]) &&
        !is_builtin_cmd(stages[1].argv[0])) {
        struct resolved_exec rx;
        if (resolve_external(&stages[1], &rx) <= 0 || rx.is_script) {
            printf("pipeline: cannot resolve %s\n", stages[1].argv[0]);
            return 127;
        }
        int used_p[2] = { -1, -1 };
        int nused_p = 0;
        int pin = shell_alloc_pipe(used_p, nused_p);
        if (pin < 0) {
            printf("pipeline: no free kernel pipes\n");
            return 1;
        }
        used_p[nused_p++] = pin;
        int pout = -1;
        FILE *fout = NULL;
        if (stages[1].out_file) {
            fout = shell_fopen(stages[1].out_file, stages[1].out_append ? "ab" : "wb");
            if (!fout) {
                shell_close_pipe_both(pin);
                printf("shell: cannot write %s\n", stages[1].out_file);
                return 1;
            }
            pout = shell_alloc_pipe(used_p, nused_p);
            if (pout < 0) {
                fclose(fout);
                shell_close_pipe_both(pin);
                printf("pipeline: no free kernel pipes\n");
                return 1;
            }
            used_p[nused_p++] = pout;
        }
        /* Spawn consumer FIRST so producer built-in never blocks on a full pipe. */
        int pid = spawn_resolved(&rx, pin, pout, 0);
        if (pid <= 0) {
            shell_close_pipe_both(pin);
            if (fout) { fclose(fout); shell_close_pipe_both(pout); }
            printf("pipeline: spawn failed for %s\n", rx.bin_name);
            return 126;
        }
        struct in_src isrc;
        struct out_sink osink;
        memset(&isrc, 0, sizeof(isrc));
        memset(&osink, 0, sizeof(osink));
        if (stages[0].in_file) {
            isrc.fp = shell_fopen(stages[0].in_file, "rb");
            if (isrc.fp) isrc.kind = SRC_FILE;
        }
        osink.kind = SINK_KPIPE;
        osink.pipe_id = pin;
        osink.is_tty = 0;
        (void)run_builtin(&stages[0], &isrc, &osink, depth);
        if (isrc.fp) fclose(isrc.fp);
        minios_pipe(MINIOS_PIPE_CLOSE_WRITE, pin, NULL, 0);

        if (fout) {
            for (;;) {
                int n = minios_pipe(MINIOS_PIPE_READ, pout, g_io_buf, sizeof(g_io_buf));
                if (n <= 0)
                    break;
                (void)fwrite(g_io_buf, 1, (size_t)n, fout);
            }
            fclose(fout);
            minios_pipe(MINIOS_PIPE_CLOSE_READ, pout, NULL, 0);
        }
        int st_code = minios_wait(pid, 0);
        return st_code < 0 ? 0 : st_code;
    }

    if (nstages == 2 && !is_builtin_cmd(stages[0].argv[0]) &&
        is_builtin_cmd(stages[1].argv[0])) {
        struct resolved_exec rx;
        if (resolve_external(&stages[0], &rx) <= 0 || rx.is_script) {
            printf("pipeline: cannot resolve %s\n", stages[0].argv[0]);
            return 127;
        }
        int pout = shell_alloc_pipe(NULL, 0);
        if (pout < 0) {
            printf("pipeline: no free kernel pipes\n");
            return 1;
        }
        int pid = spawn_resolved(&rx, -1, pout, 0);
        if (pid <= 0) {
            shell_close_pipe_both(pout);
            printf("pipeline: spawn failed for %s\n", rx.bin_name);
            return 126;
        }
        struct in_src isrc;
        struct out_sink osink;
        memset(&isrc, 0, sizeof(isrc));
        memset(&osink, 0, sizeof(osink));
        isrc.kind = SRC_KPIPE;
        isrc.pipe_id = pout;
        if (stages[1].out_file) {
            osink.fp = shell_fopen(stages[1].out_file, stages[1].out_append ? "ab" : "wb");
            if (!osink.fp) {
                minios_pipe(MINIOS_PIPE_CLOSE_READ, pout, NULL, 0);
                (void)minios_wait(pid, 0);
                printf("shell: cannot write %s\n", stages[1].out_file);
                return 1;
            }
            osink.kind = SINK_FILE;
            osink.is_tty = 0;
        } else if (script_out) {
            osink = *script_out;
        } else {
            osink.kind = SINK_STDOUT;
            osink.is_tty = 1;
        }
        int rc = run_builtin(&stages[1], &isrc, &osink, depth);
        sink_flush(&osink);
        if (osink.kind == SINK_FILE && osink.fp)
            fclose(osink.fp);
        minios_pipe(MINIOS_PIPE_CLOSE_READ, pout, NULL, 0);
        (void)minios_wait(pid, 0);
        return rc;
    }

    /* General N-stage external pipeline (up to 3 kernel pipes / 4 stages). */
    struct resolved_exec rxs[STAGE_MAX];
    for (int i = 0; i < nstages; i++) {
        if (is_builtin_cmd(stages[i].argv[0]) ||
            resolve_external(&stages[i], &rxs[i]) <= 0 || rxs[i].is_script) {
            printf("pipeline: unsupported stage %s\n", stages[i].argv[0]);
            return 127;
        }
    }
    int npipes = nstages - 1;
    int pipe_ids[4] = { -1, -1, -1, -1 };
    int nalloc = 0;
    for (int i = 0; i < npipes; i++) {
        int id = shell_alloc_pipe(pipe_ids, nalloc);
        if (id < 0) {
            for (int k = 0; k < nalloc; k++) shell_close_pipe_both(pipe_ids[k]);
            printf("pipeline: no free kernel pipes\n");
            return 1;
        }
        pipe_ids[nalloc++] = id;
    }

    int out_pipe = -1;
    FILE *fout = NULL;
    if (stages[nstages - 1].out_file && nalloc < 4) {
        fout = shell_fopen(stages[nstages - 1].out_file,
                           stages[nstages - 1].out_append ? "ab" : "wb");
        if (!fout) {
            for (int k = 0; k < nalloc; k++) shell_close_pipe_both(pipe_ids[k]);
            printf("shell: cannot write %s\n", stages[nstages - 1].out_file);
            return 1;
        }
        out_pipe = shell_alloc_pipe(pipe_ids, nalloc);
        if (out_pipe < 0) {
            fclose(fout);
            for (int k = 0; k < nalloc; k++) shell_close_pipe_both(pipe_ids[k]);
            printf("pipeline: no free kernel pipes\n");
            return 1;
        }
        pipe_ids[nalloc++] = out_pipe;
    }

    int pids[STAGE_MAX];
    for (int i = 0; i < nstages; i++) {
        int pin = (i > 0) ? pipe_ids[i - 1] : -1;
        int pout = (i < nstages - 1) ? pipe_ids[i] : out_pipe;
        pids[i] = spawn_resolved(&rxs[i], pin, pout, 0);
        if (pids[i] <= 0) {
            printf("pipeline: spawn failed for %s\n", rxs[i].bin_name);
            for (int k = 0; k < i; k++)
                if (pids[k] > 0)
                    (void)minios_kill(pids[k]);
            for (int k = 0; k < nalloc; k++)
                shell_close_pipe_both(pipe_ids[k]);
            if (fout) fclose(fout);
            return 126;
        }
    }

    if (fout) {
        for (;;) {
            int n = minios_pipe(MINIOS_PIPE_READ, out_pipe, g_io_buf, sizeof(g_io_buf));
            if (n <= 0)
                break;
            (void)fwrite(g_io_buf, 1, (size_t)n, fout);
        }
        fclose(fout);
        minios_pipe(MINIOS_PIPE_CLOSE_READ, out_pipe, NULL, 0);
    }

    int last_rc = 0;
    for (int i = 0; i < nstages; i++) {
        int st_code = minios_wait(pids[i], 0);
        if (i == nstages - 1)
            last_rc = st_code < 0 ? 0 : st_code;
    }
    return last_rc;
}

static int run_line_sink(const char *raw_line, int depth, struct out_sink *out) {
    if (depth > 8) {
        printf("shell: script recursion limit exceeded\n");
        return 1;
    }
    char work[LINE_MAX];
    strncpy(work, raw_line, sizeof(work) - 1);
    work[sizeof(work) - 1] = 0;

    /* Split by unquoted ';' into sequential commands and expand $? per segment
     * so later segments observe the status of earlier commands. */
    char *p = work;
    while (*p && !g_should_exit) {
        char *start = p;
        char q = 0;
        while (*p) {
            if (q != '\'' && *p == '\\' && p[1]) {
                p += 2;
                continue;
            }
            if (*p == '\'' || *p == '"') {
                if (!q) q = *p;
                else if (q == *p) q = 0;
            } else if (!q && *p == ';') {
                *p++ = 0;
                break;
            }
            p++;
        }
        char expanded[LINE_MAX];
        expand_vars(start, expanded, (int)sizeof(expanded));
        g_last_status = run_pipeline(expanded, depth, out);
    }
    return g_last_status;
}

static int run_line(const char *raw_line, int depth) {
    return run_line_sink(raw_line, depth, NULL);
}

static int run_script(const char *path, int depth, struct out_sink *out) {
    if (depth >= PIPE_DEPTH_MAX - 1) {
        sink_printf(out, "sh: script nesting too deep\n");
        return 1;
    }
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        sink_printf(out, "sh: cannot open %s\n", path);
        return 1;
    }
    struct in_src fsrc;
    memset(&fsrc, 0, sizeof(fsrc));
    fsrc.kind = SRC_FILE;
    fsrc.fp = fp;
    char line[LINE_MAX];
    int rc = 0;
    while (!g_should_exit && src_readline(&fsrc, line, (int)sizeof(line)) >= 0) {
        char *t = trim_inplace(line);
        if (!*t || *t == '#')
            continue;
        rc = run_line_sink(t, depth, out);
    }
    fclose(fp);
    return rc;
}

/* ------------------------------------------------------------------------- */
/* Entry point                                                               */
/* ------------------------------------------------------------------------- */

int main(int argc, char **argv) {
    int is_login = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--login") == 0) {
            is_login = 1;
        } else if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) {
            return run_line(argv[i + 1], 0);
        } else if (argv[i][0] != '-') {
            struct out_sink sout;
            memset(&sout, 0, sizeof(sout));
            sout.kind = SINK_STDOUT;
            sout.is_tty = 1;
            return run_script(argv[i], 0, &sout);
        }
    }

    if (is_login) {
        struct minios_stat st;
        if (minios_stat("AUTOEXEC.SH", &st) == 0) {
            struct out_sink sout;
            memset(&sout, 0, sizeof(sout));
            sout.kind = SINK_STDOUT;
            sout.is_tty = 1;
            (void)run_script("AUTOEXEC.SH", 0, &sout);
        }
    }

    char line[LINE_MAX];
    while (!g_should_exit) {
        jobs_reap(0);
        int n = read_interactive_line(line, (int)sizeof(line));
        if (n < 0)
            break;
        char *t = trim_inplace(line);
        if (!*t)
            continue;
        hist_push(t);
        (void)run_line(t, 0);
    }
    return g_exit_code;
}
