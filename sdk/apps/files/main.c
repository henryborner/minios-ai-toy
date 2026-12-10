/* MiniOS 2.0 Dual-Pane File Explorer (sdk/apps/files/main.c)
 *
 * Upgraded native 32bpp Ring-3 File Explorer built on <ui_kit.h>:
 *   - Top Menu Bar (File | Filter | View) + Quick Action Toolbar
 *   - Category Tabs (All | User RW | Code | Images | Apps)
 *   - Draggable Dual-Pane Split View (ui_splitter_v):
 *       Left:  Multi-column table (Name, Size, Kind) + vertical scrollbar
 *       Right: File inspector + live text/code preview + quick actions
 *   - Modal dialogs: New File (ui_modal_prompt), Rename (ui_modal_prompt),
 *     and Delete confirmation (ui_modal_confirm)
 *   - Double-clicking .TXT/.C/.H/.PY/.SH/.MD opens directly in NOTEPAD.MEX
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

#define MENU_H     22
#define TOOLBAR_H  28
#define TABS_H     24
#define STATUS_H   22
#define ROW_H      20
#define HDR_H      20
#define SB_SIZE    16
#define MAX_FILES  96
#define CAT_COUNT  5

#define PREV_LINES 48
#define PREV_COLS  96

#define MODAL_NONE   0
#define MODAL_NEW    1
#define MODAL_RENAME 2
#define MODAL_DELETE 3
#define MODAL_MKDIR  4
#define MODAL_PROPS  5
#define MODAL_SEARCH 6

struct file_item {
    char name[128];
    uint32_t size;
    uint32_t kind; /* 1 = MiniFS (RO), 2 = RAMFS (RW), 3 = FAT32 file, 4 = FAT32 dir */
};

static struct file_item g_all[MAX_FILES];
static int g_vis[MAX_FILES];
static int g_all_n = 0;
static int g_vis_n = 0;
static minios_win_t g_props_win;
static UiCtx g_props_ui;
static int g_props_dirty;
static int g_cat = 0;
static int g_sel = 0;
static int g_scroll = 0;
static int g_split_x = 310;
static int g_split_init = 0;
static int g_modal = MODAL_NONE;
static char g_prompt_buf[128] = "";
static char g_status[256] = "Ready";
static int g_drive = 0; /* 0 = C:, 1..4 = D:..G: (FAT32) */
static char g_cwd[256] = "C:/";
static int g_hd_mounted = 0;
static int g_vol_mounted[4];
static uint32_t g_vol_free_kb[4];
static uint32_t g_vol_total_kb[4];

/* Clipboard state (copy / cut / paste) */
#define CLIP_NONE 0
#define CLIP_COPY 1
#define CLIP_CUT  2
static int      g_clip_mode = CLIP_NONE;
static char     g_clip_path[256] = "";
static char     g_clip_name[128] = "";
static uint32_t g_clip_kind = 0;

/* Sort / search state */
static int  g_sort_col = 0;   /* 0=Name, 1=Size, 2=Kind */
static int  g_sort_asc = 1;   /* 1=Asc, 0=Desc */
static char g_search_buf[64] = "";

/* Cached live preview for selected file */
static char g_prev_name[256] = "";
static int g_prev_is_text = 0;
static int g_prev_nlines = 0;
static char g_prev_lines[PREV_LINES][PREV_COLS];

/* Preview modes: text, 128-byte hex dump, or P6-PPM thumbnail */
#define PREV_NONE 0
#define PREV_TEXT 1
#define PREV_HEX  2
#define PREV_PPM  3
#define PPM_MAX_W 160
#define PPM_MAX_H 120

static int       g_prev_mode = PREV_NONE;
static int       g_ppm_w = 0, g_ppm_h = 0;         /* thumbnail size */
static int       g_ppm_src_w = 0, g_ppm_src_h = 0; /* original image size */
static uint32_t *g_ppm_pix = NULL;                 /* PPM_MAX_W*PPM_MAX_H XRGB8888 */

static const char k_hexd[17] = "0123456789ABCDEF";

static const char *const k_menus[3] = { "File", "Filter", "View" };
static const char *const k_menu_file[17] = {
    "Open\tEnter",
    "Edit in Notepad\tE",
    "Hex View\tX",
    "---",
    "New File...\tN",
    "New Folder...\tK",
    "Copy to Desktop",
    "Copy\tC",
    "Cut\tM",
    "Paste\tV",
    "Properties...",
    "Rename...\tR",
    "Delete...\tDel",
    "---",
    "Sync Floppy\tS",
    "Refresh\tF",
    "Exit\tEsc"
};
static const char *const k_cats[CAT_COUNT] = {
    "All", "User RW", "Code", "Images", "Apps"
};
static const char *const k_tcols[3] = { "Name", "Size", "Kind" };
static const char *const k_ctx_file[11] = {
    "Open\tEnter", "Edit in Notepad\tE", "Hex View\tX", "---",
    "Copy to Desktop", "Copy\tC", "Cut\tM", "Paste\tV",
    "Properties...", "Rename...\tR", "Delete...\tDel"
};
static int g_ctx_x = 0, g_ctx_y = 0;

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

static int ci_eq_str(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'a' && ca <= 'z') ca = (char)(ca - 32);
        if (cb >= 'a' && cb <= 'z') cb = (char)(cb - 32);
        if (ca != cb) return 0;
    }
    return *a == '\0' && *b == '\0';
}

/* Case-insensitive full-path equality that treats '\\' and '/' as the same
 * separator, matching the FAT/MiniFS lookup semantics. */
static int ci_path_eq(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a++;
        char cb = *b++;
        if (ca == '\\') ca = '/';
        if (cb == '\\') cb = '/';
        if (ca >= 'a' && ca <= 'z') ca = (char)(ca - 32);
        if (cb >= 'a' && cb <= 'z') cb = (char)(cb - 32);
        if (ca != cb) return 0;
    }
    return *a == '\0' && *b == '\0';
}

static void normalize_name_ex(char *dst, int cap, const char *src, int allow_lfn) {
    int p = 0;
    if (!src || cap <= 0) { if (cap > 0) dst[0] = '\0'; return; }
    while (*src == ' ') src++;
    if (!allow_lfn) {
        while (*src && p < cap - 1 && p < 15) {
            char c = *src++;
            if (c >= 'a' && c <= 'z') c = (char)(c - 32);
            if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                c == '.' || c == '_' || c == '-') {
                dst[p++] = c;
            }
        }
        dst[p] = '\0';
        return;
    }
    while (*src && p < cap - 1) {
        char c = *src++;
        if (c < 32 || c > 126) continue;
        if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|') continue;
        dst[p++] = c;
    }
    while (p > 0 && dst[p - 1] == ' ') p--;
    dst[p] = '\0';
    if (dst[0] == '.' && (dst[1] == '\0' || (dst[1] == '.' && dst[2] == '\0'))) {
        dst[0] = '\0';
        return;
    }
    while (p > 0 && dst[p - 1] == '.') p--;
    while (p > 0 && dst[p - 1] == ' ') p--;
    dst[p] = '\0';
}

static int is_text_file(const char *name) {
    return ends_ci(name, ".TXT") || ends_ci(name, ".C") ||
           ends_ci(name, ".H")   || ends_ci(name, ".PY") ||
           ends_ci(name, ".SH")  || ends_ci(name, ".MD") ||
           ends_ci(name, ".CFG") || ends_ci(name, ".OUT");
}

static int is_rw_kind(uint32_t k) {
    return k == 2u || k == 3u || k == 4u;
}

static void make_full_path(char *out, int cap, const char *name) {
    if (g_drive == 0) {
        int i = 0;
        while (name[i] && i < cap - 1) { out[i] = name[i]; i++; }
        out[i] = '\0';
        return;
    }
    int len = (int)strlen(g_cwd);
    int i = 0;
    while (i < len && i < cap - 1) { out[i] = g_cwd[i]; i++; }
    if (i > 0 && out[i - 1] != '/' && i < cap - 1)
        out[i++] = '/';
    int j = 0;
    while (name[j] && i < cap - 1) { out[i++] = name[j++]; }
    out[i] = '\0';
}

static int file_matches_cat(const struct file_item *it, int cat) {
    if (cat == 0) return 1;
    if (cat == 1) return is_rw_kind(it->kind);
    if (it->kind == 4u) return 0;
    if (cat == 2) return is_text_file(it->name);
    if (cat == 3) return ends_ci(it->name, ".PPM");
    if (cat == 4) return ends_ci(it->name, ".MEX") || ends_ci(it->name, ".BIN");
    return 1;
}

static const char *file_type_label(const char *name, uint32_t kind) {
    if (kind == 4u) return "Folder";
    if (ends_ci(name, ".MEX")) return "App";
    if (ends_ci(name, ".BIN")) return "Bin";
    if (ends_ci(name, ".PPM")) return "Image";
    if (ends_ci(name, ".PY"))  return "Python";
    if (ends_ci(name, ".C") || ends_ci(name, ".H")) return "C Src";
    if (ends_ci(name, ".SH"))  return "Script";
    if (ends_ci(name, ".TXT") || ends_ci(name, ".MD")) return "Text";
    return "File";
}

static void fmt_u32(char *buf, uint32_t v) {
    char tmp[16];
    int n = 0;
    if (v == 0) { buf[0] = '0'; buf[1] = '\0'; return; }
    while (v > 0 && n < 15) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    for (int i = 0; i < n; i++) buf[i] = tmp[n - 1 - i];
    buf[n] = '\0';
}

static void fmt_size(char *buf, uint32_t sz) {
    char nbuf[16];
    if (sz >= 1024u) {
        fmt_u32(nbuf, sz / 1024u);
        strcpy(buf, nbuf); strcat(buf, " KB");
    } else {
        fmt_u32(nbuf, sz);
        strcpy(buf, nbuf); strcat(buf, " B");
    }
}

static const struct file_item *selected_item(void) {
    if (g_vis_n <= 0 || g_sel < 0 || g_sel >= g_vis_n)
        return NULL;
    return &g_all[g_vis[g_sel]];
}

/* MiniCC stdio provides no fgetc(); emulate it with fread. */
static int ppm_getc(FILE *fp) {
    uint8_t b;
    return fread(&b, 1, 1, fp) == 1 ? (int)b : -1;
}

static int ppm_skip_ws(FILE *fp) {
    int c;
    for (;;) {
        c = ppm_getc(fp);
        if (c == '#') {
            while (c != EOF && c != '\n') c = ppm_getc(fp);
        } else if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            continue;
        } else {
            return c;
        }
    }
}

/* Parse one decimal header field; *term receives the delimiter that ended it. */
static int ppm_read_int(FILE *fp, int *out, int *term) {
    int c = ppm_skip_ws(fp);
    int v = 0;
    if (c < '0' || c > '9') return 0;
    while (c >= '0' && c <= '9') {
        v = v * 10 + (c - '0');
        if (v > 100000) v = 100000;
        c = ppm_getc(fp);
    }
    *out = v;
    if (term) *term = c;
    return 1;
}

/* Build an aspect-fit P6 thumbnail (<=160x120) into g_ppm_pix. */
static int load_ppm_thumb(const char *full_path) {
    FILE *fp = fopen(full_path, "rb");
    int sw = 0, sh = 0, mv = 0, term = 0;
    if (!fp) return 0;
    if (ppm_getc(fp) != 'P' || ppm_getc(fp) != '6') { fclose(fp); return 0; }
    if (!ppm_read_int(fp, &sw, &term)) { fclose(fp); return 0; }
    if (!ppm_read_int(fp, &sh, &term)) { fclose(fp); return 0; }
    if (!ppm_read_int(fp, &mv, &term)) { fclose(fp); return 0; }
    if (sw < 1 || sw > 2048 || sh < 1 || sh > 2048 || mv != 255) {
        fclose(fp);
        return 0;
    }
    if (term == '\r') (void)ppm_getc(fp); /* swallow LF of a CRLF header end */
    long pix_off = ftell(fp);
    if (pix_off < 0) { fclose(fp); return 0; }

    int tw, th;
    if (sw <= PPM_MAX_W && sh <= PPM_MAX_H) {
        tw = sw; th = sh;                       /* small image: no upscale */
    } else if (sw * PPM_MAX_H >= sh * PPM_MAX_W) {
        tw = PPM_MAX_W;
        th = (sh * PPM_MAX_W) / sw;
    } else {
        th = PPM_MAX_H;
        tw = (sw * PPM_MAX_H) / sh;
    }
    if (tw < 1) tw = 1;
    if (th < 1) th = 1;
    if (tw > PPM_MAX_W) tw = PPM_MAX_W;
    if (th > PPM_MAX_H) th = PPM_MAX_H;

    if (!g_ppm_pix) {
        g_ppm_pix = (uint32_t *)malloc((size_t)PPM_MAX_W * PPM_MAX_H * 4u);
        if (!g_ppm_pix) { fclose(fp); return 0; }
    }
    uint8_t *line = (uint8_t *)malloc((size_t)sw * 3u);
    if (!line) { fclose(fp); return 0; }

    int ty;
    for (ty = 0; ty < th; ty++) {
        int sy = (ty * sh) / th;
        size_t need = (size_t)sw * 3u;
        if (fseek(fp, pix_off + (long)sy * (long)sw * 3L, SEEK_SET) != 0) break;
        if (fread(line, 1, need, fp) != need) break;
        uint32_t *rowp = g_ppm_pix + ty * tw;
        for (int tx = 0; tx < tw; tx++) {
            int p = ((tx * sw) / tw) * 3;
            uint32_t r = line[p];
            uint32_t g = line[p + 1];
            uint32_t b = line[p + 2];
            rowp[tx] = (r << 16) | (g << 8) | b;
        }
    }
    /* Truncated file: paint the rest black instead of leaving garbage. */
    for (; ty < th; ty++) {
        uint32_t *rowp = g_ppm_pix + ty * tw;
        for (int tx = 0; tx < tw; tx++) rowp[tx] = 0u;
    }
    free(line);
    fclose(fp);
    g_ppm_w = tw;
    g_ppm_h = th;
    g_ppm_src_w = sw;
    g_ppm_src_h = sh;
    return 1;
}

