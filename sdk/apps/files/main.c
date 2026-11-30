/* MiniOS 2.0 Files (sdk/apps/files/main.c)
 *
 * Native 32bpp Ring-3 File Manager built on theme-aware <ui_card.h>:
 *   - Automatically adapts to Modern Light/Slate, Global Dark, and Classic 95 3D
 *   - Left category sidebar: All Files, User (RW), Text & Code, Pictures, Apps
 *   - Top toolbar: Open, Edit, Hex, Delete, Sync, Reload
 *   - Main file table with RO/RW storage badges, keyboard & mouse navigation
 *
 * 100% original MIT code. Integer-only, MiniCC --slim -O1 --gui safe.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <minios.h>
#include <ui_card.h>

#define TOP_H     40
#define SIDE_W    116
#define BOT_H     24
#define ROW_H     22
#define MAX_FILES 96
#define CAT_COUNT 5

struct file_item {
    char name[16];
    uint32_t size;
    uint32_t kind; /* 1 = MiniFS (RO), 2 = RAMFS/SaveFS (RW) */
};

static int g_w = 540;
static int g_h = 360;
static int g_mx = -1;
static int g_my = -1;
static int g_cat = 0;
static int g_sel = 0;
static int g_scroll = 0;
static int g_all_n = 0;
static int g_vis_n = 0;
static struct file_item g_all[MAX_FILES];
static int g_vis[MAX_FILES];
static uint32_t g_last_click_ms = 0;
static int g_last_click_row = -1;
static char g_status[64] = "Ready";

static const char *const k_cats[CAT_COUNT] = {
    "All Files", "User (RW)", "Text & Code", "Pictures", "Apps"
};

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

static int file_matches_cat(const struct file_item *it, int cat) {
    if (cat == 0) return 1;
    if (cat == 1) return it->kind == 2u;
    if (cat == 2) {
        return ends_ci(it->name, ".TXT") || ends_ci(it->name, ".C") ||
               ends_ci(it->name, ".H") || ends_ci(it->name, ".PY") ||
               ends_ci(it->name, ".MD") || ends_ci(it->name, ".CFG");
    }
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
    if (ends_ci(name, ".TXT") || ends_ci(name, ".MD")) return "Text";
    return "File";
}

static void fmt_u32(char *buf, uint32_t v) {
    char tmp[16];
    int n = 0;
    if (v == 0) { buf[0] = '0'; buf[1] = 0; return; }
    while (v > 0 && n < 15) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    for (int i = 0; i < n; i++) buf[i] = tmp[n - 1 - i];
    buf[n] = 0;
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
}

static void reload_files(void) {
    g_all_n = 0;
    struct minios_dirent de;
    for (uint32_t i = 0; i < MAX_FILES; i++) {
        if (minios_readdir(i, &de) <= 0) break;
        memcpy(g_all[g_all_n].name, de.name, 16);
        g_all[g_all_n].name[15] = 0;
        g_all[g_all_n].size = de.size;
        g_all[g_all_n].kind = de.kind;
        g_all_n++;
    }
    rebuild_filter();
}

static int list_rows_visible(void) {
    int lh = g_h - TOP_H - BOT_H - 36;
    int r = lh / ROW_H;
    return r < 1 ? 1 : r;
}

static void ensure_sel_visible(void) {
    int rows = list_rows_visible();
    if (g_sel < g_scroll) g_scroll = g_sel;
    if (g_sel >= g_scroll + rows) g_scroll = g_sel - rows + 1;
    if (g_scroll < 0) g_scroll = 0;
}

static void spawn_bg(const char *prog, const char *arg1) {
    const char *argv[2];
    struct minios_spawn_req req;
    memset(&req, 0, sizeof(req));
    argv[0] = prog; argv[1] = arg1;
    req.name = prog; req.argv = argv; req.argc = arg1 ? 2u : 1u;
    req.console_id = -1; req.pipe_in = -1; req.pipe_out = -1;
    req.flags = MINIOS_SPAWN_BG;
    minios_spawn_ex(&req);
}

