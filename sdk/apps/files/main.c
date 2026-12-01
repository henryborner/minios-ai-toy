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

struct file_item {
    char name[16];
    uint32_t size;
    uint32_t kind; /* 1 = MiniFS (RO), 2 = RAMFS/SaveFS (RW) */
};

static struct file_item g_all[MAX_FILES];
static int g_vis[MAX_FILES];
static int g_all_n = 0;
static int g_vis_n = 0;
static int g_cat = 0;
static int g_sel = 0;
static int g_scroll = 0;
static int g_split_x = 310;
static int g_split_init = 0;
static int g_modal = MODAL_NONE;
static char g_prompt_buf[24] = "";
static char g_status[80] = "Ready";

/* Cached live preview for selected file */
static char g_prev_name[16] = "";
static int g_prev_is_text = 0;
static int g_prev_nlines = 0;
static char g_prev_lines[PREV_LINES][PREV_COLS];

static const char *const k_menus[3] = { "File", "Filter", "View" };
static const char *const k_menu_file[11] = {
    "Open\tEnter",
    "Edit in Notepad\tE",
    "Hex View\tX",
    "---",
    "New File...\tN",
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
static const char *const k_ctx_file[6] = {
    "Open\tEnter", "Edit in Notepad\tE", "Hex View\tX", "---", "Rename...\tR", "Delete...\tDel"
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

static void normalize_name(char *dst, int cap, const char *src) {
    int p = 0;
    if (!src) { dst[0] = '\0'; return; }
    while (*src == ' ') src++;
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

static int is_text_file(const char *name) {
    return ends_ci(name, ".TXT") || ends_ci(name, ".C") ||
           ends_ci(name, ".H")   || ends_ci(name, ".PY") ||
           ends_ci(name, ".SH")  || ends_ci(name, ".MD") ||
           ends_ci(name, ".CFG") || ends_ci(name, ".OUT");
}

static int file_matches_cat(const struct file_item *it, int cat) {
    if (cat == 0) return 1;
    if (cat == 1) return it->kind == 2u;
    if (cat == 2) return is_text_file(it->name);
    if (cat == 3) return ends_ci(it->name, ".PPM");
    if (cat == 4) return ends_ci(it->name, ".MEX") || ends_ci(it->name, ".BIN");
    return 1;
}

static const char *file_type_label(const char *name) {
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

static void load_preview(int force) {
    const struct file_item *it = selected_item();
    if (!it) {
        g_prev_name[0] = '\0';
        g_prev_is_text = 0;
        g_prev_nlines = 0;
        return;
    }
    if (!force && strcmp(g_prev_name, it->name) == 0)
        return;
    strcpy(g_prev_name, it->name);
    g_prev_nlines = 0;
    g_prev_is_text = is_text_file(it->name);
    if (!g_prev_is_text)
        return;

    FILE *fp = fopen(it->name, "rb");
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
}

static void rebuild_filter(void) {
    g_vis_n = 0;
    for (int i = 0; i < g_all_n; i++) {
        if (file_matches_cat(&g_all[i], g_cat))
            g_vis[g_vis_n++] = i;
    }
    if (g_sel >= g_vis_n) g_sel = g_vis_n - 1;
    if (g_sel < 0) g_sel = 0;
    if (g_scroll > g_sel) g_scroll = g_sel;
    if (g_scroll < 0) g_scroll = 0;
    load_preview(1);
}

static void reload_files(const char *select_name) {
    g_all_n = 0;
    struct minios_dirent de;
    for (uint32_t i = 0; i < MAX_FILES; i++) {
        if (minios_readdir(i, &de) <= 0) break;
        memcpy(g_all[g_all_n].name, de.name, 16);
        g_all[g_all_n].name[15] = '\0';
        g_all[g_all_n].size = de.size;
        g_all[g_all_n].kind = de.kind;
        g_all_n++;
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

static void spawn_bg(const char *prog, const char *arg1) {
    const char *argv[2];
    struct minios_spawn_req req;
    memset(&req, 0, sizeof(req));
    argv[0] = prog;
    argv[1] = arg1;
    req.name = prog;
    req.argv = argv;
    req.argc = arg1 ? 2u : 1u;
    req.console_id = -1;
    req.pipe_in = -1;
    req.pipe_out = -1;
    req.flags = MINIOS_SPAWN_BG;
    minios_spawn_ex(&req);
}

static void open_selected(int mode) {
    const struct file_item *it = selected_item();
    if (!it) return;
    if (mode == 2) {
        spawn_bg("XXD.MEX", it->name);
        strcpy(g_status, "Hex view: "); strcat(g_status, it->name);
        return;
    }
    if (mode == 1) {
        spawn_bg("NOTEPAD.MEX", it->name);
        strcpy(g_status, "Opened in Notepad: "); strcat(g_status, it->name);
        return;
    }
    if (ends_ci(it->name, ".PPM")) {
        spawn_bg("PAINT.MEX", it->name);
        strcpy(g_status, "Opened in Paint: "); strcat(g_status, it->name);
    } else if (ends_ci(it->name, ".MEX")) {
        spawn_bg(it->name, NULL);
        strcpy(g_status, "Launched: "); strcat(g_status, it->name);
    } else if (is_text_file(it->name)) {
        spawn_bg("NOTEPAD.MEX", it->name);
        strcpy(g_status, "Opened in Notepad: "); strcat(g_status, it->name);
    } else {
        spawn_bg("XXD.MEX", it->name);
        strcpy(g_status, "Hex view: "); strcat(g_status, it->name);
    }
}

static void create_new_file(const char *raw) {
    char clean[16];
    normalize_name(clean, sizeof(clean), raw);
    if (!clean[0]) {
        strcpy(g_status, "Invalid filename");
        return;
    }
    FILE *fp = fopen(clean, "wb");
    if (!fp) {
        strcpy(g_status, "Create failed: "); strcat(g_status, clean);
        return;
    }
    fclose(fp);
    reload_files(clean);
    strcpy(g_status, "Created "); strcat(g_status, clean);
}

static void rename_selected(const char *raw_new) {
    const struct file_item *it = selected_item();
    if (!it) return;
    if (it->kind != 2u) {
        strcpy(g_status, "Cannot rename read-only MiniFS file");
        return;
    }
    char dst[16];
    normalize_name(dst, sizeof(dst), raw_new);
    if (!dst[0] || strcmp(dst, it->name) == 0) {
        strcpy(g_status, "Rename unchanged");
        return;
    }
    char src[16];
    strcpy(src, it->name);

    if (rename(src, dst) != 0) {
        strcpy(g_status, "Rename failed");
        return;
    }
    reload_files(dst);
    strcpy(g_status, "Renamed ");
    strcat(g_status, src);
    strcat(g_status, " -> ");
    strcat(g_status, dst);
}

static void delete_selected_confirmed(void) {
    const struct file_item *it = selected_item();
    if (!it || it->kind != 2u) {
        strcpy(g_status, "Read-only MiniFS file");
        return;
    }
    char nm[16];
    strcpy(nm, it->name);
    if (remove(nm) == 0) {
        reload_files(NULL);
        strcpy(g_status, "Deleted "); strcat(g_status, nm);
    } else {
        strcpy(g_status, "Delete failed");
    }
}

static void trigger_rename(UiCtx *u) {
    const struct file_item *it = selected_item();
    if (!it) return;
    if (it->kind != 2u) {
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
    if (it->kind != 2u) {
        strcpy(g_status, "Read-only MiniFS file (cannot delete)");
        u->dirty = 1;
        return;
    }
    g_modal = MODAL_DELETE;
    u->dirty = 1;
}

int main(void) {
    if (minios_canvas_open("Files") < 0)
        return 1;
    minios_canvas_config(580, 380, 360, 220, 0);
    minios_canvas_batch(1);
    minios_canvas_capture(1);

    UiCtx ui;
    ui_ctx_init(&ui);
    reload_files(NULL);
    int last_theme = minios_get_theme();

    while (!ui.closed) {
        struct minios_canvas_event ev;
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

        if (!ui.dirty) {
            minios_sleep_ms(16);
            continue;
        }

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

        /* 2. Top Toolbar */
        ui_toolbar(0, MENU_H, w, TOOLBAR_H);
        int ty = MENU_H + 3;
        int bx = 6;
        if (ui_tool_btn(&ui, 10, bx, ty, 48, 22, "Open", 0))
            open_selected(0);
        bx += 52;
        if (ui_tool_btn(&ui, 11, bx, ty, 44, 22, "New", 0)) {
            strcpy(g_prompt_buf, "NEW.TXT");
            g_modal = MODAL_NEW;
            ui.dirty = 1;
        }
        bx += 48;
        if (ui_tool_btn(&ui, 12, bx, ty, 60, 22, "Rename", 0))
            trigger_rename(&ui);
        bx += 64;
        if (ui_tool_btn(&ui, 13, bx, ty, 58, 22, "Delete", 0))
            trigger_delete(&ui);
        bx += 62;
        if (ui_tool_btn(&ui, 14, bx, ty, 48, 22, "Sync", 0)) {
            if (minios_sync() == 0) strcpy(g_status, "Synced SaveFS to floppy");
            else strcpy(g_status, "Sync failed");
            ui.dirty = 1;
        }
        bx += 52;
        if (ui_tool_btn(&ui, 15, bx, ty, 58, 22, "Reload", 0)) {
            reload_files(NULL);
            strcpy(g_status, "Reloaded directory");
            ui.dirty = 1;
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
            } else if (k == 'n' || k == 'N') {
                strcpy(g_prompt_buf, "NEW.TXT");
                g_modal = MODAL_NEW;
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
                else strcpy(g_status, "Sync failed");
            } else if (k == 'f' || k == 'F') {
                reload_files(NULL);
                strcpy(g_status, "Reloaded directory");
            } else if (k == MINIOS_KEY_ESC) {
                ui.closed = 1;
            }
        }

        int c1 = inner_w - 118;
        if (c1 < 80) c1 = 80;
        int col_w[3] = { c1, 58, 60 };
        ui_table_header(lx + 2, body_y + 2, inner_w, HDR_H, k_tcols, col_w, 3);
        ui_scrollbar_v(&ui, 72, lx + lw - SB_SIZE - 2, body_y + 2, body_h - 4,
                       g_vis_n, vis_rows, &g_scroll);

        for (int i = 0; i < vis_rows; i++) {
            int idx = g_scroll + i;
            if (idx >= g_vis_n) break;
            const struct file_item *it = &g_all[g_vis[idx]];
            char szbuf[16];
            char kbuf[16];
            fmt_size(szbuf, it->size);
            strcpy(kbuf, file_type_label(it->name));
            if (it->kind == 2u) strcat(kbuf, "*");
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
                fmt_size(szb, it->size);
                strcpy(meta, szb);
                strcat(meta, " | ");
                strcat(meta, file_type_label(it->name));
                strcat(meta, it->kind == 2u ? " | RW" : " | RO");
                ui_label_sec(px, py, meta, pw);
                py += 14;

                /* Live preview well */
                int prev_h = body_h - (py - body_y) - 36;
                if (prev_h >= 40) {
                    ui_well(px, py, pw, prev_h);
                    if (g_prev_is_text) {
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
                    } else {
                        ui_text_clip(px + 6, py + 8, "Binary / Media file", pw - 12, ui_sec());
                        ui_text_clip(px + 6, py + 24, "Double-click or click", pw - 12, ui_sec());
                        ui_text_clip(px + 6, py + 38, "Open / Hex below.", pw - 12, ui_sec());
                    }
                }

                /* Bottom quick action buttons in right pane */
                int ab_y = body_y + body_h - 30;
                int half = (pw - 6) / 2;
                if (half > 84) half = 84;
                if (ui_btn(&ui, 80, px, ab_y, half, 22,
                           is_text_file(it->name) ? "Notepad" : "Open", 1))
                    open_selected(0);
                if (ui_btn(&ui, 81, px + half + 6, ab_y, half, 22, "Hex", 0))
                    open_selected(2);
            } else {
                ui_label_sec(rx + 10, body_y + 34, "No files in view", rw - 20);
            }
        }

        /* 5. Bottom Status Bar */
        int sy = h - STATUS_H;
        ui_statusbar(0, sy, w, STATUS_H, g_status);
        int rw_cnt = 0;
        for (int i = 0; i < g_all_n; i++)
            if (g_all[i].kind == 2u) rw_cnt++;
        char rinfo[40], nb[12];
        ui_fmt_i32(nb, g_vis_n);
        strcpy(rinfo, nb);
        strcat(rinfo, "/");
        ui_fmt_i32(nb, g_all_n);
        strcat(rinfo, nb);
        strcat(rinfo, " files (");
        ui_fmt_i32(nb, rw_cnt);
        strcat(rinfo, nb);
        strcat(rinfo, " RW)");
        int riw = (int)strlen(rinfo) * UI_CHAR_W + 12;
        if (w - riw > 140) {
            minios_canvas_rect(w - riw - 4, sy + 2, riw + 2, STATUS_H - 4,
                               (cur_theme == 3) ? UI_COL_CL_FACE : ui_surf());
            minios_canvas_text(w - riw, sy + (STATUS_H - UI_CHAR_H) / 2, rinfo, ui_sec());
        }

        /* 6. Menu Bar Popups */
        if (open_menu == 0) {
            int mi = ui_menu_popup(&ui, 500, menu_xs[0], MENU_H, 196, k_menu_file, 11);
            if (mi == 0) open_selected(0);
            else if (mi == 1) open_selected(1);
            else if (mi == 2) open_selected(2);
            else if (mi == 4) { strcpy(g_prompt_buf, "NEW.TXT"); g_modal = MODAL_NEW; ui.dirty = 1; }
            else if (mi == 5) trigger_rename(&ui);
            else if (mi == 6) trigger_delete(&ui);
            else if (mi == 8) {
                if (minios_sync() == 0) strcpy(g_status, "Synced SaveFS to floppy");
                else strcpy(g_status, "Sync failed");
                ui.dirty = 1;
            } else if (mi == 9) { reload_files(NULL); strcpy(g_status, "Reloaded"); ui.dirty = 1; }
            else if (mi == 10) ui.closed = 1;
        } else if (open_menu == 1) {
            const char *fitems[5];
            fitems[0] = (g_cat == 0) ? "[x] All Files" : "[ ] All Files";
            fitems[1] = (g_cat == 1) ? "[x] User (RW)" : "[ ] User (RW)";
            fitems[2] = (g_cat == 2) ? "[x] Text & Code" : "[ ] Text & Code";
            fitems[3] = (g_cat == 3) ? "[x] Pictures" : "[ ] Pictures";
            fitems[4] = (g_cat == 4) ? "[x] Apps & Bins" : "[ ] Apps & Bins";
            int mi = ui_menu_popup(&ui, 501, menu_xs[1], MENU_H, 168, fitems, 5);
            if (mi >= 0 && mi < 5) {
                g_cat = mi;
                g_sel = 0;
                g_scroll = 0;
                rebuild_filter();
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
            int ci = ui_menu_popup(&ui, 510, g_ctx_x, g_ctx_y, 192, k_ctx_file, 6);
            if (ci == 0) open_selected(0);
            else if (ci == 1) open_selected(1);
            else if (ci == 2) open_selected(2);
            else if (ci == 4) trigger_rename(&ui);
            else if (ci == 5) trigger_delete(&ui);
            if (ci >= 0) ui.dirty = 1;
        }

        /* 7. Modal Dialogs */
        ui.modal_active = 0;
        if (g_modal == MODAL_NEW) {
            int mres = ui_modal_prompt(&ui, 210, "New File",
                                       "Enter filename (<= 15 chars, ASCII):",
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
                                       "Enter new filename (<= 15 chars):",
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
        } else if (g_modal == MODAL_DELETE) {
            const struct file_item *it = selected_item();
            char l1[48];
            strcpy(l1, "Delete ");
            strcat(l1, it ? it->name : "file");
            strcat(l1, " from RAMFS?");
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
        }

        ui_ctx_end_frame(&ui);
    }

    minios_canvas_capture(0);
    minios_canvas_batch(0);
    minios_canvas_close();
    return 0;
}
