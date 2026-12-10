/* MiniOS 2.0 Notepad & Lightweight Code Editor (sdk/apps/notepad/main.c)
 *
 * Flagship Ring-3 GUI editor built on theme-aware <ui_kit.h>:
 *   - Top Menu Bar (File | Edit | View) with separators & shortcut hints
 *   - Toolbar: New, Open, Save, Run (.C -> CC.MEX, .PY -> MPY.BIN, .SH -> SHELL.MEX),
 *     Line-number toggle, and live filename + modified (*) badge
 *   - Toggleable line-number gutter, subtle active-line highlight, click-to-place
 *     cursor, and synchronized vertical + horizontal scrollbars
 *   - Full multi-line editing: Enter, Backspace, Delete, Tab (4 spaces),
 *     Arrows, Home, End, PgUp, PgDn, Ctrl+N/O/S/W/R/D/K/Q
 *   - Modal Open / Save As prompts (ui_modal_prompt) and unsaved-changes
 *     confirm dialog (ui_modal_confirm)
 *
 * 100% original MIT code. Integer-only, MiniCC --slim -O1 --gui safe.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <minios.h>
#include <ui_kit.h>
#include <ui_app.h>

#define MAX_LINES  384
#define LINE_CAP   160
#define LINE_H     14
#define MENU_H     22
#define TOOLBAR_H  28
#define STATUS_H   22
#define SB_SIZE    16
#define GUTTER_W   38

/* Modal states */
#define MODAL_NONE        0
#define MODAL_OPEN        1
#define MODAL_SAVE_AS     2
#define MODAL_CONFIRM     3
#define MODAL_FIND        4
#define MODAL_REPL_FIND   5
#define MODAL_REPL_WITH   6
#define MODAL_GOTO        7

/* Pending action after unsaved-changes confirm */
#define PEND_NONE   0
#define PEND_NEW    1
#define PEND_OPEN   2
#define PEND_EXIT   3

static char g_lines[MAX_LINES][LINE_CAP];
static int g_nlines = 1;
static int g_row = 0;
static int g_col = 0;
static int g_sel_on = 0;
static int g_sel_r = 0;
static int g_sel_c = 0;
static int g_drag_sel = 0;
static uint32_t g_ed_click_ms = 0;
static int g_ed_clicks = 0;
static int g_ed_click_r = -1;
static int g_ed_click_c = -1;
static int g_top = 0;
static int g_left = 0;
static int g_mod = 0;
static int g_show_ln = 1;
static int g_hi_line = 1;
static int g_modal = MODAL_NONE;
static int g_pending = PEND_NONE;
static char g_name[256] = "NOTES.TXT";
static char g_prompt_buf[256] = "";
static UiFileDlg g_fdlg;
static char g_find_buf[64] = "";
static char g_repl_buf[64] = "";
static int g_auto_indent = 1;
static int g_syntax = 1;
static char g_status[256] = "Ready";
static int g_truncated = 0;
static minios_win_t g_main_win;
static minios_win_t g_props_win;
static UiCtx g_props_ui;
static int g_props_dirty;
static minios_win_t g_find_win;
static UiCtx g_find_ui;
static int g_find_replace;
static int g_find_dirty;
static int g_editor_dirty;
static minios_win_t g_confirm_win;
static UiCtx g_confirm_ui;
static int g_confirm_dirty;
static UiCtx *g_main_ui;

#define UNDO_MAX 16
#define UNDO_MEM_CAP (256 * 1024)
struct undo_snap { char *data; int bytes; int row; int col; };
static struct undo_snap g_undo[UNDO_MAX];
static int g_undo_cnt = 0;
static int g_undo_bytes = 0;
static struct undo_snap g_redo[UNDO_MAX];
static int g_redo_cnt = 0;
static int g_redo_bytes = 0;
static int g_undo_typing = 0;
static int g_pasting = 0;

static void ed_undo_clear(void);
static void open_find_window(int replace);
static void open_confirm_window(int action);

static const char *const k_menus[3] = { "File", "Edit", "View" };
static const char *const k_menu_file[9] = {
    "New\tCtrl+N",
    "Open...\tCtrl+O",
    "Save\tCtrl+S",
    "Save As...",
    "Save + Sync\tCtrl+W",
    "---",
    "Run / Build\tCtrl+R",
    "---",
    "Exit\tCtrl+Q"
};
static const char *const k_menu_edit[18] = {
    "Undo\tCtrl+Z",
    "Redo\tCtrl+Y",
    "Copy Line\tCtrl+C",
    "Cut Line\tCtrl+X",
    "Paste\tCtrl+V",
    "Select All\tCtrl+A",
    "---",
    "Delete Line\tCtrl+D",
    "Duplicate Line\tCtrl+K",
    "Insert Tab\tTab",
    "---",
    "Go to Top",
    "Go to Bottom",
    "---",
    "Find...\tCtrl+F",
    "Find Next\tF3",
    "Replace...\tCtrl+H",
    "Go to Line...\tCtrl+L"
};
static const char *const k_ctx_edit[7] = {
    "Copy Line\tCtrl+C",
    "Cut Line\tCtrl+X",
    "Paste\tCtrl+V",
    "Select All\tCtrl+A",
    "---",
    "Delete Line\tCtrl+D",
    "Save\tCtrl+S"
};
static int g_ctx_x = 0, g_ctx_y = 0;

static const char *const k_c_kw[] = {
    "if", "else", "for", "while", "do", "switch", "case", "default",
    "break", "continue", "return", "void", "int", "char", "short", "long",
    "unsigned", "signed", "const", "static", "struct", "enum", "typedef",
    "sizeof", "NULL", 0
};
static const char *const k_py_kw[] = {
    "def", "class", "if", "elif", "else", "for", "while", "in", "return",
    "import", "from", "as", "try", "except", "finally", "with", "pass",
    "break", "continue", "and", "or", "not", "True", "False", "None",
    "print", "range", "len", 0
};

static int syn_kw(const char *s, int n, const char *const *tbl) {
    for (int t = 0; tbl[t]; t++) {
        const char *k = tbl[t];
        int j = 0;
        while (j < n && k[j] && k[j] == s[j]) j++;
        if (j == n && k[j] == '\0') return 1;
    }
    return 0;
}

static int draw_syntax_line(int x, int y, const char *ln, int llen,
                            int left, int vis_cols, int lang, int cur_theme,
                            int in_blk) {
    uint32_t c_com, c_str, c_num, c_kw, c_pre;
    int light = (cur_theme != 1);
    if (light) {
        c_com = minios_rgb32(80, 120, 80);
        c_str = minios_rgb32(163, 21, 21);
        c_num = minios_rgb32(9, 134, 88);
        c_kw  = minios_rgb32(175, 0, 175);
        c_pre = minios_rgb32(122, 62, 0);
    } else {
        c_com = minios_rgb32(106, 153, 120);
        c_str = minios_rgb32(206, 145, 120);
        c_num = minios_rgb32(181, 206, 168);
        c_kw  = minios_rgb32(197, 134, 192);
        c_pre = minios_rgb32(220, 200, 130);
    }
    int first = 0;
    while (first < llen && (ln[first] == ' ' || ln[first] == '\t')) first++;
    int vend = left + vis_cols;
    if (vend > llen) vend = llen;

    int i = 0;
    while (i < llen) {
        int s = i, e = i + 1;
        uint32_t col = ui_pri();
        char ch = ln[i];

        if (lang == 1 && in_blk) {
            int p = -1;
            for (int q = i; q + 1 < llen; q++) {
                if (ln[q] == '*' && ln[q + 1] == '/') { p = q; break; }
            }
            if (p >= 0) { e = p + 2; in_blk = 0; }
            else { e = llen; }
            col = c_com;
        } else if (ch == ' ' || ch == '\t') { i++; continue; }

        else if (lang == 1 && ch == '#' && i == first) {
            e = llen;
            col = c_pre;
        } else if (lang == 2 && ch == '#') {
            e = llen;
            col = c_com;
        } else if (lang == 1 && ch == '/' && i + 1 < llen && ln[i + 1] == '*') {
            int q = i + 2;
            int found = 0;
            while (q + 1 < llen) {
                if (ln[q] == '*' && ln[q + 1] == '/') { q += 2; found = 1; break; }
                q++;
            }
            e = found ? q : llen;
            col = c_com;
            if (!found) in_blk = 1;
        } else if (lang == 1 && ch == '/' && i + 1 < llen && ln[i + 1] == '/') {
            e = llen;
            col = c_com;
        } else if (ch == '"' || ch == '\'') {
            e = i + 1;
            while (e < llen) {
                if (ln[e] == '\\' && e + 1 < llen) { e += 2; continue; }
                if (ln[e] == ch) { e++; break; }
                e++;
            }
            col = c_str;
        } else if (ch >= '0' && ch <= '9') {
            e = i;
            if (ln[e] == '0' && e + 1 < llen &&
                (ln[e + 1] == 'x' || ln[e + 1] == 'X')) {
                e += 2;
                while (e < llen &&
                       ((ln[e] >= '0' && ln[e] <= '9') ||
                        (ln[e] >= 'a' && ln[e] <= 'f') ||
                        (ln[e] >= 'A' && ln[e] <= 'F'))) e++;
            } else {
                while (e < llen && ln[e] >= '0' && ln[e] <= '9') e++;
                if (e < llen && ln[e] == '.') {
                    e++;
                    while (e < llen && ln[e] >= '0' && ln[e] <= '9') e++;
                }
            }
            col = c_num;
        } else if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_') {
            e = i;
            while (e < llen) {
                char c2 = ln[e];
                if ((c2 >= 'a' && c2 <= 'z') || (c2 >= 'A' && c2 <= 'Z') ||
                    (c2 >= '0' && c2 <= '9') || c2 == '_') e++;
                else break;
            }
            if (lang == 1 && syn_kw(ln + i, e - i, k_c_kw)) col = c_kw;
            else if (lang == 2 && syn_kw(ln + i, e - i, k_py_kw)) col = c_kw;
        }

        if (e <= s) e = s + 1;
        int vs = (s < left) ? left : s;
        int ve = (e < vend) ? e : vend;
        if (ve > vs) {
            int n = ve - vs;
            if (n > LINE_CAP - 1) n = LINE_CAP - 1;
            char tmp[LINE_CAP];
            memcpy(tmp, ln + vs, (size_t)n);
            tmp[n] = '\0';
            minios_canvas_text(x + (vs - left) * UI_CHAR_W, y, tmp, col);
        }
        i = e;
    }
    return in_blk;
}

