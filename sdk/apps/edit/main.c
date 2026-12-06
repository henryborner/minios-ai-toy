/* MiniOS 2.0 Native Text Editor (EDIT.MEX)
 * 100% original MIT code. Built with MiniOS SDK v1 (--slim -O1 --mex).
 *
 * Replaces c/pylib/ed.py with an instant-launch native Ring-3 editor:
 *   - Arrows / Home / End / Backspace / Delete / Enter / Tab (4 spaces)
 *   - Ctrl-S: save to RAMFS
 *   - Ctrl-W: save + sync to SaveFS floppy
 *   - Ctrl-Q: save (if modified) and quit
 *   - Ctrl-C: quit without saving
 *   - Ctrl-R: save and run (.PY / .SH / .C)
 */
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <minios.h>

#define MAX_LINES 512
#define LINE_CAP  160

static char g_lines[MAX_LINES][LINE_CAP];
static int g_nlines;
static int g_row;
static int g_col;
static int g_top;
static int g_mod;
static char g_name[256];
static char g_msg[96];

static int ci_ext(const char *s, const char *ext) {
    size_t sl = strlen(s), el = strlen(ext);
    if (sl < el) return 0;
    for (size_t i = 0; i < el; i++) {
        if (tolower((unsigned char)s[sl - el + i]) !=
            tolower((unsigned char)ext[i]))
            return 0;
    }
    return 1;
}

static int load_file(const char *path) {
    g_nlines = 0;
    int truncated = 0;
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        g_lines[0][0] = 0;
        g_nlines = 1;
        return 0;
    }
    char buf[512];
    int cur = 0;
    int col = 0;
    g_lines[0][0] = 0;
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) {
        for (size_t i = 0; i < n; i++) {
            char ch = buf[i];
            if (ch == '\r')
                continue;
            if (ch == '\n') {
                g_lines[cur][col] = 0;
                if (cur + 1 >= MAX_LINES) {
                    truncated = 1;
                    break;
                }
                cur++;
                col = 0;
                g_lines[cur][0] = 0;
            } else if (ch == '\t') {
                for (int s = 0; s < 4 && col < LINE_CAP - 1; s++)
                    g_lines[cur][col++] = ' ';
                g_lines[cur][col] = 0;
            } else if ((unsigned char)ch >= 32 && (unsigned char)ch < 127) {
                if (col < LINE_CAP - 1) {
                    g_lines[cur][col++] = ch;
                    g_lines[cur][col] = 0;
                }
            }
        }
        if (truncated)
            break;
    }
    fclose(fp);
    g_nlines = cur + 1;
    /* Drop trailing empty line caused by final newline if file had content. */
    if (g_nlines > 1 && g_lines[g_nlines - 1][0] == 0)
        g_nlines--;
    if (g_nlines < 1) {
        g_nlines = 1;
        g_lines[0][0] = 0;
    }
    return truncated;
}

static int save_file(const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp)
        return 0;
    int ok = 1;
    for (int i = 0; i < g_nlines; i++) {
        size_t len = strlen(g_lines[i]);
        if (len > 0 && fwrite(g_lines[i], 1, len, fp) != len) {
            ok = 0;
            break;
        }
        if (fwrite("\n", 1, 1, fp) != 1) {
            ok = 0;
            break;
        }
    }
    if (fclose(fp) != 0)
        ok = 0;
    if (!ok)
        return 0;
    g_mod = 0;
    return 1;
}