/* First 64 bytes as a compact 4-bytes-per-line hex + ASCII dump (16 lines max). */
static void load_hex_preview(const char *full_path) {
    uint8_t tmp[64];
    int n = 0, rows, r, k;
    FILE *fp = fopen(full_path, "rb");
    g_prev_nlines = 0;
    if (fp) {
        n = (int)fread(tmp, 1, sizeof(tmp), fp);
        fclose(fp);
    }
    rows = (n + 3) / 4;
    if (rows > 16) rows = 16;
    for (r = 0; r < rows; r++) {
        char *ln = g_prev_lines[r];
        int p = 0, off = r * 4;
        ln[p++] = k_hexd[(off >> 12) & 15];
        ln[p++] = k_hexd[(off >> 8) & 15];
        ln[p++] = k_hexd[(off >> 4) & 15];
        ln[p++] = k_hexd[off & 15];
        ln[p++] = ':';
        ln[p++] = ' ';
        for (k = 0; k < 4; k++) {
            int o = off + k;
            if (o < n) {
                uint32_t v = tmp[o];
                ln[p++] = k_hexd[(v >> 4) & 15];
                ln[p++] = k_hexd[v & 15];
            } else {
                ln[p++] = ' ';
                ln[p++] = ' ';
            }
            ln[p++] = ' ';
        }
        ln[p++] = '|';
        for (k = 0; k < 4; k++) {
            int o = off + k;
            char ch = '.';
            if (o < n && tmp[o] >= 32 && tmp[o] < 127) ch = (char)tmp[o];
            ln[p++] = ch;
        }
        ln[p] = '\0';
    }
    g_prev_nlines = rows;
    g_prev_is_text = 0;
}

static void load_preview(int force) {
    const struct file_item *it = selected_item();
    if (!it) {
        g_prev_name[0] = '\0';
        g_prev_is_text = 0;
        g_prev_nlines = 0;
        g_prev_mode = PREV_NONE;
        return;
    }
    char full[256];
    make_full_path(full, sizeof(full), it->name);
    if (!force && strcmp(g_prev_name, full) == 0)
        return;
    strcpy(g_prev_name, full);
    g_prev_nlines = 0;
    if (it->kind == 4u) {
        g_prev_is_text = 0;
        g_prev_mode = PREV_NONE;
        return;
    }
    if (is_text_file(it->name)) {
        g_prev_is_text = 1;
        g_prev_mode = PREV_TEXT;

        FILE *fp = fopen(full, "rb");
        if (!fp)
            return;
        static char buf[4096];
        size_t n = fread(buf, 1, sizeof(buf), fp);
        fclose(fp);

        int row = 0, col = 0;
        g_prev_lines[0][0] = '\0';
        for (size_t i = 0; i < n && row < PREV_LINES; i++) {
            char ch = buf[i];
            if (ch == '\r') continue;
            if (ch == '\n') {
                g_prev_lines[row][col] = '\0';
                row++;
                col = 0;
                if (row < PREV_LINES) g_prev_lines[row][0] = '\0';
            } else if (ch == '\t') {
                for (int s = 0; s < 2 && col < PREV_COLS - 1; s++)
                    g_prev_lines[row][col++] = ' ';
                g_prev_lines[row][col] = '\0';
            } else if ((unsigned char)ch >= 32 && (unsigned char)ch < 127) {
                if (col < PREV_COLS - 1) {
                    g_prev_lines[row][col++] = ch;
                    g_prev_lines[row][col] = '\0';
                }
            }
        }
        g_prev_nlines = (row < PREV_LINES) ? (row + 1) : PREV_LINES;
        if (g_prev_nlines > 1 && g_prev_lines[g_prev_nlines - 1][0] == '\0')
            g_prev_nlines--;
        return;
    }

    g_prev_is_text = 0;
    if (ends_ci(it->name, ".PPM") && load_ppm_thumb(full)) {
        g_prev_mode = PREV_PPM;
        return;
    }
    load_hex_preview(full);
    g_prev_mode = PREV_HEX;
}

static int ci_lower_ch(int c) {
    if (c >= 'A' && c <= 'Z') return c + 32;
    return c;
}

static int ci_contains(const char *hay, const char *needle) {
    if (!needle || needle[0] == '\0') return 1;
    int nlen = (int)strlen(needle);
    if (nlen <= 0) return 1;
    for (int i = 0; hay[i]; i++) {
        int j = 0;
        while (j < nlen && hay[i + j] &&
               ci_lower_ch((unsigned char)hay[i + j]) ==
               ci_lower_ch((unsigned char)needle[j]))
            j++;
        if (j == nlen) return 1;
    }
    return 0;
}

static int cmp_name_ci(const char *a, const char *b) {
    while (*a && *b) {
        int ca = ci_lower_ch((unsigned char)*a);
        int cb = ci_lower_ch((unsigned char)*b);
        if (ca != cb) return (ca < cb) ? -1 : 1;
        a++; b++;
    }
    if (*a) return 1;
    if (*b) return -1;
    return 0;
}

/* Directories always sort first, regardless of ascending/descending. */
static int cmp_file_idx(int ia, int ib) {
    const struct file_item *a = &g_all[ia];
    const struct file_item *b = &g_all[ib];
    int da = (a->kind == 4u);
    int db = (b->kind == 4u);
    if (da != db) return da ? -1 : 1;
    int r = 0;
    if (g_sort_col == 0) {
        r = cmp_name_ci(a->name, b->name);
    } else if (g_sort_col == 1) {
        if (a->size < b->size) r = -1;
        else if (a->size > b->size) r = 1;
        else r = cmp_name_ci(a->name, b->name);
    } else {
        r = strcmp(file_type_label(a->name, a->kind),
                   file_type_label(b->name, b->kind));
        if (r == 0) r = cmp_name_ci(a->name, b->name);
    }
    if (!g_sort_asc) r = -r;
    return r;
}

static void rebuild_filter(void) {
    char prev_name[128];
    prev_name[0] = '\0';
    if (g_vis_n > 0 && g_sel >= 0 && g_sel < g_vis_n)
        strcpy(prev_name, g_all[g_vis[g_sel]].name);

    g_vis_n = 0;
    for (int i = 0; i < g_all_n; i++) {
        if (file_matches_cat(&g_all[i], g_cat) &&
            ci_contains(g_all[i].name, g_search_buf))
            g_vis[g_vis_n++] = i;
    }

    /* Insertion sort by sort column (stable, folders first). */
    for (int i = 1; i < g_vis_n; i++) {
        int key = g_vis[i];
        int j = i - 1;
        while (j >= 0 && cmp_file_idx(g_vis[j], key) > 0) {
            g_vis[j + 1] = g_vis[j];
            j--;
        }
        g_vis[j + 1] = key;
    }

    g_sel = 0;
    if (prev_name[0]) {
        for (int i = 0; i < g_vis_n; i++) {
            if (strcmp(g_all[g_vis[i]].name, prev_name) == 0) {
                g_sel = i;
                break;
            }
        }
    }
    if (g_sel >= g_vis_n) g_sel = g_vis_n - 1;
    if (g_sel < 0) g_sel = 0;
    if (g_scroll > g_sel) g_scroll = g_sel;
    if (g_scroll < 0) g_scroll = 0;
    load_preview(1);
}

static void update_win_title(void) {
    char title[160];
    strcpy(title, "Files - ");
    int len = (int)strlen(g_cwd);
    const char *p = g_cwd;
    if (len > 32) p += (len - 32);
    strcat(title, p);
    if (g_search_buf[0]) {
        strcat(title, " [? ");
        strcat(title, g_search_buf);
        strcat(title, "]");
    }
    minios_canvas_set_title(title);
}

static void reload_files(const char *select_name) {
    struct minios_diskinfo di;
    for (uint32_t v = 0; v < 4u; v++) {
        if (minios_disk_info_vol(v, &di) == 0 && di.mounted) {
            g_vol_mounted[v] = 1;
            g_vol_free_kb[v] = di.free_kb;
            g_vol_total_kb[v] = di.total_kb;
        } else {
            g_vol_mounted[v] = 0;
            g_vol_free_kb[v] = 0;
            g_vol_total_kb[v] = 0;
        }
    }
    g_hd_mounted = g_vol_mounted[0];
    if (g_drive >= 1 && (g_drive > 4 || !g_vol_mounted[g_drive - 1])) {
        g_drive = 0;
        strcpy(g_cwd, "C:/");
    }
    update_win_title();

    g_all_n = 0;
    struct minios_dirent de;
    for (uint32_t i = 0; i < MAX_FILES; i++) {
        int r = (g_drive >= 1) ? minios_readdir_path(g_cwd, i, &de)
                               : minios_readdir(i, &de);
        if (r <= 0) break;
        memcpy(g_all[g_all_n].name, de.name, 128);
        g_all[g_all_n].name[127] = '\0';
        g_all[g_all_n].size = de.size;
        g_all[g_all_n].kind = de.kind;
        g_all_n++;
    }
    if (g_drive >= 1 && g_all_n > 1) {
        for (int i = 0; i < g_all_n; i++) {
            for (int j = i + 1; j < g_all_n; j++) {
                int di_dir = (g_all[i].kind == 4u);
                int dj_dir = (g_all[j].kind == 4u);
                if (dj_dir && !di_dir) {
                    struct file_item tmp = g_all[i];
                    g_all[i] = g_all[j];
                    g_all[j] = tmp;
                }
            }
        }
    }
    rebuild_filter();
    if (select_name && select_name[0]) {
        for (int i = 0; i < g_vis_n; i++) {
            if (strcmp(g_all[g_vis[i]].name, select_name) == 0) {
                g_sel = i;
                break;
            }
        }
    }
    load_preview(1);
}

static void spawn_bg2(const char *prog, const char *arg1, const char *arg2) {
    const char *argv[3];
    struct minios_spawn_req req;
    memset(&req, 0, sizeof(req));
    argv[0] = prog;
    argv[1] = arg1;
    argv[2] = arg2;
    req.name = prog;
    req.argv = argv;
    req.argc = arg2 ? 3u : (arg1 ? 2u : 1u);
    req.console_id = -1;
    req.pipe_in = -1;
    req.pipe_out = -1;
    req.flags = MINIOS_SPAWN_BG;
    minios_spawn_ex(&req);
}

static void spawn_bg(const char *prog, const char *arg1) {
    spawn_bg2(prog, arg1, NULL);
}

static void go_drive(int drv) {
    if (drv < 0 || drv > 4) return;
    if (drv >= 1 && !g_vol_mounted[drv - 1]) return;
    g_drive = drv;
    if (drv == 0) {
        strcpy(g_cwd, "C:/");
    } else {
        g_cwd[0] = (char)('D' + drv - 1);
        g_cwd[1] = ':';
        g_cwd[2] = '/';
        g_cwd[3] = '\0';
    }
    g_cat = 0;
    g_sel = 0;
    g_scroll = 0;
    reload_files(NULL);
    if (drv == 0)
        strcpy(g_status, "Switched to C:/ (MiniFS/RAMFS)");
    else
        snprintf(g_status, sizeof(g_status), "Switched to %c:/ (FAT32)", (char)('D' + drv - 1));
}

static void go_up(void) {
    if (g_drive < 1 || g_cwd[3] == '\0') return;
    int len = (int)strlen(g_cwd);
    while (len > 3 && g_cwd[len - 1] == '/') len--;
    while (len > 3 && g_cwd[len - 1] != '/') len--;
    if (len <= 3) {
        g_cwd[3] = '\0';
    } else {
        g_cwd[len - 1] = '\0';
    }
    g_sel = 0;
    g_scroll = 0;
    reload_files(NULL);
    snprintf(g_status, sizeof(g_status), "Dir: %s", g_cwd);
}

static void open_selected(int mode) {
    const struct file_item *it = selected_item();
    if (!it) return;
    char full[256];
    make_full_path(full, sizeof(full), it->name);
    if (it->kind == 4u) {
        strcpy(g_cwd, full);
        g_cat = 0;
        g_sel = 0;
        g_scroll = 0;
        reload_files(NULL);
        snprintf(g_status, sizeof(g_status), "Dir: %s", g_cwd);
        return;
    }
    if (mode == 2) {
        spawn_bg("XXD.MEX", full);
        snprintf(g_status, sizeof(g_status), "Hex view: %s", full);
        return;
    }
    if (mode == 1) {
        spawn_bg("NOTEPAD.MEX", full);
        snprintf(g_status, sizeof(g_status), "Opened in Notepad: %s", full);
        return;
    }
    if (ends_ci(it->name, ".PPM")) {
        spawn_bg("PAINT.MEX", full);
        snprintf(g_status, sizeof(g_status), "Opened in Paint: %s", full);
    } else if (ends_ci(it->name, ".WAV")) {
        spawn_bg2("PLAY.MEX", "-g", full);
        snprintf(g_status, sizeof(g_status), "Playing audio: %s", full);
    } else if (ends_ci(it->name, ".MEX")) {
        spawn_bg(full, NULL);
        snprintf(g_status, sizeof(g_status), "Launched: %s", full);
    } else if (is_text_file(it->name)) {
        spawn_bg("NOTEPAD.MEX", full);
        snprintf(g_status, sizeof(g_status), "Opened in Notepad: %s", full);
    } else {
        spawn_bg("XXD.MEX", full);
        snprintf(g_status, sizeof(g_status), "Hex view: %s", full);
    }
}

static void create_new_file(const char *raw) {
    char clean[128];
    normalize_name_ex(clean, sizeof(clean), raw, g_drive >= 1);
    if (!clean[0]) {
        strcpy(g_status, "Invalid filename");
        return;
    }
    char full[256];
    make_full_path(full, sizeof(full), clean);
    FILE *fp = fopen(full, "wb");
    if (!fp) {
        snprintf(g_status, sizeof(g_status), "Create failed: %s", full);
        return;
    }
    fclose(fp);
    reload_files(clean);
    snprintf(g_status, sizeof(g_status), "Created %s", full);
}

static void create_new_dir(const char *raw) {
    if (g_drive < 1) {
        strcpy(g_status, "Folders are only supported on FAT32 drives (D:-G:)");
        return;
    }
    char clean[128];
    normalize_name_ex(clean, sizeof(clean), raw, 1);
    if (!clean[0]) {
        strcpy(g_status, "Invalid folder name");
        return;
    }
    char full[256];
    make_full_path(full, sizeof(full), clean);
    if (minios_mkdir(full) != 0) {
        snprintf(g_status, sizeof(g_status), "Mkdir failed: %s", full);
        return;
    }
    reload_files(clean);
    snprintf(g_status, sizeof(g_status), "Created folder %s", full);
}