static int syn_c_block_before(int target_row) {
    int in_blk = 0;
    for (int r = 0; r < target_row && r < g_nlines; r++) {
        const char *ln = g_lines[r];
        int llen = (int)strlen(ln);
        int i = 0;
        while (i < llen) {
            char ch = ln[i];
            if (in_blk) {
                if (ch == '*' && i + 1 < llen && ln[i + 1] == '/') {
                    in_blk = 0;
                    i += 2;
                } else {
                    i++;
                }
            } else if (ch == '/' && i + 1 < llen && ln[i + 1] == '/') {
                break;
            } else if (ch == '/' && i + 1 < llen && ln[i + 1] == '*') {
                in_blk = 1;
                i += 2;
            } else if (ch == '"' || ch == '\'') {
                char qc = ch;
                i++;
                while (i < llen) {
                    if (ln[i] == '\\' && i + 1 < llen) { i += 2; continue; }
                    if (ln[i] == qc) { i++; break; }
                    i++;
                }
            } else {
                i++;
            }
        }
    }
    return in_blk;
}

static int ends_ci(const char *s, const char *suf) {
    int ls = (int)strlen(s), lf = (int)strlen(suf);
    if (ls < lf) return 0;
    s += ls - lf;
    for (int i = 0; i < lf; i++) {
        char a = s[i], b = suf[i];
        if (a >= 'a' && a <= 'z') a = (char)(a - 32);
        if (b >= 'a' && b <= 'z') b = (char)(b - 32);
        if (a != b) return 0;
    }
    return 1;
}

static int detect_lang(const char *name) {
    if (ends_ci(name, ".C") || ends_ci(name, ".H")) return 1;
    if (ends_ci(name, ".PY")) return 2;
    return 0;
}

static int is_d_path(const char *s) {
    if (!s || s[1] != ':') return 0;
    return (s[0] >= 'D' && s[0] <= 'G') || (s[0] >= 'd' && s[0] <= 'g');
}

static void normalize_name(char *dst, int cap, const char *src) {
    int p = 0;
    if (!src || cap <= 0) {
        if (cap > 0) dst[0] = '\0';
        return;
    }
    while (*src == ' ') src++;
    if (is_d_path(src)) {
        if (cap < 4) { dst[0] = '\0'; return; }
        char drive = src[0];
        if (drive >= 'a' && drive <= 'z') drive = (char)(drive - 32);
        src += 2;
        while (*src == '/' || *src == '\\') src++;
        dst[p++] = drive;
        dst[p++] = ':';
        dst[p++] = '/';
        while (*src && p < cap - 1) {
            char c = *src++;
            if (c == '\\') c = '/';
            if (c == '/' && p > 3 && dst[p - 1] == '/') continue;
            if (c >= 32 && c <= 126 &&
                c != ':' && c != '*' && c != '?' && c != '"' &&
                c != '<' && c != '>' && c != '|') {
                dst[p++] = c;
            }
        }
        while (p > 3 && (dst[p - 1] == '/' || dst[p - 1] == ' ')) p--;
        dst[p] = '\0';
        return;
    }
    if ((src[0] == 'C' || src[0] == 'c') && src[1] == ':') {
        src += 2;
        while (*src == '/' || *src == '\\') src++;
    }
    while (*src && p < cap - 1 && p < 15) {
        char c = *src++;
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '.' || c == '_' || c == '-') {
            dst[p++] = c;
        }
    }
    dst[p] = '\0';
}

static const char *file_kind_tag(const char *name) {
    if (ends_ci(name, ".C") || ends_ci(name, ".H")) return "C";
    if (ends_ci(name, ".PY")) return "PY";
    if (ends_ci(name, ".SH")) return "SH";
    return "TXT";
}

static int is_runnable(const char *name) {
    return ends_ci(name, ".C") || ends_ci(name, ".PY") || ends_ci(name, ".SH");
}

static void reset_buffer(const char *name) {
    g_nlines = 1;
    g_lines[0][0] = '\0';
    g_row = 0;
    g_col = 0;
    g_sel_on = 0;
    g_drag_sel = 0;
    g_top = 0;
    g_left = 0;
    g_mod = 0;
    g_truncated = 0;
    ed_undo_clear();
    normalize_name(g_name, sizeof(g_name), name);
    if (g_name[0] == '\0')
        strcpy(g_name, "NEW.TXT");
}

static void load_file(const char *raw_name) {
    char clean[256];
    normalize_name(clean, sizeof(clean), raw_name);
    if (clean[0] == '\0')
        strcpy(clean, "NOTES.TXT");
    strcpy(g_name, clean);

    g_nlines = 0;
    g_row = 0;
    g_col = 0;
    g_sel_on = 0;
    g_drag_sel = 0;
    g_top = 0;
    g_left = 0;
    g_mod = 0;
    g_truncated = 0;
    ed_undo_clear();

    FILE *fp = fopen(g_name, "rb");
    if (!fp) {
        g_lines[0][0] = '\0';
        g_nlines = 1;
        snprintf(g_status, sizeof(g_status), "New file: %s", g_name);
        return;
    }

    char buf[512];
    int cur = 0;
    int col = 0;
    g_lines[0][0] = '\0';
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) {
        for (size_t i = 0; i < n; i++) {
            char ch = buf[i];
            if (ch == '\r')
                continue;
            if (ch == '\n') {
                g_lines[cur][col] = '\0';
                if (cur + 1 < MAX_LINES) {
                    cur++;
                    col = 0;
                    g_lines[cur][0] = '\0';
                } else {
                    g_truncated = 1;
                }
            } else if (ch == '\t') {
                for (int s = 0; s < 4; s++) {
                    if (col >= LINE_CAP - 1) { g_truncated = 1; break; }
                    g_lines[cur][col++] = ' ';
                }
                g_lines[cur][col] = '\0';
            } else if ((unsigned char)ch >= 32 && (unsigned char)ch < 127) {
                if (col < LINE_CAP - 1) {
                    g_lines[cur][col++] = ch;
                    g_lines[cur][col] = '\0';
                } else {
                    g_truncated = 1;
                }
            }
        }
    }
    fclose(fp);
    g_nlines = cur + 1;
    if (g_nlines > 1 && g_lines[g_nlines - 1][0] == '\0')
        g_nlines--;
    if (g_nlines < 1) {
        g_nlines = 1;
        g_lines[0][0] = '\0';
    }
    if (g_truncated)
        snprintf(g_status, sizeof(g_status), "Opened %s (%d lines) [TRUNCATED]", g_name, g_nlines);
    else
        snprintf(g_status, sizeof(g_status), "Opened %s (%d lines)", g_name, g_nlines);
}

static int save_file(const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        snprintf(g_status, sizeof(g_status), "Save FAILED: %s", path);
        return 0;
    }
    for (int i = 0; i < g_nlines; i++) {
        size_t len = strlen(g_lines[i]);
        if (len > 0)
            (void)fwrite(g_lines[i], 1, len, fp);
        (void)fwrite("\n", 1, 1, fp);
    }
    fclose(fp);
    g_mod = 0;
    snprintf(g_status, sizeof(g_status), "Saved %s (%d lines)", path, g_nlines);
    return 1;
}

static int save_current(void) {
    if (g_truncated) {
        strcpy(g_status, "Truncated file: use Save As to avoid data loss");
        return 0;
    }
    return save_file(g_name);
}

static void save_and_sync(void) {
    if (!save_current())
        return;
    if (is_d_path(g_name)) {
        snprintf(g_status, sizeof(g_status), "Saved to FAT32 %s", g_name);
        return;
    }
    if (minios_sync() == 0) {
        snprintf(g_status, sizeof(g_status), "Saved + synced %s", g_name);
    } else {
        strcpy(g_status, "Saved (no floppy / RAM mode)");
    }
}

static void run_current_file(void) {
    if (!is_runnable(g_name)) {
        strcpy(g_status, "Run supports .C, .PY, or .SH files");
        return;
    }
    if (!save_current())
        return;

    struct minios_spawn_req req;
    memset(&req, 0, sizeof(req));
    req.console_id = -1;
    req.pipe_in = -1;
    req.pipe_out = -1;
    req.flags = MINIOS_SPAWN_BG;

    const char *av[4];
    if (ends_ci(g_name, ".PY")) {
        req.name = "MPY.BIN";
        av[0] = "py";
        av[1] = g_name;
        req.argv = av;
        req.argc = 2;
        if (minios_spawn_ex(&req) > 0) {
            snprintf(g_status, sizeof(g_status), "Running %s via MPY.BIN (see Terminal)", g_name);
        } else {
            strcpy(g_status, "Failed to launch MPY.BIN");
        }
    } else if (ends_ci(g_name, ".SH")) {
        req.name = "SHELL.MEX";
        av[0] = "sh";
        av[1] = g_name;
        req.argv = av;
        req.argc = 2;
        if (minios_spawn_ex(&req) > 0) {
            snprintf(g_status, sizeof(g_status), "Running %s via SHELL.MEX", g_name);
        } else {
            strcpy(g_status, "Failed to launch SHELL.MEX");
        }
    } else if (ends_ci(g_name, ".C")) {
        struct minios_stat st;
        req.name = (minios_stat("CC.BIN", &st) == 0) ? "CC.BIN" : "CC.MEX";
        av[0] = "cc";
        av[1] = "-O1";
        av[2] = "--slim";
        av[3] = g_name;
        req.argv = av;
        req.argc = 4;
        if (minios_spawn_ex(&req) > 0) {
            snprintf(g_status, sizeof(g_status), "Compiling %s via CC.MEX (see Terminal)", g_name);
        } else {
            strcpy(g_status, "Failed to launch CC.MEX");
        }
    }
}

static int max_line_length(void) {
    int mx = 0;
    for (int i = 0; i < g_nlines; i++) {
        int l = (int)strlen(g_lines[i]);
        if (l > mx) mx = l;
    }
    return mx;
}

static void clamp_cursor(void) {
    if (g_nlines < 1) g_nlines = 1;
    if (g_row < 0) g_row = 0;
    if (g_row >= g_nlines) g_row = g_nlines - 1;
    int len = (int)strlen(g_lines[g_row]);
    if (g_col < 0) g_col = 0;
    if (g_col > len) g_col = len;
}

static void ensure_cursor_visible(int vis_rows, int vis_cols) {
    clamp_cursor();
    if (vis_rows < 1) vis_rows = 1;
    if (vis_cols < 1) vis_cols = 1;
    if (g_row < g_top)
        g_top = g_row;
    if (g_row >= g_top + vis_rows)
        g_top = g_row - vis_rows + 1;
    if (g_top < 0) g_top = 0;

    if (g_col < g_left)
        g_left = g_col;
    if (g_col >= g_left + vis_cols)
        g_left = g_col - vis_cols + 1;
    if (g_left < 0) g_left = 0;
}