static void render(void) {
    int cols = 76, rows = 24;
    if (minios_console_size(&cols, &rows) != 0 || cols < 20 || rows < 6) {
        cols = 76;
        rows = 24;
    }
    int avail = rows - 4;
    if (avail < 3)
        avail = 3;
    if (g_row < g_top)
        g_top = g_row;
    if (g_row >= g_top + avail)
        g_top = g_row - avail + 1;

    int text_w = cols - 6;
    if (text_w < 10)
        text_w = 10;
    int hscroll = 0;
    if (g_col >= text_w)
        hscroll = g_col - text_w + 1;

    printf("\x1b[2J\x1b[H");
    printf("\x1b[36mEDIT %s%s  Ln %d/%d Col %d\x1b[0m\n",
           g_name, g_mod ? " [*]" : "", g_row + 1, g_nlines, g_col + 1);
    printf("\x1b[90m");
    for (int i = 0; i < cols - 1 && i < 110; i++)
        putchar('-');
    printf("\x1b[0m\n");

    int end = g_top + avail;
    if (end > g_nlines)
        end = g_nlines;
    for (int i = g_top; i < end; i++) {
        const char *ln = g_lines[i];
        int len = (int)strlen(ln);
        int off = (i == g_row) ? hscroll : 0;
        const char *vis = (off < len) ? (ln + off) : "";
        int vlen = (int)strlen(vis);
        if (vlen > text_w)
            vlen = text_w;
        if (i == g_row)
            printf("\x1b[1m>%3d ", i + 1);
        else
            printf(" %3d ", i + 1);
        if (vlen > 0)
            (void)fwrite(vis, 1, (size_t)vlen, stdout);
        if (i == g_row)
            printf("\x1b[0m");
        printf("\n");
    }
    for (int i = end; i < g_top + avail; i++)
        printf("\x1b[90m ~\x1b[0m\n");

    printf("\x1b[90m");
    for (int i = 0; i < cols - 1 && i < 110; i++)
        putchar('-');
    printf("\x1b[0m\n");
    int mlen = (int)strlen(g_msg);
    if (mlen > cols - 1)
        mlen = cols - 1;
    (void)fwrite(g_msg, 1, (size_t)mlen, stdout);

    /* Position terminal cursor on the edited character. */
    int cy = 3 + (g_row - g_top);
    int cx = 6 + (g_col - hscroll);
    printf("\x1b[%d;%dH", cy, cx);
    fflush(stdout);
}

static void insert_char(char ch) {
    char *ln = g_lines[g_row];
    int len = (int)strlen(ln);
    if (len >= LINE_CAP - 1)
        return;
    memmove(ln + g_col + 1, ln + g_col, (size_t)(len - g_col + 1));
    ln[g_col++] = ch;
    g_mod = 1;
}

static void handle_enter(void) {
    if (g_nlines >= MAX_LINES)
        return;
    for (int i = g_nlines; i > g_row + 1; i--)
        memcpy(g_lines[i], g_lines[i - 1], LINE_CAP);
    g_nlines++;
    strcpy(g_lines[g_row + 1], g_lines[g_row] + g_col);
    g_lines[g_row][g_col] = 0;
    g_row++;
    g_col = 0;
    g_mod = 1;
}

static void handle_backspace(void) {
    if (g_col > 0) {
        char *ln = g_lines[g_row];
        int len = (int)strlen(ln);
        memmove(ln + g_col - 1, ln + g_col, (size_t)(len - g_col + 1));
        g_col--;
        g_mod = 1;
    } else if (g_row > 0) {
        int prev_len = (int)strlen(g_lines[g_row - 1]);
        int cur_len = (int)strlen(g_lines[g_row]);
        if (prev_len + cur_len < LINE_CAP) {
            strcat(g_lines[g_row - 1], g_lines[g_row]);
            for (int i = g_row; i < g_nlines - 1; i++)
                memcpy(g_lines[i], g_lines[i + 1], LINE_CAP);
            g_nlines--;
            g_row--;
            g_col = prev_len;
            g_mod = 1;
        }
    }
}

static void handle_delete(void) {
    char *ln = g_lines[g_row];
    int len = (int)strlen(ln);
    if (g_col < len) {
        memmove(ln + g_col, ln + g_col + 1, (size_t)(len - g_col));
        g_mod = 1;
    } else if (g_row + 1 < g_nlines) {
        int next_len = (int)strlen(g_lines[g_row + 1]);
        if (len + next_len < LINE_CAP) {
            strcat(ln, g_lines[g_row + 1]);
            for (int i = g_row + 1; i < g_nlines - 1; i++)
                memcpy(g_lines[i], g_lines[i + 1], LINE_CAP);
            g_nlines--;
            g_mod = 1;
        }
    }
}

static void run_current_file(void) {
    struct minios_spawn_req req;
    memset(&req, 0, sizeof(req));
    req.console_id = -1;
    req.pipe_in = -1;
    req.pipe_out = -1;
    const char *av[4];
    if (ci_ext(g_name, ".PY")) {
        req.name = "MPY.BIN";
        av[0] = "py";
        av[1] = g_name;
        req.argv = av;
        req.argc = 2;
    } else if (ci_ext(g_name, ".SH")) {
        req.name = "SHELL.MEX";
        av[0] = "sh";
        av[1] = g_name;
        req.argv = av;
        req.argc = 2;
    } else if (ci_ext(g_name, ".C")) {
        struct minios_stat st;
        req.name = (minios_stat("CC.BIN", &st) == 0) ? "CC.BIN" : "CC.MEX";
        av[0] = "cc";
        av[1] = "-O1";
        av[2] = "--slim";
        av[3] = g_name;
        req.argv = av;
        req.argc = 4;
    } else {
        printf("Cannot auto-run %s\n", g_name);
        return;
    }
    int pid = minios_spawn_ex(&req);
    if (pid > 0)
        (void)minios_wait(pid, 0);
}