static void open_selected(int mode) {
    if (g_vis_n <= 0 || g_sel < 0 || g_sel >= g_vis_n) return;
    const struct file_item *it = &g_all[g_vis[g_sel]];
    if (mode == 2) {
        spawn_bg("XXD.MEX", it->name);
        strcpy(g_status, "Hex view: "); strcat(g_status, it->name);
        return;
    }
    if (mode == 1) {
        spawn_bg("EDIT.MEX", it->name);
        strcpy(g_status, "Editing: "); strcat(g_status, it->name);
        return;
    }
    if (ends_ci(it->name, ".PPM")) {
        spawn_bg("PAINT.MEX", it->name);
        strcpy(g_status, "Opened in Paint: "); strcat(g_status, it->name);
    } else if (ends_ci(it->name, ".MEX")) {
        spawn_bg(it->name, NULL);
        strcpy(g_status, "Launched: "); strcat(g_status, it->name);
    } else if (ends_ci(it->name, ".PY")) {
        spawn_bg("MPY.BIN", it->name);
        strcpy(g_status, "Running Python: "); strcat(g_status, it->name);
    } else {
        spawn_bg("EDIT.MEX", it->name);
        strcpy(g_status, "Editing: "); strcat(g_status, it->name);
    }
}

static void delete_selected(void) {
    if (g_vis_n <= 0 || g_sel < 0 || g_sel >= g_vis_n) return;
    const struct file_item *it = &g_all[g_vis[g_sel]];
    if (it->kind != 2u) {
        strcpy(g_status, "Read-only MiniFS file");
        return;
    }
    char nm[16];
    strcpy(nm, it->name);
    if (remove(nm) == 0) {
        strcpy(g_status, "Deleted "); strcat(g_status, nm);
        reload_files();
    } else {
        strcpy(g_status, "Delete failed");
    }
}

static void draw_toolbar(void) {
    minios_canvas_rect(0, 0, g_w, TOP_H, ui_surf());
    ui_divider(0, TOP_H - (ui_is_classic() ? 2 : 1), g_w);

    int can_del = (g_vis_n > 0 && g_sel >= 0 && g_sel < g_vis_n &&
                   g_all[g_vis[g_sel]].kind == 2u);

    int x = 10, y = 7;
    ui_button(x, y, 60, 26, "Open", 1, ui_hit(g_mx, g_my, x, y, 60, 26));
    x += 68;
    ui_button(x, y, 56, 26, "Edit", 0, ui_hit(g_mx, g_my, x, y, 56, 26));
    x += 64;
    ui_button(x, y, 52, 26, "Hex", 0, ui_hit(g_mx, g_my, x, y, 52, 26));
    x += 60;
    if (can_del) {
        int hov = ui_hit(g_mx, g_my, x, y, 66, 26);
        if (ui_is_classic())
            ui_button(x, y, 66, 26, "Delete", 0, hov);
        else
            ui_button_ex(x, y, 66, 26, "Delete",
                         hov ? UI_COL_ERR : ui_surf(), UI_COL_ERR,
                         hov ? UI_COL_WHITE : UI_COL_ERR);
    } else if (ui_is_classic()) {
        ui_bevel(x, y, 66, 26, 0, UI_COL_CL_FACE);
        ui_text_clip(x + 10, y + 9, "Delete", 50, UI_COL_CL_SHADOW);
    } else {
        ui_button_ex(x, y, 66, 26, "Delete", ui_bg(), ui_div(), ui_sec());
    }

    int rx = g_w - 138;
    if (rx > x + 76) {
        ui_button(rx, y, 60, 26, "Sync", 0, ui_hit(g_mx, g_my, rx, y, 60, 26));
        ui_button(rx + 68, y, 60, 26, "Reload", 0,
                  ui_hit(g_mx, g_my, rx + 68, y, 60, 26));
    }
}

static void draw_sidebar(void) {
    int sy = TOP_H;
    int sh = g_h - TOP_H - BOT_H;
    minios_canvas_rect(0, sy, SIDE_W, sh, ui_surf());
    if (ui_is_classic()) {
        minios_canvas_rect(SIDE_W - 2, sy, 1, sh, UI_COL_CL_SHADOW);
        minios_canvas_rect(SIDE_W - 1, sy, 1, sh, UI_COL_WHITE);
    } else {
        minios_canvas_rect(SIDE_W - 1, sy, 1, sh, ui_bdr());
    }

    for (int i = 0; i < CAT_COUNT; i++) {
        int ny = sy + 10 + i * 30;
        int hov = ui_hit(g_mx, g_my, 6, ny, SIDE_W - 13, 26);
        ui_nav_item(6, ny, SIDE_W - 13, 26, k_cats[i], g_cat == i, hov);
    }
}