static void rename_selected(const char *raw_new) {
    const struct file_item *it = selected_item();
    if (!it) return;
    if (!is_rw_kind(it->kind)) {
        strcpy(g_status, "Cannot rename read-only MiniFS file");
        return;
    }
    char dst[128];
    normalize_name_ex(dst, sizeof(dst), raw_new, g_drive >= 1);
    if (!dst[0] || strcmp(dst, it->name) == 0) {
        strcpy(g_status, "Rename unchanged");
        return;
    }
    char old_nm[128], src_full[256], dst_full[256];
    strcpy(old_nm, it->name);
    make_full_path(src_full, sizeof(src_full), old_nm);
    make_full_path(dst_full, sizeof(dst_full), dst);

    if (rename(src_full, dst_full) != 0) {
        strcpy(g_status, "Rename failed");
        return;
    }
    reload_files(dst);
    snprintf(g_status, sizeof(g_status), "Renamed %s -> %s", old_nm, dst);
}

static void delete_selected_confirmed(void) {
    const struct file_item *it = selected_item();
    if (!it || !is_rw_kind(it->kind)) {
        strcpy(g_status, "Read-only MiniFS file");
        return;
    }
    char nm[128], full[256];
    uint32_t k = it->kind;
    strcpy(nm, it->name);
    make_full_path(full, sizeof(full), nm);
    int r = (k == 4u) ? minios_rmdir(full) : remove(full);
    if (r == 0) {
        reload_files(NULL);
        snprintf(g_status, sizeof(g_status), "Deleted %s", nm);
    } else {
        strcpy(g_status, k == 4u ? "Rmdir failed (not empty?)" : "Delete failed");
    }
}

static void trigger_rename(UiCtx *u) {
    const struct file_item *it = selected_item();
    if (!it) return;
    if (!is_rw_kind(it->kind)) {
        strcpy(g_status, "Read-only MiniFS file (cannot rename)");
        u->dirty = 1;
        return;
    }
    strcpy(g_prompt_buf, it->name);
    g_modal = MODAL_RENAME;
    u->dirty = 1;
}

static void trigger_delete(UiCtx *u) {
    const struct file_item *it = selected_item();
    if (!it) return;
    if (!is_rw_kind(it->kind)) {
        strcpy(g_status, "Read-only MiniFS file (cannot delete)");
        u->dirty = 1;
        return;
    }
    g_modal = MODAL_DELETE;
    u->dirty = 1;
}

static void copy_str_bounded(char *dst, int cap, const char *src) {
    int i = 0;
    if (cap <= 0) return;
    while (src[i] && i < cap - 1) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static int copy_file_stream(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb");
    if (!in) return 0;
    FILE *out = fopen(dst, "wb");
    if (!out) { fclose(in); return 0; }
    uint8_t *buf = (uint8_t *)malloc(4096);
    if (!buf) { fclose(in); fclose(out); return 0; }
    int ok = 1;
    for (;;) {
        size_t n = fread(buf, 1, 4096, in);
        if (n == 0) break;
        if (fwrite(buf, 1, n, out) != n) { ok = 0; break; }
    }
    free(buf);
    fclose(in);
    if (fclose(out) != 0) ok = 0;
    return ok;
}

/* Build a non-clobbering destination file name in the current directory. */
static void make_copy_dest_name(char *out, int cap, const char *base_name, int dst_drive) {
    char cand[160];
    char full[256];
    struct minios_stat st;
    int n;
    if (cap <= 0) return;
    out[0] = '\0';
    if (dst_drive >= 1) {
        for (n = 1; n <= 9; n++) {
            if (n == 1) snprintf(cand, sizeof(cand), "COPY_%s", base_name);
            else snprintf(cand, sizeof(cand), "COPY%d_%s", n, base_name);
            make_full_path(full, sizeof(full), cand);
            if (minios_stat(full, &st) < 0) {
                copy_str_bounded(out, cap, cand);
                return;
            }
        }
        return;
    }
    {
        char base[20], stem[20], ext[20], pre[8];
        int bl, dot, i, el, p;
        normalize_name_ex(base, sizeof(base), base_name, 0);
        if (!base[0]) { copy_str_bounded(out, cap, "COPY"); return; }
        bl = (int)strlen(base);
        dot = -1;
        for (i = bl - 1; i > 0; i--) {
            if (base[i] == '.') { dot = i; break; }
        }
        if (dot > 0) {
            for (i = 0; i < dot; i++) stem[i] = base[i];
            stem[dot] = '\0';
            for (i = dot; base[i]; i++) ext[i - dot] = base[i];
            ext[bl - dot] = '\0';
        } else {
            copy_str_bounded(stem, sizeof(stem), base);
            ext[0] = '\0';
        }
        for (n = 1; n <= 9; n++) {
            snprintf(pre, sizeof(pre), "CP%d_", n);
            el = (int)strlen(ext);
            p = 0;
            for (i = 0; pre[i] && p < 15; i++) cand[p++] = pre[i];
            for (i = 0; stem[i] && p < 15 - el; i++) cand[p++] = stem[i];
            for (i = 0; ext[i] && p < 15; i++) cand[p++] = ext[i];
            cand[p] = '\0';
            make_full_path(full, sizeof(full), cand);
            if (minios_stat(full, &st) < 0) {
                copy_str_bounded(out, cap, cand);
                return;
            }
        }
    }
}

static void trigger_copy(int is_cut) {
    const struct file_item *it = selected_item();
    if (!it) { strcpy(g_status, "No file selected"); return; }
    if (is_cut && !is_rw_kind(it->kind)) {
        strcpy(g_status, "Read-only file cannot be cut");
        return;
    }
    if (!is_cut && it->kind == 4u) {
        strcpy(g_status, "Folder copy not supported (use Cut/Move)");
        return;
    }
    g_clip_mode = is_cut ? CLIP_CUT : CLIP_COPY;
    make_full_path(g_clip_path, (int)sizeof(g_clip_path), it->name);
    copy_str_bounded(g_clip_name, (int)sizeof(g_clip_name), it->name);
    g_clip_kind = it->kind;
    snprintf(g_status, sizeof(g_status), "%s: %s (press V to paste)",
             is_cut ? "Cut" : "Copied", it->name);
}

static void paste_clipboard(void) {
    struct minios_stat st;
    char dst_name[128];
    char dst_full[256];
    if (g_clip_mode == CLIP_NONE) { strcpy(g_status, "Clipboard is empty"); return; }
    int src_drv = (g_clip_path[0] >= 'D' && g_clip_path[0] <= 'G' && g_clip_path[1] == ':')
                      ? (g_clip_path[0] - 'D' + 1) : 0;
    int dst_drv = g_drive;

    if (g_clip_kind == 4u && g_clip_mode == CLIP_CUT) {
        int pl = (int)strlen(g_clip_path);
        if (!(src_drv >= 1 && src_drv == dst_drv)) {
            strcpy(g_status, "Folder move requires the same drive");
            return;
        }
        if (strncmp(g_cwd, g_clip_path, (size_t)pl) == 0 &&
            (g_cwd[pl] == '\0' || g_cwd[pl] == '/')) {
            strcpy(g_status, "Cannot move a folder into itself");
            return;
        }
        copy_str_bounded(dst_name, (int)sizeof(dst_name), g_clip_name);
        make_full_path(dst_full, (int)sizeof(dst_full), dst_name);
        if (ci_path_eq(g_clip_path, dst_full)) {
            g_clip_mode = CLIP_NONE;
            strcpy(g_status, "Same location");
            return;
        }
        if (minios_stat(dst_full, &st) == 0) {
            strcpy(g_status, "Target already exists");
            return;
        }
        if (rename(g_clip_path, dst_full) == 0) {
            g_clip_mode = CLIP_NONE;
            reload_files(dst_name);
            snprintf(g_status, sizeof(g_status), "Moved: %s", dst_name);
        } else {
            strcpy(g_status, "Move failed");
        }
        return;
    }

    if (dst_drv == 0) normalize_name_ex(dst_name, 16, g_clip_name, 0);
    else copy_str_bounded(dst_name, (int)sizeof(dst_name), g_clip_name);
    if (!dst_name[0]) { strcpy(g_status, "Invalid destination name"); return; }
    make_full_path(dst_full, (int)sizeof(dst_full), dst_name);

    if (g_clip_mode == CLIP_CUT && src_drv == dst_drv) {
        if (ci_path_eq(g_clip_path, dst_full)) {
            g_clip_mode = CLIP_NONE;
            strcpy(g_status, "Same location");
            return;
        }
        if (minios_stat(dst_full, &st) == 0) {
            strcpy(g_status, "Target already exists");
            return;
        }
        if (rename(g_clip_path, dst_full) == 0) {
            g_clip_mode = CLIP_NONE;
            reload_files(dst_name);
            snprintf(g_status, sizeof(g_status), "Moved: %s", dst_name);
        } else {
            strcpy(g_status, "Move failed");
        }
        return;
    }

    if (g_clip_mode == CLIP_COPY) {
        if (ci_path_eq(g_clip_path, dst_full) || minios_stat(dst_full, &st) == 0) {
            make_copy_dest_name(dst_name, (int)sizeof(dst_name), g_clip_name, dst_drv);
            if (!dst_name[0]) { strcpy(g_status, "Cannot create copy name"); return; }
            make_full_path(dst_full, (int)sizeof(dst_full), dst_name);
        }
    } else if (minios_stat(dst_full, &st) == 0) {
        strcpy(g_status, "Target already exists");
        return;
    }
    if (ci_path_eq(g_clip_path, dst_full)) {
        strcpy(g_status, "Source and destination are the same");
        return;
    }
    if (!copy_file_stream(g_clip_path, dst_full)) {
        strcpy(g_status, "Paste failed");
        return;
    }
    if (g_clip_mode == CLIP_CUT) {
        remove(g_clip_path);
        g_clip_mode = CLIP_NONE;
        reload_files(dst_name);
        snprintf(g_status, sizeof(g_status), "Moved: %s", dst_name);
    } else {
        reload_files(dst_name);
        snprintf(g_status, sizeof(g_status), "Pasted: %s", dst_name);
    }
}

static void copy_selected_to_desktop(void) {
    const struct file_item *it = selected_item();
    if (!it) {
        strcpy(g_status, "No file selected");
        return;
    }
    if (!g_hd_mounted) {
        strcpy(g_status, "D: drive not mounted");
        return;
    }
    if (it->kind == 4u) {
        strcpy(g_status, "Cannot copy folder to Desktop");
        return;
    }
    char src[256], dst[256];
    make_full_path(src, (int)sizeof(src), it->name);
    snprintf(dst, sizeof(dst), "D:/DESKTOP/%s", it->name);
    if (ci_path_eq(src, dst)) {
        strcpy(g_status, "File is already on Desktop");
        return;
    }
    (void)minios_mkdir("D:/DESKTOP");
    int ok = copy_file_stream(src, dst);
    if (ok) {
        strcpy(g_status, "Copied to D:/DESKTOP/");
        strcat(g_status, it->name);
        /* No listing refresh is needed: when the current directory *is*
         * D:/DESKTOP the src==dst guard above has already returned, so the
         * destination is never the directory being browsed. The desktop
         * shell picks the new file up through its own 2 s directory poll. */
    } else {
        strcpy(g_status, "Copy to Desktop failed");
    }
}

/* ============================================================================
 * Ring-3 Desktop Shell Mode (`FILES.MEX --desktop`)
 * Shares file operations & launcher dispatch with the File Explorer.
 * ============================================================================ */
#define DESK_SYS_COUNT   7
#define DESK_MAX_ITEMS   32
#define DESK_MAX_SLOTS   48
#define DESK_TILE_W      84
#define DESK_TILE_H      76
#define DESK_STEP_X      96
#define DESK_STEP_Y      86
#define DESK_LAYOUT_PATH "D:/DESKTOP/LAYOUT.CFG"

struct desk_item {
    char name[128];
    uint32_t size;
    uint32_t kind; /* 3 = FAT32 file, 4 = FAT32 dir */
};

struct desk_slot {
    char key[128];
    int col;
    int row;
};

static struct desk_item g_desk[DESK_MAX_ITEMS];
static int g_desk_n = 0;
static uint32_t g_desk_sig = 0;

static struct desk_slot g_slots[DESK_MAX_SLOTS];
static int g_slots_n = 0;
static int g_item_col[DESK_SYS_COUNT + DESK_MAX_ITEMS];
static int g_item_row[DESK_SYS_COUNT + DESK_MAX_ITEMS];
static int g_grid_cols = 10;
static int g_grid_rows = 8;

/* Snapshot of the item targeted by a Delete/Rename modal, captured when the
 * modal opens so confirm never re-indexes g_desk[]/g_item_* after a poll. */
static char g_modal_path[256];
static char g_modal_name[128];
static int  g_modal_is_dir;
static int  g_modal_is_desk;
static int  g_modal_col;
static int  g_modal_row;

static void desk_modal_snapshot(int idx) {
    int di = idx - DESK_SYS_COUNT;
    g_modal_path[0] = '\0';
    g_modal_name[0] = '\0';
    g_modal_is_dir = 0;
    g_modal_is_desk = 0;
    g_modal_col = 0;
    g_modal_row = 0;
    if (di >= 0 && di < g_desk_n) {
        snprintf(g_modal_path, sizeof(g_modal_path), "D:/DESKTOP/%s", g_desk[di].name);
        copy_str_bounded(g_modal_name, (int)sizeof(g_modal_name), g_desk[di].name);
        g_modal_is_dir = (g_desk[di].kind == 4u) ? 1 : 0;
        g_modal_is_desk = 1;
    }
    if (idx >= 0 && idx < DESK_SYS_COUNT + DESK_MAX_ITEMS) {
        g_modal_col = g_item_col[idx];
        g_modal_row = g_item_row[idx];
    }
}

static const char *const k_sys_names[DESK_SYS_COUNT] = {
    "Terminal", "Python", "Files", "Editor", "Paint", "Clock", "System"
};
static const char *const k_sys_bins[DESK_SYS_COUNT] = {
    "SHELL.MEX", "MPY.BIN", "FILES.MEX", "NOTEPAD.MEX", "PAINT.MEX", "CLOCK.MEX", "SETTINGS.MEX"
};
static const char *const k_desk_ctx_blank[10] = {
    "Refresh Desktop",
    "Reset Icon Layout",
    "---",
    "New File (D:/DESKTOP)...",
    "New Folder (D:/DESKTOP)...",
    "---",
    "Open Files",
    "Open Terminal",
    "Display Settings",
    "Theme: Next"
};
static const char *const k_desk_ctx_item[6] = {
    "Open",
    "Edit in Notepad",
    "---",
    "Properties...",
    "Rename...",
    "Delete..."
};
static const char *const k_desk_ctx_sys[3] = {
    "Open",
    "---",
    "Properties..."
};

static void desk_item_key(int idx, char *out) {
    if (idx < DESK_SYS_COUNT) {
        out[0] = '@';
        out[1] = (char)('0' + idx);
        out[2] = '\0';
    } else {
        int di = idx - DESK_SYS_COUNT;
        if (di >= 0 && di < g_desk_n) {
            memcpy(out, g_desk[di].name, 128);
            out[127] = '\0';
        } else {
            out[0] = '\0';
        }
    }
}

static int desk_find_slot(const char *key) {
    for (int i = 0; i < g_slots_n; i++) {
        if (strcmp(g_slots[i].key, key) == 0)
            return i;
    }
    return -1;
}

static void desk_set_slot(const char *key, int col, int row) {
    int idx = desk_find_slot(key);
    if (idx >= 0) {
        g_slots[idx].col = col;
        g_slots[idx].row = row;
        return;
    }
    if (g_slots_n < DESK_MAX_SLOTS) {
        strncpy(g_slots[g_slots_n].key, key, 127);
        g_slots[g_slots_n].key[127] = '\0';
        g_slots[g_slots_n].col = col;
        g_slots[g_slots_n].row = row;
        g_slots_n++;
    }
}

static int desk_load_layout(int *out_theme) {
    g_slots_n = 0;
    struct minios_diskinfo di;
    if (minios_disk_info(&di) != 0 || !di.mounted)
        return 0;
    FILE *fp = fopen(DESK_LAYOUT_PATH, "rb");
    if (!fp) return 0;
    int got_theme = 0;
    char line[192];
    while (fgets(line, (int)sizeof(line), fp)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (p[0] == 'T' && p[1] == ' ') {
            int tv = atoi(p + 2);
            if (tv >= 0 && tv <= 3 && out_theme) {
                *out_theme = tv;
                got_theme = 1;
            }
        } else if (p[0] == 'S' && p[1] == ' ') {
            char *q = p + 2;
            int si = atoi(q);
            char *sp1 = strchr(q, ' ');
            if (sp1) {
                int col = atoi(sp1 + 1);
                char *sp2 = strchr(sp1 + 1, ' ');
                if (sp2 && si >= 0 && si < DESK_SYS_COUNT) {
                    int row = atoi(sp2 + 1);
                    char key[16];
                    key[0] = '@'; key[1] = (char)('0' + si); key[2] = '\0';
                    desk_set_slot(key, col, row);
                }
            }
        } else if (p[0] == 'F' && p[1] == ' ') {
            /* "F <name> <col> <row>" - split from the RIGHT so a D:/DESKTOP
             * entry whose name contains spaces still round-trips. */
            char *q = p + 2;
            int qn = (int)strlen(q);
            while (qn > 0 && (q[qn - 1] == '\n' || q[qn - 1] == '\r' ||
                              q[qn - 1] == ' ' || q[qn - 1] == '\t'))
                q[--qn] = '\0';
            char *sp_row = strrchr(q, ' ');
            if (sp_row) {
                *sp_row = '\0';
                char *sp_col = strrchr(q, ' ');
                if (sp_col) {
                    *sp_col = '\0';
                    int nlen = (int)strlen(q);
                    if (nlen > 0 && nlen < 128) {
                        char key[128];
                        memcpy(key, q, (size_t)nlen);
                        key[nlen] = '\0';
                        desk_set_slot(key, atoi(sp_col + 1), atoi(sp_row + 1));
                    }
                }
            }
        }
    }
    fclose(fp);
    return got_theme;
}

static void desk_save_layout(int theme) {
    struct minios_diskinfo di;
    if (minios_disk_info(&di) != 0 || !di.mounted)
        return;
    (void)minios_mkdir("D:/DESKTOP");
    FILE *fp = fopen(DESK_LAYOUT_PATH, "wb");
    if (!fp) return;
    char line[192];
    int n = snprintf(line, sizeof(line), "T %d\n", theme & 3);
    (void)fwrite(line, 1, (size_t)n, fp);
    int total = DESK_SYS_COUNT + g_desk_n;
    for (int i = 0; i < total; i++) {
        if (i < DESK_SYS_COUNT) {
            n = snprintf(line, sizeof(line), "S %d %d %d\n",
                         i, g_item_col[i], g_item_row[i]);
        } else {
            n = snprintf(line, sizeof(line), "F %s %d %d\n",
                         g_desk[i - DESK_SYS_COUNT].name,
                         g_item_col[i], g_item_row[i]);
        }
        (void)fwrite(line, 1, (size_t)n, fp);
    }
    fclose(fp);
}

/* Drop saved slots whose key no longer exists on the desktop. Without this
 * the fixed-size slot table fills up with stale names after enough
 * create/delete churn and new positions stop being remembered. */
static void desk_prune_slots(void) {
    int total = DESK_SYS_COUNT + g_desk_n;
    int keep = 0;
    for (int i = 0; i < g_slots_n; i++) {
        int alive = 0;
        for (int k = 0; k < total && !alive; k++) {
            char key[128];
            desk_item_key(k, key);
            if (key[0] && strcmp(key, g_slots[i].key) == 0)
                alive = 1;
        }
        if (alive) {
            if (keep != i)
                g_slots[keep] = g_slots[i];
            keep++;
        }
    }
    g_slots_n = keep;
}

static void desk_assign_slots(int w, int h) {
    int cols = (w - 24) / DESK_STEP_X;
    int rows = (h - 24) / DESK_STEP_Y;
    if (cols < 1) cols = 1;
    if (cols > 12) cols = 12;
    if (rows < 1) rows = 1;
    if (rows > 10) rows = 10;
    g_grid_cols = cols;
    g_grid_rows = rows;

    desk_prune_slots();

    uint8_t occ[12][10];
    memset(occ, 0, sizeof(occ));
    int total = DESK_SYS_COUNT + g_desk_n;
    for (int i = 0; i < total; i++) {
        g_item_col[i] = -1;
        g_item_row[i] = -1;
    }

    /* Pass 1: honor saved positions if valid & unoccupied */
    for (int i = 0; i < total; i++) {
        char key[128];
        desk_item_key(i, key);
        int si = desk_find_slot(key);
        if (si >= 0) {
            int c = g_slots[si].col;
            int r = g_slots[si].row;
            if (c >= 0 && c < cols && r >= 0 && r < rows && !occ[c][r]) {
                g_item_col[i] = c;
                g_item_row[i] = r;
                occ[c][r] = 1;
            }
        }
    }

    /* Pass 2: assign remaining icons to free grid slots */
    int sys_cols = (DESK_SYS_COUNT + rows - 1) / rows;
    if (sys_cols >= cols) sys_cols = 0;
    for (int i = 0; i < total; i++) {
        if (g_item_col[i] >= 0) continue;
        int start_c = (i < DESK_SYS_COUNT) ? 0 : sys_cols;
        int placed = 0;
        for (int pass = 0; pass < 2 && !placed; pass++) {
            int c0 = (pass == 0) ? start_c : 0;
            for (int c = c0; c < cols && !placed; c++) {
                for (int r = 0; r < rows && !placed; r++) {
                    if (!occ[c][r]) {
                        g_item_col[i] = c;
                        g_item_row[i] = r;
                        occ[c][r] = 1;
                        placed = 1;
                    }
                }
            }
        }
        if (!placed) {
            g_item_col[i] = 0;
            g_item_row[i] = 0;
        }
    }
}

static void desk_sync_slots_from_grid(void) {
    int total = DESK_SYS_COUNT + g_desk_n;
    for (int i = 0; i < total; i++) {
        char key[128];
        desk_item_key(i, key);
        if (key[0])
            desk_set_slot(key, g_item_col[i], g_item_row[i]);
    }
}

static uint32_t desk_scan_dir(void) {
    struct minios_diskinfo di;
    if (minios_disk_info(&di) != 0 || !di.mounted) {
        g_desk_n = 0;
        return 0;
    }
    int n = 0;
    uint32_t sig = 2166136261u;
    struct minios_dirent de;
    for (uint32_t i = 0; i < DESK_MAX_ITEMS + 4u; i++) {
        if (minios_readdir_path("D:/DESKTOP", i, &de) <= 0)
            break;
        if (ci_eq_str(de.name, "LAYOUT.CFG"))
            continue;
        if (n >= DESK_MAX_ITEMS)
            break;
        memcpy(g_desk[n].name, de.name, 128);
        g_desk[n].name[127] = '\0';
        g_desk[n].size = de.size;
        g_desk[n].kind = de.kind;
        for (int k = 0; g_desk[n].name[k]; k++)
            sig = (sig ^ (uint32_t)(unsigned char)g_desk[n].name[k]) * 16777619u;
        sig ^= de.size ^ (de.kind << 24);
        n++;
    }
    /* Sort folders before files */
    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            if (g_desk[j].kind == 4u && g_desk[i].kind != 4u) {
                struct desk_item tmp = g_desk[i];
                g_desk[i] = g_desk[j];
                g_desk[j] = tmp;
            }
        }
    }
    g_desk_n = n;
    return sig;
}