int main(int argc, char **argv) {
    const char *path = (argc >= 2 && argv[1][0]) ? argv[1] : "NOTES.TXT";
    snprintf(g_name, sizeof(g_name), "%s", path);

    int truncated = load_file(g_name);
    strcpy(g_msg, "Ctrl-S save | Ctrl-W sync | Ctrl-R save+run | Ctrl-Q save+quit | Ctrl-C quit");
    if (truncated)
        snprintf(g_msg, sizeof(g_msg), "Loaded (truncated at 512 lines)");
    render();

    for (;;) {
        int c = getchar();
        if (c < 0)
            break;
        if (c == 3) { /* Ctrl-C: quit without saving */
            printf("\x1b[2J\x1b[H");
            printf("closed %s%s\n", g_name, g_mod ? " (discarded changes)" : "");
            fflush(stdout);
            return 0;
        }
        if (c == 17) { /* Ctrl-Q: save if modified + quit */
            if (g_mod && !save_file(g_name)) {
                snprintf(g_msg, sizeof(g_msg), "save FAILED: %s", g_name);
                render();
                continue;
            }
            printf("\x1b[2J\x1b[H");
            printf("left %s\n", g_name);
            fflush(stdout);
            return 0;
        }
        if (c == 19) { /* Ctrl-S: save */
            if (save_file(g_name))
                snprintf(g_msg, sizeof(g_msg), "saved %s (%d lines)", g_name, g_nlines);
            else
                snprintf(g_msg, sizeof(g_msg), "save FAILED: %s", g_name);
            render();
            continue;
        }
        if (c == 23) { /* Ctrl-W: save + sync */
            if (!save_file(g_name)) {
                snprintf(g_msg, sizeof(g_msg), "save FAILED: %s", g_name);
            } else if (minios_sync() == 0) {
                snprintf(g_msg, sizeof(g_msg), "saved + synced %s", g_name);
            } else {
                snprintf(g_msg, sizeof(g_msg), "saved %s; sync FAILED", g_name);
            }
            render();
            continue;
        }
        if (c == 18) { /* Ctrl-R: save + run */
            if (!save_file(g_name)) {
                snprintf(g_msg, sizeof(g_msg), "save FAILED: %s", g_name);
                render();
                continue;
            }
            printf("\x1b[2J\x1b[H");
            printf("running %s...\n", g_name);
            fflush(stdout);
            run_current_file();
            return 0;
        }
        if (c == 1) { /* Ctrl-A: Home */
            g_col = 0;
            render();
            continue;
        }
        if (c == 5) { /* Ctrl-E: End */
            g_col = (int)strlen(g_lines[g_row]);
            render();
            continue;
        }
        if (c == '\r' || c == '\n') {
            handle_enter();
            render();
            continue;
        }
        if (c == 8 || c == 127) {
            handle_backspace();
            render();
            continue;
        }
        if (c == '\t') {
            for (int s = 0; s < 4; s++)
                insert_char(' ');
            render();
            continue;
        }
        if (c == 27) {
            int c1 = getchar();
            if (c1 == '[') {
                int c2 = getchar();
                if (c2 == 'A') {
                    if (g_row > 0) {
                        g_row--;
                        int l = (int)strlen(g_lines[g_row]);
                        if (g_col > l) g_col = l;
                    }
                } else if (c2 == 'B') {
                    if (g_row + 1 < g_nlines) {
                        g_row++;
                        int l = (int)strlen(g_lines[g_row]);
                        if (g_col > l) g_col = l;
                    }
                } else if (c2 == 'D') {
                    if (g_col > 0) g_col--;
                    else if (g_row > 0) { g_row--; g_col = (int)strlen(g_lines[g_row]); }
                } else if (c2 == 'C') {
                    int l = (int)strlen(g_lines[g_row]);
                    if (g_col < l) g_col++;
                    else if (g_row + 1 < g_nlines) { g_row++; g_col = 0; }
                } else if (c2 == 'H') {
                    g_col = 0;
                } else if (c2 == 'F') {
                    g_col = (int)strlen(g_lines[g_row]);
                } else if (c2 == '3') {
                    if (getchar() == '~')
                        handle_delete();
                }
            }
            render();
            continue;
        }
        if (c >= 32 && c < 127) {
            insert_char((char)c);
            render();
        }
    }
    return 0;
}