static void draw_file_list(void) {
    int lx = SIDE_W + 10;
    int ly = TOP_H + 10;
    int lw = g_w - SIDE_W - 20;
    int lh = g_h - TOP_H - BOT_H - 20;
    if (lw < 160) lw = 160;
    if (lh < 60) lh = 60;

    ui_well(lx, ly, lw, lh);

    /* Table header */
    int pad = ui_is_classic() ? 2 : 1;
    if (ui_is_classic()) {
        ui_bevel(lx + pad, ly + pad, lw - pad * 2, 20, 0, UI_COL_CL_FACE);
    } else {
        minios_canvas_rect(lx + 1, ly + 1, lw - 2, 22, ui_bg());
        minios_canvas_rect(lx + 1, ly + 23, lw - 2, 1, ui_div());
    }

    int c_name = lx + 12;
    int c_type = lx + lw - 184;
    int c_size = lx + lw - 116;
    int c_kind = lx + lw - 44;
    uint32_t hcol = ui_is_classic() ? UI_COL_CL_DARK : ui_sec();
    ui_text_clip(c_name, ly + 8, "Name", c_type - c_name - 6, hcol);
    ui_text_clip(c_type, ly + 8, "Type", 60, hcol);
    ui_text_clip(c_size, ly + 8, "Size", 64, hcol);
    ui_text_clip(c_kind, ly + 8, "FS", 32, hcol);

    int rows = list_rows_visible();
    if (g_vis_n == 0) {
        ui_text_clip(lx + 16, ly + 36, "No files in this category.", lw - 32, ui_sec());
        return;
    }

    for (int r = 0; r < rows; r++) {
        int idx = g_scroll + r;
        if (idx >= g_vis_n) break;
        const struct file_item *it = &g_all[g_vis[idx]];
        int ry = ly + 25 + r * ROW_H;
        if (ry + ROW_H > ly + lh - pad) break;

        int sel = (idx == g_sel);
        int hov = ui_hit(g_mx, g_my, lx + pad, ry, lw - pad * 2, ROW_H);
        if (sel) {
            minios_canvas_rect(lx + pad, ry, lw - pad * 2, ROW_H, ui_sel_bg());
            if (!ui_is_classic())
                minios_canvas_rect(lx + pad, ry + 3, 3, ROW_H - 6, ui_accent());
        } else if (hov) {
            minios_canvas_rect(lx + pad, ry, lw - pad * 2, ROW_H, ui_hov());
        }

        char sbuf[16];
        fmt_size(sbuf, it->size);
        uint32_t fg_name = sel ? ui_sel_fg() : (ui_is_classic() ? UI_COL_CL_DARK : ui_pri());
        uint32_t fg_meta = sel && (ui_is_classic() || ui_is_dark()) ? UI_COL_WHITE : ui_sec();
        ui_text_clip(c_name, ry + 7, it->name, c_type - c_name - 8, fg_name);
        ui_text_clip(c_type, ry + 7, file_type_label(it->name), 60, fg_meta);
        ui_text_clip(c_size, ry + 7, sbuf, 64, fg_meta);

        if (it->kind == 2u) {
            minios_canvas_rect(c_kind - 2, ry + 4, 24, 14, UI_COL_TEAL);
            minios_canvas_text(c_kind + 2, ry + 7, "RW", UI_COL_WHITE);
        } else {
            minios_canvas_rect(c_kind - 2, ry + 4, 24, 14, ui_hov());
            minios_canvas_text(c_kind + 2, ry + 7, "RO", ui_sec());
        }
    }
}

static void render(void) {
    ui_begin_frame();
    draw_toolbar();
    draw_sidebar();
    draw_file_list();

    char left[64], n1[16];
    fmt_u32(n1, (uint32_t)g_vis_n);
    strcpy(left, n1); strcat(left, " items  |  "); strcat(left, g_status);
    ui_statusbar(0, g_h - BOT_H, g_w, BOT_H, left);
    minios_canvas_present();
}