static void desk_tile_rect(int idx, int *ox, int *oy) {
    *ox = 18 + g_item_col[idx] * DESK_STEP_X;
    *oy = 18 + g_item_row[idx] * DESK_STEP_Y;
}

static int desk_hit_tile(int mx, int my) {
    int total = DESK_SYS_COUNT + g_desk_n;
    for (int i = 0; i < total; i++) {
        int tx, ty;
        desk_tile_rect(i, &tx, &ty);
        if (ui_hit(mx, my, tx, ty, DESK_TILE_W, DESK_TILE_H))
            return i;
    }
    return -1;
}

static void desk_cell_from_xy(int mx, int my, int *oc, int *orow) {
    int c = (mx - 18) / DESK_STEP_X;
    int r = (my - 18) / DESK_STEP_Y;
    if (c < 0) c = 0;
    if (c >= g_grid_cols) c = g_grid_cols - 1;
    if (r < 0) r = 0;
    if (r >= g_grid_rows) r = g_grid_rows - 1;
    *oc = c;
    *orow = r;
}

static void desk_draw_wallpaper(int w, int h, int theme) {
    uint32_t bg = 0x011A4170u;
    uint32_t band1 = 0x011F4B80u;
    uint32_t band2 = 0x01255692u;
    if (theme == 1) {
        bg = 0x010D1626u; band1 = 0x01122038u; band2 = 0x01182A48u;
    } else if (theme == 2) {
        bg = 0x01D8E4F0u; band1 = 0x01CCDCECu; band2 = 0x01C0D4E8u;
    } else if (theme == 3) {
        bg = 0x01008080u; band1 = 0x01008080u; band2 = 0x01008080u;
    }
    minios_canvas_rect(0, 0, w, h, bg);
    if (theme != 3) {
        /* Subtle geometric accent ribbons in bottom-right */
        minios_canvas_rect(w - 320, h - 72, 280, 34, band2);
        minios_canvas_rect(w - 280, h - 116, 240, 30, band1);
        minios_canvas_rect(w - 230, h - 154, 190, 26, band1);
    }
}

static void desk_draw_glyph(int ix, int iy, int idx) {
    if (idx == 0) {
        minios_canvas_rect(ix, iy + 2, 36, 30, 0x011C2430u);
        minios_canvas_rect(ix + 2, iy + 4, 32, 26, 0x01101822u);
        minios_canvas_text(ix + 6, iy + 11, ">_", 0x0138E078u);
    } else if (idx == 1) {
        minios_canvas_rect(ix + 2, iy + 2, 32, 30, 0x012B6CB0u);
        minios_canvas_rect(ix + 8, iy + 8, 20, 9, 0x01F6C945u);
        minios_canvas_rect(ix + 10, iy + 19, 16, 6, 0x01E2E8F0u);
    } else if (idx == 2) {
        minios_canvas_rect(ix + 2, iy + 5, 14, 5, 0x01D69E2Eu);
        minios_canvas_rect(ix + 2, iy + 9, 32, 22, 0x01ECC94Bu);
        minios_canvas_rect(ix + 4, iy + 12, 28, 3, 0x01F6E05Eu);
    } else if (idx == 3) {
        minios_canvas_rect(ix + 5, iy + 2, 26, 30, 0x01F8FAFCu);
        minios_canvas_rect(ix + 9, iy + 8, 18, 2, 0x013B82F6u);
        minios_canvas_rect(ix + 9, iy + 14, 16, 2, 0x0164748Bu);
        minios_canvas_rect(ix + 9, iy + 20, 14, 2, 0x0164748Bu);
    } else if (idx == 4) {
        minios_canvas_rect(ix + 2, iy + 3, 32, 28, 0x01F8FAFCu);
        minios_canvas_rect(ix + 5, iy + 7, 26, 5, 0x01EF4444u);
        minios_canvas_rect(ix + 5, iy + 14, 26, 5, 0x0122C55Eu);
        minios_canvas_rect(ix + 5, iy + 21, 26, 5, 0x013B82F6u);
    } else if (idx == 5) {
        minios_canvas_rect(ix + 4, iy + 3, 28, 28, 0x011E293Bu);
        minios_canvas_rect(ix + 6, iy + 5, 24, 24, 0x01F8FAFCu);
        minios_canvas_rect(ix + 17, iy + 9, 2, 9, 0x011E293Bu);
        minios_canvas_rect(ix + 17, iy + 16, 8, 2, 0x01EF4444u);
    } else if (idx == 6) {
        minios_canvas_rect(ix + 2, iy + 3, 32, 28, 0x011E3A5Fu);
        minios_canvas_rect(ix + 7, iy + 18, 5, 9, 0x0138BDF8u);
        minios_canvas_rect(ix + 15, iy + 12, 5, 15, 0x014ADE80u);
        minios_canvas_rect(ix + 23, iy + 8, 5, 19, 0x01FACC15u);
    } else {
        const struct desk_item *it = &g_desk[idx - DESK_SYS_COUNT];
        if (it->kind == 4u) {
            minios_canvas_rect(ix + 2, iy + 5, 14, 5, 0x01D69E2Eu);
            minios_canvas_rect(ix + 2, iy + 9, 32, 22, 0x01ECC94Bu);
            minios_canvas_rect(ix + 4, iy + 12, 28, 3, 0x01F6E05Eu);
        } else if (ends_ci(it->name, ".MEX") || ends_ci(it->name, ".BIN")) {
            minios_canvas_rect(ix + 3, iy + 4, 30, 26, 0x01334155u);
            minios_canvas_rect(ix + 3, iy + 4, 30, 6, 0x013B82F6u);
            minios_canvas_text(ix + 7, iy + 14, "APP", 0x01E2E8F0u);
        } else if (ends_ci(it->name, ".PPM")) {
            minios_canvas_rect(ix + 3, iy + 4, 30, 26, 0x01F8FAFCu);
            minios_canvas_rect(ix + 6, iy + 8, 24, 6, 0x01F97316u);
            minios_canvas_rect(ix + 6, iy + 16, 24, 6, 0x010EA5E9u);
        } else {
            minios_canvas_rect(ix + 5, iy + 2, 26, 30, 0x01F8FAFCu);
            minios_canvas_rect(ix + 9, iy + 8, 18, 2, 0x012563EBu);
            minios_canvas_rect(ix + 9, iy + 14, 16, 2, 0x0164748Bu);
            minios_canvas_rect(ix + 9, iy + 20, 14, 2, 0x0164748Bu);
        }
    }
}