static void ed_snap_clear(struct undo_snap *stk, int *cnt, int *bytes) {
    for (int i = 0; i < *cnt; i++)
        free(stk[i].data);
    for (int i = 0; i < UNDO_MAX; i++) {
        stk[i].data = NULL;
        stk[i].bytes = 0;
    }
    *cnt = 0;
    *bytes = 0;
}

static void ed_undo_clear(void) {
    ed_snap_clear(g_undo, &g_undo_cnt, &g_undo_bytes);
    ed_snap_clear(g_redo, &g_redo_cnt, &g_redo_bytes);
    g_undo_typing = 0;
}

static void ed_snap_push(struct undo_snap *stk, int *cnt, int *bytes) {
    int need = 0;
    for (int r = 0; r < g_nlines; r++)
        need += (int)strlen(g_lines[r]) + 1;
    if (need <= 0)
        return;
    while (*cnt >= UNDO_MAX ||
           (*cnt > 0 && *bytes + need > UNDO_MEM_CAP)) {
        if (*cnt <= 0)
            break;
        *bytes -= stk[0].bytes;
        free(stk[0].data);
        for (int i = 0; i + 1 < *cnt; i++)
            stk[i] = stk[i + 1];
        (*cnt)--;
    }
    if (*cnt >= UNDO_MAX || *bytes + need > UNDO_MEM_CAP)
        return;
    char *buf = (char *)malloc((size_t)need);
    if (!buf)
        return;
    int p = 0;
    for (int r = 0; r < g_nlines; r++) {
        const char *ln = g_lines[r];
        int l = (int)strlen(ln);
        memcpy(buf + p, ln, (size_t)l);
        p += l;
        if (r + 1 < g_nlines)
            buf[p++] = '\n';
    }
    buf[p] = '\0';
    stk[*cnt].data = buf;
    stk[*cnt].bytes = need;
    stk[*cnt].row = g_row;
    stk[*cnt].col = g_col;
    (*cnt)++;
    *bytes += need;
}

static void ed_snap_restore(char *data, int row, int col,
                            int vis_rows, int vis_cols, const char *msg) {
    g_nlines = 0;
    int p = 0;
    int len = (int)strlen(data);
    while (1) {
        if (g_nlines >= MAX_LINES)
            break;
        char *dst = g_lines[g_nlines];
        int q = 0;
        while (p < len && data[p] != '\n') {
            if (q < LINE_CAP - 1)
                dst[q++] = data[p];
            p++;
        }
        dst[q] = '\0';
        g_nlines++;
        if (p >= len)
            break;
        p++;
    }
    if (g_nlines < 1) {
        g_nlines = 1;
        g_lines[0][0] = '\0';
    }
    free(data);
    g_row = row;
    if (g_row < 0) g_row = 0;
    if (g_row >= g_nlines) g_row = g_nlines - 1;
    g_col = col;
    {
        int rl = (int)strlen(g_lines[g_row]);
        if (g_col > rl) g_col = rl;
        if (g_col < 0) g_col = 0;
    }
    g_sel_on = 0;
    g_drag_sel = 0;
    g_mod = 1;
    g_undo_typing = 0;
    ensure_cursor_visible(vis_rows, vis_cols);
    strcpy(g_status, msg);
}

static void ed_undo_push(void) {
    ed_snap_clear(g_redo, &g_redo_cnt, &g_redo_bytes);
    ed_snap_push(g_undo, &g_undo_cnt, &g_undo_bytes);
}

static void ed_undo_pop(int vis_rows, int vis_cols) {
    if (g_undo_cnt <= 0) {
        strcpy(g_status, "Nothing to undo");
        g_undo_typing = 0;
        return;
    }
    g_undo_cnt--;
    g_undo_bytes -= g_undo[g_undo_cnt].bytes;
    char *data = g_undo[g_undo_cnt].data;
    int row = g_undo[g_undo_cnt].row;
    int col = g_undo[g_undo_cnt].col;
    g_undo[g_undo_cnt].data = NULL;
    g_undo[g_undo_cnt].bytes = 0;
    if (!data) {
        strcpy(g_status, "Nothing to undo");
        g_undo_typing = 0;
        return;
    }
    ed_snap_push(g_redo, &g_redo_cnt, &g_redo_bytes);
    ed_snap_restore(data, row, col, vis_rows, vis_cols, "Undo");
}

static void ed_redo_pop(int vis_rows, int vis_cols) {
    if (g_redo_cnt <= 0) {
        strcpy(g_status, "Nothing to redo");
        g_undo_typing = 0;
        return;
    }
    g_redo_cnt--;
    g_redo_bytes -= g_redo[g_redo_cnt].bytes;
    char *data = g_redo[g_redo_cnt].data;
    int row = g_redo[g_redo_cnt].row;
    int col = g_redo[g_redo_cnt].col;
    g_redo[g_redo_cnt].data = NULL;
    g_redo[g_redo_cnt].bytes = 0;
    if (!data) {
        strcpy(g_status, "Nothing to redo");
        g_undo_typing = 0;
        return;
    }
    ed_snap_push(g_undo, &g_undo_cnt, &g_undo_bytes);
    ed_snap_restore(data, row, col, vis_rows, vis_cols, "Redo");
}

static void ed_insert_char(char ch) {
    char *ln = g_lines[g_row];
    int len = (int)strlen(ln);
    if (g_col < 0) g_col = 0;
    if (g_col > len) g_col = len;
    if (len >= LINE_CAP - 1)
        return;
    if (!g_pasting && (!g_undo_typing || ch == ' ')) {
        ed_undo_push();
        g_undo_typing = (ch != ' ');
    }
    memmove(ln + g_col + 1, ln + g_col, (size_t)(len - g_col + 1));
    ln[g_col++] = ch;
    g_mod = 1;
}

static void ed_enter(void) {
    g_undo_typing = 0;
    if (!g_pasting)
        ed_undo_push();
    int indent = 0;
    if (g_auto_indent && !g_pasting) {
        char *cur = g_lines[g_row];
        int len0 = (int)strlen(cur);
        while (indent < len0 && indent < LINE_CAP - 1 && cur[indent] == ' ')
            indent++;
        int e = len0;
        while (e > 0 && cur[e - 1] == ' ')
            e--;
        if (e > 0 && (cur[e - 1] == '{' || cur[e - 1] == ':'))
            indent += 4;
        if (indent > 40) indent = 40;
        if (indent > LINE_CAP - 1) indent = LINE_CAP - 1;
    }
    if (g_nlines >= MAX_LINES)
        return;
    for (int i = g_nlines; i > g_row + 1; i--)
        memcpy(g_lines[i], g_lines[i - 1], LINE_CAP);
    g_nlines++;
    {
        char rest[LINE_CAP];
        int rlen = (int)strlen(g_lines[g_row] + g_col);
        if (rlen > LINE_CAP - 1 - indent)
            rlen = LINE_CAP - 1 - indent;
        memcpy(rest, g_lines[g_row] + g_col, (size_t)rlen);
        rest[rlen] = '\0';
        for (int i = 0; i < indent; i++)
            g_lines[g_row + 1][i] = ' ';
        memcpy(g_lines[g_row + 1] + indent, rest, (size_t)rlen + 1);
    }
    g_lines[g_row][g_col] = '\0';
    g_row++;
    g_col = indent;
    g_mod = 1;
}