static void handle_click(int mx, int my) {
    if (my < TOP_H) {
        if (ui_hit(mx, my, 10, 7, 60, 26)) { open_selected(0); return; }
        if (ui_hit(mx, my, 78, 7, 56, 26)) { open_selected(1); return; }
        if (ui_hit(mx, my, 142, 7, 52, 26)) { open_selected(2); return; }
        if (ui_hit(mx, my, 202, 7, 66, 26)) { delete_selected(); return; }
        int rx = g_w - 138;
        if (rx > 278) {
            if (ui_hit(mx, my, rx, 7, 60, 26)) { minios_sync(); strcpy(g_status, "Synced SaveFS"); return; }
            if (ui_hit(mx, my, rx + 68, 7, 60, 26)) { reload_files(); strcpy(g_status, "Refreshed"); return; }
        }
        return;
    }

    if (mx < SIDE_W && my >= TOP_H && my < g_h - BOT_H) {
        for (int i = 0; i < CAT_COUNT; i++) {
            int ny = TOP_H + 10 + i * 30;
            if (ui_hit(mx, my, 6, ny, SIDE_W - 13, 26)) {
                g_cat = i; g_sel = 0; g_scroll = 0;
                rebuild_filter(); strcpy(g_status, k_cats[i]);
                return;
            }
        }
        return;
    }

    int lx = SIDE_W + 10, ly = TOP_H + 10;
    int lw = g_w - SIDE_W - 20, lh = g_h - TOP_H - BOT_H - 20;
    if (ui_hit(mx, my, lx + 2, ly + 25, lw - 4, lh - 27)) {
        int r = (my - (ly + 25)) / ROW_H;
        int idx = g_scroll + r;
        if (idx >= 0 && idx < g_vis_n) {
            uint32_t now = minios_ticks_ms();
            g_sel = idx;
            if (idx == g_last_click_row && (now - g_last_click_ms) < 450u) {
                open_selected(0); g_last_click_row = -1;
            } else {
                g_last_click_row = idx; g_last_click_ms = now;
                strcpy(g_status, g_all[g_vis[idx]].name);
            }
        }
    }
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "--selftest") == 0) {
        reload_files();
        printf("FILES selftest OK (%d files)\n", g_all_n);
        return 0;
    }

    reload_files();
    if (minios_canvas_open("MiniOS Files") != 0) {
        printf("files: cannot open GUI window\n");
        return 1;
    }
    minios_canvas_size(&g_w, &g_h);
    minios_canvas_batch(1);
    minios_canvas_capture(1);
    render();

    struct minios_canvas_event ev;
    int running = 1;
    uint32_t last_chk = minios_ticks_ms();
    int last_theme = g_ui_theme;
    while (running) {
        int dirty = 0;
        while (minios_canvas_event(&ev) > 0) {
            if (ev.closed || ev.type == 6) { running = 0; break; }
            if (ev.type == 5) { minios_canvas_size(&g_w, &g_h); ensure_sel_visible(); dirty = 1; }
            else if (ev.type == 3) { g_mx = ev.x; g_my = ev.y; dirty = 1; }
            else if (ev.type == 1) { g_mx = ev.x; g_my = ev.y; handle_click(ev.x, ev.y); dirty = 1; }
            else if (ev.type == 4) {
                uint32_t k = ev.key;
                if (k == 27 || k == 'q' || k == 'Q') { running = 0; break; }
                else if (k == 0x80 || k == 'k' || k == 'K') { if (g_sel > 0) g_sel--; ensure_sel_visible(); dirty = 1; }
                else if (k == 0x81 || k == 'j' || k == 'J') { if (g_sel + 1 < g_vis_n) g_sel++; ensure_sel_visible(); dirty = 1; }
                else if (k == '\n' || k == '\r') { open_selected(0); dirty = 1; }
                else if (k == 'r' || k == 'R') { reload_files(); strcpy(g_status, "Refreshed"); dirty = 1; }
            }
        }
        uint32_t now = minios_ticks_ms();
        if (now - last_chk >= 500u) {
            last_chk = now;
            int cur_t = minios_get_theme();
            if (cur_t != last_theme) { last_theme = cur_t; dirty = 1; }
        }
        if (dirty && running) { last_theme = minios_get_theme(); render(); }
        else minios_sleep_ms(16);
    }

    minios_canvas_capture(0);
    minios_canvas_batch(0);
    minios_canvas_close();
    return 0;
}