static void desk_launch_tile(int idx, int edit_mode) {
    if (idx < 0) return;
    if (idx < DESK_SYS_COUNT) {
        if (idx == 0) minios_new_console();
        else if (idx == 1) spawn_bg("MPY.BIN", NULL);
        else if (idx == 2) spawn_bg("FILES.MEX", NULL);
        else if (idx == 3) spawn_bg("NOTEPAD.MEX", NULL);
        else if (idx == 4) spawn_bg("PAINT.MEX", NULL);
        else if (idx == 5) spawn_bg("CLOCK.MEX", NULL);
        else if (idx == 6) spawn_bg("SETTINGS.MEX", NULL);
        return;
    }
    int di = idx - DESK_SYS_COUNT;
    if (di < 0 || di >= g_desk_n) return;
    const struct desk_item *it = &g_desk[di];
    char full[256];
    snprintf(full, sizeof(full), "D:/DESKTOP/%s", it->name);
    if (it->kind == 4u) {
        spawn_bg("FILES.MEX", full);
    } else if (edit_mode || is_text_file(it->name)) {
        spawn_bg("NOTEPAD.MEX", full);
    } else if (ends_ci(it->name, ".PPM")) {
        spawn_bg("PAINT.MEX", full);
    } else if (ends_ci(it->name, ".MEX")) {
        spawn_bg(full, NULL);
    } else {
        spawn_bg("XXD.MEX", full);
    }
}

static int run_desktop(void) {
    if (minios_canvas_open("Desktop") < 0)
        return 1;
    minios_canvas_config(0, 0, 0, 0, MINIOS_CANVAS_DESKTOP);
    minios_canvas_batch(1);
    minios_canvas_capture(0);

    UiCtx ui;
    ui_ctx_init(&ui);
    int saved_theme = 0;
    if (desk_load_layout(&saved_theme)) {
        if (saved_theme == 0) minios_kdiag("theme classic");
        else if (saved_theme == 1) minios_kdiag("theme midnight");
        else if (saved_theme == 2) minios_kdiag("theme amber");
        else if (saved_theme == 3) minios_kdiag("theme retro");
    }
    g_desk_sig = desk_scan_dir();
    desk_assign_slots(ui.w > 0 ? ui.w : 1024, ui.h > 0 ? ui.h : 736);

    int d_sel = -1;
    int d_hov = -1;
    int d_modal = MODAL_NONE;
    int d_ctx_idx = -1;
    int d_ctx_x = 0, d_ctx_y = 0;
    int d_drag_idx = -1;
    int d_drag_active = 0;
    int d_drag_sx = 0, d_drag_sy = 0;
    int d_drop_col = -1, d_drop_row = -1;
    uint32_t last_click_ms = 0;
    int last_click_idx = -1;
    int last_theme = minios_get_theme();
    uint32_t last_poll_ms = minios_ticks_ms();
    int cap_on = 0;

    while (!ui.closed) {
        int need_draw = 0;
        struct minios_canvas_event ev;
        while (minios_canvas_event(&ev) > 0) {
            int prev_dirty = ui.dirty;
            ui_ctx_event(&ui, &ev);
            if (ev.type == MINIOS_EV_RESIZE) {
                desk_assign_slots(ui.w, ui.h);
                need_draw = 1;
            } else if (ev.type == MINIOS_EV_MOUSE_MOVE &&
                       d_modal == MODAL_NONE && ui.open_popup_id == 0) {
                if (d_drag_idx >= 0 && ui.mouse_down) {
                    int dist = abs(ui.mx - d_drag_sx) + abs(ui.my - d_drag_sy);
                    if (!d_drag_active && dist >= 8) {
                        d_drag_active = 1;
                        last_click_idx = -1;
                    }
                    if (d_drag_active) {
                        int tc, tr;
                        desk_cell_from_xy(ui.mx, ui.my, &tc, &tr);
                        if (tc != d_drop_col || tr != d_drop_row) {
                            d_drop_col = tc;
                            d_drop_row = tr;
                            need_draw = 1;
                        } else {
                            ui.dirty = prev_dirty;
                        }
                    } else {
                        ui.dirty = prev_dirty;
                    }
                } else {
                    int nh = desk_hit_tile(ui.mx, ui.my);
                    if (nh != d_hov) {
                        d_hov = nh;
                        need_draw = 1;
                    } else {
                        ui.dirty = prev_dirty;
                    }
                }
            } else {
                need_draw = 1;
            }
        }

        int tnow = minios_get_theme();
        if (tnow != last_theme) {
            last_theme = tnow;
            /* Theme changed from anywhere (desktop menu or Settings), so
             * persist it - otherwise the next desktop start would restore
             * an older LAYOUT.CFG theme and silently override the choice. */
            desk_save_layout(tnow);
            need_draw = 1;
        }

        uint32_t now_ms = minios_ticks_ms();
        if (d_modal == MODAL_NONE && !d_drag_active && ui.open_popup_id == 0 &&
            (uint32_t)(now_ms - last_poll_ms) >= 2000u) {
            last_poll_ms = now_ms;
            uint32_t nsig = desk_scan_dir();
            if (nsig != g_desk_sig) {
                g_desk_sig = nsig;
                desk_assign_slots(ui.w, ui.h);
                if (d_sel >= DESK_SYS_COUNT + g_desk_n) d_sel = -1;
                need_draw = 1;
            }
        }

        int want_cap = (d_modal != MODAL_NONE);
        if (want_cap != cap_on) {
            cap_on = want_cap;
            minios_canvas_capture(cap_on);
        }

        if (!ui.dirty && !need_draw) {
            (void)minios_canvas_wait(250u);
            continue;
        }
        ui.dirty = 1;

        ui_ctx_begin_frame(&ui);
        int w = ui.w;
        int h = ui.h;
        int cur_theme = ui_theme_sync();
        desk_draw_wallpaper(w, h, cur_theme);

        /* Handle clicks & drag-drop when no modal/popup is open */
        if (d_modal == MODAL_NONE && ui.open_popup_id == 0) {
            if (ui.mouse_pressed) {
                int hit = desk_hit_tile(ui.mx, ui.my);
                uint32_t tms = minios_ticks_ms();
                if (hit >= 0 && hit == last_click_idx &&
                    (uint32_t)(tms - last_click_ms) < 400u) {
                    last_click_idx = -1;
                    d_drag_idx = -1;
                    d_drag_active = 0;
                    desk_launch_tile(hit, 0);
                } else {
                    d_sel = hit;
                    last_click_idx = hit;
                    last_click_ms = tms;
                    d_drag_idx = hit;
                    d_drag_active = 0;
                    d_drag_sx = ui.mx;
                    d_drag_sy = ui.my;
                    d_drop_col = (hit >= 0) ? g_item_col[hit] : -1;
                    d_drop_row = (hit >= 0) ? g_item_row[hit] : -1;
                }
            }
            if (ui.mouse_released && d_drag_idx >= 0) {
                if (d_drag_active) {
                    int tc, tr;
                    desk_cell_from_xy(ui.mx, ui.my, &tc, &tr);
                    int total = DESK_SYS_COUNT + g_desk_n;
                    int occ_idx = -1;
                    for (int i = 0; i < total; i++) {
                        if (i != d_drag_idx && g_item_col[i] == tc && g_item_row[i] == tr) {
                            occ_idx = i;
                            break;
                        }
                    }
                    int oc = g_item_col[d_drag_idx];
                    int orow = g_item_row[d_drag_idx];
                    if (tc != oc || tr != orow) {
                        if (occ_idx >= 0) {
                            g_item_col[occ_idx] = oc;
                            g_item_row[occ_idx] = orow;
                        }
                        g_item_col[d_drag_idx] = tc;
                        g_item_row[d_drag_idx] = tr;
                        desk_sync_slots_from_grid();
                        desk_save_layout(cur_theme);
                    }
                }
                d_drag_idx = -1;
                d_drag_active = 0;
                d_drop_col = -1;
                d_drop_row = -1;
                ui.dirty = 1;
            }
            if (ui.mouse_rpressed) {
                d_drag_idx = -1;
                d_drag_active = 0;
                int hit = desk_hit_tile(ui.mx, ui.my);
                d_sel = hit;
                d_ctx_idx = hit;
                d_ctx_x = ui.mx;
                d_ctx_y = ui.my;
                if (d_ctx_x + 228 > w) d_ctx_x = w - 228;
                if (d_ctx_y + 230 > h) d_ctx_y = h - 230;
                if (d_ctx_x < 4) d_ctx_x = 4;
                if (d_ctx_y < 4) d_ctx_y = 4;
                if (hit >= DESK_SYS_COUNT) ui.open_popup_id = 611;
                else if (hit >= 0) ui.open_popup_id = 612;
                else ui.open_popup_id = 610;
                ui.dirty = 1;
            }
        }

        /* Draw all desktop icons (system + D:/DESKTOP/) */
        int total = DESK_SYS_COUNT + g_desk_n;
        uint32_t label_fg = (cur_theme == 2) ? 0x011E293Bu : 0x01F8FAFCu;
        uint32_t sel_bg   = (cur_theme == 2) ? 0x0193C5FDu : 0x012B6CB0u;
        uint32_t hov_bg   = (cur_theme == 2) ? 0x01BFDBFEu : 0x01234E7Au;
        for (int i = 0; i < total; i++) {
            int tx, ty;
            desk_tile_rect(i, &tx, &ty);
            if (tx + DESK_TILE_W > w) continue;
            if (i == d_sel) {
                minios_canvas_rect(tx, ty, DESK_TILE_W, DESK_TILE_H, sel_bg);
            } else if (i == d_hov && !d_drag_active && d_modal == MODAL_NONE && ui.open_popup_id == 0) {
                minios_canvas_rect(tx, ty, DESK_TILE_W, DESK_TILE_H, hov_bg);
            }
            desk_draw_glyph(tx + 24, ty + 8, i);
            const char *lbl = (i < DESK_SYS_COUNT)
                                  ? k_sys_names[i]
                                  : g_desk[i - DESK_SYS_COUNT].name;
            int ll = (int)strlen(lbl);
            if (ll <= 10) {
                int lx = tx + (DESK_TILE_W - ll * UI_CHAR_W) / 2;
                minios_canvas_text(lx, ty + 52, lbl, label_fg);
            } else {
                char line1[12], line2[12];
                int brk = -1;
                for (int k = 10; k >= 4; k--)
                    if (lbl[k] == ' ') { brk = k; break; }
                if (brk < 0) {
                    for (int k = 9; k >= 3; k--) {
                        if (lbl[k] == '.' || lbl[k] == '_' || lbl[k] == '-') {
                            brk = k;
                            break;
                        }
                    }
                }
                if (brk < 0) {
                    brk = (ll + 1) / 2;
                    if (brk > 10) brk = 10;
                }
                memcpy(line1, lbl, (size_t)brk);
                line1[brk] = '\0';
                const char *rest = lbl + brk;
                while (*rest == ' ') rest++;
                int rl = (int)strlen(rest);
                if (rl <= 10) {
                    memcpy(line2, rest, (size_t)rl);
                    line2[rl] = '\0';
                } else {
                    memcpy(line2, rest, 8);
                    line2[8] = '.';
                    line2[9] = '.';
                    line2[10] = '\0';
                }
                int l1 = (int)strlen(line1);
                int l2 = (int)strlen(line2);
                int lx1 = tx + (DESK_TILE_W - l1 * UI_CHAR_W) / 2;
                int lx2 = tx + (DESK_TILE_W - l2 * UI_CHAR_W) / 2;
                minios_canvas_text(lx1, ty + 49, line1, label_fg);
                minios_canvas_text(lx2, ty + 60, line2, label_fg);
            }
        }

        /* Full-name hover tooltip */
        if (d_hov >= DESK_SYS_COUNT && d_hov < total && !d_drag_active &&
            d_modal == MODAL_NONE && ui.open_popup_id == 0) {
            const char *fn = g_desk[d_hov - DESK_SYS_COUNT].name;
            int fnl = (int)strlen(fn);
            if (fnl > 10) {
                int tx, ty;
                desk_tile_rect(d_hov, &tx, &ty);
                int tw = fnl * UI_CHAR_W + 12;
                if (tw > w - 16) tw = w - 16;
                int px = tx;
                if (px + tw > w - 8) px = w - 8 - tw;
                if (px < 8) px = 8;
                int py = ty + DESK_TILE_H + 2;
                if (py + 18 > h - 4) py = ty - 20;
                ui_card(px, py, tw, 18, ui_surf(), ui_accent());
                ui_text_clip(px + 6, py + 5, fn, tw - 12, ui_pri());
            }
        }

        /* Drag target cell indicator */
        if (d_drag_active && d_drag_idx >= 0 && d_drop_col >= 0 && d_drop_row >= 0) {
            int dx = 18 + d_drop_col * DESK_STEP_X;
            int dy = 18 + d_drop_row * DESK_STEP_Y;
            minios_canvas_box(dx, dy, DESK_TILE_W, DESK_TILE_H, UI_COL_ACCENT);
            minios_canvas_box(dx + 1, dy + 1, DESK_TILE_W - 2, DESK_TILE_H - 2, UI_COL_ACCENT);
        }

        /* Context menus */
        if (ui.open_popup_id == 610) {
            int ci = ui_menu_popup(&ui, 610, d_ctx_x, d_ctx_y, 224, k_desk_ctx_blank, 10);
            if (ci == 0) {
                g_desk_sig = desk_scan_dir();
                desk_assign_slots(w, h);
            } else if (ci == 1) {
                g_slots_n = 0;
                desk_assign_slots(w, h);
                desk_sync_slots_from_grid();
                desk_save_layout(cur_theme);
            } else if (ci == 3) {
                (void)minios_mkdir("D:/DESKTOP");
                strcpy(g_prompt_buf, "NOTE.TXT");
                d_modal = MODAL_NEW;
            } else if (ci == 4) {
                (void)minios_mkdir("D:/DESKTOP");
                strcpy(g_prompt_buf, "FOLDER");
                d_modal = MODAL_MKDIR;
            } else if (ci == 6) {
                spawn_bg("FILES.MEX", NULL);
            } else if (ci == 7) {
                minios_new_console();
            } else if (ci == 8) {
                spawn_bg("SETTINGS.MEX", NULL);
            } else if (ci == 9) {
                int nt = (cur_theme + 1) & 3;
                if (nt == 0) minios_kdiag("theme classic");
                else if (nt == 1) minios_kdiag("theme midnight");
                else if (nt == 2) minios_kdiag("theme amber");
                else minios_kdiag("theme retro");
                /* persisted by the theme-change detector in the main loop so
                 * a theme picked in Settings is saved the same way */
            }
            if (ci >= 0) ui.dirty = 1;
        } else if (ui.open_popup_id == 611) {
            int ci = ui_menu_popup(&ui, 611, d_ctx_x, d_ctx_y, 176, k_desk_ctx_item, 6);
            int di = d_ctx_idx - DESK_SYS_COUNT;
            if (di >= 0 && di < g_desk_n) {
                if (ci == 0) desk_launch_tile(d_ctx_idx, 0);
                else if (ci == 1) desk_launch_tile(d_ctx_idx, 1);
                else if (ci == 3) d_modal = MODAL_PROPS;
                else if (ci == 4) {
                    desk_modal_snapshot(d_ctx_idx);
                    copy_str_bounded(g_prompt_buf, (int)sizeof(g_prompt_buf), g_modal_name);
                    d_modal = MODAL_RENAME;
                } else if (ci == 5) {
                    desk_modal_snapshot(d_ctx_idx);
                    d_modal = MODAL_DELETE;
                }
            }
            if (ci >= 0) ui.dirty = 1;
        } else if (ui.open_popup_id == 612) {
            int ci = ui_menu_popup(&ui, 612, d_ctx_x, d_ctx_y, 152, k_desk_ctx_sys, 3);
            if (d_ctx_idx >= 0 && d_ctx_idx < DESK_SYS_COUNT) {
                if (ci == 0) desk_launch_tile(d_ctx_idx, 0);
                else if (ci == 2) d_modal = MODAL_PROPS;
            }
            if (ci >= 0) ui.dirty = 1;
        }

        /* Modals for D:/DESKTOP file/folder actions */
        ui.modal_active = 0;
        if (d_modal == MODAL_NEW) {
            int mres = ui_modal_prompt(&ui, 620, "New Desktop File",
                                       "Filename in D:/DESKTOP (8.3 ASCII):",
                                       g_prompt_buf, sizeof(g_prompt_buf),
                                       "Create", "Cancel");
            if (mres == 1) {
                char clean[128], full[256];
                normalize_name_ex(clean, sizeof(clean), g_prompt_buf, 1);
                if (clean[0] && !ci_eq_str(clean, "LAYOUT.CFG")) {
                    snprintf(full, sizeof(full), "D:/DESKTOP/%s", clean);
                    FILE *fp = fopen(full, "wb");
                    if (fp) fclose(fp);
                    g_desk_sig = desk_scan_dir();
                    desk_assign_slots(w, h);
                }
                d_modal = MODAL_NONE;
                ui.focus_id = 0;
                ui.dirty = 1;
            } else if (mres == -1) {
                d_modal = MODAL_NONE;
                ui.focus_id = 0;
                ui.dirty = 1;
            }
        } else if (d_modal == MODAL_MKDIR) {
            int mres = ui_modal_prompt(&ui, 621, "New Desktop Folder",
                                       "Folder name in D:/DESKTOP (8.3):",
                                       g_prompt_buf, sizeof(g_prompt_buf),
                                       "Create", "Cancel");
            if (mres == 1) {
                char clean[128], full[256];
                normalize_name_ex(clean, sizeof(clean), g_prompt_buf, 1);
                if (clean[0] && !ci_eq_str(clean, "LAYOUT.CFG")) {
                    snprintf(full, sizeof(full), "D:/DESKTOP/%s", clean);
                    (void)minios_mkdir(full);
                    g_desk_sig = desk_scan_dir();
                    desk_assign_slots(w, h);
                }
                d_modal = MODAL_NONE;
                ui.focus_id = 0;
                ui.dirty = 1;
            } else if (mres == -1) {
                d_modal = MODAL_NONE;
                ui.focus_id = 0;
                ui.dirty = 1;
            }
        } else if (d_modal == MODAL_RENAME) {
            int mres = ui_modal_prompt(&ui, 622, "Rename Desktop Item",
                                       "New name in D:/DESKTOP:",
                                       g_prompt_buf, sizeof(g_prompt_buf),
                                       "Rename", "Cancel");
            if (mres == 1 && g_modal_is_desk) {
                char clean[128], dst[256];
                normalize_name_ex(clean, sizeof(clean), g_prompt_buf, 1);
                if (clean[0] && strcmp(clean, g_modal_name) != 0 &&
                    !ci_eq_str(clean, "LAYOUT.CFG")) {
                    snprintf(dst, sizeof(dst), "D:/DESKTOP/%s", clean);
                    if (rename(g_modal_path, dst) == 0) {
                        desk_set_slot(clean, g_modal_col, g_modal_row);
                        g_desk_sig = desk_scan_dir();
                        desk_assign_slots(w, h);
                        desk_save_layout(cur_theme);
                    }
                }
                d_modal = MODAL_NONE;
                ui.focus_id = 0;
                ui.dirty = 1;
            } else if (mres == -1 || mres == 1) {
                d_modal = MODAL_NONE;
                ui.focus_id = 0;
                ui.dirty = 1;
            }
        } else if (d_modal == MODAL_DELETE) {
            char l1[192];
            strcpy(l1, "Delete ");
            strcat(l1, (g_modal_is_desk && g_modal_name[0]) ? g_modal_name : "item");
            strcat(l1, " from D:/DESKTOP?");
            int mres = ui_modal_confirm(&ui, 623, "Confirm Delete",
                                        l1, "This action cannot be undone.",
                                        "Delete", "Cancel");
            if (mres == 1 && g_modal_is_desk) {
                if (g_modal_is_dir) (void)minios_rmdir(g_modal_path);
                else (void)remove(g_modal_path);
                g_desk_sig = desk_scan_dir();
                desk_assign_slots(w, h);
                d_sel = -1;
                d_modal = MODAL_NONE;
                ui.focus_id = 0;
                ui.dirty = 1;
            } else if (mres == -1 || mres == 1) {
                d_modal = MODAL_NONE;
                ui.focus_id = 0;
                ui.dirty = 1;
            }
        } else if (d_modal == MODAL_PROPS) {
            char l1[192], l2[192];
            if (d_ctx_idx >= 0 && d_ctx_idx < DESK_SYS_COUNT) {
                snprintf(l1, sizeof(l1), "%s (%s)", k_sys_names[d_ctx_idx], k_sys_bins[d_ctx_idx]);
                snprintf(l2, sizeof(l2), "System Shortcut | Grid (%d, %d)",
                         g_item_col[d_ctx_idx], g_item_row[d_ctx_idx]);
            } else {
                int di = d_ctx_idx - DESK_SYS_COUNT;
                if (di >= 0 && di < g_desk_n) {
                    char szb[16];
                    if (g_desk[di].kind == 4u) strcpy(szb, "<DIR>");
                    else fmt_size(szb, g_desk[di].size);
                    snprintf(l1, sizeof(l1), "D:/DESKTOP/%s", g_desk[di].name);
                    snprintf(l2, sizeof(l2), "%s | %s | Grid (%d, %d)",
                             file_type_label(g_desk[di].name, g_desk[di].kind),
                             szb, g_item_col[d_ctx_idx], g_item_row[d_ctx_idx]);
                } else {
                    strcpy(l1, "Desktop Item");
                    strcpy(l2, "Not available");
                }
            }
            int mres = ui_modal_confirm(&ui, 624, "Properties", l1, l2, "OK", NULL);
            if (mres != 0) {
                d_modal = MODAL_NONE;
                ui.focus_id = 0;
                ui.dirty = 1;
            }
        }

        ui_ctx_end_frame(&ui);
    }

    minios_canvas_capture(0);
    minios_canvas_batch(0);
    minios_canvas_close();
    return 0;
}