static void ed_backspace(void) {
    g_undo_typing = 0;
    ed_undo_push();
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

static void ed_delete(void) {
    g_undo_typing = 0;
    ed_undo_push();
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

static void ed_delete_line(void) {
    g_undo_typing = 0;
    g_sel_on = 0;
    ed_undo_push();
    if (g_nlines == 1) {
        g_lines[0][0] = '\0';
        g_col = 0;
        g_mod = 1;
        return;
    }
    for (int i = g_row; i < g_nlines - 1; i++)
        memcpy(g_lines[i], g_lines[i + 1], LINE_CAP);
    g_nlines--;
    if (g_row >= g_nlines) g_row = g_nlines - 1;
    clamp_cursor();
    g_mod = 1;
}

static void ed_dup_line(void) {
    if (g_nlines >= MAX_LINES)
        return;
    g_undo_typing = 0;
    g_sel_on = 0;
    ed_undo_push();
    for (int i = g_nlines; i > g_row + 1; i--)
        memcpy(g_lines[i], g_lines[i - 1], LINE_CAP);
    g_nlines++;
    memcpy(g_lines[g_row + 1], g_lines[g_row], LINE_CAP);
    g_row++;
    g_mod = 1;
}

static int is_word_ch(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

static int ed_has_sel(void) {
    return g_sel_on && (g_sel_r != g_row || g_sel_c != g_col);
}

static void ed_sel_bounds(int *r0, int *c0, int *r1, int *c1) {
    int sr = g_sel_r, sc = g_sel_c, rr = g_row, cc = g_col;
    if (sr < 0) sr = 0;
    if (sr >= g_nlines) sr = g_nlines - 1;
    if (rr < 0) rr = 0;
    if (rr >= g_nlines) rr = g_nlines - 1;
    int slen = (int)strlen(g_lines[sr]);
    int rlen = (int)strlen(g_lines[rr]);
    if (sc < 0) sc = 0;
    if (sc > slen) sc = slen;
    if (cc < 0) cc = 0;
    if (cc > rlen) cc = rlen;
    if (sr < rr || (sr == rr && sc <= cc)) {
        *r0 = sr; *c0 = sc; *r1 = rr; *c1 = cc;
    } else {
        *r0 = rr; *c0 = cc; *r1 = sr; *c1 = sc;
    }
}

static void ed_clear_sel(void) {
    g_sel_on = 0;
}

static void ed_select_all(void) {
    g_sel_on = 1;
    g_sel_r = 0;
    g_sel_c = 0;
    g_row = g_nlines - 1;
    g_col = (int)strlen(g_lines[g_row]);
}

static void ed_delete_sel(void) {
    if (!ed_has_sel())
        return;
    g_undo_typing = 0;
    if (!g_pasting)
        ed_undo_push();
    int r0, c0, r1, c1;
    ed_sel_bounds(&r0, &c0, &r1, &c1);
    if (r0 == r1) {
        char *ln = g_lines[r0];
        int len = (int)strlen(ln);
        if (c1 > len) c1 = len;
        if (c0 < c1)
            memmove(ln + c0, ln + c1, (size_t)(len - c1 + 1));
    } else {
        char tail[LINE_CAP];
        int l1 = (int)strlen(g_lines[r1]);
        if (c1 > l1) c1 = l1;
        strcpy(tail, g_lines[r1] + c1);
        g_lines[r0][c0] = '\0';
        int avail = LINE_CAP - 1 - c0;
        if (avail > 0)
            strncat(g_lines[r0], tail, (size_t)avail);
        int rem = r1 - r0;
        for (int i = r0 + 1; i + rem < g_nlines; i++)
            memcpy(g_lines[i], g_lines[i + rem], LINE_CAP);
        g_nlines -= rem;
        if (g_nlines < 1) { g_nlines = 1; g_lines[0][0] = '\0'; }
    }
    g_row = r0;
    g_col = c0;
    g_sel_on = 0;
    clamp_cursor();
    g_mod = 1;
}

static void ed_copy_sel_or_line(void) {
    if (!ed_has_sel()) {
        const char *ln = g_lines[g_row];
        minios_clip_set(ln, (uint32_t)strlen(ln));
        strcpy(g_status, "Copied line to clipboard");
        return;
    }
    static char out[4096];
    int p = 0, r0, c0, r1, c1;
    ed_sel_bounds(&r0, &c0, &r1, &c1);
    for (int r = r0; r <= r1 && p < (int)sizeof(out) - 2; r++) {
        const char *ln = g_lines[r];
        int len = (int)strlen(ln);
        int a = (r == r0) ? c0 : 0;
        int b = (r == r1) ? c1 : len;
        if (a < 0) a = 0;
        if (b > len) b = len;
        for (int c = a; c < b && p < (int)sizeof(out) - 2; c++)
            out[p++] = ln[c];
        if (r < r1 && p < (int)sizeof(out) - 2)
            out[p++] = '\n';
    }
    out[p] = '\0';
    minios_clip_set(out, (uint32_t)p);
    strcpy(g_status, "Copied selection to clipboard");
}

static void ed_copy_line(void) {
    ed_copy_sel_or_line();
}

static void ed_cut_line(void) {
    if (ed_has_sel()) {
        ed_copy_sel_or_line();
        ed_delete_sel();
        strcpy(g_status, "Cut selection to clipboard");
    } else {
        const char *ln = g_lines[g_row];
        minios_clip_set(ln, (uint32_t)strlen(ln));
        ed_delete_line();
        strcpy(g_status, "Cut line to clipboard");
    }
}

static void ed_paste(int vis_rows, int vis_cols) {
    static char cbuf[4096];
    int n = minios_clip_get(cbuf, sizeof(cbuf));
    if (n <= 0) {
        strcpy(g_status, "Clipboard is empty");
        return;
    }
    if (n > (int)sizeof(cbuf)) n = (int)sizeof(cbuf);
    int saved_indent = g_auto_indent;
    g_undo_typing = 0;
    ed_undo_push();
    g_pasting = 1;
    g_auto_indent = 0;
    if (ed_has_sel()) ed_delete_sel();
    for (int i = 0; i < n; i++) {
        char ch = cbuf[i];
        if (ch == '\r') continue;
        if (ch == '\n') ed_enter();
        else if (ch == '\t') { for (int s = 0; s < 4; s++) ed_insert_char(' '); }
        else if ((unsigned char)ch >= 32 && (unsigned char)ch < 127) ed_insert_char(ch);
    }
    g_pasting = 0;
    g_auto_indent = saved_indent;
    g_undo_typing = 0;
    ensure_cursor_visible(vis_rows, vis_cols);
    strcpy(g_status, "Pasted from clipboard");
}

static void request_action(UiCtx *u, int action) {
    if (action == PEND_NEW) {
        if (g_mod) {
            g_pending = PEND_NEW;
            open_confirm_window(PEND_NEW);
            u->dirty = 1;
        } else {
            reset_buffer("NEW.TXT");
            strcpy(g_status, "New document: NEW.TXT");
            u->dirty = 1;
        }
    } else if (action == PEND_OPEN) {
        if (g_mod) {
            g_pending = PEND_OPEN;
            open_confirm_window(PEND_OPEN);
            u->dirty = 1;
        } else {
            ui_file_dlg_open(&g_fdlg, 0, g_name);
            g_modal = MODAL_OPEN;
            u->dirty = 1;
        }
    } else if (action == PEND_EXIT) {
        if (g_mod) {
            g_pending = PEND_EXIT;
            open_confirm_window(PEND_EXIT);
            u->dirty = 1;
        } else {
            u->closed = 1;
        }
    }
}

static int ci_lower_ch(int c) {
    if (c >= 'A' && c <= 'Z')
        return c + 32;
    return c;
}

static int ci_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (ci_lower_ch((unsigned char)*a) != ci_lower_ch((unsigned char)*b))
            return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static void fmt_int(char *out, int v) {
    char rev[16];
    int p = 0, q = 0;
    if (v < 0) {
        out[p++] = '-';
        v = -v;
    }
    if (v == 0)
        rev[q++] = '0';
    while (v > 0) {
        rev[q++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (q > 0)
        out[p++] = rev[--q];
    out[p] = '\0';
}

static int ci_find_in_line(const char *line, int start_col, const char *needle) {
    int ll = (int)strlen(line);
    int nl = (int)strlen(needle);
    if (nl <= 0 || start_col < 0)
        return -1;
    for (int i = start_col; i + nl <= ll; i++) {
        int m = 1;
        for (int j = 0; j < nl; j++) {
            if (ci_lower_ch((unsigned char)line[i + j]) !=
                ci_lower_ch((unsigned char)needle[j])) {
                m = 0;
                break;
            }
        }
        if (m)
            return i;
    }
    return -1;
}

static void ed_find_next(int vis_rows, int vis_cols) {
    int nl = (int)strlen(g_find_buf);
    int sr = g_row, sc = g_col;
    int found_r = -1, found_c = -1;
    if (nl <= 0) {
        strcpy(g_status, "Find: type a search string first");
        return;
    }
    for (int step = 0; step < g_nlines && found_r < 0; step++) {
        int r = (sr + step) % g_nlines;
        int start = (step == 0) ? sc : 0;
        int col = ci_find_in_line(g_lines[r], start, g_find_buf);
        if (col >= 0) {
            found_r = r;
            found_c = col;
        }
    }
    if (found_r < 0 && sc > 0) {
        int col = ci_find_in_line(g_lines[sr], 0, g_find_buf);
        if (col >= 0 && col < sc) {
            found_r = sr;
            found_c = col;
        }
    }
    if (found_r < 0) {
        strcpy(g_status, "Find: no match for ");
        strncat(g_status, g_find_buf, 40);
        return;
    }
    g_sel_on = 1;
    g_sel_r = found_r;
    g_sel_c = found_c;
    g_row = found_r;
    g_col = found_c + nl;
    ensure_cursor_visible(vis_rows, vis_cols);
    strcpy(g_status, "Found ");
    strncat(g_status, g_find_buf, 40);
}

static void ed_replace_all(const char *find, const char *repl) {
    int fl = (int)strlen(find);
    int rl = (int)strlen(repl);
    int count = 0;
    int truncated = 0;
    if (fl <= 0) {
        strcpy(g_status, "Replace: type a search string first");
        return;
    }
    {
        int any = 0;
        for (int r = 0; r < g_nlines && !any; r++) {
            const char *s = g_lines[r];
            int sl = (int)strlen(s);
            for (int i = 0; i + fl <= sl; i++) {
                int m = 1;
                for (int j = 0; j < fl; j++) {
                    if (ci_lower_ch((unsigned char)s[i + j]) !=
                        ci_lower_ch((unsigned char)find[j])) {
                        m = 0;
                        break;
                    }
                }
                if (m) { any = 1; break; }
            }
        }
        if (any) {
            g_undo_typing = 0;
            ed_undo_push();
        }
    }
    for (int r = 0; r < g_nlines; r++) {
        char out[LINE_CAP];
        const char *src = g_lines[r];
        int sl = (int)strlen(src);
        int p = 0, i = 0;
        while (i < sl) {
            int m = 0;
            if (i + fl <= sl) {
                m = 1;
                for (int j = 0; j < fl; j++) {
                    if (ci_lower_ch((unsigned char)src[i + j]) !=
                        ci_lower_ch((unsigned char)find[j])) {
                        m = 0;
                        break;
                    }
                }
            }
            if (m) {
                if (p + rl > LINE_CAP - 1)
                    truncated = 1;
                for (int j = 0; j < rl && p < LINE_CAP - 1; j++)
                    out[p++] = repl[j];
                i += fl;
                count++;
            } else {
                if (p < LINE_CAP - 1)
                    out[p++] = src[i];
                else
                    truncated = 1;
                i++;
            }
        }
        out[p] = '\0';
        strcpy(g_lines[r], out);
    }
    if (count > 0) {
        g_mod = 1;
        ed_clear_sel();
        clamp_cursor();
    }
    {
        char num[16];
        fmt_int(num, count);
        strcpy(g_status, "Replaced ");
        strcat(g_status, num);
        strcat(g_status, " occurrence(s)");
        if (truncated)
            strcat(g_status, " (truncated)");
    }
}

static void ed_goto_line(int ln1, int vis_rows, int vis_cols) {
    char num[16];
    if (ln1 < 1) ln1 = 1;
    if (ln1 > g_nlines) ln1 = g_nlines;
    g_row = ln1 - 1;
    g_col = 0;
    ed_clear_sel();
    ensure_cursor_visible(vis_rows, vis_cols);
    fmt_int(num, ln1);
    strcpy(g_status, "Line ");
    strcat(g_status, num);
}

static void handle_editor_key(UiCtx *u, int k, int vis_rows, int vis_cols) {
    int shift = (u->key_mods & MINIOS_MOD_SHIFT) != 0;
    int ctrl = (u->key_mods & MINIOS_MOD_CTRL) != 0;
    if (k == 14) { /* Ctrl+N */
        request_action(u, PEND_NEW);
        return;
    }
    if (k == 15) { /* Ctrl+O */
        request_action(u, PEND_OPEN);
        return;
    }
    if (k == 19) { /* Ctrl+S */
        save_current();
        return;
    }
    if (k == 23) { /* Ctrl+W */
        save_and_sync();
        return;
    }
    if (k == 18) { /* Ctrl+R */
        run_current_file();
        return;
    }
    if (k == 17) { /* Ctrl+Q */
        request_action(u, PEND_EXIT);
        return;
    }
    if (k == 1) { /* Ctrl+A */
        ed_select_all();
        ensure_cursor_visible(vis_rows, vis_cols);
        return;
    }
    if (k == 3) { /* Ctrl+C */
        ed_copy_line();
        return;
    }
    if (k == 24) { /* Ctrl+X */
        ed_cut_line();
        ensure_cursor_visible(vis_rows, vis_cols);
        return;
    }
    if (k == 22) { /* Ctrl+V */
        ed_paste(vis_rows, vis_cols);
        return;
    }
    if (k == 4) { /* Ctrl+D */
        ed_delete_line();
        ensure_cursor_visible(vis_rows, vis_cols);
        return;
    }
    if (k == 11) { /* Ctrl+K */
        ed_dup_line();
        ensure_cursor_visible(vis_rows, vis_cols);
        return;
    }
    if (k == 6) { /* Ctrl+F */
        open_find_window(0);
        u->dirty = 1;
        return;
    }
    if (k == 7) { /* Ctrl+G */
        ed_find_next(vis_rows, vis_cols);
        u->dirty = 1;
        return;
    }
    if (k == 21) { /* Ctrl+U */
        open_find_window(1);
        u->dirty = 1;
        return;
    }
    if (k == 12) { /* Ctrl+L */
        fmt_int(g_prompt_buf, g_row + 1);
        g_modal = MODAL_GOTO;
        u->dirty = 1;
        return;
    }
    if (k == 26) { /* Ctrl+Z undo */
        ed_undo_pop(vis_rows, vis_cols);
        u->dirty = 1;
        return;
    }
    if (k == 25) { /* Ctrl+Y redo */
        ed_redo_pop(vis_rows, vis_cols);
        u->dirty = 1;
        return;
    }
    if (k == 8 && ctrl) { /* Ctrl+H replace */
        open_find_window(1);
        u->dirty = 1;
        return;
    }
    if (k == MINIOS_KEY_F3) { /* Find next */
        ed_find_next(vis_rows, vis_cols);
        u->dirty = 1;
        return;
    }

    if (k == MINIOS_KEY_UP || k == MINIOS_KEY_DOWN || k == MINIOS_KEY_LEFT ||
        k == MINIOS_KEY_RIGHT || k == MINIOS_KEY_HOME || k == MINIOS_KEY_END ||
        k == MINIOS_KEY_PGUP || k == MINIOS_KEY_PGDN)
        g_undo_typing = 0;

    if (k == MINIOS_KEY_UP) {
        if (shift) {
            if (!g_sel_on) { g_sel_on = 1; g_sel_r = g_row; g_sel_c = g_col; }
        } else {
            ed_clear_sel();
        }
        if (g_row > 0) g_row--;
        ensure_cursor_visible(vis_rows, vis_cols);
    } else if (k == MINIOS_KEY_DOWN) {
        if (shift) {
            if (!g_sel_on) { g_sel_on = 1; g_sel_r = g_row; g_sel_c = g_col; }
        } else {
            ed_clear_sel();
        }
        if (g_row + 1 < g_nlines) g_row++;
        ensure_cursor_visible(vis_rows, vis_cols);
    } else if (k == MINIOS_KEY_LEFT) {
        if (!shift && ed_has_sel()) {
            int r0, c0, r1, c1;
            ed_sel_bounds(&r0, &c0, &r1, &c1);
            g_row = r0; g_col = c0; ed_clear_sel();
        } else {
            int ln_len = (int)strlen(g_lines[g_row]);
            if (g_col > ln_len) g_col = ln_len;
            if (shift) {
                if (!g_sel_on) { g_sel_on = 1; g_sel_r = g_row; g_sel_c = g_col; }
            } else {
                ed_clear_sel();
            }
            if (ctrl && g_col > 0) {
                while (g_col > 0 && !is_word_ch(g_lines[g_row][g_col - 1]))
                    g_col--;
                while (g_col > 0 && is_word_ch(g_lines[g_row][g_col - 1]))
                    g_col--;
            } else if (g_col > 0) {
                g_col--;
            } else if (g_row > 0) {
                g_row--;
                g_col = (int)strlen(g_lines[g_row]);
            }
        }
        ensure_cursor_visible(vis_rows, vis_cols);
    } else if (k == MINIOS_KEY_RIGHT) {
        if (!shift && ed_has_sel()) {
            int r0, c0, r1, c1;
            ed_sel_bounds(&r0, &c0, &r1, &c1);
            g_row = r1; g_col = c1; ed_clear_sel();
        } else {
            int ln_len = (int)strlen(g_lines[g_row]);
            if (g_col > ln_len) g_col = ln_len;
            if (shift) {
                if (!g_sel_on) { g_sel_on = 1; g_sel_r = g_row; g_sel_c = g_col; }
            } else {
                ed_clear_sel();
            }
            if (ctrl && g_col < ln_len) {
                while (g_col < ln_len && is_word_ch(g_lines[g_row][g_col]))
                    g_col++;
                while (g_col < ln_len && !is_word_ch(g_lines[g_row][g_col]))
                    g_col++;
            } else if (g_col < ln_len) {
                g_col++;
            } else if (g_row + 1 < g_nlines) {
                g_row++;
                g_col = 0;
            }
        }
        ensure_cursor_visible(vis_rows, vis_cols);
    } else if (k == MINIOS_KEY_HOME) {
        if (shift) {
            if (!g_sel_on) { g_sel_on = 1; g_sel_r = g_row; g_sel_c = g_col; }
        } else {
            ed_clear_sel();
        }
        g_col = 0;
        ensure_cursor_visible(vis_rows, vis_cols);
    } else if (k == MINIOS_KEY_END) {
        if (shift) {
            if (!g_sel_on) { g_sel_on = 1; g_sel_r = g_row; g_sel_c = g_col; }
        } else {
            ed_clear_sel();
        }
        g_col = (int)strlen(g_lines[g_row]);
        ensure_cursor_visible(vis_rows, vis_cols);
    } else if (k == MINIOS_KEY_PGUP) {
        if (shift) {
            if (!g_sel_on) { g_sel_on = 1; g_sel_r = g_row; g_sel_c = g_col; }
        } else {
            ed_clear_sel();
        }
        g_row -= (vis_rows > 1 ? vis_rows - 1 : 1);
        if (g_row < 0) g_row = 0;
        ensure_cursor_visible(vis_rows, vis_cols);
    } else if (k == MINIOS_KEY_PGDN) {
        if (shift) {
            if (!g_sel_on) { g_sel_on = 1; g_sel_r = g_row; g_sel_c = g_col; }
        } else {
            ed_clear_sel();
        }
        g_row += (vis_rows > 1 ? vis_rows - 1 : 1);
        if (g_row >= g_nlines) g_row = g_nlines - 1;
        ensure_cursor_visible(vis_rows, vis_cols);
    } else if (k == '\r' || k == '\n') {
        if (ed_has_sel()) ed_delete_sel();
        ed_enter();
        ensure_cursor_visible(vis_rows, vis_cols);
    } else if (k == '\b' || k == 127) {
        if (ed_has_sel()) ed_delete_sel();
        else ed_backspace();
        ensure_cursor_visible(vis_rows, vis_cols);
    } else if (k == MINIOS_KEY_DEL) {
        if (ed_has_sel()) ed_delete_sel();
        else ed_delete();
        ensure_cursor_visible(vis_rows, vis_cols);
    } else if (k == '\t') {
        if (ed_has_sel()) ed_delete_sel();
        for (int s = 0; s < 4; s++)
            ed_insert_char(' ');
        ensure_cursor_visible(vis_rows, vis_cols);
    } else if (k >= 32 && k < 127) {
        if (ed_has_sel()) ed_delete_sel();
        ed_insert_char((char)k);
        ensure_cursor_visible(vis_rows, vis_cols);
    }
}

static void draw_props_window(void) {
    if (!g_props_win)
        return;
    (void)minios_canvas_bind(g_props_win);
    ui_ctx_begin_frame(&g_props_ui);
    minios_canvas_clear(ui_bg());
    ui_text_clip(8, 8, "Properties", g_props_ui.w - 16, ui_pri());
    char buf[64];
    snprintf(buf, sizeof(buf), "File: %s", g_name);
    ui_text_clip(8, 28, buf, g_props_ui.w - 16, ui_sec());
    snprintf(buf, sizeof(buf), "Line %d, Col %d", g_row + 1, g_col + 1);
    ui_text_clip(8, 46, buf, g_props_ui.w - 16, ui_pri());
    snprintf(buf, sizeof(buf), "Lines: %d", g_nlines);
    ui_text_clip(8, 64, buf, g_props_ui.w - 16, ui_sec());
    snprintf(buf, sizeof(buf), "Modified: %s", g_mod ? "yes" : "no");
    ui_text_clip(8, 82, buf, g_props_ui.w - 16, g_mod ? UI_COL_WARN : ui_sec());
    snprintf(buf, sizeof(buf), "Syntax: %s", g_syntax ? "on" : "off");
    ui_text_clip(8, 100, buf, g_props_ui.w - 16, ui_sec());
    snprintf(buf, sizeof(buf), "Line numbers: %s", g_show_ln ? "on" : "off");
    ui_text_clip(8, 118, buf, g_props_ui.w - 16, ui_sec());
    ui_ctx_end_frame(&g_props_ui);
    g_props_dirty = 0;
    (void)minios_canvas_bind(g_main_win);
}

static void close_find_window(void) {
    if (g_find_win) {
        (void)minios_win_destroy(g_find_win);
        g_find_win = 0;
    }
    g_find_dirty = 0;
    (void)minios_canvas_bind(g_main_win);
}

static void open_find_window(int replace) {
    if (g_find_win) {
        if (g_find_replace == replace) {
            g_find_dirty = 1;
            (void)minios_win_focus(g_find_win);
            return;
        }
        close_find_window();
    }
    g_find_replace = replace;
    g_find_win = minios_win_create(replace ? "Replace" : "Find",
                                   360, replace ? 210 : 160,
                                   MINIOS_WIN_MODAL | MINIOS_WIN_DIALOG, 0);
    if (!g_find_win) {
        strcpy(g_status, "Cannot open Find window");
        return;
    }
    ui_ctx_init_win(&g_find_ui, g_find_win);
    (void)minios_canvas_bind(g_find_win);
    (void)minios_canvas_capture(1);
    g_find_ui.focus_id = 9001;
    g_find_ui.cursor_pos = (int)strlen(g_find_buf);
    g_find_ui.sel_anchor = g_find_ui.cursor_pos;
    g_find_dirty = 1;
    (void)minios_canvas_bind(g_main_win);
}

static void draw_find_window(void) {
    if (!g_find_win)
        return;
    (void)minios_canvas_bind(g_find_win);
    ui_ctx_begin_frame(&g_find_ui);
    minios_canvas_clear(ui_bg());
    ui_text_clip(10, 10, g_find_replace ? "Replace" : "Find",
                 g_find_ui.w - 20, ui_pri());
    ui_text_clip(10, 30, "Find:", 50, ui_sec());
    int enter = ui_textbox(&g_find_ui, 9001, 10, 42, g_find_ui.w - 20, 24,
                           g_find_buf, (int)sizeof(g_find_buf), "text");
    int by = 78;
    if (g_find_replace) {
        ui_text_clip(10, 72, "Replace with:", 90, ui_sec());
        (void)ui_textbox(&g_find_ui, 9002, 10, 84, g_find_ui.w - 20, 24,
                         g_repl_buf, (int)sizeof(g_repl_buf), "replacement");
        by = 120;
    }
    int action = 0;
    if (ui_btn(&g_find_ui, 9010, 10, by, 90, 24, "Find Next", 1)) {
        ed_find_next(24, 80);
        g_editor_dirty = 1;
        action = 1;
    }
    if (g_find_replace && ui_btn(&g_find_ui, 9011, 108, by, 100, 24,
                                 "Replace All", 0)) {
        ed_replace_all(g_find_buf, g_repl_buf);
        g_editor_dirty = 1;
        action = 1;
    }
    if (ui_btn(&g_find_ui, 9012, g_find_ui.w - 88, by, 78, 24, "Close", 0))
        action = 2;
    if (enter == 1) {
        ed_find_next(24, 80);
        g_editor_dirty = 1;
        action = 1;
    }
    if (g_find_ui.key == MINIOS_KEY_ESC)
        action = 2;
    ui_ctx_end_frame(&g_find_ui);
    g_find_dirty = 0;
    (void)minios_canvas_bind(g_main_win);
    if (action == 2)
        close_find_window();
}

static void perform_pending_action(int act) {
    UiCtx *u = g_main_ui;
    if (!u)
        return;
    if (act == PEND_NEW) {
        reset_buffer("NEW.TXT");
        strcpy(g_status, "New document: NEW.TXT");
    } else if (act == PEND_OPEN) {
        ui_file_dlg_open(&g_fdlg, 0, g_name);
        g_modal = MODAL_OPEN;
    } else if (act == PEND_EXIT) {
        u->closed = 1;
    }
    u->dirty = 1;
}

static void close_confirm_window(void) {
    if (g_confirm_win) {
        (void)minios_win_destroy(g_confirm_win);
        g_confirm_win = 0;
    }
    g_confirm_dirty = 0;
    g_pending = PEND_NONE;
    (void)minios_canvas_bind(g_main_win);
}

static void open_confirm_window(int action) {
    if (g_confirm_win)
        return;
    g_pending = action;
    g_confirm_win = minios_win_create("Unsaved Changes", 380, 170,
                                      MINIOS_WIN_MODAL | MINIOS_WIN_DIALOG, 0);
    if (!g_confirm_win) {
        g_modal = MODAL_CONFIRM; /* fallback to the old overlay */
        return;
    }
    ui_ctx_init_win(&g_confirm_ui, g_confirm_win);
    (void)minios_canvas_bind(g_confirm_win);
    (void)minios_canvas_capture(1);
    g_confirm_ui.focus_id = 9101;
    g_confirm_dirty = 1;
    (void)minios_canvas_bind(g_main_win);
}

static void draw_confirm_window(void) {
    if (!g_confirm_win)
        return;
    (void)minios_canvas_bind(g_confirm_win);
    ui_ctx_begin_frame(&g_confirm_ui);
    minios_canvas_clear(ui_bg());
    ui_text_clip(12, 10, "Unsaved Changes", g_confirm_ui.w - 24, ui_pri());
    ui_text_clip(12, 36, "The document has unsaved changes.", g_confirm_ui.w - 24, ui_sec());
    ui_text_clip(12, 56, "Discard changes and continue?", g_confirm_ui.w - 24, ui_sec());
    int discard = 0, cancel = 0;
    if (ui_btn(&g_confirm_ui, 9101, 12, 96, 110, 26, "Discard", 1))
        discard = 1;
    if (ui_btn(&g_confirm_ui, 9102, g_confirm_ui.w - 122, 96, 110, 26,
               "Cancel", 0))
        cancel = 1;
    if (g_confirm_ui.key == MINIOS_KEY_ESC)
        cancel = 1;
    ui_ctx_end_frame(&g_confirm_ui);
    g_confirm_dirty = 0;
    (void)minios_canvas_bind(g_main_win);
    if (discard) {
        int act = g_pending;
        close_confirm_window();
        perform_pending_action(act);
    } else if (cancel) {
        close_confirm_window();
        strcpy(g_status, "Cancelled");
        if (g_main_ui)
            g_main_ui->dirty = 1;
    }
}

int main(int argc, char **argv) {
    const char *init_path = (argc >= 2 && argv[1][0]) ? argv[1] : "NOTES.TXT";
    load_file(init_path);

    minios_win_t main_win = minios_win_create("Notepad", 560, 380, 0, 0);
    if (!main_win)
        return 1;
    g_main_win = main_win;
    (void)minios_canvas_bind(main_win);
    minios_canvas_batch(1);
    minios_canvas_capture(1);

    g_props_win = minios_win_create("Properties", 240, 180,
                                    MINIOS_WIN_TOOL | MINIOS_WIN_NO_FOCUS, 0);
    if (g_props_win) {
        ui_ctx_init_win(&g_props_ui, g_props_win);
        g_props_dirty = 1;
    }
    (void)minios_canvas_bind(g_main_win);

    UiCtx ui;
    ui_ctx_init_win(&ui, main_win);
    g_main_ui = &ui;
    int last_theme = minios_get_theme();
    char last_title[48] = "";

    while (!ui.closed) {
        struct minios_canvas_event ev;
        (void)minios_canvas_bind(g_main_win);
        if (g_props_win) {
            struct minios_canvas_event pev;
            while (minios_win_event(g_props_win, &pev) > 0) {
                if (pev.closed || pev.type == MINIOS_EV_CLOSE) {
                    minios_win_destroy(g_props_win);
                    g_props_win = 0;
                    break;
                }
                ui_ctx_event(&g_props_ui, &pev);
                g_props_dirty = 1;
            }
            (void)minios_canvas_bind(g_main_win);
        }
        if (g_find_win) {
            struct minios_canvas_event fev;
            while (minios_win_event(g_find_win, &fev) > 0) {
                if (fev.closed || fev.type == MINIOS_EV_CLOSE) {
                    close_find_window();
                    break;
                }
                ui_ctx_event(&g_find_ui, &fev);
                g_find_dirty = 1;
            }
            (void)minios_canvas_bind(g_main_win);
        }
        if (g_confirm_win) {
            struct minios_canvas_event cev;
            while (minios_win_event(g_confirm_win, &cev) > 0) {
                if (cev.closed || cev.type == MINIOS_EV_CLOSE) {
                    g_pending = PEND_NONE;
                    close_confirm_window();
                    strcpy(g_status, "Cancelled");
                    if (g_main_ui) g_main_ui->dirty = 1;
                    break;
                }
                ui_ctx_event(&g_confirm_ui, &cev);
                g_confirm_dirty = 1;
            }
            (void)minios_canvas_bind(g_main_win);
        }
        while (minios_canvas_event(&ev) > 0)
            ui_ctx_event(&ui, &ev);
        if (g_editor_dirty) {
            ui.dirty = 1;
            g_editor_dirty = 0;
        }
        if (g_props_win && ui.dirty)
            g_props_dirty = 1;
        if (g_find_win && ui.dirty)
            g_find_dirty = 1;
        if (g_confirm_win && ui.dirty)
            g_confirm_dirty = 1;

        int tnow = minios_get_theme();
        if (tnow != last_theme) {
            last_theme = tnow;
            ui.dirty = 1;
        }

        if (!ui.dirty && !g_props_dirty && !g_find_dirty && !g_confirm_dirty) {
            if (g_props_win || g_find_win || g_confirm_win)
                minios_sleep_ms(30);
            else
                (void)minios_canvas_wait(250u);
            continue;
        }
        if (g_props_win && g_props_dirty)
            draw_props_window();
        if (g_find_win && g_find_dirty)
            draw_find_window();
        if (g_confirm_win && g_confirm_dirty)
            draw_confirm_window();

        if (ui.close_requested)
            request_action(&ui, PEND_EXIT);
        {
            char cur_title[48];
            const char *disp = g_name;
            int dlen = (int)strlen(disp);
            if (dlen > 28) disp += (dlen - 28);
            strcpy(cur_title, disp);
            if (g_mod) strcat(cur_title, " *");
            strcat(cur_title, " - Notepad");
            if (strcmp(cur_title, last_title) != 0) {
                strcpy(last_title, cur_title);
                minios_canvas_set_title(cur_title);
            }
        }
        ui_ctx_begin_frame(&ui);
        int w = ui.w;
        int h = ui.h;
        int cur_theme = ui_theme_sync();

        /* 1. Top Menu Bar */
        int menu_xs[3] = { 4, 52, 100 };
        int open_menu = ui_menubar(&ui, 500, 0, 0, w, MENU_H, k_menus, 3, menu_xs);

        /* 2. Top Toolbar */
        ui_toolbar(0, MENU_H, w, TOOLBAR_H);
        int ty = MENU_H + 3;
        int bx = 6;
        if (ui_tool_btn(&ui, 10, bx, ty, 44, 22, "New", 0))
            request_action(&ui, PEND_NEW);
        bx += 48;
        if (ui_tool_btn(&ui, 11, bx, ty, 48, 22, "Open", 0))
            request_action(&ui, PEND_OPEN);
        bx += 52;
        if (ui_tool_btn(&ui, 12, bx, ty, 48, 22, "Save", 0))
            save_current();
        bx += 52;
        if (ui_tool_btn(&ui, 13, bx, ty, 44, 22, "Run", is_runnable(g_name)))
            run_current_file();

        /* Right-aligned filename + modified (*) badge on toolbar */
        char fbadge[24];
        const char *fdisp = g_name;
        for (const char *p = g_name; *p; p++) {
            if (*p == '/' || *p == '\\' || *p == ':')
                fdisp = p + 1;
        }
        if (!*fdisp) fdisp = g_name;
        snprintf(fbadge, sizeof(fbadge), "%.21s%s", fdisp, g_mod ? " *" : "");
        int bw = (int)strlen(fbadge) * UI_CHAR_W + 14;
        if (bw < 60) bw = 60;
        int badge_x = w - bw - 8;
        if (badge_x > bx + 52) {
            ui_badge(badge_x, ty + 2, fbadge,
                     g_mod ? UI_COL_WARN : ui_accent(), UI_COL_WHITE);
        }

        /* 3. Editor Geometry */
        int ed_x = 0;
        int ed_y = MENU_H + TOOLBAR_H;
        int ed_w = w - SB_SIZE;
        int ed_h = h - ed_y - STATUS_H - SB_SIZE;
        if (ed_w < 64) ed_w = 64;
        if (ed_h < 32) ed_h = 32;

        int gut_w = g_show_ln ? GUTTER_W : 0;
        int text_x = ed_x + 2 + gut_w + 4;
        int text_y = ed_y + 4;
        int text_w = ed_w - 4 - gut_w - 6;
        int text_h = ed_h - 6;
        int vis_rows = text_h / LINE_H;
        int vis_cols = text_w / UI_CHAR_W;
        if (vis_rows < 1) vis_rows = 1;
        if (vis_cols < 4) vis_cols = 4;

        /* Handle editor keyboard input when no modal/popup is open */
        int can_edit = (g_modal == MODAL_NONE && ui.open_popup_id == 0);
        if (can_edit && ui.wheel_dy != 0) {
            g_top -= ui.wheel_dy * 3;
            int max_top = g_nlines - vis_rows;
            if (max_top < 0) max_top = 0;
            if (g_top < 0) g_top = 0;
            if (g_top > max_top) g_top = max_top;
        }
        while (can_edit && ui.key != 0) {
            int prev_mod = g_mod;
            handle_editor_key(&ui, ui.key, vis_rows, vis_cols);
            if (g_mod != prev_mod)
                ui.dirty = 1;
            ui_ctx_next_key(&ui);
            can_edit = (g_modal == MODAL_NONE && ui.open_popup_id == 0);
        }

        /* Handle right-click inside editor to open context menu */
        if (g_modal == MODAL_NONE && ui.mouse_rpressed &&
            ui_hit(ui.mx, ui.my, ed_x + 2, ed_y + 2, ed_w - 4, ed_h - 4)) {
            g_ctx_x = ui.mx;
            g_ctx_y = ui.my;
            ui.open_popup_id = 510;
            ui.dirty = 1;
        }
        /* Handle mouse press / drag-select / double-click word / triple-click line */
        if (can_edit && ui.mouse_pressed &&
            ui_hit(ui.mx, ui.my, ed_x + 2 + gut_w, ed_y + 2, ed_w - 4 - gut_w, ed_h - 4)) {
            int r = g_top + (ui.my - text_y) / LINE_H;
            int c = g_left + (ui.mx - text_x + UI_CHAR_W / 2) / UI_CHAR_W;
            if (r < 0) r = 0;
            if (r >= g_nlines) r = g_nlines - 1;
            if (c < 0) c = 0;
            int llen = (int)strlen(g_lines[r]);
            if (c > llen) c = llen;
            if (r == g_ed_click_r && (c >= g_ed_click_c - 1 && c <= g_ed_click_c + 1) &&
                (ui.frame_ms - g_ed_click_ms) < 420u) {
                g_ed_clicks++;
            } else {
                g_ed_clicks = 1;
            }
            g_ed_click_ms = ui.frame_ms;
            g_ed_click_r = r;
            g_ed_click_c = c;
            if (g_ed_clicks == 2) {
                /* Double-click: select word */
                const char *ln = g_lines[r];
                int a = c, b = c;
                if (a > 0 && a == llen) a--;
                if (a < llen && is_word_ch(ln[a])) {
                    while (a > 0 && is_word_ch(ln[a - 1])) a--;
                    b = a;
                    while (b < llen && is_word_ch(ln[b])) b++;
                } else if (a < llen) {
                    b = a + 1;
                }
                g_sel_on = 1; g_sel_r = r; g_sel_c = a;
                g_row = r; g_col = b;
                g_drag_sel = 0;
            } else if (g_ed_clicks >= 3) {
                /* Triple-click: select entire line */
                g_sel_on = 1; g_sel_r = r; g_sel_c = 0;
                g_row = r; g_col = llen;
                g_drag_sel = 0;
                g_ed_clicks = 0;
            } else {
                g_row = r; g_col = c;
                g_sel_on = 1; g_sel_r = r; g_sel_c = c;
                g_drag_sel = 1;
            }
            ui.focus_id = 0;
        }
        if (g_drag_sel && ui.mouse_down && !ui.mouse_pressed) {
            int r = g_top + (ui.my - text_y) / LINE_H;
            int c = g_left + (ui.mx - text_x + UI_CHAR_W / 2) / UI_CHAR_W;
            if (r < 0) r = 0;
            if (r >= g_nlines) r = g_nlines - 1;
            if (c < 0) c = 0;
            int llen = (int)strlen(g_lines[r]);
            if (c > llen) c = llen;
            g_row = r;
            g_col = c;
            ensure_cursor_visible(vis_rows, vis_cols);
        }
        if (ui.mouse_released) {
            g_drag_sel = 0;
            if (g_sel_on && g_sel_r == g_row && g_sel_c == g_col)
                g_sel_on = 0;
        }

        /* 4. Draw Editor Well, Gutter, Lines, and Cursor */
        int lang = detect_lang(g_name);
        ui_well(ed_x, ed_y, ed_w, ed_h);
        if (g_show_ln) {
            uint32_t gbg = (cur_theme == 3) ? UI_COL_CL_FACE : ui_surf();
            minios_canvas_rect(ed_x + 2, ed_y + 2, gut_w, ed_h - 4, gbg);
            minios_canvas_rect(ed_x + 2 + gut_w - 1, ed_y + 2, 1, ed_h - 4, ui_div());
        }

        int c_blk = (g_syntax && lang == 1) ? syn_c_block_before(g_top) : 0;
        for (int i = 0; i < vis_rows; i++) {
            int ln_idx = g_top + i;
            int ry = text_y + i * LINE_H;
            if (ln_idx >= g_nlines) {
                if (g_show_ln)
                    minios_canvas_text(ed_x + 16, ry + 3, "~", ui_sec());
                continue;
            }
            if (g_hi_line && ln_idx == g_row) {
                uint32_t hcol = (cur_theme == 3) ? UI_COL_CL_LIGHT : ui_hov();
                minios_canvas_rect(ed_x + 2 + gut_w, ry, ed_w - 4 - gut_w, LINE_H, hcol);
            }
            if (g_show_ln) {
                char lnb[8];
                ui_fmt_i32(lnb, ln_idx + 1);
                int lx = ed_x + 2 + gut_w - 6 - (int)strlen(lnb) * UI_CHAR_W;
                uint32_t lcol = (ln_idx == g_row) ? ui_accent() : ui_sec();
                minios_canvas_text(lx, ry + 3, lnb, lcol);
            }
            const char *ln = g_lines[ln_idx];
            int llen = (int)strlen(ln);
            int hl_a = -1, hl_b = -1;
            if (ed_has_sel()) {
                int r0, c0, r1, c1;
                ed_sel_bounds(&r0, &c0, &r1, &c1);
                if (ln_idx >= r0 && ln_idx <= r1) {
                    hl_a = (ln_idx == r0) ? c0 : 0;
                    hl_b = (ln_idx == r1) ? c1 : (llen + 1);
                    int va = hl_a - g_left, vb = hl_b - g_left;
                    if (va < 0) va = 0;
                    if (vb > vis_cols) vb = vis_cols;
                    if (vb > va)
                        minios_canvas_rect(text_x + va * UI_CHAR_W, ry, (vb - va) * UI_CHAR_W, LINE_H, ui_sel_bg());
                }
            }
            if (g_syntax && lang != 0) {
                c_blk = draw_syntax_line(text_x, ry + 3, ln, llen, g_left,
                                         vis_cols, lang, cur_theme, c_blk);
            } else if (llen > g_left) {
                char tmp[256];
                int n = llen - g_left;
                if (n > vis_cols) n = vis_cols;
                if (n > 127) n = 127;
                memcpy(tmp, ln + g_left, (size_t)n);
                tmp[n] = '\0';
                minios_canvas_text(text_x, ry + 3, tmp, ui_pri());
            }
            if (llen > g_left && hl_b > hl_a && hl_a >= 0) {
                int n = llen - g_left;
                if (n > vis_cols) n = vis_cols;
                if (n > 127) n = 127;
                int va = hl_a - g_left, vb = hl_b - g_left;
                if (va < 0) va = 0;
                if (vb > n) vb = n;
                if (vb > va) {
                    char stmp[256];
                    int sn = vb - va;
                    memcpy(stmp, ln + g_left + va, (size_t)sn);
                    stmp[sn] = '\0';
                    minios_canvas_text(text_x + va * UI_CHAR_W, ry + 3, stmp, ui_sel_fg());
                }
            }
        }

        /* Draw caret when editor is active */
        if (g_row >= g_top && g_row < g_top + vis_rows &&
            g_col >= g_left && g_col <= g_left + vis_cols) {
            int cx = text_x + (g_col - g_left) * UI_CHAR_W;
            int cy = text_y + (g_row - g_top) * LINE_H + 1;
            uint32_t ccol = (cur_theme == 3) ? UI_COL_CL_DARK : ui_accent();
            if (cx >= text_x && cx < ed_x + ed_w - 3)
                minios_canvas_rect(cx, cy, 2, LINE_H - 2, ccol);
        }

        /* 5. Vertical & Horizontal Scrollbars + Corner Box */
        ui_scrollbar_v(&ui, 70, ed_w, ed_y, ed_h, g_nlines, vis_rows, &g_top);
        int max_cols = max_line_length() + 4;
        if (max_cols < vis_cols) max_cols = vis_cols;
        ui_scrollbar_h(&ui, 71, 0, ed_y + ed_h, ed_w, max_cols, vis_cols, &g_left);
        minios_canvas_rect(ed_w, ed_y + ed_h, SB_SIZE, SB_SIZE,
                           (cur_theme == 3) ? UI_COL_CL_FACE : ui_surf());

        /* 6. Bottom Status Bar (left: status, right: Ln/Col/Type) */
        int sy = h - STATUS_H;
        ui_statusbar(0, sy, w, STATUS_H, g_status);
        char rinfo[48], nb[12];
        strcpy(rinfo, "Ln ");
        ui_fmt_i32(nb, g_row + 1);
        strcat(rinfo, nb);
        strcat(rinfo, "/");
        ui_fmt_i32(nb, g_nlines);
        strcat(rinfo, nb);
        strcat(rinfo, "  Col ");
        ui_fmt_i32(nb, g_col + 1);
        strcat(rinfo, nb);
        strcat(rinfo, "  [");
        strcat(rinfo, file_kind_tag(g_name));
        strcat(rinfo, "]");
        int rw = (int)strlen(rinfo) * UI_CHAR_W + 12;
        if (w - rw > 140) {
            minios_canvas_rect(w - rw - 4, sy + 2, rw + 2, STATUS_H - 4,
                               (cur_theme == 3) ? UI_COL_CL_FACE : ui_surf());
            minios_canvas_text(w - rw, sy + (STATUS_H - UI_CHAR_H) / 2, rinfo, ui_sec());
        }

        /* 7. Menu Bar Popups (rendered on top of editor) */
        if (open_menu == 0) {
            int mi = ui_menu_popup(&ui, 500, menu_xs[0], MENU_H, 186, k_menu_file, 9);
            if (mi == 0) request_action(&ui, PEND_NEW);
            else if (mi == 1) request_action(&ui, PEND_OPEN);
            else if (mi == 2) save_current();
            else if (mi == 3) {
                ui_file_dlg_open(&g_fdlg, 1, g_name);
                g_modal = MODAL_SAVE_AS;
                ui.dirty = 1;
            } else if (mi == 4) save_and_sync();
            else if (mi == 6) run_current_file();
            else if (mi == 8) request_action(&ui, PEND_EXIT);
        } else if (open_menu == 1) {
            int mi = ui_menu_popup(&ui, 501, menu_xs[1], MENU_H, 194, k_menu_edit, 18);
            if (mi == 0) { ed_undo_pop(vis_rows, vis_cols); ui.dirty = 1; }
            else if (mi == 1) { ed_redo_pop(vis_rows, vis_cols); ui.dirty = 1; }
            else if (mi == 2) ed_copy_line();
            else if (mi == 3) { ed_cut_line(); ensure_cursor_visible(vis_rows, vis_cols); }
            else if (mi == 4) ed_paste(vis_rows, vis_cols);
            else if (mi == 5) { ed_select_all(); ensure_cursor_visible(vis_rows, vis_cols); }
            else if (mi == 7) {
                ed_delete_line();
                ensure_cursor_visible(vis_rows, vis_cols);
                strcpy(g_status, "Deleted line");
            } else if (mi == 8) {
                ed_dup_line();
                ensure_cursor_visible(vis_rows, vis_cols);
                strcpy(g_status, "Duplicated line");
            } else if (mi == 9) {
                for (int s = 0; s < 4; s++) ed_insert_char(' ');
                ensure_cursor_visible(vis_rows, vis_cols);
            } else if (mi == 11) {
                ed_clear_sel(); g_row = 0; g_col = 0;
                ensure_cursor_visible(vis_rows, vis_cols);
            } else if (mi == 12) {
                g_row = g_nlines - 1;
                g_col = (int)strlen(g_lines[g_row]);
                ensure_cursor_visible(vis_rows, vis_cols);
            } else if (mi == 14) {
                open_find_window(0);
                ui.dirty = 1;
            } else if (mi == 15) {
                ed_find_next(vis_rows, vis_cols);
                ui.dirty = 1;
            } else if (mi == 16) {
                open_find_window(1);
                ui.dirty = 1;
            } else if (mi == 17) {
                fmt_int(g_prompt_buf, g_row + 1);
                g_modal = MODAL_GOTO;
                ui.dirty = 1;
            }
        } else if (open_menu == 2) {
            const char *vitems[8];
            vitems[0] = g_show_ln ? "[x] Line Numbers" : "[ ] Line Numbers";
            vitems[1] = g_hi_line ? "[x] Highlight Line" : "[ ] Highlight Line";
            vitems[2] = g_syntax ? "[x] Syntax Highlight" : "[ ] Syntax Highlight";
            vitems[3] = "---";
            vitems[4] = "Theme: Slate";
            vitems[5] = "Theme: Midnight";
            vitems[6] = "Theme: Light";
            vitems[7] = "Theme: Classic";
            int mi = ui_menu_popup(&ui, 502, menu_xs[2], MENU_H, 172, vitems, 8);
            if (mi == 0) {
                g_show_ln = !g_show_ln;
                strcpy(g_status, g_show_ln ? "Line numbers: ON" : "Line numbers: OFF");
                ui.dirty = 1;
            } else if (mi == 1) {
                g_hi_line = !g_hi_line;
                strcpy(g_status, g_hi_line ? "Line highlight: ON" : "Line highlight: OFF");
                ui.dirty = 1;
            } else if (mi == 2) {
                g_syntax = !g_syntax;
                strcpy(g_status, g_syntax ? "Syntax highlight: ON" : "Syntax highlight: OFF");
                ui.dirty = 1;
            } else if (mi == 4) {
                minios_kdiag("theme classic"); ui.dirty = 1;
            } else if (mi == 5) {
                minios_kdiag("theme midnight"); ui.dirty = 1;
            } else if (mi == 6) {
                minios_kdiag("theme amber"); ui.dirty = 1;
            } else if (mi == 7) {
                minios_kdiag("theme retro"); ui.dirty = 1;
            }
        }

        if (ui.open_popup_id == 510) {
            int ci = ui_menu_popup(&ui, 510, g_ctx_x, g_ctx_y, 184, k_ctx_edit, 7);
            if (ci == 0) ed_copy_line();
            else if (ci == 1) { ed_cut_line(); ensure_cursor_visible(vis_rows, vis_cols); }
            else if (ci == 2) ed_paste(vis_rows, vis_cols);
            else if (ci == 3) { ed_select_all(); ensure_cursor_visible(vis_rows, vis_cols); }
            else if (ci == 5) { ed_delete_line(); ensure_cursor_visible(vis_rows, vis_cols); strcpy(g_status, "Deleted line"); }
            else if (ci == 6) save_current();
            if (ci >= 0) ui.dirty = 1;
        }

        /* 8. Modal Dialogs (Open / Save As / Unsaved Changes Confirm) */
        ui.modal_active = 0;
        if (g_modal == MODAL_OPEN) {
            int mres = ui_file_dlg_draw(&ui, &g_fdlg, 210);
            if (mres == 1) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                if (g_fdlg.out_path[0])
                    load_file(g_fdlg.out_path);
                ui.dirty = 1;
            } else if (mres == -1) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                strcpy(g_status, "Open cancelled");
                ui.dirty = 1;
            }
        } else if (g_modal == MODAL_SAVE_AS) {
            int mres = ui_file_dlg_draw(&ui, &g_fdlg, 220);
            if (mres == 1) {
                char clean[256];
                normalize_name(clean, sizeof(clean), g_fdlg.out_path);
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                if (clean[0]) {
                    if (g_truncated && ci_eq(clean, g_name)) {
                        strcpy(g_status, "Truncated file: use Save As to avoid data loss");
                    } else if (save_file(clean)) {
                        strcpy(g_name, clean);
                        g_truncated = 0;
                    }
                } else {
                    strcpy(g_status, "Invalid filename");
                }
                ui.dirty = 1;
            } else if (mres == -1) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                strcpy(g_status, "Save As cancelled");
                ui.dirty = 1;
            }
        } else if (g_modal == MODAL_CONFIRM) {
            const char *msg1 = "You have unsaved changes in this file.";
            const char *msg2 = "Discard changes and continue?";
            int mres = ui_modal_confirm(&ui, 230, "Unsaved Changes",
                                        msg1, msg2, "Discard", "Cancel");
            if (mres == 1) {
                int act = g_pending;
                g_pending = PEND_NONE;
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                if (act == PEND_NEW) {
                    reset_buffer("NEW.TXT");
                    strcpy(g_status, "New document: NEW.TXT");
                } else if (act == PEND_OPEN) {
                    ui_file_dlg_open(&g_fdlg, 0, g_name);
                    g_modal = MODAL_OPEN;
                } else if (act == PEND_EXIT) {
                    ui.closed = 1;
                }
                ui.dirty = 1;
            } else if (mres == -1) {
                g_pending = PEND_NONE;
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                strcpy(g_status, "Cancelled");
                ui.dirty = 1;
            }
        } else if (g_modal == MODAL_FIND) {
            int mres = ui_modal_prompt(&ui, 240, "Find",
                                       "Search text (case-insensitive):",
                                       g_prompt_buf, sizeof(g_prompt_buf),
                                       "Find", "Cancel");
            if (mres == 1) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                if (g_prompt_buf[0]) {
                    strncpy(g_find_buf, g_prompt_buf, 63);
                    g_find_buf[63] = '\0';
                    ed_find_next(vis_rows, vis_cols);
                } else {
                    strcpy(g_status, "Find: empty search string");
                }
                ui.dirty = 1;
            } else if (mres == -1) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                strcpy(g_status, "Find cancelled");
                ui.dirty = 1;
            }
        } else if (g_modal == MODAL_REPL_FIND) {
            int mres = ui_modal_prompt(&ui, 242, "Replace",
                                       "Find text (case-insensitive):",
                                       g_prompt_buf, sizeof(g_prompt_buf),
                                       "Next", "Cancel");
            if (mres == 1) {
                if (g_prompt_buf[0]) {
                    strncpy(g_find_buf, g_prompt_buf, 63);
                    g_find_buf[63] = '\0';
                    strcpy(g_prompt_buf, g_repl_buf);
                    g_modal = MODAL_REPL_WITH;
                } else {
                    g_modal = MODAL_NONE;
                    ui.focus_id = 0;
                    strcpy(g_status, "Replace: empty search string");
                }
                ui.dirty = 1;
            } else if (mres == -1) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                strcpy(g_status, "Replace cancelled");
                ui.dirty = 1;
            }
        } else if (g_modal == MODAL_REPL_WITH) {
            int mres = ui_modal_prompt(&ui, 244, "Replace With",
                                       "Replacement text:",
                                       g_prompt_buf, sizeof(g_prompt_buf),
                                       "Replace All", "Cancel");
            if (mres == 1) {
                strncpy(g_repl_buf, g_prompt_buf, 63);
                g_repl_buf[63] = '\0';
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                ed_replace_all(g_find_buf, g_repl_buf);
                ui.dirty = 1;
            } else if (mres == -1) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                strcpy(g_status, "Replace cancelled");
                ui.dirty = 1;
            }
        } else if (g_modal == MODAL_GOTO) {
            int mres = ui_modal_prompt(&ui, 246, "Go to Line",
                                       "Line number:",
                                       g_prompt_buf, sizeof(g_prompt_buf),
                                       "Go", "Cancel");
            if (mres == 1) {
                int ln = 0;
                int i = 0;
                while (g_prompt_buf[i] == ' ' || g_prompt_buf[i] == '\t')
                    i++;
                while (g_prompt_buf[i] >= '0' && g_prompt_buf[i] <= '9') {
                    ln = ln * 10 + (g_prompt_buf[i] - '0');
                    i++;
                }
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                if (ln > 0)
                    ed_goto_line(ln, vis_rows, vis_cols);
                else
                    strcpy(g_status, "Invalid line number");
                ui.dirty = 1;
            } else if (mres == -1) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                strcpy(g_status, "Go to Line cancelled");
                ui.dirty = 1;
            }
        }

        ui_ctx_end_frame(&ui);
    }

    ed_undo_clear();
    if (g_confirm_win) {
        minios_win_destroy(g_confirm_win);
        g_confirm_win = 0;
    }
    if (g_find_win) {
        minios_win_destroy(g_find_win);
        g_find_win = 0;
    }
    if (g_props_win) {
        minios_win_destroy(g_props_win);
        g_props_win = 0;
    }
    (void)minios_canvas_bind(main_win);
    minios_canvas_capture(0);
    minios_canvas_batch(0);
    (void)minios_win_destroy(main_win);
    return 0;
}