static void draw_props_window(void) {
    if (!g_props_win)
        return;
    (void)minios_canvas_bind(g_props_win);
    ui_ctx_begin_frame(&g_props_ui);
    minios_canvas_clear(ui_bg());
    ui_text_clip(8, 8, "Properties", g_props_ui.w - 16, ui_pri());
    const struct file_item *it = selected_item();
    if (!it) {
        ui_text_clip(8, 32, "(no selection)", g_props_ui.w - 16, ui_sec());
    } else {
        char buf[300];
        char szb[24];
        fmt_size(szb, it->size);
        ui_text_clip(8, 30, it->name, g_props_ui.w - 16, ui_pri());
        snprintf(buf, sizeof(buf), "Type: %s", file_type_label(it->name, it->kind));
        ui_text_clip(8, 48, buf, g_props_ui.w - 16, ui_sec());
        snprintf(buf, sizeof(buf), "Size: %s", szb);
        ui_text_clip(8, 66, buf, g_props_ui.w - 16, ui_sec());
        const char *src = it->kind == 1u ? "MiniFS (RO)" :
                          (it->kind == 2u ? "RAMFS (RW)" :
                           (it->kind == 4u ? "FAT32 folder" : "FAT32 file"));
        snprintf(buf, sizeof(buf), "Source: %s", src);
        ui_text_clip(8, 84, buf, g_props_ui.w - 16, ui_sec());
        snprintf(buf, sizeof(buf), "%s%s", g_cwd, it->name);
        ui_text_clip(8, 104, buf, g_props_ui.w - 16, ui_pri());
    }
    ui_ctx_end_frame(&g_props_ui);
    g_props_dirty = 0;
    (void)minios_canvas_bind(0);
}

static void open_props_window(void) {
    if (!g_props_win) {
        g_props_win = minios_win_create("Properties", 260, 150,
                                        MINIOS_WIN_TOOL | MINIOS_WIN_NO_FOCUS, 0);
        if (!g_props_win)
            return;
        ui_ctx_init_win(&g_props_ui, g_props_win);
        (void)minios_canvas_bind(0);
    }
    g_props_dirty = 1;
    (void)minios_win_focus(g_props_win);
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "--desktop") == 0)
        return run_desktop();

    if (minios_canvas_open("Files") < 0)
        return 1;
    minios_canvas_config(580, 380, 360, 220, 0);
    minios_canvas_batch(1);
    minios_canvas_capture(1);

    UiCtx ui;
    ui_ctx_init(&ui);
    if (argc >= 2 && argv[1][0] && argv[1][1] == ':' &&
        ((argv[1][0] >= 'D' && argv[1][0] <= 'G') || (argv[1][0] >= 'd' && argv[1][0] <= 'g'))) {
        char drv = (argv[1][0] >= 'a' && argv[1][0] <= 'z')
                       ? (char)(argv[1][0] - 'a' + 'A') : argv[1][0];
        uint32_t v = (uint32_t)(drv - 'D');
        struct minios_diskinfo di;
        if (minios_disk_info_vol(v, &di) == 0 && di.mounted) {
            g_drive = (int)(v + 1u);
            int pi = 0;
            const char *sp = argv[1] + 2;
            g_cwd[pi++] = drv;
            g_cwd[pi++] = ':';
            if (*sp == '\0') {
                g_cwd[pi++] = '/';
            } else {
                if (*sp != '/' && *sp != '\\')
                    g_cwd[pi++] = '/';
                while (*sp && pi < (int)sizeof(g_cwd) - 1) {
                    char c = *sp++;
                    if (c == '\\') c = '/';
                    g_cwd[pi++] = c;
                }
            }
            while (pi > 3 && g_cwd[pi - 1] == '/')
                pi--;
            g_cwd[pi] = '\0';
        }
    }
    reload_files(NULL);
    int last_theme = minios_get_theme();

    while (!ui.closed) {
        struct minios_canvas_event ev;
        (void)minios_canvas_bind(0);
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
            (void)minios_canvas_bind(0);
        }
        while (minios_canvas_event(&ev) > 0) {
            int prev_w = ui.w;
            ui_ctx_event(&ui, &ev);
            if (ev.type == MINIOS_EV_RESIZE && g_split_init && prev_w > 0 && ui.w > 0 && ui.w != prev_w)
                g_split_x = (g_split_x * ui.w) / prev_w;
        }

        int tnow = minios_get_theme();
        if (tnow != last_theme) {
            last_theme = tnow;
            ui.dirty = 1;
        }

        if (g_props_win && ui.dirty)
            g_props_dirty = 1;
        if (!ui.dirty && !g_props_dirty) {
            if (g_props_win)
                minios_sleep_ms(30);
            else
                (void)minios_canvas_wait(250u);
            continue;
        }
        if (g_props_win && g_props_dirty)
            draw_props_window();

        ui_ctx_begin_frame(&ui);
        int w = ui.w;
        int h = ui.h;
        int cur_theme = ui_theme_sync();
        if (!g_split_init && w > 240) {
            g_split_x = (w * 58) / 100;
            g_split_init = 1;
        }

        /* 1. Top Menu Bar */
        int menu_xs[3] = { 4, 52, 114 };
        int open_menu = ui_menubar(&ui, 500, 0, 0, w, MENU_H, k_menus, 3, menu_xs);

        /* 2. Top Toolbar (Drive switcher + actions) */
        ui_toolbar(0, MENU_H, w, TOOLBAR_H);
        int ty = MENU_H + 3;
        int bx = 6;
        if (ui_tool_btn(&ui, 16, bx, ty, 30, 22, "C:", g_drive == 0)) {
            go_drive(0);
            ui.dirty = 1;
        }
        bx += 33;
        for (int v = 0; v < 4; v++) {
            if (!g_vol_mounted[v]) continue;
            char dlbl[3];
            dlbl[0] = (char)('D' + v);
            dlbl[1] = ':';
            dlbl[2] = '\0';
            int bid = (v == 0) ? 17 : (29 + v);
            if (ui_tool_btn(&ui, bid, bx, ty, 30, 22, dlbl, g_drive == v + 1)) {
                go_drive(v + 1);
                ui.dirty = 1;
            }
            bx += 33;
        }
        if (g_drive >= 1 && g_cwd[3] != '\0') {
            if (ui_tool_btn(&ui, 18, bx, ty, 30, 22, "Up", 0)) {
                go_up();
                ui.dirty = 1;
            }
            bx += 33;
        }
        if (ui_tool_btn(&ui, 10, bx, ty, 44, 22, "Open", 0))
            open_selected(0);
        bx += 47;
        if (ui_tool_btn(&ui, 11, bx, ty, 38, 22, "New", 0)) {
            strcpy(g_prompt_buf, "NEW.TXT");
            g_modal = MODAL_NEW;
            ui.dirty = 1;
        }
        bx += 41;
        if (g_drive >= 1) {
            if (ui_tool_btn(&ui, 19, bx, ty, 50, 22, "Mkdir", 0)) {
                strcpy(g_prompt_buf, "FOLDER");
                g_modal = MODAL_MKDIR;
                ui.dirty = 1;
            }
            bx += 53;
        }
        if (ui_tool_btn(&ui, 12, bx, ty, 56, 22, "Rename", 0))
            trigger_rename(&ui);
        bx += 59;
        if (ui_tool_btn(&ui, 13, bx, ty, 54, 22, "Delete", 0))
            trigger_delete(&ui);
        bx += 57;
        if (g_drive == 0 && bx + 44 < w) {
            if (ui_tool_btn(&ui, 14, bx, ty, 44, 22, "Sync", 0)) {
                if (minios_sync() == 0) strcpy(g_status, "Synced SaveFS to floppy");
                else strcpy(g_status, "Sync skipped (no floppy / RAM mode)");
                ui.dirty = 1;
            }
            bx += 47;
        }
        if (g_clip_mode != CLIP_NONE && bx + 54 < w) {
            if (ui_tool_btn(&ui, 21, bx, ty, 50, 22, "Paste", 0)) {
                paste_clipboard();
                ui.dirty = 1;
            }
            bx += 53;
        }
        if (bx + 54 < w) {
            if (ui_tool_btn(&ui, 15, bx, ty, 54, 22, "Reload", 0)) {
                reload_files(NULL);
                strcpy(g_status, "Reloaded directory");
                ui.dirty = 1;
            }
        }

        /* 3. Category Tabs */
        if (ui_tabs(&ui, 20, 0, MENU_H + TOOLBAR_H, w, TABS_H,
                    k_cats, CAT_COUNT, &g_cat, 76)) {
            g_sel = 0;
            g_scroll = 0;
            rebuild_filter();
            strcpy(g_status, "Filter: ");
            strcat(g_status, k_cats[g_cat]);
            ui.dirty = 1;
        }

        /* 4. Dual-Pane Split View */
        int body_y = MENU_H + TOOLBAR_H + TABS_H + 4;
        int body_h = h - body_y - STATUS_H - 4;
        if (body_h < 64) body_h = 64;

        int min_sx = 200;
        int max_sx = w - 150;
        if (max_sx < min_sx) max_sx = min_sx;
        if (g_split_x < min_sx) g_split_x = min_sx;
        if (g_split_x > max_sx) g_split_x = max_sx;
        ui_splitter_v(&ui, 70, body_y, body_h, min_sx, max_sx, &g_split_x);

        /* Left Pane: Multi-Column File Table */
        int lx = 6;
        int lw = g_split_x - lx - 5;
        if (lw < 120) lw = 120;
        ui_well(lx, body_y, lw, body_h);

        int inner_w = lw - SB_SIZE - 4;
        int inner_h = body_h - HDR_H - 4;
        int vis_rows = inner_h / ROW_H;
        if (vis_rows < 1) vis_rows = 1;

        /* Mouse wheel scrolling & keyboard navigation */
        if (g_modal == MODAL_NONE && ui.open_popup_id == 0 && ui.wheel_dy != 0) {
            g_scroll -= ui.wheel_dy * 3;
            int max_sc = g_vis_n - vis_rows;
            if (max_sc < 0) max_sc = 0;
            if (g_scroll < 0) g_scroll = 0;
            if (g_scroll > max_sc) g_scroll = max_sc;
        }
        if (g_modal == MODAL_NONE && ui.open_popup_id == 0 && ui.key != 0) {
            int k = ui.key;
            if (k == MINIOS_KEY_UP && g_sel > 0) {
                g_sel--;
                if (g_sel < g_scroll) g_scroll = g_sel;
                load_preview(0);
            } else if (k == MINIOS_KEY_DOWN && g_sel + 1 < g_vis_n) {
                g_sel++;
                if (g_sel >= g_scroll + vis_rows) g_scroll = g_sel - vis_rows + 1;
                load_preview(0);
            } else if (k == MINIOS_KEY_PGUP && g_vis_n > 0) {
                g_sel -= vis_rows;
                if (g_sel < 0) g_sel = 0;
                if (g_sel < g_scroll) g_scroll = g_sel;
                load_preview(0);
            } else if (k == MINIOS_KEY_PGDN && g_vis_n > 0) {
                g_sel += vis_rows;
                if (g_sel >= g_vis_n) g_sel = g_vis_n - 1;
                if (g_sel >= g_scroll + vis_rows) g_scroll = g_sel - vis_rows + 1;
                load_preview(0);
            } else if (k == MINIOS_KEY_HOME && g_vis_n > 0) {
                g_sel = 0; g_scroll = 0; load_preview(0);
            } else if (k == MINIOS_KEY_END && g_vis_n > 0) {
                g_sel = g_vis_n - 1;
                if (g_sel >= vis_rows) g_scroll = g_sel - vis_rows + 1;
                load_preview(0);
            } else if (k == '\r' || k == '\n') {
                open_selected(0);
            } else if (k == 'e' || k == 'E') {
                open_selected(1);
            } else if (k == 'x' || k == 'X') {
                open_selected(2);
            } else if (k == 8) {
                go_up();
            } else if (k == 'n' || k == 'N') {
                strcpy(g_prompt_buf, "NEW.TXT");
                g_modal = MODAL_NEW;
                ui.key = 0;
                ui.dirty = 1;
            } else if ((k == 'k' || k == 'K') && g_drive >= 1) {
                strcpy(g_prompt_buf, "FOLDER");
                g_modal = MODAL_MKDIR;
                ui.key = 0;
                ui.dirty = 1;
            } else if (k == 'r' || k == 'R') {
                trigger_rename(&ui);
                ui.key = 0;
            } else if (k == MINIOS_KEY_DEL) {
                trigger_delete(&ui);
                ui.key = 0;
            } else if (k == 's' || k == 'S') {
                if (minios_sync() == 0) strcpy(g_status, "Synced SaveFS to floppy");
                else strcpy(g_status, "Sync skipped (no floppy / RAM mode)");
            } else if (k == 'f' || k == 'F') {
                reload_files(NULL);
                strcpy(g_status, "Reloaded directory");
            } else if (k == '/') {
                strcpy(g_prompt_buf, g_search_buf);
                g_modal = MODAL_SEARCH;
                ui.key = 0;
                ui.dirty = 1;
            } else if (k == 'c' || k == 'C') {
                trigger_copy(0);
                ui.dirty = 1;
            } else if (k == 'm' || k == 'M') {
                trigger_copy(1);
                ui.dirty = 1;
            } else if (k == 'v' || k == 'V') {
                paste_clipboard();
                ui.dirty = 1;
            } else if (k == 17) { /* Ctrl+Q */
                ui.closed = 1;
            } else if (k == 3) { /* Ctrl+C */
                trigger_copy(0);
                ui.dirty = 1;
            } else if (k == 24) { /* Ctrl+X */
                trigger_copy(1);
                ui.dirty = 1;
            } else if (k == 22) { /* Ctrl+V */
                paste_clipboard();
                ui.dirty = 1;
            } else if (k == MINIOS_KEY_F2) {
                trigger_rename(&ui);
                ui.key = 0;
            } else if (k == MINIOS_KEY_F5) {
                reload_files(NULL);
                strcpy(g_status, "Reloaded directory");
            } else if (k == MINIOS_KEY_ESC) {
                if (g_search_buf[0]) {
                    g_search_buf[0] = '\0';
                    rebuild_filter();
                    strcpy(g_status, "Cleared filter");
                    ui.dirty = 1;
                } else if (g_clip_mode != CLIP_NONE) {
                    g_clip_mode = CLIP_NONE;
                    strcpy(g_status, "Cleared clipboard");
                    ui.dirty = 1;
                } else {
                    strcpy(g_status, "Press Ctrl+Q or X to close");
                    ui.dirty = 1;
                }
            }
        }

        int c1 = inner_w - 118;
        if (c1 < 80) c1 = 80;
        int col_w[3] = { c1, 58, 60 };
        char hdr_buf[3][24];
        const char *hdrs[3];
        for (int hc = 0; hc < 3; hc++) {
            strcpy(hdr_buf[hc], k_tcols[hc]);
            if (hc == g_sort_col)
                strcat(hdr_buf[hc], g_sort_asc ? " ^" : " v");
            hdrs[hc] = hdr_buf[hc];
        }
        ui_table_header(lx + 2, body_y + 2, inner_w, HDR_H,
                        (const char *const *)hdrs, col_w, 3);
        if (g_modal == MODAL_NONE && ui.open_popup_id == 0 && ui.mouse_pressed &&
            ui_hit(ui.mx, ui.my, lx + 2, body_y + 2, inner_w, HDR_H)) {
            int rx = ui.mx - (lx + 3);
            int clicked = 0;
            if (rx >= col_w[0]) {
                clicked = 1;
                if (rx >= col_w[0] + col_w[1]) clicked = 2;
            }
            if (clicked == g_sort_col) g_sort_asc = !g_sort_asc;
            else { g_sort_col = clicked; g_sort_asc = 1; }
            rebuild_filter();
            strcpy(g_status, "Sorted by ");
            strcat(g_status, k_tcols[g_sort_col]);
            strcat(g_status, g_sort_asc ? " (asc)" : " (desc)");
            ui.dirty = 1;
        }
        ui_scrollbar_v(&ui, 72, lx + lw - SB_SIZE - 2, body_y + 2, body_h - 4,
                       g_vis_n, vis_rows, &g_scroll);

        for (int i = 0; i < vis_rows; i++) {
            int idx = g_scroll + i;
            if (idx >= g_vis_n) break;
            const struct file_item *it = &g_all[g_vis[idx]];
            char szbuf[16];
            char kbuf[16];
            if (it->kind == 4u) strcpy(szbuf, "<DIR>");
            else fmt_size(szbuf, it->size);
            strcpy(kbuf, file_type_label(it->name, it->kind));
            if (it->kind == 2u) strcat(kbuf, "*");
            else if (it->kind == 3u) {
                char dt[4]; dt[0] = ' '; dt[1] = (char)('D' + (g_drive > 0 ? g_drive - 1 : 0)); dt[2] = ':'; dt[3] = '\0';
                strcat(kbuf, dt);
            }
            const char *cells[3] = { it->name, szbuf, kbuf };
            int ry = body_y + 2 + HDR_H + i * ROW_H;
            if (g_modal == MODAL_NONE && ui.mouse_rpressed &&
                ui_hit(ui.mx, ui.my, lx + 2, ry, inner_w, ROW_H)) {
                g_sel = idx;
                load_preview(0);
                g_ctx_x = ui.mx;
                g_ctx_y = ui.my;
                ui.open_popup_id = 510;
                ui.dirty = 1;
            }
            int act = ui_table_row(&ui, 100 + idx, lx + 2, ry,
                                   inner_w, ROW_H, cells, col_w, 3, idx == g_sel);
            if (act == 1) {
                g_sel = idx;
                load_preview(0);
            } else if (act == 2) {
                g_sel = idx;
                load_preview(0);
                open_selected(0);
            }
        }

        /* Right Pane: Inspector & Live Preview */
        int rx = g_split_x + 5;
        int rw = w - rx - 6;
        if (rw >= 110) {
            ui_panel(rx, body_y, rw, body_h);
            ui_panel_header(rx, body_y, rw, "Preview");

            const struct file_item *it = selected_item();
            if (it) {
                int px = rx + 8;
                int pw = rw - 16;
                int py = body_y + 28;
                ui_label(px, py, it->name, pw);
                py += 14;
                char meta[48], szb[16];
                if (it->kind == 4u) strcpy(szb, "<DIR>");
                else fmt_size(szb, it->size);
                strcpy(meta, szb);
                strcat(meta, " | ");
                strcat(meta, file_type_label(it->name, it->kind));
                strcat(meta, is_rw_kind(it->kind) ? " | RW" : " | RO");
                ui_label_sec(px, py, meta, pw);
                py += 14;

                /* Live preview well */
                int prev_h = body_h - (py - body_y) - 36;
                if (prev_h >= 40) {
                    ui_well(px, py, pw, prev_h);
                    if (g_prev_mode == PREV_TEXT) {
                        int max_r = (prev_h - 8) / 12;
                        if (max_r > g_prev_nlines) max_r = g_prev_nlines;
                        if (g_prev_nlines == 0) {
                            ui_text_clip(px + 6, py + 6, "(empty file)", pw - 12, ui_sec());
                        } else {
                            for (int r = 0; r < max_r; r++) {
                                ui_text_clip(px + 6, py + 5 + r * 12,
                                             g_prev_lines[r], pw - 12, ui_pri());
                            }
                        }
                    } else if (g_prev_mode == PREV_HEX) {
                        int max_r = (prev_h - 8) / 12;
                        if (max_r > g_prev_nlines) max_r = g_prev_nlines;
                        if (g_prev_nlines == 0) {
                            ui_text_clip(px + 6, py + 6, "(empty file)", pw - 12, ui_sec());
                        } else {
                            for (int r = 0; r < max_r; r++) {
                                ui_text_clip(px + 6, py + 5 + r * 12,
                                             g_prev_lines[r], pw - 12, ui_sec());
                            }
                        }
                    } else if (g_prev_mode == PREV_PPM) {
                        /* Strictly bounds-checked; aspect-fit when the source
                         * exceeds the well so thumbnails never clip borders. */
                        int avail_w = pw - 8;
                        int avail_h = prev_h - 22;
                        char dim[48], nb[16];
                        int drawn_h = 0;
                        if (g_ppm_pix && g_ppm_w > 0 && g_ppm_h > 0 &&
                            avail_w >= 24 && avail_h >= 24) {
                            if (g_ppm_w <= avail_w && g_ppm_h <= avail_h) {
                                minios_canvas_blit32(px + (pw - g_ppm_w) / 2, py + 6,
                                                     g_ppm_w, g_ppm_h, g_ppm_pix);
                                drawn_h = g_ppm_h;
                            } else {
                                int dw, dh;
                                if (g_ppm_w * avail_h >= g_ppm_h * avail_w) {
                                    dw = avail_w;
                                    dh = (g_ppm_h * avail_w) / g_ppm_w;
                                } else {
                                    dh = avail_h;
                                    dw = (g_ppm_w * avail_h) / g_ppm_h;
                                }
                                if (dw < 1) dw = 1;
                                if (dh < 1) dh = 1;
                                uint32_t *scaled = (uint32_t *)malloc((size_t)dw * (size_t)dh * 4u);
                                if (scaled) {
                                    for (int sy = 0; sy < dh; sy++) {
                                        int src_y = (sy * g_ppm_h) / dh;
                                        for (int sx = 0; sx < dw; sx++) {
                                            int src_x = (sx * g_ppm_w) / dw;
                                            scaled[sy * dw + sx] = g_ppm_pix[src_y * g_ppm_w + src_x];
                                        }
                                    }
                                    minios_canvas_blit32(px + (pw - dw) / 2, py + 6,
                                                         dw, dh, scaled);
                                    free(scaled);
                                    drawn_h = dh;
                                }
                            }
                        }
                        strcpy(dim, "PPM ");
                        fmt_u32(nb, (uint32_t)g_ppm_src_w);
                        strcat(dim, nb);
                        strcat(dim, "x");
                        fmt_u32(nb, (uint32_t)g_ppm_src_h);
                        strcat(dim, nb);
                        if (drawn_h > 0) {
                            ui_text_clip(px + 6, py + 6 + drawn_h + 4, dim,
                                         pw - 12, ui_sec());
                        } else {
                            strcat(dim, " (widen pane)");
                            ui_text_clip(px + 6, py + 8, dim, pw - 12, ui_sec());
                        }
                    } else if (it->kind == 4u) {
                        ui_text_clip(px + 6, py + 8, "FAT32 Folder", pw - 12, ui_sec());
                        ui_text_clip(px + 6, py + 24, "Double-click or press", pw - 12, ui_sec());
                        ui_text_clip(px + 6, py + 38, "Enter to open.", pw - 12, ui_sec());
                    } else {
                        ui_text_clip(px + 6, py + 8, "No preview available", pw - 12, ui_sec());
                    }
                }

                /* Bottom quick action buttons in right pane */
                int ab_y = body_y + body_h - 30;
                int half = (pw - 6) / 2;
                if (half > 84) half = 84;
                if (ui_btn(&ui, 80, px, ab_y, half, 22,
                           (it->kind != 4u && is_text_file(it->name)) ? "Notepad" : "Open", 1))
                    open_selected(0);
                if (it->kind != 4u) {
                    if (ui_btn(&ui, 81, px + half + 6, ab_y, half, 22, "Hex", 0))
                        open_selected(2);
                }
            } else {
                ui_label_sec(rx + 10, body_y + 34, "No files in view", rw - 20);
            }
        }

        /* 5. Bottom Status Bar */
        int sy = h - STATUS_H;
        ui_statusbar(0, sy, w, STATUS_H, g_status);
        char rinfo[64], nb[16];
        rinfo[0] = '\0';
        if (g_clip_mode != CLIP_NONE)
            strcat(rinfo, (g_clip_mode == CLIP_CUT) ? "[CUT] " : "[COPY] ");
        if (g_drive >= 1 && g_vol_mounted[g_drive - 1]) {
            char dp[4];
            dp[0] = (char)('D' + g_drive - 1);
            dp[1] = ':';
            dp[2] = ' ';
            dp[3] = '\0';
            strcat(rinfo, dp);
            fmt_u32(nb, g_vol_free_kb[g_drive - 1]);
            strcat(rinfo, nb);
            strcat(rinfo, "/");
            fmt_u32(nb, g_vol_total_kb[g_drive - 1]);
            strcat(rinfo, nb);
            strcat(rinfo, " KB free | ");
            if (g_sort_col == 1) strcat(rinfo, "Size");
            else if (g_sort_col == 2) strcat(rinfo, "Kind");
            else strcat(rinfo, "Name");
            strcat(rinfo, g_sort_asc ? "^" : "v");
        } else {
            int rw_cnt = 0;
            for (int i = 0; i < g_all_n; i++)
                if (is_rw_kind(g_all[i].kind)) rw_cnt++;
            ui_fmt_i32(nb, g_vis_n);
            strcat(rinfo, nb);
            strcat(rinfo, "/");
            ui_fmt_i32(nb, g_all_n);
            strcat(rinfo, nb);
            strcat(rinfo, " files (");
            ui_fmt_i32(nb, rw_cnt);
            strcat(rinfo, nb);
            strcat(rinfo, " RW)");
        }
        int riw = (int)strlen(rinfo) * UI_CHAR_W + 12;
        if (w - riw > 140) {
            minios_canvas_rect(w - riw - 4, sy + 2, riw + 2, STATUS_H - 4,
                               (cur_theme == 3) ? UI_COL_CL_FACE : ui_surf());
            minios_canvas_text(w - riw, sy + (STATUS_H - UI_CHAR_H) / 2, rinfo, ui_sec());
        }

        /* 6. Menu Bar Popups */
        if (open_menu == 0) {
            int mi = ui_menu_popup(&ui, 500, menu_xs[0], MENU_H, 196, k_menu_file, 17);
            if (mi == 0) open_selected(0);
            else if (mi == 1) open_selected(1);
            else if (mi == 2) open_selected(2);
            else if (mi == 4) { strcpy(g_prompt_buf, "NEW.TXT"); g_modal = MODAL_NEW; ui.dirty = 1; }
            else if (mi == 5) {
                if (g_drive >= 1) { strcpy(g_prompt_buf, "FOLDER"); g_modal = MODAL_MKDIR; }
                else strcpy(g_status, "Switch to a FAT32 drive (D:-G:) to create folders");
                ui.dirty = 1;
            }
            else if (mi == 6) { copy_selected_to_desktop(); ui.dirty = 1; }
            else if (mi == 7) { trigger_copy(0); ui.dirty = 1; }
            else if (mi == 8) { trigger_copy(1); ui.dirty = 1; }
            else if (mi == 9) { paste_clipboard(); ui.dirty = 1; }
            else if (mi == 10) { if (selected_item()) open_props_window(); ui.dirty = 1; }
            else if (mi == 11) trigger_rename(&ui);
            else if (mi == 12) trigger_delete(&ui);
            else if (mi == 14) {
                if (minios_sync() == 0) strcpy(g_status, "Synced SaveFS to floppy");
                else strcpy(g_status, "Sync skipped (no floppy / RAM mode)");
                ui.dirty = 1;
            } else if (mi == 15) { reload_files(NULL); strcpy(g_status, "Reloaded"); ui.dirty = 1; }
            else if (mi == 16) ui.closed = 1;
        } else if (open_menu == 1) {
            const char *fitems[8];
            fitems[0] = (g_cat == 0) ? "[x] All Files" : "[ ] All Files";
            fitems[1] = (g_cat == 1) ? "[x] User (RW)" : "[ ] User (RW)";
            fitems[2] = (g_cat == 2) ? "[x] Text & Code" : "[ ] Text & Code";
            fitems[3] = (g_cat == 3) ? "[x] Pictures" : "[ ] Pictures";
            fitems[4] = (g_cat == 4) ? "[x] Apps & Bins" : "[ ] Apps & Bins";
            fitems[5] = "---";
            fitems[6] = "Search Name...\t/";
            fitems[7] = "Clear Search";
            int mi = ui_menu_popup(&ui, 501, menu_xs[1], MENU_H, 196, fitems, 8);
            if (mi >= 0 && mi < 5) {
                g_cat = mi;
                g_sel = 0;
                g_scroll = 0;
                rebuild_filter();
                ui.dirty = 1;
            } else if (mi == 6) {
                strcpy(g_prompt_buf, g_search_buf);
                g_modal = MODAL_SEARCH;
                ui.dirty = 1;
            } else if (mi == 7) {
                g_search_buf[0] = '\0';
                g_sel = 0;
                g_scroll = 0;
                rebuild_filter();
                update_win_title();
                strcpy(g_status, "Search cleared");
                ui.dirty = 1;
            }
        } else if (open_menu == 2) {
            static const char *const k_vitems[4] = {
                "Theme: Slate", "Theme: Midnight", "Theme: Light", "Theme: Classic"
            };
            int mi = ui_menu_popup(&ui, 502, menu_xs[2], MENU_H, 160, k_vitems, 4);
            if (mi == 0) { minios_kdiag("theme classic"); ui.dirty = 1; }
            else if (mi == 1) { minios_kdiag("theme midnight"); ui.dirty = 1; }
            else if (mi == 2) { minios_kdiag("theme amber"); ui.dirty = 1; }
            else if (mi == 3) { minios_kdiag("theme retro"); ui.dirty = 1; }
        }

        if (ui.open_popup_id == 510) {
            int ci = ui_menu_popup(&ui, 510, g_ctx_x, g_ctx_y, 196, k_ctx_file, 11);
            if (ci == 0) open_selected(0);
            else if (ci == 1) open_selected(1);
            else if (ci == 2) open_selected(2);
            else if (ci == 4) copy_selected_to_desktop();
            else if (ci == 5) trigger_copy(0);
            else if (ci == 6) trigger_copy(1);
            else if (ci == 7) paste_clipboard();
            else if (ci == 8) { if (selected_item()) open_props_window(); }
            else if (ci == 9) trigger_rename(&ui);
            else if (ci == 10) trigger_delete(&ui);
            if (ci >= 0) ui.dirty = 1;
        }

        /* 7. Modal Dialogs */
        ui.modal_active = 0;
        if (g_modal == MODAL_NEW) {
            int mres = ui_modal_prompt(&ui, 210, "New File",
                                       g_drive >= 1
                                           ? "Enter filename (FAT32 LFN, spaces OK):"
                                           : "Enter filename (<= 15 chars, ASCII):",
                                       g_prompt_buf, sizeof(g_prompt_buf),
                                       "Create", "Cancel");
            if (mres == 1) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                create_new_file(g_prompt_buf);
                ui.dirty = 1;
            } else if (mres == -1) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                strcpy(g_status, "New file cancelled");
                ui.dirty = 1;
            }
        } else if (g_modal == MODAL_RENAME) {
            int mres = ui_modal_prompt(&ui, 220, "Rename File",
                                       g_drive >= 1
                                           ? "Enter new name (FAT32 LFN):"
                                           : "Enter new filename (<= 15 chars):",
                                       g_prompt_buf, sizeof(g_prompt_buf),
                                       "Rename", "Cancel");
            if (mres == 1) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                rename_selected(g_prompt_buf);
                ui.dirty = 1;
            } else if (mres == -1) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                strcpy(g_status, "Rename cancelled");
                ui.dirty = 1;
            }
        } else if (g_modal == MODAL_MKDIR) {
            char mtitle[24];
            snprintf(mtitle, sizeof(mtitle), "New Folder (%c:)", (char)('D' + (g_drive > 0 ? g_drive - 1 : 0)));
            int mres = ui_modal_prompt(&ui, 225, mtitle,
                                       "Enter folder name (FAT32 LFN):",
                                       g_prompt_buf, sizeof(g_prompt_buf),
                                       "Create", "Cancel");
            if (mres == 1) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                create_new_dir(g_prompt_buf);
                ui.dirty = 1;
            } else if (mres == -1) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                strcpy(g_status, "New folder cancelled");
                ui.dirty = 1;
            }
        } else if (g_modal == MODAL_SEARCH) {
            int mres = ui_modal_prompt(&ui, 240, "Filter by Name",
                                       "Substring (empty clears):",
                                       g_prompt_buf, sizeof(g_prompt_buf),
                                       "Apply", "Cancel");
            if (mres == 1) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                strncpy(g_search_buf, g_prompt_buf, sizeof(g_search_buf) - 1);
                g_search_buf[sizeof(g_search_buf) - 1] = '\0';
                g_sel = 0;
                g_scroll = 0;
                rebuild_filter();
                update_win_title();
                if (g_search_buf[0]) {
                    strcpy(g_status, "Search: ");
                    strcat(g_status, g_search_buf);
                } else {
                    strcpy(g_status, "Search cleared");
                }
                ui.dirty = 1;
            } else if (mres == -1) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                strcpy(g_status, "Search cancelled");
                ui.dirty = 1;
            }
        } else if (g_modal == MODAL_DELETE) {
            const struct file_item *it = selected_item();
            char l1[192];
            strcpy(l1, "Delete ");
            strcat(l1, it ? it->name : "item");
            if (g_drive >= 1) {
                char dmsg[20];
                snprintf(dmsg, sizeof(dmsg), " from %c: (FAT32)?", (char)('D' + g_drive - 1));
                strcat(l1, dmsg);
            } else {
                strcat(l1, " from RAMFS?");
            }
            int mres = ui_modal_confirm(&ui, 230, "Confirm Delete",
                                        l1, "This action cannot be undone.",
                                        "Delete", "Cancel");
            if (mres == 1) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                delete_selected_confirmed();
                ui.dirty = 1;
            } else if (mres == -1) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                strcpy(g_status, "Delete cancelled");
                ui.dirty = 1;
            }
        } else if (g_modal == MODAL_PROPS) {
            const struct file_item *it = selected_item();
            char l1[192], l2[192], szb[16];
            if (it) {
                make_full_path(l1, (int)sizeof(l1), it->name);
                if (it->kind == 4u) strcpy(szb, "<DIR>");
                else fmt_size(szb, it->size);
                char fsbuf[16];
                if (it->kind == 1u) strcpy(fsbuf, "MiniFS RO");
                else if (it->kind == 2u) strcpy(fsbuf, "RAMFS RW");
                else snprintf(fsbuf, sizeof(fsbuf), "FAT32 %c:", (char)('D' + (g_drive > 0 ? g_drive - 1 : 0)));
                const char *fs = fsbuf;
                snprintf(l2, sizeof(l2), "%s | %s | %s",
                         file_type_label(it->name, it->kind), szb, fs);
            } else {
                strcpy(l1, "No item selected");
                strcpy(l2, "");
            }
            int mres = ui_modal_confirm(&ui, 235, "File Properties", l1, l2, "OK", NULL);
            if (mres != 0) {
                g_modal = MODAL_NONE;
                ui.focus_id = 0;
                ui.dirty = 1;
            }
        }

        ui_ctx_end_frame(&ui);
    }

    if (g_ppm_pix) { free(g_ppm_pix); g_ppm_pix = NULL; }
    if (g_props_win) {
        minios_win_destroy(g_props_win);
        g_props_win = 0;
    }
    (void)minios_canvas_bind(0);
    minios_canvas_capture(0);
    minios_canvas_batch(0);
    minios_canvas_close();
    return 0;
}
