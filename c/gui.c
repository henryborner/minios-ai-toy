#include "gui.h"
#include "gui_damage.h"
#include "gui_font.h"

/* MiniOS High-Resolution Minimalist Card metrics (active at >= 800px wide). */
#define UI_HI        (scr_w >= 800)
#define UI_FONT_H    (UI_HI ? 16 : 8)
#define UI_ROW_H     (UI_HI ? 18 : 9)
#define UI_TOP_Y     (UI_HI ? 0 : 18)
#define TASKBAR_H    (UI_HI ? 38 : 14)
#define TASKBAR_Y    (scr_h - TASKBAR_H)
#define SHADOW_PX    (UI_HI ? 5 : 3)
#define TERM_PAD_X   (UI_HI ? 10 : 4)

/* MiniOS Minimalist Card palette indices (232..255). */
#define COL_WP_TOP      232
#define COL_WP_MID1     233
#define COL_WP_MID2     234
#define COL_WP_BOT      235
#define COL_WP_ACCENT   236
#define COL_CARD_BG     237
#define COL_CARD_SURF   15
#define COL_CARD_HOV    239
#define COL_BORDER      240
#define COL_BORDER_IN   241
#define COL_TEXT_PRI    242
#define COL_TEXT_SEC    243
#define COL_TB_BG       244
#define COL_TB_HOV      245
#define COL_TB_ACT      246
#define COL_TB_LINE     247
#define COL_DARK_WIN    248
#define COL_DARK_CARD   249
#define COL_DARK_BDR    250
#define COL_ACCENT      251
#define COL_ACCENT_SOFT 252
#define COL_ACCENT_HOV  253
#define COL_SHADOW_1    254
#define COL_SHADOW_2    255

#define TERM_ROWS 96
#define TERM_COLS 80
#define GUI_KEY_PGUP 0xFE
#define GUI_KEY_PGDN 0xFF
#define GUI_KEY_UP 0xF7
#define GUI_KEY_DOWN 0xF8
#define GUI_KEY_LEFT 0xF9
#define GUI_KEY_RIGHT 0xFA
#define GUI_KEY_HOME 0xFB
#define GUI_KEY_END 0xFC
#define GUI_KEY_DEL 0xFD
#define SYS_W (UI_HI ? 520 : 236)
#define SYS_H (UI_HI ? 336 : 98)
#define ABOUT_W (UI_HI ? 360 : 208)
#define ABOUT_H (UI_HI ? 236 : 104)

#define NCONS 8
#define WIN_C0 0
#define WIN_C1 1
#define WIN_C2 2
#define WIN_C3 3
#define WIN_C4 4
#define WIN_C5 5
#define WIN_C6 6
#define WIN_C7 7
#define WIN_SYS 8
#define WIN_ABOUT 9
#define WIN_FILES 10
#define WIN_SYS_COUNT 11
#define WIN_CANVAS_BASE WIN_SYS_COUNT

#define MENU_X (UI_HI ? 8 : 2)
#define MENU_W (UI_HI ? 232 : 120)
#define MENU_ITEM_H (UI_HI ? 28 : 12)
#define MENU_HDR_H (UI_HI ? 34 : 0)
#define MENU_ITEMS 11
#define MENU_H (MENU_HDR_H + MENU_ITEMS * MENU_ITEM_H + (UI_HI ? 12 : 4))
#define MENU_Y (TASKBAR_Y - MENU_H - (UI_HI ? 8 : 4))

#define LIST_W (UI_HI ? 280 : 188)
#define LIST_X ((scr_w - LIST_W) / 2)
#define LIST_ITEM_H (UI_HI ? 28 : 16)
#define LIST_HDR_H (UI_HI ? 34 : 14)

#define CTX_W (UI_HI ? 192 : 128)
#define CTX_ITEM_H (UI_HI ? 26 : 12)

#define HIT_NONE 0
#define HIT_START 1
#define HIT_TB_C1 2
#define HIT_TB_C2 3
#define HIT_TB_SYS 4
#define HIT_TB_WIN 5
#define HIT_TB_WINDOW_BASE 400000
#define HIT_MENU_BASE 100
#define HIT_OK 300
#define HIT_CTX_BASE 1000
#define HIT_SYS_TAB_BASE 1600
#define HIT_SYS_ROW_BASE 1700
#define HIT_SYS_KILL 1800
#define HIT_FILES_ROW_BASE 1900
#define HIT_FILES_BTN_BASE 2000
#define HIT_ICON_BASE 2100
/* Per-window ranges are spaced so a growable window table cannot collide. */
#define HIT_CLOSE_BASE 10000
#define HIT_LIST_BASE 20000
#define TITLE_H (UI_HI ? 32 : 16)
#define BODY_DY (TITLE_H - 11)
#define TEXT_DY (TITLE_H + (UI_HI ? 8 : 3))
#define CAP_BTN_W (UI_HI ? 36 : 12)
#define CAP_BTN_H (UI_HI ? 30 : 12)
#define HIT_TITLE_BASE 30000
#define HIT_BODY_BASE 40000
#define HIT_SCROLL_BASE 50000
#define HIT_MIN_BASE 60000
#define HIT_MAX_BASE 70000
#define HIT_RESIZE_BASE 200000
#define CANVAS_MAX_W 600
#define CANVAS_MAX_H 420

struct console {
    int x, y, w, h;
    int win_id;
    char title[32];
    char term[TERM_ROWS][TERM_COLS];
    int n;
    int cur;
    int col;
    int scroll;
    int cols, rows;
    u8 esc;
    u8 cur_attr;
    u8 ansi_len;
    char ansi_buf[8];
    u8 *attrs;
    u8 wants_shell;
    u8 shell_started;
    u32 shell_respawn_at;
};

struct window {
    struct rect previous_bounds;
    u8 previous_minimized, previous_maximized, previous_visible;
    int previous_z;
    int x, y, w, h;
    int saved_x, saved_y, saved_w, saved_h;
    u8 visible;
    u8 minimized;
    u8 maximized;
    const char *title;
};

struct canvas_state {
    struct damage unpublished;
    u8 *buf, *back, *target;
    int w, h;
    int open, batch, key_capture;
    int win_id;
    u32 owner_pid;
    char title[32];
    struct gui_canvas_event queue[32];
    u8 qhead, qtail;
};
static struct canvas_state *canvases;
static int canvas_cap, canvas_live;
static struct canvas_state *canvas_active;
static struct window *wins;
static int *zorder;
static int win_cap, win_live;

static int list_height(void) {
    int pad = UI_HI ? 62 : 28;
    int h = pad + win_live * LIST_ITEM_H;
    int max = TASKBAR_Y - (UI_HI ? 48 : 16);
    if (h > max) h = max;
    if (h < (UI_HI ? 96 : 44)) h = (UI_HI ? 96 : 44);
    return h;
}

static int list_y(void) {
    return (TASKBAR_Y - list_height()) / 2;
}
static void win_tables_grow(void);
static int win_add(void);
static void canvas_tables_grow(void);

#define canvas_buf       (canvas_active->buf)
#define canvas_back      (canvas_active->back)
#define canvas_target    (canvas_active->target)
#define canvas_w         (canvas_active->w)
#define canvas_h         (canvas_active->h)
#define canvas_queue     (canvas_active->queue)
#define canvas_qhead     (canvas_active->qhead)
#define canvas_qtail     (canvas_active->qtail)
#define canvas_open      (canvas_active->open)
#define canvas_batch     (canvas_active->batch)
#define canvas_key_capture (canvas_active->key_capture)
#define canvas_title     (canvas_active->title)

static u8 *fb;
static u32 *fb32;
static u32 pal32[256];
static const u8 *const FONT = (const u8 *)0x000FFA6E;

static int con_w = 296;
static int con_h = 144;
static int term_vis = 14;
static int term_width = 35;

static struct console *consoles;
static int console_cap;
static int console_count = 4;
static void console_tables_grow(void);
static int console_index_for_window(int wid);
static struct console *console_for_window(int wid);
static char console_titles[NCONS][32];
static int focus_win;
static int last_console;
static struct console *sys_output;

static int menu_open;
static int list_open;
static int list_sel;
static int ctx_open;
static int ctx_x, ctx_y;
static int ctx_count;
static int ctx_target;

static u8 *term_attrs;
static int term_attrs_cap = NCONS;
static u8 term_default_attr = 0xF0;
static int term_dark;
static volatile int pending_py_flag;
static char pending_py_name[17];
static int files_scroll;
static int files_sel;
void gui_desktop_theme(int t);
static int icon_sel = -1;
static int desktop_theme;
static int canvas_slot_for_window(int id);
static int sys_tab;
static int sys_task_sel;
static char clipboard[256];
static int clipboard_len;
static int sel_id = -1;
static int sel_active;
static int sel_r0, sel_c0, sel_r1, sel_c1;



static int pressed_hit;
static int drag_win;
static int drag_dx, drag_dy;
static int resize_win = -1;
static int resize_dir;
static int resize_sx, resize_sy, resize_sw, resize_sh;
static int scroll_drag = -1;
static int snap_mode;
static int last_buttons;

static char clock_hm[6];
static char clock_hms[9];
static char date_str[11];
static char uptime_str[9];
static struct damage pending_damage;
static u8 redraw_busy;
static int pointer_x, pointer_y, caret_on, memory_bar;
static int cursor_hot_x, cursor_hot_y;
static const int cursor_hot_x_table[5] = {0, 6, 6, 6, 6};
static const int cursor_hot_y_table[5] = {0, 8, 9, 8, 8};

static u32 perf_redraws, perf_full_redraws, perf_pixels, perf_damage_rects;
static u32 perf_mouse_events, perf_canvas_presents;
static u32 perf_redraw_cycles, perf_max_cycles;

static u32 perf_tsc(void) {
    u32 lo, hi;
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    return lo;
}

static void perf_reset(void) {
    perf_redraws = perf_full_redraws = perf_pixels = 0;
    perf_damage_rects = perf_mouse_events = perf_canvas_presents = 0;
    perf_redraw_cycles = perf_max_cycles = 0;
}

/* Last composed GUI state, used by the independent observer. */
static int observer_ready;
static int prev_pointer_x, prev_pointer_y;
static int prev_cursor_valid;
static int prev_cursor_x, prev_cursor_y, prev_cursor_shape;
static int prev_buttons, prev_pressed_hit, prev_hover_hit;
static int prev_focus_win = -1;
static int prev_icon_sel = -1;
static int prev_menu_open, prev_list_open, prev_ctx_open;
static int prev_list_sel;
static int prev_list_y, prev_list_h, prev_win_live;
static int prev_ctx_x, prev_ctx_y, prev_ctx_count;
static int prev_snap_mode;
static int prev_desktop_theme;
static int prev_clock_ok;
static char prev_clock[6];
static u32 prev_panel_tick;
static int prev_sys_tab = -1, prev_sys_sel = -1;
static int prev_files_sel = -1, prev_files_scroll;
static int prev_caret_valid, prev_caret_x, prev_caret_y;
static u8 prev_caret_on;

static int compose_active;
static int compose_x0, compose_y0, compose_x1, compose_y1;
static u32 rtc_last_tick;
static u8 rtc_valid;

static const char cursor_art[18][13] = {
    "X...........", "XX..........", "XWX.........", "XWWX........",
    "XWWWX.......", "XWWWWX......", "XWWWWWX.....", "XWWWWWWX....",
    "XWWWWWWWX...", "XWWWWWWWWX..", "XWWWWWWWWWX.", "XWWWWWXXXXXX",
    "XWWWXWX.....", "XWWX.XWX....", "XWX..XWX....", "XX....XWX...",
    "X.....XWX...", "......XXX..."
};
static int cursor_shape;

static inline u8 inb(u16 port) {
    u8 value;
    __asm__ __volatile__("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void outb(u16 port, u8 value) {
    __asm__ __volatile__("outb %0, %1" : : "a"(value), "Nd"(port));
}

/* -----------------------------------------------------------------------------
 * Framebuffer primitives
 * ----------------------------------------------------------------------------- */
/* MiniOS Modern ANSI 16 palette (6-bit VGA DAC 0..63). */
static const u8 base_palette[48] = {
    4,  5,  6,      /*  0: deep charcoal black (#111318) */
    0,  30, 52,     /*  1: MiniOS Accent Blue (#0078D4) */
    4,  31, 4,      /*  2: Forest Green (#107C10) */
    0,  35, 37,     /*  3: Modern Teal (#008B94) */
    48, 11, 7,      /*  4: Crimson Red (#C42B1C) */
    34, 6,  38,     /*  5: Royal Purple (#881798) */
    39, 23, 0,      /*  6: Warm Amber (#9D5D00) */
    56, 57, 59,     /*  7: Soft Light Gray (#E5E8EE) */
    27, 29, 32,     /*  8: Muted Slate Gray (#6E7681) */
    15, 39, 63,     /*  9: Bright Sky Blue (#3B9EFF) */
    9,  49, 23,     /* 10: Fresh Terminal Green (#22C55E) */
    14, 47, 61,     /* 11: Crisp Terminal Cyan (#38BDF8) */
    58, 4,  9,      /* 12: Close Hover Red (#E81123) */
    48, 33, 62,     /* 13: Soft Lavender Magenta (#C084FC) */
    62, 50, 5,      /* 14: Crisp Terminal Yellow (#FACC15) */
    63, 63, 63      /* 15: Pure White (#FFFFFF) */
};

/* MiniOS Minimalist Card UI colors for indices 232..255 (6-bit DAC). */
static const u8 card_ui_palette[72] = {
    4,  8,  15,     /* 232 COL_WP_TOP      #0F1F3D */
    5,  11, 22,     /* 233 COL_WP_MID1     #152E58 */
    7,  16, 30,     /* 234 COL_WP_MID2     #1D4279 */
    10, 22, 38,     /* 235 COL_WP_BOT      #28599C */
    13, 26, 44,     /* 236 COL_WP_ACCENT   #346BB3 */
    60, 61, 62,     /* 237 COL_CARD_BG     #F3F5F8 */
    63, 63, 63,     /* 238 reserved white  #FFFFFF */
    57, 59, 60,     /* 239 COL_CARD_HOV    #E8EDF3 */
    51, 53, 55,     /* 240 COL_BORDER      #CFD6DF */
    56, 57, 59,     /* 241 COL_BORDER_IN   #E3E8EE */
    7,  9,  10,     /* 242 COL_TEXT_PRI    #1D232A */
    23, 25, 28,     /* 243 COL_TEXT_SEC    #5C6672 */
    6,  7,  9,      /* 244 COL_TB_BG       #181C24 */
    9,  11, 13,     /* 245 COL_TB_HOV      #252B36 */
    12, 14, 17,     /* 246 COL_TB_ACT      #2F3746 */
    12, 14, 18,     /* 247 COL_TB_LINE     #303846 */
    7,  8,  10,     /* 248 COL_DARK_WIN    #1C2028 */
    9,  10, 13,     /* 249 COL_DARK_CARD   #252A34 */
    14, 15, 19,     /* 250 COL_DARK_BDR    #373E4C */
    0,  30, 52,     /* 251 COL_ACCENT      #0078D4 */
    54, 58, 62,     /* 252 COL_ACCENT_SOFT #DCEBFB */
    7,  34, 55,     /* 253 COL_ACCENT_HOV  #1B8AE0 */
    3,  5,  9,      /* 254 COL_SHADOW_1    #0D1526 */
    5,  9,  15      /* 255 COL_SHADOW_2    #16243D */
};

static void set_palette(void) {
    u8 pal[768];
    for (int i = 0; i < 48; i++)
        pal[i] = base_palette[i];
    for (int r = 0; r < 6; r++) {
        for (int g = 0; g < 6; g++) {
            for (int b = 0; b < 6; b++) {
                int i = 16 + r * 36 + g * 6 + b;
                pal[i * 3 + 0] = (u8)((r * 63 + 2) / 5);
                pal[i * 3 + 1] = (u8)((g * 63 + 2) / 5);
                pal[i * 3 + 2] = (u8)((b * 63 + 2) / 5);
            }
        }
    }
    for (int i = 0; i < 72; i++)
        pal[232 * 3 + i] = card_ui_palette[i];
    for (int i = 0; i < 256; i++) {
        u32 r6 = pal[i * 3 + 0];
        u32 g6 = pal[i * 3 + 1];
        u32 b6 = pal[i * 3 + 2];
        u32 r8 = (r6 << 2) | (r6 >> 4);
        u32 g8 = (g6 << 2) | (g6 >> 4);
        u32 b8 = (b6 << 2) | (b6 >> 4);
        pal32[i] = (r8 << 16) | (g8 << 8) | b8;
    }
    if (vbe_bpp == 8) {
        outb(0x3C8, 0);
        for (int i = 0; i < 768; i++)
            outb(0x3C9, pal[i]);
    }
}

static int clip_x0, clip_y0, clip_x1, clip_y1;

static int rect_intersects(int ax, int ay, int aw, int ah,
                           int bx, int by, int bw, int bh) {
    return ax < bx + bw && ax + aw > bx && ay < by + bh && ay + ah > by;
}

/* Damage may be posted from a syscall, Task 0 or an interrupt. Only the
 * bounded queue transfer needs exclusion; drawing runs with the caller's IF. */
static u32 damage_lock(void) {
    u32 flags;
    __asm__ __volatile__("pushf; pop %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static void damage_unlock(u32 flags) {
    __asm__ __volatile__("push %0; popf" : : "r"(flags) : "memory", "cc");
}

static void mark_bounds(struct rect r) {
    u32 flags = damage_lock();
    damage_add(&pending_damage, r, scr_w, scr_h);
    damage_unlock(flags);
}

static void mark_rect(int x, int y, int w, int h) {
    mark_bounds((struct rect){x, y, x + w, y + h});
}

static struct rect window_bounds(int id) {
    if (id < 0 || id >= win_live || !wins[id].visible)
        return (struct rect){0};
    const struct window *w = &wins[id];
    int sh = SHADOW_PX;
    return (struct rect){w->x, w->y, w->x + w->w + sh, w->y + w->h + sh};
}

static void mark_window(int id) {
    mark_bounds(window_bounds(id));
}

static void mark_taskbar(void) {
    mark_rect(0, TASKBAR_Y, scr_w, scr_h - TASKBAR_Y);
}

static int first_console_row(const struct console *c) {
    return max_i(0, c->n - c->rows - c->scroll);
}

static void mark_console_rect(struct console *c) {
    if (c && c->win_id >= 0 && c->win_id < win_live &&
        wins[c->win_id].visible)
        mark_rect(c->x, c->y + TITLE_H, c->w, c->h - TITLE_H);
}

static void mark_cells(struct console *c, int row, int first, int end) {
    if (!c || c->win_id < 0 || c->win_id >= win_live ||
        !wins[c->win_id].visible)
        return;
    int visible = row - first_console_row(c);
    int rh = UI_ROW_H;
    if (visible >= 0 && visible < c->rows)
        mark_rect(c->x + TERM_PAD_X + first * 8, c->y + TEXT_DY + visible * rh,
                  (min_i(c->cols, end) - first) * 8, rh);
}

static void mark_clock_rect(void) {
    if (UI_HI)
        mark_rect(scr_w - 132, TASKBAR_Y, 132, TASKBAR_H);
    else
        mark_rect(scr_w - 56, TASKBAR_Y, 52, 14);
}

static void clip_full(void) {
    if (compose_active) {
        clip_x0 = compose_x0;
        clip_y0 = compose_y0;
        clip_x1 = compose_x1;
        clip_y1 = compose_y1;
    } else {
        clip_x0 = 0;
        clip_y0 = 0;
        clip_x1 = scr_w;
        clip_y1 = scr_h;
    }
}

static void clip_set(int x, int y, int w, int h) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > scr_w) w = scr_w - x;
    if (y + h > scr_h) h = scr_h - y;
    if (w < 0) w = 0;
    if (h < 0) h = 0;
    clip_x0 = x;
    clip_y0 = y;
    clip_x1 = x + w;
    clip_y1 = y + h;
    if (compose_active) {
        if (clip_x0 < compose_x0) clip_x0 = compose_x0;
        if (clip_y0 < compose_y0) clip_y0 = compose_y0;
        if (clip_x1 > compose_x1) clip_x1 = compose_x1;
        if (clip_y1 > compose_y1) clip_y1 = compose_y1;
        if (clip_x1 < clip_x0) clip_x1 = clip_x0;
        if (clip_y1 < clip_y0) clip_y1 = clip_y0;
    }
}

static void fill_rect(int x, int y, int w, int h, u8 color) {
    if (w <= 0 || h <= 0)
        return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x < clip_x0) { w -= clip_x0 - x; x = clip_x0; }
    if (y < clip_y0) { h -= clip_y0 - y; y = clip_y0; }
    if (x + w > scr_w) w = scr_w - x;
    if (y + h > scr_h) h = scr_h - y;
    if (x + w > clip_x1) w = clip_x1 - x;
    if (y + h > clip_y1) h = clip_y1 - y;
    if (w <= 0 || h <= 0)
        return;
    if (vbe_bpp == 32 && fb32) {
        u32 c32 = pal32[color];
        for (int yy = 0; yy < h; yy++) {
            u32 *p = &fb32[(y + yy) * scr_w + x];
            for (int xx = 0; xx < w; xx++)
                p[xx] = c32;
        }
        return;
    }
    u32 pattern = (u32)color * 0x01010101u;
    for (int yy = 0; yy < h; yy++) {
        u8 *p = &fb[(y + yy) * scr_w + x];
        int xx = 0;
        for (; xx + 4 <= w; xx += 4)
            *(u32 *)(p + xx) = pattern;
        while (xx < w)
            p[xx++] = color;
    }
}

static void fill_rect32(int x, int y, int w, int h, u32 rgb) {
    if (w <= 0 || h <= 0 || !fb32)
        return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x < clip_x0) { w -= clip_x0 - x; x = clip_x0; }
    if (y < clip_y0) { h -= clip_y0 - y; y = clip_y0; }
    if (x + w > scr_w) w = scr_w - x;
    if (y + h > scr_h) h = scr_h - y;
    if (x + w > clip_x1) w = clip_x1 - x;
    if (y + h > clip_y1) h = clip_y1 - y;
    if (w <= 0 || h <= 0)
        return;
    for (int yy = 0; yy < h; yy++) {
        u32 *p = &fb32[(y + yy) * scr_w + x];
        for (int xx = 0; xx < w; xx++)
            p[xx] = rgb;
    }
}

static void blend_rect32(int x, int y, int w, int h, u32 rgb, u32 alpha) {
    if (w <= 0 || h <= 0 || !fb32 || alpha == 0)
        return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x < clip_x0) { w -= clip_x0 - x; x = clip_x0; }
    if (y < clip_y0) { h -= clip_y0 - y; y = clip_y0; }
    if (x + w > scr_w) w = scr_w - x;
    if (y + h > scr_h) h = scr_h - y;
    if (x + w > clip_x1) w = clip_x1 - x;
    if (y + h > clip_y1) h = clip_y1 - y;
    if (w <= 0 || h <= 0)
        return;
    u32 inv = 256u - alpha;
    u32 sr = ((rgb >> 16) & 0xFFu) * alpha;
    u32 sg = ((rgb >> 8) & 0xFFu) * alpha;
    u32 sb = (rgb & 0xFFu) * alpha;
    for (int yy = 0; yy < h; yy++) {
        u32 *p = &fb32[(y + yy) * scr_w + x];
        for (int xx = 0; xx < w; xx++) {
            u32 d = p[xx];
            u32 dr = (sr + ((d >> 16) & 0xFFu) * inv) >> 8;
            u32 dg = (sg + ((d >> 8) & 0xFFu) * inv) >> 8;
            u32 db = (sb + (d & 0xFFu) * inv) >> 8;
            p[xx] = (dr << 16) | (dg << 8) | db;
        }
    }
}

static void draw_char(int x, int y, char ch, u8 color, int scale) {
    if (scale < 1)
        scale = 1;
    if (UI_HI) {
        u8 uc = (u8)ch;
        if (uc >= 32 && uc <= 126) {
            const u8 *glyph = gui_font_8x16[uc - 32];
            for (int r = 0; r < 16; r++) {
                u8 bits = glyph[r];
                if (!bits)
                    continue;
                int c = 0;
                while (c < 8) {
                    if (!(bits & (0x80u >> c))) {
                        c++;
                        continue;
                    }
                    int run = 1;
                    while (c + run < 8 && (bits & (0x80u >> (c + run))))
                        run++;
                    fill_rect(x + c * scale, y + r * scale,
                              run * scale, scale, color);
                    c += run;
                }
            }
            return;
        }
    }
    const u8 *glyph = FONT + (u8)ch * 8;
    int yoff = UI_HI ? 4 * scale : 0;
    for (int r = 0; r < 8; r++) {
        u8 bits = glyph[r];
        int c = 0;
        while (c < 8) {
            if (!(bits & (0x80u >> c))) {
                c++;
                continue;
            }
            int run = 1;
            while (c + run < 8 && (bits & (0x80u >> (c + run))))
                run++;
            fill_rect(x + c * scale, y + yoff + r * scale,
                      run * scale, scale, color);
            c += run;
        }
    }
}

static void text(int x, int y, const char *s, u8 color) {
    while (*s) {
        draw_char(x, y, *s++, color, 1);
        x += 8;
        if (x >= scr_w)
            break;
    }
}

static void text_clip(int x, int y, const char *s, u8 color, int maxx) {
    while (*s && x + 8 <= maxx) {
        draw_char(x, y, *s++, color, 1);
        x += 8;
    }
}

static void text2(int x, int y, const char *s, u8 color) {
    while (*s) {
        draw_char(x, y, *s++, color, 2);
        x += 16;
        if (x >= scr_w)
            break;
    }
}

static int inside(int x, int y, int rx, int ry, int rw, int rh);

static u8 is_pressed(int hit) {
    return pressed_hit == hit && (last_buttons & 1);
}

static void stroke_rect(int x, int y, int w, int h, u8 col) {
    if (w <= 0 || h <= 0)
        return;
    fill_rect(x, y, w, 1, col);
    fill_rect(x, y + h - 1, w, 1, col);
    fill_rect(x, y, 1, h, col);
    fill_rect(x + w - 1, y, 1, h, col);
}

static void draw_card(int x, int y, int w, int h, u8 fill, u8 border) {
    fill_rect(x, y, w, h, fill);
    stroke_rect(x, y, w, h, border);
}

static void draw_shadow(int x, int y, int w, int h) {
    if (UI_HI) {
        if (vbe_bpp == 32 && fb32) {
            /* Smooth 4-layer alpha-blended MiniOS card elevation shadow */
            static const u8 alphas[4] = { 64, 42, 24, 12 };
            for (int i = 0; i < 4; i++) {
                blend_rect32(x + w + i, y + 3 + i, 1, h - 3, 0x00000000u, alphas[i]);
                blend_rect32(x + 3 + i, y + h + i, w - 2, 1, 0x00000000u, alphas[i]);
            }
            return;
        }
        /* Crisp, subtle 3px MiniOS card elevation shadow (right + bottom). */
        fill_rect(x + w, y + 3, 2, h, COL_SHADOW_2);
        fill_rect(x + 3, y + h, w, 2, COL_SHADOW_2);
        fill_rect(x + w, y + 2, 1, h, COL_SHADOW_1);
        fill_rect(x + 2, y + h, w, 1, COL_SHADOW_1);
    } else {
        fill_rect(x + 3, y + 3, w, h, 8);
    }
}

/* Original MiniOS geometric "M" monogram emblem. */
static void draw_minios_logo(int x, int y, int w, int h, u8 col) {
    int t = (w >= 20) ? 4 : (w >= 14 ? 3 : 2);
    int mid = w / 2;
    int vy = (h * 5) / 8;
    if (vy < 2) vy = 2;
    fill_rect(x, y, t, h, col);
    fill_rect(x + w - t, y, t, h, col);
    for (int dy = 0; dy < vy; dy++) {
        int dx = (dy * (mid - t)) / (vy - 1);
        fill_rect(x + t - 1 + dx, y + dy, t, 1, col);
        fill_rect(x + w - t - dx, y + dy, t, 1, col);
    }
}

static void draw_btn_flat(int x, int y, int w, int h, const char *label,
                          int hit, int primary) {
    int hov = inside(pointer_x, pointer_y, x, y, w, h);
    int prs = is_pressed(hit);
    u8 bg, bdr, fg;
    if (primary) {
        bg = prs ? 1 : (hov ? COL_ACCENT_HOV : COL_ACCENT);
        bdr = bg;
        fg = 15;
    } else {
        bg = prs ? COL_ACCENT_SOFT : (hov ? COL_CARD_HOV : COL_CARD_SURF);
        bdr = (hov || prs) ? COL_ACCENT : COL_BORDER;
        fg = COL_TEXT_PRI;
    }
    draw_card(x, y, w, h, bg, bdr);
    int len = 0;
    while (label[len]) len++;
    int tx = x + (w - len * 8) / 2;
    int ty = y + (h - UI_FONT_H) / 2;
    text(tx, ty, label, fg);
}

static void raise_box_col(int x, int y, int w, int h, u8 face) {
    fill_rect(x, y, w, h, 0);
    fill_rect(x + 1, y + 1, w - 2, h - 2, face);
    fill_rect(x + 1, y + 1, w - 2, 1, 15);
    fill_rect(x + 1, y + 1, 1, h - 2, 15);
    fill_rect(x + 1, y + h - 2, w - 2, 1, 8);
    fill_rect(x + w - 2, y + 1, 1, h - 2, 8);
}

static void sunken_box(int x, int y, int w, int h) {
    fill_rect(x, y, w, h, 0);
    fill_rect(x + 1, y + 1, w - 2, h - 2, 7);
    fill_rect(x + 1, y + 1, w - 2, 1, 8);
    fill_rect(x + 1, y + 1, 1, h - 2, 8);
    fill_rect(x + 1, y + h - 2, w - 2, 1, 15);
    fill_rect(x + w - 2, y + 1, 1, h - 2, 15);
}

static void classic_bevel(int x, int y, int w, int h, int sunken) {
    if (w < 4 || h < 4) return;
    if (vbe_bpp == 32 && fb32) {
        u32 face = 0x00C0C0C0u;
        u32 tl1 = sunken ? 0x00808080u : 0x00FFFFFFu;
        u32 tl2 = sunken ? 0x00000000u : 0x00DFDFDFu;
        u32 br1 = sunken ? 0x00FFFFFFu : 0x00000000u;
        u32 br2 = sunken ? 0x00DFDFDFu : 0x00808080u;
        fill_rect32(x, y, w, h, face);
        fill_rect32(x, y, w, 1, tl1);
        fill_rect32(x, y, 1, h, tl1);
        fill_rect32(x + 1, y + 1, w - 2, 1, tl2);
        fill_rect32(x + 1, y + 1, 1, h - 2, tl2);
        fill_rect32(x, y + h - 1, w, 1, br1);
        fill_rect32(x + w - 1, y, 1, h, br1);
        fill_rect32(x + 1, y + h - 2, w - 2, 1, br2);
        fill_rect32(x + w - 2, y + 1, 1, h - 2, br2);
        return;
    }
    if (sunken) sunken_box(x, y, w, h);
    else raise_box_col(x, y, w, h, 7);
}

static inline void copy_span(u8 *dst, const u8 *src, int bytes) {
    if (bytes >= 16 && (bytes & 3) == 0) {
        u32 *d = (u32 *)dst;
        const u32 *s = (const u32 *)src;
        u32 n = (u32)(bytes >> 2);
        __asm__ __volatile__("cld; rep movsl"
                             : "+D"(d), "+S"(s), "+c"(n)
                             :
                             : "memory");
        return;
    }
    int i = 0;
    for (; i + 4 <= bytes; i += 4)
        *(u32 *)(dst + i) = *(const u32 *)(src + i);
    while (i < bytes) {
        dst[i] = src[i];
        i++;
    }
}

static void blit_rect(int x, int y, int w, int h) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > scr_w) w = scr_w - x;
    if (y + h > scr_h) h = scr_h - y;
    if (w <= 0 || h <= 0)
        return;
    if (vbe_active && vbe_lfb) {
        if (vbe_bpp == 32 && fb32) {
            for (int yy = 0; yy < h; yy++) {
                u8 *dst = (u8 *)vbe_lfb + (u32)(y + yy) * vbe_pitch + (u32)x * 4u;
                const u8 *src = (const u8 *)(fb32 + (u32)(y + yy) * (u32)scr_w + (u32)x);
                copy_span(dst, src, w * 4);
            }
            return;
        }
        for (int yy = 0; yy < h; yy++) {
            u8 *dst = (u8 *)vbe_lfb + (u32)(y + yy) * vbe_pitch + (u32)x;
            const u8 *src = fb + (u32)(y + yy) * (u32)scr_w + (u32)x;
            copy_span(dst, src, w);
        }
        return;
    }
    u8 *dst = (u8 *)0x000A0000;
    for (int yy = 0; yy < h; yy++)
        copy_span(dst + (y + yy) * scr_w + x,
                  fb + (y + yy) * scr_w + x, w);
}

/* -----------------------------------------------------------------------------
 * RTC / time strings
 * ----------------------------------------------------------------------------- */
static u8 cmos_read(u8 reg) {
    outb(0x70, (u8)(0x80 | reg));
    return inb(0x71);
}

static int bcd2(u8 v) {
    return (v >> 4) * 10 + (v & 0x0F);
}

static void two_digits(char *out, int value) {
    out[0] = (char)('0' + (value / 10) % 10);
    out[1] = (char)('0' + value % 10);
}

static void update_clock(int force) {
    if (!force && rtc_valid && (u32)(ticks - rtc_last_tick) < 50)
        return;
    rtc_last_tick = ticks;
    rtc_valid = 1;
    int sec = bcd2(cmos_read(0x00));
    int min = bcd2(cmos_read(0x02));
    int hour = bcd2(cmos_read(0x04));
    int day = bcd2(cmos_read(0x07));
    int month = bcd2(cmos_read(0x08));
    int year = bcd2(cmos_read(0x09));
    int century = bcd2(cmos_read(0x32));

    clock_hm[0] = (char)('0' + hour / 10);
    clock_hm[1] = (char)('0' + hour % 10);
    clock_hm[2] = ':';
    clock_hm[3] = (char)('0' + min / 10);
    clock_hm[4] = (char)('0' + min % 10);
    clock_hm[5] = 0;

    two_digits(&clock_hms[0], hour);
    clock_hms[2] = ':';
    two_digits(&clock_hms[3], min);
    clock_hms[5] = ':';
    two_digits(&clock_hms[6], sec);
    clock_hms[8] = 0;

    two_digits(&date_str[0], century);
    two_digits(&date_str[2], year);
    date_str[4] = '-';
    two_digits(&date_str[5], month);
    date_str[7] = '-';
    two_digits(&date_str[8], day);
    date_str[10] = 0;
}

static void make_uptime(void) {
    u32 sec = ticks / 100;
    u32 h = (sec / 3600) % 100;
    u32 m = (sec / 60) % 60;
    u32 s = sec % 60;
    two_digits(&uptime_str[0], (int)h);
    uptime_str[2] = ':';
    two_digits(&uptime_str[3], (int)m);
    uptime_str[5] = ':';
    two_digits(&uptime_str[6], (int)s);
    uptime_str[8] = 0;
}

/* -----------------------------------------------------------------------------
 * Window management
 * ----------------------------------------------------------------------------- */
static void bring_front(int id) {
    int pos = 0;
    for (int i = 0; i < win_live; i++) {
        if (zorder[i] == id) {
            pos = i;
            break;
        }
    }
    if (pos == win_live - 1)
        return;
    mark_window(id);
    for (int i = pos; i < win_live - 1; i++)
        zorder[i] = zorder[i + 1];
    zorder[win_live - 1] = id;
}

static void focus_window(int id) {
    if (id < 0 || id >= win_live)
        return;
    wins[id].visible = 1;
    wins[id].minimized = 0;
    focus_win = id;
    bring_front(id);
    int ci = console_index_for_window(id);
    if (ci >= 0) {
        sys_output = &consoles[ci];
        last_console = ci;
    }
}

int gui_focused_console(void) {
    int ci = console_index_for_window(focus_win);
    return ci >= 0 ? ci : last_console;
}

int gui_runtime_keyboard_wanted(void) {
    if (canvas_slot_for_window(focus_win) >= 0) {
        int ci = canvas_slot_for_window(focus_win);
        if (ci >= 0)
            return canvases[ci].open && canvases[ci].key_capture;
    }
    return menu_open || list_open || focus_win == WIN_ABOUT ||
           focus_win == WIN_SYS || focus_win == WIN_FILES;
}

extern u32 kernel_current_pid(void);

static int canvas_slot_for_window(int id) {
    for (int i = 0; i < canvas_live; i++)
        if (canvases[i].win_id == id)
            return i;
    return -1;
}

static int canvas_slot_for_owner(u32 pid) {
    for (int i = 0; i < canvas_live; i++)
        if (canvases[i].open && canvases[i].owner_pid == pid)
            return i;
    return -1;
}

static int __attribute__((unused)) canvas_first_window(void) {
    for (int i = 0; i < canvas_live; i++)
        if (canvases[i].open)
            return canvases[i].win_id;
    return -1;
}

static int canvas_alloc_slot(void) {
    for (int i = 0; i < canvas_live; i++)
        if (!canvases[i].open && canvases[i].owner_pid == 0)
            return i;
    if (canvas_live >= canvas_cap)
        canvas_tables_grow();
    if (canvas_live >= canvas_cap)
        return -1;
    int slot = canvas_live++;
    struct canvas_state *cs = &canvases[slot];
    for (u32 i = 0; i < sizeof(*cs); i++)
        ((u8 *)cs)[i] = 0;
    cs->w = UI_HI ? 480 : ((scr_w >= 640) ? 300 : 180);
    cs->h = UI_HI ? 320 : ((scr_w >= 640) ? 200 : 120);
    cs->win_id = win_add();
    if (cs->win_id < 0) {
        canvas_live--;
        return -1;
    }
    return slot;
}

static int canvas_current_slot(void) {
    int s = canvas_slot_for_owner(kernel_current_pid());
    if (s < 0)
        s = 0;
    canvas_active = &canvases[s];
    return s;
}

int gui_canvas_keyboard(void) {
    int s = canvas_current_slot();
    return canvases[s].open && canvas_key_capture &&
           focus_win == canvases[s].win_id;
}

int gui_canvas_is_open(void) {
    for (int i = 0; i < canvas_live; i++)
        if (canvases[i].open)
            return 1;
    return 0;
}

void gui_canvas_capture(int on) {
    canvas_current_slot();
    canvas_key_capture = on;
}

static void focus_fallback(void) {
    for (int i = win_live - 1; i >= 0; i--) {
        int id = zorder[i];
        if (wins[id].visible) {
            focus_window(id);
            return;
        }
    }
    focus_win = -1;
}

static void hide_window(int id) {
    wins[id].visible = 0;
    wins[id].minimized = 0;
    if (focus_win == id)
        focus_fallback();
}

static void minimize_window(int id) {
    wins[id].visible = 0;
    wins[id].minimized = 1;
    if (focus_win == id)
        focus_fallback();
}

extern void *kernel_alloc_pages_zero(u32 pages);
extern void kernel_free_pages_ptr(void *p, u32 pages);

static void win_tables_grow(void) {
    int ncap = win_cap ? win_cap * 2 : 16;
    u32 wb = (u32)(ncap * sizeof(struct window));
    u32 zb = (u32)(ncap * sizeof(int));
    u32 wp = (wb + 4095u) / 4096u;
    u32 zp = (zb + 4095u) / 4096u;
    struct window *nw = (struct window *)kernel_alloc_pages_zero(wp);
    int *nz = (int *)kernel_alloc_pages_zero(zp);
    if (!nw || !nz) {
        if (nw) kernel_free_pages_ptr(nw, wp);
        if (nz) kernel_free_pages_ptr(nz, zp);
        return;
    }
    for (int i = 0; i < win_live; i++) {
        nw[i] = wins[i];
        nz[i] = zorder[i];
    }
    if (wins) {
        u32 oldp = ((u32)(win_cap * sizeof(struct window)) + 4095u) / 4096u;
        kernel_free_pages_ptr(wins, oldp);
    }
    if (zorder) {
        u32 oldp = ((u32)(win_cap * sizeof(int)) + 4095u) / 4096u;
        kernel_free_pages_ptr(zorder, oldp);
    }
    wins = nw;
    zorder = nz;
    win_cap = ncap;
}

static int win_add(void) {
    if (win_live >= win_cap)
        win_tables_grow();
    if (win_live >= win_cap)
        return -1;
    int id = win_live++;
    wins[id].visible = 0;
    wins[id].minimized = 0;
    wins[id].maximized = 0;
    wins[id].title = "";
    zorder[id] = id;
    return id;
}

static void canvas_tables_grow(void) {
    int ncap = canvas_cap ? canvas_cap * 2 : 4;
    u32 bytes = (u32)(ncap * sizeof(struct canvas_state));
    u32 pages = (bytes + 4095u) / 4096u;
    struct canvas_state *nc =
        (struct canvas_state *)kernel_alloc_pages_zero(pages);
    if (!nc)
        return;
    int active_idx = (canvas_active && canvases) ? (int)(canvas_active - canvases) : -1;
    for (int i = 0; i < canvas_live; i++)
        nc[i] = canvases[i];
    if (canvases) {
        u32 oldp = ((u32)(canvas_cap * sizeof(struct canvas_state)) + 4095u) / 4096u;
        kernel_free_pages_ptr(canvases, oldp);
    }
    canvases = nc;
    canvas_cap = ncap;
    for (int i = 0; i < canvas_live; i++)
        if (nc[i].win_id >= 0)
            wins[nc[i].win_id].title = nc[i].title;
    canvas_active = (active_idx >= 0) ? &canvases[active_idx] : &canvases[0];
}

static void init_windows(void) {
    win_cap = win_live = 0;
    canvas_cap = canvas_live = 0;
    win_tables_grow();
    canvas_tables_grow();
    canvas_active = &canvases[0];
    if (UI_HI) {
        con_w = (scr_w >= 1000) ? 688 : 632;
        con_h = (scr_h >= 720) ? 516 : 436;
        term_width = (con_w - 28) / 8;
        if (term_width > TERM_COLS - 2) term_width = TERM_COLS - 2;
        term_vis = (con_h - TITLE_H - 14) / UI_ROW_H;
        canvas_w = 480;
        canvas_h = 320;

        int base_x = (scr_w >= 1000) ? 168 : 124;
        int base_y = (scr_h >= 720) ? 56 : 30;
        for (int i = 0; i < NCONS; i++) {
            wins[WIN_C0 + i].x = base_x + i * 26;
            wins[WIN_C0 + i].y = base_y + i * 24;
        }
        wins[WIN_SYS].x = (scr_w - SYS_W) / 2 + 40;
        wins[WIN_SYS].y = (TASKBAR_Y - SYS_H) / 2;
        wins[WIN_ABOUT].x = (scr_w - ABOUT_W) / 2;
        wins[WIN_ABOUT].y = (TASKBAR_Y - ABOUT_H) / 2;
    } else if (scr_w >= 640) {
        term_width = 72;
        term_vis = 26;
        con_w = 596;
        con_h = 252;
        canvas_w = 300;
        canvas_h = 200;

        wins[WIN_C0].x = 12;  wins[WIN_C0].y = 24;
        wins[WIN_C1].x = 28;  wins[WIN_C1].y = 198;
        wins[WIN_C2].x = 20;  wins[WIN_C2].y = 110;
        wins[WIN_C3].x = 36;  wins[WIN_C3].y = 136;
        wins[WIN_C4].x = 44;  wins[WIN_C4].y = 146;
        wins[WIN_C5].x = 52;  wins[WIN_C5].y = 156;
        wins[WIN_C6].x = 60;  wins[WIN_C6].y = 166;
        wins[WIN_C7].x = 68;  wins[WIN_C7].y = 176;

        wins[WIN_SYS].x = 300; wins[WIN_SYS].y = 260;
        wins[WIN_ABOUT].x = (scr_w - ABOUT_W) / 2;
        wins[WIN_ABOUT].y = (TASKBAR_Y - ABOUT_H) / 2;
    } else {
        term_width = 35;
        term_vis = 14;
        con_w = 296;
        con_h = 144;
        canvas_w = 180;
        canvas_h = 120;

        wins[WIN_C0].x = 12;  wins[WIN_C0].y = 22;
        wins[WIN_C1].x = 16;  wins[WIN_C1].y = 28;
        wins[WIN_C2].x = 20;  wins[WIN_C2].y = 34;
        wins[WIN_C3].x = 24;  wins[WIN_C3].y = 40;
        wins[WIN_C4].x = 28;  wins[WIN_C4].y = 44;
        wins[WIN_C5].x = 32;  wins[WIN_C5].y = 48;
        wins[WIN_C6].x = 36;  wins[WIN_C6].y = 52;
        wins[WIN_C7].x = 40;  wins[WIN_C7].y = 56;

        wins[WIN_SYS].x = 42; wins[WIN_SYS].y = 42;
        wins[WIN_ABOUT].x = 56; wins[WIN_ABOUT].y = 48;
    }

    for (int i = 0; i < NCONS; i++) {
        wins[i].w = con_w;
        wins[i].h = con_h;
        wins[i].visible = (i == 0);
        wins[i].minimized = 0;
    }
    for (int i = 0; i < NCONS; i++) {
        console_titles[i][0] = 'C'; console_titles[i][1] = 'o';
        console_titles[i][2] = 'n'; console_titles[i][3] = 's';
        console_titles[i][4] = 'o'; console_titles[i][5] = 'l';
        console_titles[i][6] = 'e'; console_titles[i][7] = ' ';
        console_titles[i][8] = (char)('1' + i);
        console_titles[i][9] = 0;
        consoles[i].win_id = i;
        for (int k = 0; k < 10; k++)
            consoles[i].title[k] = console_titles[i][k];
        wins[i].title = consoles[i].title;
    }

    wins[WIN_SYS].w = UI_HI ? SYS_W : ((scr_w >= 640) ? 320 : SYS_W);
    wins[WIN_SYS].h = UI_HI ? SYS_H : ((scr_w >= 640) ? 190 : SYS_H);
    wins[WIN_SYS].visible = 0;
    wins[WIN_SYS].minimized = 0;
    wins[WIN_SYS].title = "System Information";

    wins[WIN_ABOUT].w = ABOUT_W; wins[WIN_ABOUT].h = ABOUT_H;
    wins[WIN_ABOUT].visible = 0;
    wins[WIN_ABOUT].minimized = 0;
    wins[WIN_ABOUT].title = "About MiniOS";

    wins[WIN_FILES].w = UI_HI ? 520 : ((scr_w >= 640) ? 380 : 272);
    wins[WIN_FILES].h = UI_HI ? 380 : ((scr_w >= 640) ? 160 : 82);
    wins[WIN_FILES].x = UI_HI ? 180 : ((scr_w >= 640) ? 24 : 20);
    wins[WIN_FILES].y = UI_HI ? 120 : ((scr_w >= 640) ? 286 : 104);
    wins[WIN_FILES].visible = 0;
    wins[WIN_FILES].minimized = 0;
    wins[WIN_FILES].title = "Files";

    win_live = WIN_SYS_COUNT;
    for (int i = 0; i < win_live; i++)
        zorder[i] = i;
    focus_win = WIN_C0;
}

/* -----------------------------------------------------------------------------
 * Terminal / shell
 * ----------------------------------------------------------------------------- */
static int line_len(struct console *c, int index) {
    int n = 0;
    while (n < TERM_COLS - 1 && c->term[index][n])
        n++;
    return n;
}

static void term_clear(struct console *c) {
    mark_console_rect(c);
    for (int r = 0; r < TERM_ROWS; r++)
        for (int col = 0; col < TERM_COLS; col++) {
            c->term[r][col] = 0;
            if (c->attrs)
                c->attrs[r * TERM_COLS + col] = term_default_attr;
        }
    c->n = 1;
    c->cur = 0;
    c->col = 0;
    c->scroll = 0;
    c->esc = 0;
    c->cur_attr = term_default_attr;
    c->ansi_len = 0;
}

static void term_newline(struct console *c) {
    int was_scrolled = c->scroll > 0;
    if (c->n >= c->rows)
        mark_console_rect(c);
    else
        mark_cells(c, c->n, 0, c->cols);
    if (c->n < TERM_ROWS) {
        for (int col = 0; col < TERM_COLS; col++) {
            c->term[c->n][col] = 0;
            if (c->attrs)
                c->attrs[c->n * TERM_COLS + col] = term_default_attr;
        }
        c->cur = c->n;
        c->n++;
    } else {
        for (int r = 1; r < TERM_ROWS; r++)
            for (int col = 0; col < TERM_COLS; col++) {
                c->term[r - 1][col] = c->term[r][col];
                if (c->attrs)
                    c->attrs[(r - 1) * TERM_COLS + col] =
                        c->attrs[r * TERM_COLS + col];
            }
        for (int col = 0; col < TERM_COLS; col++) {
            c->term[TERM_ROWS - 1][col] = 0;
            if (c->attrs)
                c->attrs[(TERM_ROWS - 1) * TERM_COLS + col] = term_default_attr;
        }
        c->cur = TERM_ROWS - 1;
    }
    if (was_scrolled) {
        c->scroll++;
        int max = c->n > c->rows ? c->n - c->rows : 0;
        if (c->scroll > max)
            c->scroll = max;
    }
    c->col = 0;
}

static void term_scroll_by(struct console *c, int delta) {
    int old = c->scroll;
    int max = c->n > c->rows ? c->n - c->rows : 0;
    c->scroll += delta;
    if (c->scroll < 0)
        c->scroll = 0;
    if (c->scroll > max)
        c->scroll = max;
    if (old != c->scroll)
        mark_console_rect(c);
}

static void scroll_metrics(struct console *c, int *bx, int *by, int *bh,
                           int *thumb, int *pos) {
    int track_h = c->rows * UI_ROW_H - 2;
    int t = track_h * c->rows / (c->n > 0 ? c->n : 1);
    int min_t = UI_HI ? 24 : 8;
    if (t < min_t) t = min_t;
    if (t > track_h) t = track_h;
    int max = c->n > c->rows ? c->n - c->rows : 0;
    int travel = track_h - t;
    int p = max > 0 ? travel * (max - c->scroll) / max : 0;
    *bx = c->x + c->w - (UI_HI ? 10 : 8);
    *by = c->y + TEXT_DY;
    *bh = track_h;
    *thumb = t;
    *pos = p;
}

static int scrollbar_hit(struct console *c, int x, int y) {
    if (c->n <= c->rows)
        return 0;
    int bx, by, bh, thumb, pos;
    scroll_metrics(c, &bx, &by, &bh, &thumb, &pos);
    (void)thumb;
    (void)pos;
    return x >= bx - 2 && x < bx + (UI_HI ? 8 : 5) && y >= by && y < by + bh;
}

static void scrollbar_set_from_y(struct console *c, int y) {
    if (c->n <= c->rows)
        return;
    int old = c->scroll;
    int bx, by, bh, thumb, pos;
    scroll_metrics(c, &bx, &by, &bh, &thumb, &pos);
    (void)bx;
    (void)pos;
    int max = c->n - c->rows;
    int travel = bh - thumb;
    int rel = y - by - thumb / 2;
    if (rel < 0) rel = 0;
    if (rel > travel) rel = travel;
    c->scroll = max - (travel > 0 ? (rel * max + travel / 2) / travel : 0);
    if (c->scroll < 0) c->scroll = 0;
    if (c->scroll > max) c->scroll = max;
    if (old != c->scroll)
        mark_console_rect(c);
}

static void scrollbar_draw(struct console *c) {
    if (c->n <= c->rows)
        return;
    int bx, by, bh, thumb, pos;
    scroll_metrics(c, &bx, &by, &bh, &thumb, &pos);
    if (UI_HI) {
        u8 track = term_dark ? COL_DARK_CARD : COL_CARD_HOV;
        u8 bar = term_dark ? COL_DARK_BDR : COL_BORDER;
        fill_rect(bx, by, 6, bh, track);
        fill_rect(bx + 1, by + pos, 4, thumb, bar);
    } else {
        fill_rect(bx, by, 4, bh, 8);
        fill_rect(bx, by + pos, 4, thumb, 11);
    }
}

static void term_attr_put(struct console *c, int row, int col, u8 attr) {
    if (c->attrs && row >= 0 && row < TERM_ROWS && col >= 0 && col < TERM_COLS)
        c->attrs[row * TERM_COLS + col] = attr;
}

static void term_sgr(struct console *c) {
    int vals[8];
    int n = 0, v = 0, any = 0;
    for (int i = 0; i <= c->ansi_len; i++) {
        char ch = (i < c->ansi_len) ? c->ansi_buf[i] : ';';
        if (ch >= '0' && ch <= '9') {
            v = v * 10 + (ch - '0');
            any = 1;
            if (v > 255) v = 255;
        } else if (ch == ';' && n < 8) {
            vals[n++] = any ? v : 0;
            v = 0;
            any = 0;
        }
    }
    if (n == 0)
        vals[n++] = 0;
    static const u8 ansi_to_vga[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };
    u8 fg = c->cur_attr & 15;
    u8 bg = c->cur_attr >> 4;
    for (int i = 0; i < n; i++) {
        int x = vals[i];
        if (x == 0) { fg = term_default_attr & 15; bg = term_default_attr >> 4; }
        else if (x == 1) fg |= 8;
        else if (x == 22) fg &= 7;
        else if (x >= 30 && x <= 37) fg = ansi_to_vga[x - 30];
        else if (x >= 90 && x <= 97) fg = (u8)(ansi_to_vga[x - 90] | 8);
        else if (x == 39) fg = term_default_attr & 15;
        else if (x >= 40 && x <= 47) bg = ansi_to_vga[x - 40];
        else if (x >= 100 && x <= 107) bg = (u8)(ansi_to_vga[x - 100] | 8);
        else if (x == 49) bg = term_default_attr >> 4;
    }
    c->cur_attr = (u8)((bg << 4) | (fg & 15));
}

static int term_ansi_final(struct console *c, char ch) {
    int p0 = 0, p1 = 0, pn = 0, cur_v = 0, any = 0;
    for (int i = 0; i <= c->ansi_len; i++) {
        char d = (i < c->ansi_len) ? c->ansi_buf[i] : ';';
        if (d >= '0' && d <= '9') {
            cur_v = cur_v * 10 + (d - '0');
            if (cur_v > 999) cur_v = 999;
            any = 1;
        } else if (d == ';') {
            if (pn == 0 && any) p0 = cur_v;
            else if (pn == 1 && any) p1 = cur_v;
            if (any || pn > 0) pn++;
            cur_v = 0;
            any = 0;
        }
    }
    int n = (p0 > 0) ? p0 : 1;
    if (ch == 'D') {
        c->col -= n;
        if (c->col < 0) c->col = 0;
        mark_console_rect(c);
    } else if (ch == 'C') {
        c->col += n;
        if (c->col >= c->cols) c->col = c->cols - 1;
        mark_console_rect(c);
    } else if (ch == 'A') {
        int top = c->n > c->rows ? c->n - c->rows : 0;
        c->cur -= n;
        if (c->cur < top) c->cur = top;
        mark_console_rect(c);
    } else if (ch == 'B') {
        c->cur += n;
        if (c->cur >= c->n) c->cur = c->n - 1;
        if (c->cur < 0) c->cur = 0;
        mark_console_rect(c);
    } else if (ch == 'G') {
        c->col = n - 1;
        if (c->col < 0) c->col = 0;
        if (c->col >= c->cols) c->col = c->cols - 1;
        mark_console_rect(c);
    } else if (ch == 'H' || ch == 'f') {
        if (pn >= 2) {
            int top = c->n > c->rows ? c->n - c->rows : 0;
            int r = top + (p0 > 0 ? p0 - 1 : 0);
            int col = (p1 > 0) ? p1 - 1 : 0;
            if (r >= c->n) r = c->n - 1;
            if (r < 0) r = 0;
            if (col >= c->cols) col = c->cols - 1;
            if (col < 0) col = 0;
            c->cur = r;
            c->col = col;
        } else {
            c->col = 0;
        }
        mark_console_rect(c);
    } else if (ch == 'K') {
        int start = (p0 == 2) ? 0 : c->col;
        mark_cells(c, c->cur, start, c->cols);
        for (int i = start; i < TERM_COLS; i++) {
            c->term[c->cur][i] = 0;
            term_attr_put(c, c->cur, i, c->cur_attr);
        }
    } else if (ch == 'J') {
        term_clear(c);
    }
    return 1;
}

static void term_putc_mode(struct console *c, char ch, int insert) {
    if (c->esc) {
        if (c->esc == 1) {
            if (ch == '[') {
                c->esc = 2;
                c->ansi_len = 0;
            } else {
                c->esc = 0;
            }
        } else {
            if ((ch >= '0' && ch <= '9') || ch == ';') {
                if (c->ansi_len < 7)
                    c->ansi_buf[c->ansi_len++] = ch;
                return;
            }
            c->ansi_buf[c->ansi_len] = 0;
            c->esc = 0;
            if (ch == 'm')
                term_sgr(c);
            else
                term_ansi_final(c, ch);
            c->ansi_len = 0;
        }
        return;
    }
    if (ch == 27) {
        c->esc = 1;
        c->ansi_len = 0;
        return;
    }
    if (ch == '\r') {
        c->col = 0;
        return;
    }
    if (ch == '\n') {
        term_newline(c);
        return;
    }
    if (ch == '\b') {
        int len = line_len(c, c->cur);
        if (c->col > 0) {
            mark_cells(c, c->cur, c->col - 1, len);
            for (int i = c->col - 1; i < len - 1; i++) {
                c->term[c->cur][i] = c->term[c->cur][i + 1];
                if (c->attrs)
                    c->attrs[c->cur * TERM_COLS + i] = c->attrs[c->cur * TERM_COLS + i + 1];
            }
            c->term[c->cur][len > 0 ? len - 1 : 0] = 0;
            term_attr_put(c, c->cur, len - 1, term_default_attr);
            c->col--;
        }
        return;
    }
    if (ch == '\t') {
        int spaces = 4 - (c->col & 3);
        while (spaces-- > 0)
            term_putc_mode(c, ' ', insert);
        return;
    }
    if (ch < 32)
        return;
    if (c->col >= c->cols)
        term_newline(c);
    int len = line_len(c, c->cur);
    mark_cells(c, c->cur, min_i(c->col, len),
               insert && c->col < len ? len + 1 : c->col + 1);
    if (insert && c->col < len && len < TERM_COLS - 2) {
        for (int i = len; i > c->col; i--) {
            c->term[c->cur][i] = c->term[c->cur][i - 1];
            if (c->attrs)
                c->attrs[c->cur * TERM_COLS + i] = c->attrs[c->cur * TERM_COLS + i - 1];
        }
        c->term[c->cur][len + 1] = 0;
    } else if (c->col > len) {
        for (int i = len; i < c->col; i++) {
            c->term[c->cur][i] = ' ';
            term_attr_put(c, c->cur, i, term_default_attr);
        }
    }
    c->term[c->cur][c->col] = ch;
    term_attr_put(c, c->cur, c->col, c->cur_attr);
    c->col++;
    if (c->col >= len)
        c->term[c->cur][c->col] = 0;
}

static void term_putc(struct console *c, char ch) {
    term_putc_mode(c, ch, 0);
}

static void term_puts(struct console *c, const char *s) {
    while (*s)
        term_putc(c, *s++);
}

static int streq(const char *a, const char *b);
static int hit_test(int x, int y);
static void draw_snap_preview(void);
static void sync_console_layout(int id);

void gui_theme(int dark) {
    u8 old = term_default_attr;
    u8 now = dark ? 0x0F : 0xF0;
    term_dark = dark;
    term_default_attr = now;
    if (term_attrs) {
        int nattrs = term_attrs_cap * TERM_ROWS * TERM_COLS;
        for (int i = 0; i < nattrs; i++)
            if (term_attrs[i] == old || term_attrs[i] == 0xF0 || term_attrs[i] == 0x0F)
                term_attrs[i] = now;
        for (int i = 0; i < console_count; i++) {
            if (consoles[i].cur_attr == old || consoles[i].cur_attr == 0xF0 ||
                consoles[i].cur_attr == 0x0F)
                consoles[i].cur_attr = now;
        }
    }
    for (int i = 0; i < console_count; i++)
        mark_window(consoles[i].win_id);
}

static void term_u32(struct console *c, u32 v) {
    char b[12];
    int i = 0;
    if (!v) {
        term_putc(c, '0');
        return;
    }
    while (v) {
        b[i++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (i)
        term_putc(c, b[--i]);
}

static void term_init(struct console *c, int index) {
    term_clear(c);
    c->wants_shell = 0;
    c->shell_started = 0;
    c->shell_respawn_at = 0;
    term_puts(c, "MiniOS 2.0 - Console ");
    term_u32(c, (u32)(index + 1));
    term_puts(c, "\n");
}

static int streq(const char *a, const char *b) {
    while (*a && *b && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static int starts_with(const char *s, const char *p) {
    while (*p) {
        if (*s++ != *p++)
            return 0;
    }
    return 1;
}

static int launch_python(struct console *c, const char *rest) {
    extern int run_user_module_args(const char *name, int argc,
                                    const char *const *argv);
    char buf[128];
    const char *argv[8];
    int argc = 0;
    argv[argc++] = "py";

    int bi = 0;
    while (*rest && argc < 8 && bi < 126) {
        while (*rest == ' ')
            rest++;
        if (!*rest)
            break;
        char quote = 0;
        if (*rest == '"' || *rest == '\'') {
            quote = *rest++;
        }
        argv[argc++] = &buf[bi];
        while (*rest && bi < 126) {
            if (quote) {
                if (*rest == quote) {
                    rest++;
                    break;
                }
            } else if (*rest == ' ') {
                break;
            }
            buf[bi++] = *rest++;
        }
        buf[bi++] = 0;
    }

    if (!run_user_module_args("MPY.BIN", argc, argv)) {
        term_puts(c, "Python launch failed.\n");
        return 0;
    }
    return 1;
}

static void gui_shell_exec(const char *cmd);

void gui_request_py(const char *name) {
    int i = 0;
    while (name[i] && i < 16) {
        pending_py_name[i] = name[i];
        i++;
    }
    pending_py_name[i] = 0;
    pending_py_flag = 1;
}

void gui_run_pending_py(void) {
    if (!pending_py_flag)
        return;
    pending_py_flag = 0;
    char cmd[32];
    cmd[0] = 'p'; cmd[1] = 'y'; cmd[2] = ' ';
    int n = 3;
    for (int i = 0; pending_py_name[i] && n < 30; i++)
        cmd[n++] = pending_py_name[i];
    cmd[n] = 0;
    gui_shell_exec(cmd);
}

static void py_stats(struct console *c) {
    extern volatile u32 user_module_last_ticks;
    extern volatile u32 user_module_cold_ticks;
    extern volatile u32 user_module_warm_ticks;
    extern volatile u32 user_module_last_size;
    extern volatile u8 user_module_cache_hit;
    term_puts(c, "mpy last: ");
    term_puts(c, user_module_cache_hit ? "warm" : "cold");
    term_puts(c, " ticks=");
    term_u32(c, user_module_last_ticks);
    term_puts(c, " (cold=");
    term_u32(c, user_module_cold_ticks);
    term_puts(c, " warm=");
    term_u32(c, user_module_warm_ticks);
    term_puts(c, ") bytes=");
    term_u32(c, user_module_last_size);
    term_puts(c, "\n");
}

static int term_attrs_grow(int need) {
    extern void *kernel_alloc_pages_zero(u32 pages);
    extern void kernel_free_pages_ptr(void *p, u32 pages);
    if (need <= term_attrs_cap)
        return 1;
    int ncap = term_attrs_cap;
    while (ncap < need)
        ncap *= 2;
    u32 bytes = (u32)ncap * TERM_ROWS * TERM_COLS;
    u8 *na = (u8 *)kernel_alloc_pages_zero((bytes + 4095u) / 4096u);
    if (!na)
        return 0;
    for (u32 i = 0; i < bytes; i++)
        na[i] = term_default_attr;
    if (term_attrs) {
        u32 old = (u32)term_attrs_cap * TERM_ROWS * TERM_COLS;
        for (u32 i = 0; i < old; i++)
            na[i] = term_attrs[i];
        kernel_free_pages_ptr(term_attrs, (old + 4095u) / 4096u);
    }
    term_attrs = na;
    term_attrs_cap = ncap;
    for (int i = 0; i < console_count; i++)
        consoles[i].attrs = term_attrs + i * TERM_ROWS * TERM_COLS;
    return 1;
}

static void console_tables_grow(void) {
    extern void *kernel_alloc_pages_zero(u32 pages);
    extern void kernel_free_pages_ptr(void *p, u32 pages);
    int ncap = console_cap ? console_cap * 2 : NCONS;
    u32 bytes = (u32)(ncap * sizeof(struct console));
    struct console *nc = (struct console *)kernel_alloc_pages_zero(
        (bytes + 4095u) / 4096u);
    if (!nc)
        return;
    int sys_idx = (sys_output && consoles) ? (int)(sys_output - consoles) : -1;
    for (int i = 0; i < console_count; i++)
        nc[i] = consoles[i];
    if (consoles)
        kernel_free_pages_ptr(consoles,
            ((u32)(console_cap * sizeof(struct console)) + 4095u) / 4096u);
    consoles = nc;
    console_cap = ncap;
    for (int i = 0; i < console_count; i++)
        if (consoles[i].win_id >= 0)
            wins[consoles[i].win_id].title = consoles[i].title;
    if (sys_idx >= 0 && sys_idx < console_count)
        sys_output = &consoles[sys_idx];
}

static int console_index_for_window(int wid) {
    if (!consoles)
        return -1;
    for (int i = 0; i < console_count; i++)
        if (consoles[i].win_id == wid)
            return i;
    return -1;
}

static struct console *console_for_window(int wid) {
    int idx = console_index_for_window(wid);
    return idx >= 0 ? &consoles[idx] : 0;
}

static int gui_new_console(void) {
    if (console_count >= console_cap)
        console_tables_grow();
    if (console_count >= console_cap)
        return 0;
    if (!term_attrs_grow(console_count + 1))
        return 0;
    int id = console_count++;
    extern int kernel_kbd_resize(int n);
    if (!kernel_kbd_resize(id + 1)) {
        console_count--;
        return 0;
    }
    struct console *c = &consoles[id];
    c->win_id = (id < NCONS) ? id : win_add();
    if (c->win_id < 0) {
        console_count--;
        return 0;
    }
    c->x = UI_HI ? 168 + (id & 7) * 26 : ((scr_w >= 640) ? 36 + id * 5 : 8 + id * 2);
    c->y = UI_HI ? 56 + (id & 7) * 24 : ((scr_w >= 640) ? 28 + id * 6 : 12 + id * 3);
    c->w = con_w;
    c->h = con_h;
    wins[c->win_id].x = c->x;
    wins[c->win_id].y = c->y;
    wins[c->win_id].w = c->w;
    wins[c->win_id].h = c->h;
    wins[c->win_id].visible = 1;
    wins[c->win_id].minimized = 0;
    wins[c->win_id].maximized = 0;
    sync_console_layout(id);
    c->attrs = term_attrs + id * TERM_ROWS * TERM_COLS;
    term_init(c, id);
    if (id < NCONS) {
        for (int k = 0; k < 10; k++)
            c->title[k] = console_titles[id][k];
    } else {
        const char *pre = "Console ";
        int n = 0;
        while (*pre) c->title[n++] = *pre++;
        int num = id + 1;
        char digs[4];
        int dn = 0;
        do { digs[dn++] = (char)('0' + num % 10); num /= 10; } while (num);
        while (dn) c->title[n++] = digs[--dn];
        c->title[n] = 0;
    }
    wins[c->win_id].title = c->title;
    last_console = id;
    focus_window(c->win_id);
    mark_window(c->win_id);
    return 1;
}

/* Phase 2A/3B: host-side hooks for SYS_SYS_CTL (38) and Ring-3 SHELL.MEX. */
int gui_console_new(void) {
    extern int kernel_spawn_shell(int cid, int is_login);
    if (!gui_new_console())
        return -1;
    int id = console_count - 1;
    consoles[id].wants_shell = 1;
    if (kernel_spawn_shell(id, 0)) {
        consoles[id].shell_started = 1;
        consoles[id].shell_respawn_at = 0;
    }
    return id;
}

void gui_shell_boot(int safe_mode) {
    extern int kernel_spawn_shell(int cid, int is_login);
    if (console_count <= 0)
        return;
    consoles[0].wants_shell = 1;
    if (kernel_spawn_shell(0, !safe_mode)) {
        consoles[0].shell_started = 1;
        consoles[0].shell_respawn_at = 0;
    }
}

void gui_shell_poll(void) {
    extern int kernel_console_has_live(int cid);
    extern int kernel_console_has_shell(int cid);
    extern int kernel_spawn_shell(int cid, int is_login);

    int fcid = console_index_for_window(focus_win);
    if (fcid >= 0 && !consoles[fcid].wants_shell &&
        !kernel_console_has_live(fcid)) {
        consoles[fcid].wants_shell = 1;
    }

    for (int i = 0; i < console_count; i++) {
        if (!consoles[i].wants_shell)
            continue;
        if (kernel_console_has_shell(i) || kernel_console_has_live(i)) {
            consoles[i].shell_respawn_at = 0;
            continue;
        }
        if (consoles[i].shell_started && consoles[i].shell_respawn_at == 0) {
            consoles[i].shell_respawn_at = ticks + 15;
            continue;
        }
        if (consoles[i].shell_respawn_at != 0 &&
            (int)(ticks - consoles[i].shell_respawn_at) < 0)
            continue;
        if (consoles[i].shell_started)
            term_puts(&consoles[i], "\x1b[90m[shell] respawning...\x1b[0m\n");
        if (kernel_spawn_shell(i, 0)) {
            consoles[i].shell_started = 1;
            consoles[i].shell_respawn_at = 0;
        } else {
            consoles[i].wants_shell = 0;
        }
    }
}

static void gui_shell_exec(const char *cmd) {
    extern int kernel_console_has_fg_child(int cid);
    extern int kernel_console_has_shell(int cid);
    extern int kernel_spawn_shell(int cid, int is_login);
    extern void kernel_kbd_inject(int cid, const char *s);

    int target = -1;
    for (int i = 0; i < console_count; i++) {
        if (!kernel_console_has_fg_child(i)) {
            target = i;
            break;
        }
    }
    if (target < 0) {
        target = gui_console_new();
        if (target < 0)
            return;
    }
    if (!kernel_console_has_shell(target)) {
        consoles[target].wants_shell = 1;
        if (kernel_spawn_shell(target, 0)) {
            consoles[target].shell_started = 1;
            consoles[target].shell_respawn_at = 0;
        }
    }
    focus_window(consoles[target].win_id);
    char line[120];
    int n = 0;
    while (cmd[n] && n < 117) {
        line[n] = cmd[n];
        n++;
    }
    line[n++] = '\n';
    line[n] = 0;
    kernel_kbd_inject(target, line);
}

void gui_open_syswin(int which) {
    if (which == 0)
        focus_window(WIN_FILES);
    else if (which == 1)
        focus_window(WIN_SYS);
    else if (which == 2)
        focus_window(WIN_ABOUT);
}

#ifdef MINIOS_KDIAG_EXTRA
static int launch_pipe_pair(struct console *c, const char *producer,
                            const char *consumer) {
    extern int kernel_pipe_alloc(void);
    extern int kernel_pipe_abort(int id);
    extern int kernel_pipe_bind_console(int console, int id, int write);
    extern int kernel_kill_console_task(int console);
    int self = (int)(c - consoles);
    int id = kernel_pipe_alloc();
    if (id < 0)
        return 0;
    const char *names[2] = { producer, consumer };
    int cons[2] = { -1, -1 };
    for (int i = 0; i < 2; i++) {
        if (!gui_new_console()) {
            c = &consoles[self];
            kernel_pipe_abort(id);
            if (cons[0] >= 0)
                kernel_kill_console_task(cons[0]);
            return 0;
        }
        int nc = console_count - 1;
        char linebuf[64];
        int n = 0;
        while (names[i][n] && n < 56) {
            linebuf[n] = names[i][n];
            n++;
        }
        linebuf[n++] = ' ';
        linebuf[n++] = (char)('0' + id);
        linebuf[n] = 0;
        if (!launch_python(&consoles[nc], linebuf)) {
            c = &consoles[self];
            kernel_pipe_abort(id);
            if (cons[0] >= 0)
                kernel_kill_console_task(cons[0]);
            return 0;
        }
        cons[i] = nc;
        c = &consoles[self];
        focus_window(consoles[self].win_id);
    }
    c = &consoles[self];
    if (!kernel_pipe_bind_console(cons[0], id, 1) ||
        !kernel_pipe_bind_console(cons[1], id, 0)) {
        kernel_pipe_abort(id);
        kernel_kill_console_task(cons[0]);
        kernel_kill_console_task(cons[1]);
        return 0;
    }
    term_puts(c, "pipeline: started on pipe ");
    term_u32(c, (u32)id);
    term_puts(c, "\n");
    return 1;
}

#endif

int gui_console_size(int cid) {
    if (cid < 0 || cid >= console_count)
        cid = 0;
    return (consoles[cid].cols << 16) | (consoles[cid].rows & 0xFFFF);
}

static int kdiag_bg_py(struct console *c, int self, const char *script,
                       const char *tag) {
    if (!gui_new_console()) {
        c = &consoles[self];
        term_puts(c, tag);
        term_puts(c, ": console failed\n");
        return 0;
    }
    int nc = console_count - 1;
    int ok = launch_python(&consoles[nc], script);
    c = &consoles[self];
    focus_window(consoles[self].win_id);
    term_puts(c, tag);
    term_puts(c, ok ? ": started\n" : ": launch failed\n");
    return ok;
}

/* Phase 3B: compact kernel-internal diagnostic dispatcher (SYS_SYS_CTL op 7).
 * All user-facing shell commands now live in Ring-3 SHELL.MEX. */
int gui_kdiag(int cid, const char *line) {
    if (!line || cid < 0 || cid >= console_count)
        return -1;
    while (*line == ' ')
        line++;
    if (!*line)
        return -1;
    struct console *c = &consoles[cid];
    int self = cid;
    sys_output = c;

    if (streq(line, "selftest")) {
        extern int gui_selftest(void);
        extern void serial_selftest_result(int ok);
        int ok = gui_selftest();
        serial_selftest_result(ok);
        term_puts(c, ok ? "selftest PASS\n" : "selftest FAIL\n");
    } else if (streq(line, "metrics")) {
        extern void serial_metrics(void);
        serial_metrics();
        term_puts(c, "metrics written to COM1.\n");
    } else if (streq(line, "regress")) {
        extern int prepare_regress_scripts(void);
        if (!prepare_regress_scripts())
            term_puts(c, "regress: scripts failed\n");
        else
            kdiag_bg_py(c, self, "REGRESS.PY", "regress");
    } else if (streq(line, "cpu")) {
        term_puts(c, "CPU: "); term_puts(c, cpu); term_puts(c, "\n");
    } else if (streq(line, "time")) {
        update_clock(1);
        term_puts(c, "Time: "); term_puts(c, clock_hms); term_puts(c, "\n");
    } else if (streq(line, "date")) {
        update_clock(1);
        term_puts(c, "Date: "); term_puts(c, date_str); term_puts(c, "\n");
    } else if (streq(line, "keymap")) {
        extern const char *kernel_keymap_name(void);
        term_puts(c, "keymap "); term_puts(c, kernel_keymap_name()); term_puts(c, "\n");
    } else if (starts_with(line, "keymap ")) {
        extern int kernel_keymap_set(const char *name);
        if (!kernel_keymap_set(line + 7))
            term_puts(c, "usage: keymap us|uk|dvorak|colemak\n");
        else {
            term_puts(c, "keymap "); term_puts(c, line + 7); term_puts(c, "\n");
        }
    } else if (streq(line, "keydebug")) {
        extern int kernel_key_debug_toggle(void);
        term_puts(c, kernel_key_debug_toggle() ? "keydebug on\n" : "keydebug off\n");
    } else if (streq(line, "perf blit")) {
        u32 t0 = perf_tsc();
        for (int i = 0; i < 4; i++)
            blit_rect(0, 0, scr_w, scr_h);
        u32 cycles = perf_tsc() - t0;
        term_puts(c, "blit4="); term_u32(c, cycles);
        term_puts(c, " avg="); term_u32(c, cycles / 4); term_puts(c, "\n");
    } else if (streq(line, "perf")) {
        extern int vbe_wc;
        term_puts(c, "redraws="); term_u32(c, perf_redraws);
        term_puts(c, " full="); term_u32(c, perf_full_redraws);
        term_puts(c, " pixels="); term_u32(c, perf_pixels);
        term_puts(c, " rects="); term_u32(c, perf_damage_rects);
        term_puts(c, " mouse="); term_u32(c, perf_mouse_events);
        term_puts(c, " presents="); term_u32(c, perf_canvas_presents);
        term_puts(c, " cycles="); term_u32(c, perf_redraw_cycles);
        term_puts(c, " max="); term_u32(c, perf_max_cycles);
        term_puts(c, " bpp="); term_u32(c, (u32)vbe_bpp); term_puts(c, " wc="); term_u32(c, (u32)vbe_wc); term_puts(c, "\n");
    } else if (streq(line, "perf reset")) {
        perf_reset();
        term_puts(c, "perf reset\n");
    } else if (streq(line, "memmap")) {
        volatile u32 *magic = (volatile u32 *)0x1800u;
        volatile u16 *ver = (volatile u16 *)0x1804u;
        volatile u16 *status = (volatile u16 *)0x1806u;
        volatile u16 *count = (volatile u16 *)0x1808u;
        volatile u16 *stride = (volatile u16 *)0x180Au;
        term_puts(c, "E820 magic="); term_u32(c, *magic);
        term_puts(c, " ver="); term_u32(c, *ver);
        term_puts(c, " status="); term_u32(c, *status);
        term_puts(c, " count="); term_u32(c, *count);
        term_puts(c, " stride="); term_u32(c, *stride); term_puts(c, "\n");
#ifdef MINIOS_KDIAG_EXTRA
    } else if (streq(line, "memtest")) {
        extern int kernel_mem_selftest(void);
        term_puts(c, kernel_mem_selftest() ? "memtest: PASS\n" : "memtest: FAIL\n");
    } else if (starts_with(line, "memfail ")) {
        extern void kernel_mem_fail_after(u32 n);
        u32 n = 0;
        for (const char *p = line + 8; *p >= '0' && *p <= '9'; p++)
            n = n * 10 + (u32)(*p - '0');
        kernel_mem_fail_after(n);
        term_puts(c, "memfail armed\n");
    } else if (streq(line, "disktest")) {
        extern void disk_test(void);
        disk_test();
    } else if (streq(line, "ring3")) {
        extern void enter_ring3_demo(void);
        term_puts(c, "Entering Ring 3 (paging on)...\n");
        gui_redraw();
        enter_ring3_demo();
    } else if (streq(line, "tasks")) {
        extern void run_task_demo(void);
        term_puts(c, "Starting preemptive Ring 3 tasks...\n");
        gui_redraw();
        run_task_demo();
    } else if (streq(line, "progs")) {
        extern void list_programs(void);
        list_programs();
    } else if (starts_with(line, "run ")) {
        extern int run_pack_program(const char *name);
        if (!run_pack_program(line + 4))
            term_puts(c, "Run failed.\n");
    } else if (streq(line, "modtest")) {
        extern int run_module(const char *name);
        run_module("MODTEST.BIN");
    } else if (starts_with(line, "mod ")) {
        extern int run_module(const char *name);
        run_module(line + 4);
    } else if (streq(line, "big512")) {
        extern int run_user_module(const char *name);
        if (!run_user_module("BIG512.BIN"))
            term_puts(c, "big512 failed.\n");
    } else if (streq(line, "utest")) {
        extern int run_user_module(const char *name);
        run_user_module("UMTEST.BIN");
    } else if (streq(line, "uargs")) {
        extern int run_user_module_args(const char *name, int argc,
                                        const char *const *argv);
        static const char *args[2] = { "alpha", "beta" };
        if (!run_user_module_args("BIGARG.BIN", 2, args))
            term_puts(c, "uargs failed.\n");
#endif
    } else if (streq(line, "serial")) {
        extern void serial_info(void);
        serial_info();
        term_puts(c, "COM1 115200 8N1 ready.\n");
    } else if (starts_with(line, "uploadb ")) {
        extern int serial_upload_binary(const char *name, u32 expected_size);
        const char *p = line + 8;
        char nm[16];
        int nn = 0;
        u32 sz = 0;
        while (*p == ' ') p++;
        while (*p && *p != ' ' && nn < 15) nm[nn++] = *p++;
        nm[nn] = 0;
        while (*p == ' ') p++;
        while (*p >= '0' && *p <= '9') sz = sz * 10 + (u32)(*p++ - '0');
        if (!nn || !sz)
            term_puts(c, "usage: uploadb NAME SIZE\n");
        else if (!serial_upload_binary(nm, sz))
            term_puts(c, "Binary upload failed.\n");
    } else if (starts_with(line, "upload ")) {
        extern int serial_upload_file(const char *name);
        if (!serial_upload_file(line + 7))
            term_puts(c, "Upload failed.\n");
    } else if (starts_with(line, "download ")) {
        extern int serial_download_file(const char *name);
        if (!serial_download_file(line + 9))
            term_puts(c, "Download failed.\n");
    } else if (streq(line, "pystat")) {
        py_stats(c);
#ifdef MINIOS_KDIAG_EXTRA
    } else if (streq(line, "pyntest")) {
        extern int run_demo_n(int n);
        while (console_count < 5)
            if (!gui_new_console()) break;
        c = &consoles[self];
        if (console_count < 5 || !run_demo_n(5))
            term_puts(c, "pyntest failed\n");
        else
            focus_window(consoles[self].win_id);
    } else if (streq(line, "py4test")) {
        extern int run_four_demo(void);
        if (!run_four_demo())
            term_puts(c, "py4 self-test failed.\n");
    } else if (streq(line, "gctest")) {
        extern int prepare_gc_script(void);
        if (!prepare_gc_script()) term_puts(c, "gctest: script failed\n");
        else kdiag_bg_py(c, self, "GCTEST.PY", "gctest");
    } else if (streq(line, "diskread")) {
        extern int prepare_disk_script(void);
        extern void fdc_invalidate(void);
        fdc_invalidate();
        if (!prepare_disk_script() || !launch_python(c, "DISKREAD.PY"))
            term_puts(c, "diskread: failed\n");
    } else if (streq(line, "diskreadbg")) {
        extern int prepare_disk_script(void);
        extern void fdc_invalidate(void);
        fdc_invalidate();
        if (!prepare_disk_script()) term_puts(c, "diskreadbg: script failed\n");
        else kdiag_bg_py(c, self, "DISKREAD.PY", "diskreadbg");
    } else if (streq(line, "locktestbg")) {
        extern int prepare_locktest_script(void);
        if (!prepare_locktest_script()) term_puts(c, "locktestbg: script failed\n");
        else kdiag_bg_py(c, self, "LOCKTEST.PY", "locktestbg");
    } else if (streq(line, "fdctestbg")) {
        extern int prepare_fdctest_script(void);
        if (!prepare_fdctest_script()) term_puts(c, "fdctestbg: script failed\n");
        else kdiag_bg_py(c, self, "FDCTEST.PY", "fdctestbg");
    } else if (streq(line, "fdcyield")) {
        extern u32 kernel_task0_fdc_blocks(void);
        term_puts(c, "task0 fdc yields: "); term_u32(c, kernel_task0_fdc_blocks()); term_puts(c, "\n");
    } else if (streq(line, "fdcfault")) {
        extern void fdc_inject_fault(void);
        fdc_inject_fault();
    } else if (streq(line, "fdchold")) {
        extern void fdc_set_hold(int);
        fdc_set_hold(1);
    } else if (streq(line, "fdcrelease")) {
        extern void fdc_release_hold(void);
        extern void kernel_fdc_wake(void);
        fdc_release_hold();
        kernel_fdc_wake();
    } else if (streq(line, "proctest")) {
        extern int prepare_proc_scripts(void);
        if (!prepare_proc_scripts() || !launch_python(c, "PARENT.PY"))
            term_puts(c, "proctest: failed\n");
    } else if (streq(line, "orphantest")) {
        extern int prepare_proc_scripts(void);
        if (!prepare_proc_scripts() || !launch_python(c, "PARENTO.PY"))
            term_puts(c, "orphantest: failed\n");
    } else if (streq(line, "cputest")) {
        extern int prepare_cpu_scripts(void);
        if (prepare_cpu_scripts()) {
            kdiag_bg_py(c, self, "CPUA.PY", "cputest");
            kdiag_bg_py(&consoles[self], self, "CPUB.PY", "cputest");
        }
    } else if (streq(line, "pipedemo")) {
        extern int prepare_pipe_scripts(void);
        if (!prepare_pipe_scripts() || !launch_pipe_pair(c, "PPROD.PY", "PCONS.PY"))
            term_puts(&consoles[self], "pipedemo: failed\n");
    } else if (streq(line, "pipefull")) {
        extern int prepare_full_scripts(void);
        if (!prepare_full_scripts() || !launch_pipe_pair(c, "PFULLP.PY", "PFULLC.PY"))
            term_puts(&consoles[self], "pipefull: failed\n");
    } else if (streq(line, "longjob")) {
        extern int prepare_long_script(void);
        if (!prepare_long_script()) term_puts(c, "longjob: failed\n");
        else kdiag_bg_py(c, self, "LONG.PY", "longjob");
#endif
    } else if (streq(line, "windows")) {
        list_open = 1;
        list_sel = focus_win >= 0 ? focus_win : 0;
        menu_open = 0;
        gui_redraw();
    } else if (streq(line, "close")) {
        hide_window(c->win_id);
    } else if (starts_with(line, "console ")) {
        int n = 0;
        for (const char *p = line + 8; *p >= '0' && *p <= '9'; p++)
            n = n * 10 + (*p - '0');
        if (n >= 1 && n <= console_count)
            focus_window(consoles[n - 1].win_id);
    } else if (streq(line, "sysinfo tasks")) {
        sys_tab = 1;
        focus_window(WIN_SYS);
    } else if (streq(line, "theme classic")) {
        gui_desktop_theme(0); term_puts(c, "Theme: Classic Teal\n");
    } else if (streq(line, "theme midnight")) {
        gui_theme(1); gui_desktop_theme(1); term_puts(c, "Theme: Midnight Dark\n");
    } else if (streq(line, "theme amber")) {
        gui_theme(0); gui_desktop_theme(2); term_puts(c, "Theme: Light\n");
    } else if (streq(line, "theme retro")) {
        gui_theme(0); gui_desktop_theme(3); term_puts(c, "Theme: Classic\n");
    } else if (streq(line, "theme light")) {
        gui_theme(0); term_puts(c, "Theme: light\n");
    } else if (streq(line, "theme dark")) {
        gui_theme(1); term_puts(c, "Theme: dark\n");
    } else if (starts_with(line, "fg ")) {
        extern int kernel_task_snapshot(int, u32 *, int *, u32 *, u32 *, char *);
        extern int task_bg_pid(u32 pid);
        u32 want = 0, pid, state, pages;
        int con;
        char name[16];
        for (const char *p = line + 3; *p >= '0' && *p <= '9'; p++)
            want = want * 10 + (u32)(*p - '0');
        for (int i = 0; want && kernel_task_snapshot(i, &pid, &con, &state, &pages, name); i++) {
            int cc = con - 1;
            if (pid == want && cc >= 0 && cc < console_count) {
                task_bg_pid(pid);
                focus_window(consoles[cc].win_id);
                return 0;
            }
        }
        term_puts(c, "fg: pid not found\n");
    } else {
        return -1;
    }
    return 0;
}

static struct console *active_console(void) {
    extern int kernel_task_console(void);
    int tc = kernel_task_console();
    if (tc >= 0 && tc < console_count)
        return &consoles[tc];
    if (sys_output)
        return sys_output;
    struct console *fc = console_for_window(focus_win);
    if (fc)
        return fc;
    return &consoles[0];
}

/* -----------------------------------------------------------------------------
 * Window drawing
 * ----------------------------------------------------------------------------- */
static void taskbar_button(int x, int y, int w, const char *label, int hit, int active) {
    if (UI_HI && desktop_theme == 3) {
        int pressed = active || is_pressed(hit);
        classic_bevel(x, y + 4, w, TASKBAR_H - 9, pressed);
        if (pressed && vbe_bpp == 32 && fb32)
            fill_rect32(x + 2, y + 6, w - 4, TASKBAR_H - 13, 0x00D4D4D4u);
        int tx = x + 8 + (pressed ? 1 : 0);
        text_clip(tx, y + 10 + (pressed ? 1 : 0), label, 0, x + w - 6);
        return;
    }
    if (UI_HI) {
        int h = TASKBAR_H - 1;
        int hov = inside(pointer_x, pointer_y, x, y, w, h);
        u8 bg = active ? COL_TB_ACT : ((hov || is_pressed(hit)) ? COL_TB_HOV : COL_TB_BG);
        if (bg != COL_TB_BG)
            fill_rect(x, y, w, h, bg);
        int len = 0;
        while (label[len]) len++;
        int tx = x + (w - len * 8) / 2;
        if (tx < x + 6) tx = x + 6;
        text_clip(tx, y + (h - 16) / 2, label, active ? 15 : 7, x + w - 4);
        if (active)
            fill_rect(x + 8, y + h - 2, w - 16, 2, COL_ACCENT_HOV);
        else if (hit >= HIT_TB_WINDOW_BASE)
            fill_rect(x + 14, y + h - 2, w - 28, 2, COL_TEXT_SEC);
        return;
    }
    if (is_pressed(hit))
        sunken_box(x, y, w, 10);
    else
        raise_box_col(x, y, w, 10, active ? 11 : 7);
    text(x + 4, y + 1, label, 0);
}

static const char *icon_names[6] = {
    "Terminal", "Python", "Files", "Editor", "Paint", "System"
};
static const u8 icon_cols[6] = { 1, 2, 3, 5, 12, 6 };

static void draw_icon_badge(int i, int bx, int by) {
    if (i == 0) {
        /* Terminal card badge: dark slate with cyan >_ */
        draw_card(bx, by, 34, 34, COL_DARK_WIN, COL_DARK_BDR);
        fill_rect(bx + 1, by + 1, 32, 6, COL_DARK_CARD);
        text(bx + 6, by + 11, ">_", 11);
    } else if (i == 1) {
        /* Python card badge: Accent blue + gold/white */
        draw_card(bx, by, 34, 34, COL_ACCENT, COL_ACCENT_HOV);
        fill_rect(bx + 7, by + 9, 14, 6, 15);
        fill_rect(bx + 13, by + 19, 14, 6, 14);
        fill_rect(bx + 10, by + 11, 2, 2, COL_ACCENT);
        fill_rect(bx + 22, by + 21, 2, 2, COL_ACCENT);
    } else if (i == 2) {
        /* Files folder icon: crisp amber folder silhouette */
        fill_rect(bx + 3, by + 7, 13, 5, 14);
        draw_card(bx + 2, by + 11, 30, 19, 14, 6);
        fill_rect(bx + 3, by + 12, 28, 2, 15);
    } else if (i == 3) {
        /* Editor document card */
        draw_card(bx + 4, by + 2, 26, 30, 15, COL_BORDER);
        fill_rect(bx + 8, by + 8, 16, 2, COL_ACCENT);
        fill_rect(bx + 8, by + 13, 18, 2, COL_TEXT_SEC);
        fill_rect(bx + 8, by + 18, 14, 2, COL_TEXT_SEC);
        fill_rect(bx + 8, by + 23, 17, 2, COL_BORDER);
    } else if (i == 4) {
        /* Paint RGB spectrum bars card */
        draw_card(bx, by, 34, 34, 15, COL_BORDER);
        fill_rect(bx + 5, by + 6, 24, 4, 12);
        fill_rect(bx + 5, by + 12, 24, 4, 10);
        fill_rect(bx + 5, by + 18, 24, 4, COL_ACCENT);
        fill_rect(bx + 5, by + 24, 16, 4, 14);
        fill_rect(bx + 23, by + 23, 6, 6, COL_DARK_WIN);
    } else {
        /* System monitor bar-chart card */
        draw_card(bx, by, 34, 34, COL_DARK_CARD, COL_ACCENT);
        fill_rect(bx + 6, by + 20, 5, 8, 11);
        fill_rect(bx + 14, by + 13, 5, 15, COL_ACCENT_HOV);
        fill_rect(bx + 22, by + 8, 5, 20, 10);
    }
}

static void draw_icons(void) {
    if (UI_HI) {
        u8 label_fg = (desktop_theme == 2) ? COL_TEXT_PRI : 15;
        for (int i = 0; i < 6; i++) {
            int x = 18, y = 20 + i * 86;
            int sel = (i == icon_sel);
            if (sel) {
                u8 sel_bg = (desktop_theme == 2) ? COL_ACCENT_SOFT : COL_WP_ACCENT;
                draw_card(x, y, 84, 76, sel_bg, COL_ACCENT_HOV);
            }
            draw_icon_badge(i, x + 25, y + 10);
            int len = 0;
            while (icon_names[i][len]) len++;
            int tx = x + (84 - len * 8) / 2;
            text(tx, y + 50, icon_names[i], (sel && desktop_theme == 2) ? COL_TEXT_PRI : label_fg);
        }
        return;
    }
    for (int i = 0; i < 6; i++) {
        int x = 8, y = 34 + i * 34;
        if (i == icon_sel) {
            fill_rect(x - 2, y - 2, 88, 30, 1);
            fill_rect(x - 1, y - 1, 86, 28, 11);
        }
        fill_rect(x, y, 16, 16, 0);
        fill_rect(x + 2, y + 2, 12, 12, icon_cols[i]);
        text(x + 22, y + 2, icon_names[i], i == icon_sel ? 0 : 15);
    }
}

int gui_selftest(void) {
    for (int i = 0; i < 3; i++) {
        gui_canvas_open("selftest");
        if (!canvas_buf)
            return 0;
        struct gui_canvas_cmd cmd;
        for (u32 j = 0; j < sizeof(cmd); j++)
            ((u8 *)&cmd)[j] = 0;
        cmd.op = 0;
        cmd.color = (u32)(i + 1);
        gui_canvas_cmd(&cmd);
        gui_canvas_present();
        gui_canvas_close();
    }
    focus_window(WIN_C0);
    return 1;
}

void gui_desktop_theme(int t) {
    if (desktop_theme != t) {
        desktop_theme = t;
        gui_mark_dirty();
    }
}

int gui_get_desktop_theme(void) {
    return desktop_theme;
}

static void draw_desktop(void) {
    if (UI_HI) {
        int h = TASKBAR_Y;
        if (vbe_bpp == 32 && fb32) {
            int y0 = clip_y0 > 0 ? clip_y0 : 0;
            int y1 = clip_y1 < h ? clip_y1 : h;
            u32 r0, g0, b0, r1, g1, b1;
            if (desktop_theme == 3) {
                fill_rect32(0, y0, scr_w, y1 - y0, 0x00008080u);
                draw_icons();
                return;
            }
            if (desktop_theme == 1) {
                r0 = 0x12; g0 = 0x16; b0 = 0x1F;
                r1 = 0x25; g1 = 0x2C; b1 = 0x3A;
            } else if (desktop_theme == 2) {
                r0 = 0xEE; g0 = 0xF3; b0 = 0xF9;
                r1 = 0xD8; g1 = 0xE5; b1 = 0xF4;
            } else {
                /* Silky 24-bit MiniOS deep slate-blue gradient */
                r0 = 0x0B; g0 = 0x19; b0 = 0x34;
                r1 = 0x20; g1 = 0x4E; b1 = 0x8C;
            }
            int denom = (h > 1) ? (h - 1) : 1;
            for (int yy = y0; yy < y1; yy++) {
                u32 r = r0 + ((int)(r1 - r0) * yy) / denom;
                u32 g = g0 + ((int)(g1 - g0) * yy) / denom;
                u32 b = b0 + ((int)(b1 - b0) * yy) / denom;
                fill_rect32(0, yy, scr_w, 1, (r << 16) | (g << 8) | b);
            }
            if (desktop_theme == 0) {
                /* Soft translucent MiniOS stepped horizon ribbons on bottom-right */
                int gx = scr_w - 320, gy = h - 156;
                blend_rect32(gx + 80, gy, 210, 28, 0x0074B9FFu, 28);
                blend_rect32(gx + 36, gy + 42, 254, 34, 0x008AC8FFu, 36);
                blend_rect32(gx, gy + 90, 290, 42, 0x009AD2FFu, 42);
            } else if (desktop_theme == 2) {
                blend_rect32(scr_w - 300, h - 180, 260, 140, 0x000078D4u, 24);
            }
            draw_icons();
            return;
        }
        if (desktop_theme == 1) {
            /* Midnight Minimal: clean deep graphite bands */
            int b1 = h / 3, b2 = (h * 2) / 3;
            fill_rect(0, 0, scr_w, b1, COL_TB_BG);
            fill_rect(0, b1, scr_w, b2 - b1, COL_DARK_WIN);
            fill_rect(0, b2, scr_w, h - b2, COL_DARK_CARD);
        } else if (desktop_theme == 2) {
            /* Clean Light Minimal */
            int b1 = h / 2;
            fill_rect(0, 0, scr_w, b1, COL_CARD_BG);
            fill_rect(0, b1, scr_w, h - b1, COL_CARD_HOV);
            fill_rect(scr_w - 300, h - 180, 260, 140, COL_ACCENT_SOFT);
        } else {
            /* MiniOS Clean Deep Slate-Blue Minimalist Wallpaper */
            fill_rect(0, 0, scr_w, h, COL_WP_MID1);
            /* Subtle ambient top vignette & soft horizon glow */
            fill_rect(0, 0, scr_w, h / 5, COL_WP_TOP);
            fill_rect(0, (h * 4) / 5, scr_w, h - (h * 4) / 5, COL_WP_MID2);
            /* Subtle ordered 12px dither transitions (eliminates hard band seams) */
            int seam1 = h / 5 - 6;
            int seam2 = (h * 4) / 5 - 6;
            for (int sy = 0; sy < 12; sy++) {
                int y1 = seam1 + sy;
                int y2 = seam2 + sy;
                for (int sx = 0; sx < scr_w; sx += 2) {
                    int odd = (sy & 1);
                    if (sy >= 6 && y1 >= clip_y0 && y1 < clip_y1 &&
                        sx + odd >= clip_x0 && sx + odd < clip_x1)
                        fb[y1 * scr_w + sx + odd] = COL_WP_TOP;
                    else if (sy < 6 && y1 >= clip_y0 && y1 < clip_y1 &&
                             sx + odd >= clip_x0 && sx + odd < clip_x1)
                        fb[y1 * scr_w + sx + odd] = COL_WP_MID1;
                    if (sy >= 6 && y2 >= clip_y0 && y2 < clip_y1 &&
                        sx + odd >= clip_x0 && sx + odd < clip_x1)
                        fb[y2 * scr_w + sx + odd] = COL_WP_MID1;
                    else if (sy < 6 && y2 >= clip_y0 && y2 < clip_y1 &&
                             sx + odd >= clip_x0 && sx + odd < clip_x1)
                        fb[y2 * scr_w + sx + odd] = COL_WP_MID2;
                }
            }
            /* Subtle MiniOS stepped horizon ribbons on bottom-right */
            int gx = scr_w - 320, gy = h - 156;
            fill_rect(gx + 80, gy, 210, 28, COL_WP_BOT);
            fill_rect(gx + 36, gy + 42, 254, 34, COL_WP_BOT);
            fill_rect(gx, gy + 90, 290, 42, COL_WP_BOT);
        }
        draw_icons();
        return;
    }
    u8 bg = desktop_theme == 1 ? 1 : (desktop_theme == 2 ? 6 : 3);
    fill_rect(0, 0, scr_w, TASKBAR_Y, bg);
    if (scr_w >= 640) {
        text(8, 5, "MiniOS 2.0 - Live MicroPython Desktop", 15);
        text(scr_w - 244, 5, "640x480 VBE | F4 Windows", 11);
    } else {
        text(8, 5, "MiniOS 2.0", 15);
        text(188, 5, "F4 windows", 11);
    }
    int bw = 40;
    int bx = scr_w - bw - 4;
    fill_rect(bx, 4, bw, 7, 0);
    {
        fill_rect(bx + 1, 5, bw - 2, 5, 8);
        fill_rect(bx + 1, 5, memory_bar, 5, 2);
    }
    fill_rect(0, 17, scr_w, 1, 2);
    draw_icons();
}

static int taskbar_show(int id) {
    if (id == WIN_SYS)
        return 0;
    return wins[id].visible || wins[id].minimized;
}

static int taskbar_label(int id, char *buf) {
    int ci = console_index_for_window(id);
    if (ci >= 0) {
        if (UI_HI) {
            const char *p = "Console ";
            int n = 0;
            while (p[n]) { buf[n] = p[n]; n++; }
            int num = ci + 1;
            if (num >= 10) {
                buf[n++] = (char)('0' + num / 10);
                buf[n++] = (char)('0' + num % 10);
            } else {
                buf[n++] = (char)('0' + num);
            }
            buf[n] = 0;
            return n;
        }
        buf[0] = 'C'; buf[1] = 'o'; buf[2] = 'n';
        int num = ci + 1;
        if (num >= 10) {
            buf[3] = (char)('0' + num / 10);
            buf[4] = (char)('0' + num % 10);
            buf[5] = 0;
            return 5;
        }
        buf[3] = (char)('0' + num); buf[4] = 0;
        return 4;
    }
    const char *s = wins[id].title;
    if (id == WIN_FILES) s = "Files";
    else if (id == WIN_ABOUT) s = "About";
    int lim = UI_HI ? 12 : 8;
    int n = 0;
    while (n < lim && s && s[n])
        n++;
    for (int i = 0; i < n; i++)
        buf[i] = s[i];
    buf[n] = 0;
    return n;
}

static void title_icon_col(int kind, int bx, int by, int maximized, u8 col) {
    if (UI_HI) {
        int cx = bx + CAP_BTN_W / 2 - 5;
        int cy = by + CAP_BTN_H / 2 - 5;
        if (kind == 1) {
            fill_rect(cx, cy + 5, 10, 1, col);
        } else if (kind == 0) {
            if (!maximized) {
                stroke_rect(cx, cy, 10, 10, col);
            } else {
                stroke_rect(cx + 2, cy, 8, 8, col);
                fill_rect(cx, cy + 2, 8, 8, col);
                fill_rect(cx + 1, cy + 3, 6, 6, (col == 15) ? COL_DARK_CARD : COL_CARD_SURF);
            }
        } else {
            for (int i = 0; i < 10; i++) {
                fill_rect(cx + i, cy + i, 1, 1, col);
                fill_rect(cx + 9 - i, cy + i, 1, 1, col);
            }
        }
        return;
    }
    int x = bx + 2;
    int y = by + 2;
    if (kind == 0) {
        if (!maximized) {
            fill_rect(x, y, 8, 1, col);
            fill_rect(x, y + 7, 8, 1, col);
            fill_rect(x, y + 1, 1, 6, col);
            fill_rect(x + 7, y + 1, 1, 6, col);
        } else {
            fill_rect(x + 3, y, 5, 1, col);
            fill_rect(x + 3, y + 1, 1, 4, col);
            fill_rect(x + 7, y + 1, 1, 4, col);
            fill_rect(x + 3, y + 4, 5, 1, col);
            fill_rect(x, y + 3, 5, 1, col);
            fill_rect(x, y + 4, 1, 4, col);
            fill_rect(x + 4, y + 4, 1, 4, col);
            fill_rect(x, y + 7, 5, 1, col);
        }
    } else if (kind == 1) {
        fill_rect(x, y + 4, 8, 1, col);
    } else {
        for (int i = 0; i < 8; i++) {
            fill_rect(x + i, y + i, 1, 1, col);
            fill_rect(x + 7 - i, y + i, 1, 1, col);
        }
    }
}

static int taskbar_dynamic_hit(int mx, int my) {
    if (my < TASKBAR_Y)
        return -1;
    if (UI_HI) {
        int dx = 166;
        int limit = scr_w - 140;
        for (int id = 0; id < win_live; id++) {
            if (!taskbar_show(id))
                continue;
            int bw = 114;
            if (dx + bw > limit)
                break;
            if (mx >= dx && mx < dx + bw)
                return id;
            dx += bw + 4;
        }
        return -1;
    }
    int dx = 160;
    int limit = scr_w - 60;
    for (int id = 0; id < win_live; id++) {
        if (!taskbar_show(id))
            continue;
        char label[16];
        int n = taskbar_label(id, label);
        int bw = n * 8 + 10;
        if (bw < 28) bw = 28;
        if (dx + bw > limit)
            break;
        if (mx >= dx && mx < dx + bw)
            return id;
        dx += bw + 2;
    }
    return -1;
}

static void draw_taskbar(void) {
    int ty = TASKBAR_Y;
    if (UI_HI && desktop_theme == 3) {
        if (vbe_bpp == 32 && fb32) {
            fill_rect32(0, ty, scr_w, TASKBAR_H, 0x00C0C0C0u);
            fill_rect32(0, ty, scr_w, 1, 0x00DFDFDFu);
            fill_rect32(0, ty + 1, scr_w, 1, 0x00FFFFFFu);
        } else {
            fill_rect(0, ty, scr_w, TASKBAR_H, 7);
            fill_rect(0, ty, scr_w, 1, 15);
        }
        int sp = menu_open || is_pressed(HIT_START);
        classic_bevel(4, ty + 5, 44, TASKBAR_H - 9, sp);
        draw_minios_logo(18 + (sp ? 1 : 0), ty + 12 + (sp ? 1 : 0), 16, 13, 1);

        taskbar_button(52, ty + 1, 50, "Sys", HIT_TB_SYS, focus_win == WIN_SYS);
        taskbar_button(106, ty + 1, 54, "Wins", HIT_TB_WIN, list_open);

        int dx = 166, limit = scr_w - 134;
        for (int id = 0; id < win_live; id++) {
            if (!taskbar_show(id)) continue;
            char label[16];
            taskbar_label(id, label);
            int bw = 114;
            if (dx + bw > limit) break;
            taskbar_button(dx, ty + 1, bw, label, HIT_TB_WINDOW_BASE + id, focus_win == id);
            dx += bw + 4;
        }
        classic_bevel(scr_w - 76, ty + 5, 70, TASKBAR_H - 9, 1);
        text(scr_w - 60, ty + 11, clock_hm, 0);
        return;
    }
    if (UI_HI) {
        fill_rect(0, ty, scr_w, TASKBAR_H, COL_TB_BG);
        fill_rect(0, ty, scr_w, 1, COL_TB_LINE);

        /* MiniOS launcher button with geometric M emblem */
        int s_hov = inside(pointer_x, pointer_y, 0, ty + 1, 48, TASKBAR_H - 1);
        if (menu_open || is_pressed(HIT_START))
            fill_rect(0, ty + 1, 48, TASKBAR_H - 1, COL_TB_ACT);
        else if (s_hov)
            fill_rect(0, ty + 1, 48, TASKBAR_H - 1, COL_TB_HOV);
        draw_minios_logo(16, ty + 12, 16, 14, (menu_open || s_hov) ? COL_ACCENT_HOV : 15);
        if (menu_open)
            fill_rect(10, ty + TASKBAR_H - 2, 28, 2, COL_ACCENT_HOV);

        taskbar_button(50, ty + 1, 52, "Sys", HIT_TB_SYS, focus_win == WIN_SYS);
        taskbar_button(104, ty + 1, 56, "Wins", HIT_TB_WIN, list_open);

        int dx = 166;
        int limit = scr_w - 140;
        for (int id = 0; id < win_live; id++) {
            if (!taskbar_show(id))
                continue;
            char label[16];
            taskbar_label(id, label);
            int bw = 114;
            if (dx + bw > limit)
                break;
            taskbar_button(dx, ty + 1, bw, label, HIT_TB_WINDOW_BASE + id,
                           focus_win == id);
            dx += bw + 4;
        }

        /* Minimalist right tray: subtle RAM meter + clean clock */
        int rx = scr_w - 126;
        fill_rect(rx, ty + 16, 44, 6, COL_TB_LINE);
        int fill = memory_bar;
        if (fill < 2) fill = 2;
        if (fill > 42) fill = 42;
        fill_rect(rx + 1, ty + 17, fill, 4, COL_ACCENT_HOV);
        text(scr_w - 64, ty + 11, clock_hm, 15);
        return;
    }

    fill_rect(0, ty, scr_w, 14, 7);
    fill_rect(0, ty, scr_w, 1, 15);
    fill_rect(0, ty + 1, scr_w, 1, 8);

    taskbar_button(2, ty + 2, 44, "Start", HIT_START, menu_open);
    taskbar_button(48, ty + 2, 50, "Sys", HIT_TB_SYS, focus_win == WIN_SYS);
    taskbar_button(100, ty + 2, 56, "Wins", HIT_TB_WIN, list_open);

    int dx = 160;
    int limit = scr_w - 60;
    for (int id = 0; id < win_live; id++) {
        if (!taskbar_show(id))
            continue;
        char label[16];
        int n = taskbar_label(id, label);
        int bw = n * 8 + 10;
        if (bw < 28) bw = 28;
        if (dx + bw > limit)
            break;
        taskbar_button(dx, ty + 2, bw, label, HIT_TB_WINDOW_BASE + id,
                       focus_win == id);
        dx += bw + 2;
    }

    int cx = scr_w - 56;
    fill_rect(cx, ty + 2, 52, 10, 0);
    fill_rect(cx + 1, ty + 3, 50, 8, 15);
    text(cx + 10, ty + 3, clock_hm, 0);
}

static void window_frame(int id) {
    clip_full();
    struct window *w = &wins[id];
    int active = (focus_win == id);

    if (UI_HI && desktop_theme == 3) {
        classic_bevel(w->x, w->y, w->w, w->h, 0);
        if (vbe_bpp == 32 && fb32)
            fill_rect32(w->x + 3, w->y + 3, w->w - 6, TITLE_H - 4,
                        active ? 0x00000080u : 0x00808080u);
        else
            fill_rect(w->x + 3, w->y + 3, w->w - 6, TITLE_H - 4, active ? 1 : 8);
        int cap_x0 = w->x + w->w - 3 - CAP_BTN_W * 3;
        text_clip(w->x + 10, w->y + 8, w->title, 15, cap_x0 - 6);
        int by = w->y + 5;
        int bh = TITLE_H - 9;
        int xs[3] = { cap_x0 + 2, cap_x0 + CAP_BTN_W + 2, cap_x0 + CAP_BTN_W * 2 + 2 };
        int hits[3] = { HIT_MIN_BASE + id, HIT_MAX_BASE + id, HIT_CLOSE_BASE + id };
        int kinds[3] = { 1, 0, 2 };
        for (int bi = 0; bi < 3; bi++) {
            int pr = is_pressed(hits[bi]);
            classic_bevel(xs[bi], by, CAP_BTN_W - 4, bh, pr);
            title_icon_col(kinds[bi], xs[bi] - 2 + (pr ? 1 : 0), w->y + 1 + (pr ? 1 : 0),
                           bi == 1 ? w->maximized : 0, 0);
        }
        return;
    }
    if (UI_HI) {
        int is_dark = (desktop_theme == 1) || (console_index_for_window(id) >= 0 && term_dark);
        u8 tb_bg = is_dark ? COL_DARK_CARD : COL_CARD_SURF;
        u8 body_bg = is_dark ? COL_DARK_WIN : COL_CARD_BG;
        u8 bdr = active ? COL_ACCENT : (is_dark ? COL_DARK_BDR : COL_BORDER);
        u8 sep = is_dark ? COL_DARK_BDR : COL_BORDER_IN;
        u8 tfg = active ? (is_dark ? 15 : COL_TEXT_PRI) : (is_dark ? 8 : COL_TEXT_SEC);
        u8 hov_bg = is_dark ? COL_TB_ACT : COL_CARD_HOV;

        draw_shadow(w->x, w->y, w->w, w->h);
        draw_card(w->x, w->y, w->w, w->h, body_bg, bdr);
        fill_rect(w->x + 1, w->y + 1, w->w - 2, TITLE_H - 2, tb_bg);
        fill_rect(w->x + 1, w->y + TITLE_H - 1, w->w - 2, 1, sep);

        /* Minimalist left accent indicator + crisp title */
        fill_rect(w->x + 10, w->y + 9, 3, 14, active ? COL_ACCENT : sep);
        int cap_x0 = w->x + w->w - 1 - CAP_BTN_W * 3;
        text_clip(w->x + 20, w->y + 8, w->title, tfg, cap_x0 - 6);

        int by = w->y + 1;
        int min_x = cap_x0;
        int max_x = cap_x0 + CAP_BTN_W;
        int cls_x = cap_x0 + CAP_BTN_W * 2;

        if (is_pressed(HIT_MIN_BASE + id) ||
            inside(pointer_x, pointer_y, min_x, by, CAP_BTN_W, CAP_BTN_H))
            fill_rect(min_x, by, CAP_BTN_W, CAP_BTN_H, hov_bg);
        title_icon_col(1, min_x, by, 0, tfg);

        if (is_pressed(HIT_MAX_BASE + id) ||
            inside(pointer_x, pointer_y, max_x, by, CAP_BTN_W, CAP_BTN_H))
            fill_rect(max_x, by, CAP_BTN_W, CAP_BTN_H, hov_bg);
        title_icon_col(0, max_x, by, w->maximized, tfg);

        int cls_hov = is_pressed(HIT_CLOSE_BASE + id) ||
                      inside(pointer_x, pointer_y, cls_x, by, CAP_BTN_W, CAP_BTN_H);
        if (cls_hov)
            fill_rect(cls_x, by, CAP_BTN_W, CAP_BTN_H, 12);
        title_icon_col(2, cls_x, by, 0, cls_hov ? 15 : tfg);
        return;
    }

    fill_rect(w->x + 3, w->y + 3, w->w, w->h, 8);
    fill_rect(w->x, w->y, w->w, w->h, 0);
    fill_rect(w->x + 1, w->y + 1, w->w - 2, w->h - 2, 7);
    fill_rect(w->x + 1, w->y + 1, w->w - 2, TITLE_H - 1, active ? 1 : 8);
    text_clip(w->x + 4, w->y + 4, w->title, 15, w->x + w->w - 46);

    int min_hit = HIT_MIN_BASE + id;
    if (is_pressed(min_hit))
        sunken_box(w->x + w->w - 42, w->y + 2, 12, 12);
    else
        raise_box_col(w->x + w->w - 42, w->y + 2, 12, 12, 7);
    title_icon_col(1, w->x + w->w - 42, w->y + 2, 0, 0);

    int max_hit = HIT_MAX_BASE + id;
    if (is_pressed(max_hit))
        sunken_box(w->x + w->w - 28, w->y + 2, 12, 12);
    else
        raise_box_col(w->x + w->w - 28, w->y + 2, 12, 12, 7);
    title_icon_col(0, w->x + w->w - 28, w->y + 2, w->maximized, 0);

    int close_hit = HIT_CLOSE_BASE + id;
    if (is_pressed(close_hit))
        sunken_box(w->x + w->w - 14, w->y + 2, 12, 12);
    else
        raise_box_col(w->x + w->w - 14, w->y + 2, 12, 12, 7);
    title_icon_col(2, w->x + w->w - 14, w->y + 2, 0, 0);
    fill_rect(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1, 15);
    for (int i = 0; i < 4; i++)
        fill_rect(w->x + w->w - 3 - i, w->y + w->h - 3 - i, 2, 2, 8);
}

static void draw_console(int ci) {
    struct console *c = &consoles[ci];
    window_frame(c->win_id);
    clip_set(c->x + 1, c->y + TITLE_H, c->w - 2, c->h - TITLE_H - 1);
    u8 def_bg = (UI_HI && term_dark) ? COL_DARK_WIN : (term_default_attr >> 4);
    fill_rect(c->x + 1, c->y + TITLE_H, c->w - 2, c->h - TITLE_H - 1, def_bg);
    int start = c->n > c->rows ? c->n - c->rows - c->scroll : 0;
    int slo = sel_r0 < sel_r1 ? sel_r0 : sel_r1;
    int shi = sel_r0 < sel_r1 ? sel_r1 : sel_r0;
    int clo = sel_c0 < sel_c1 ? sel_c0 : sel_c1;
    int chi = sel_c0 < sel_c1 ? sel_c1 : sel_c0;
    int rh = UI_ROW_H;
    int px0 = c->x + TERM_PAD_X;
    for (int r = 0; r < c->rows; r++) {
        int idx = start + r;
        if (idx < 0 || idx >= c->n)
            continue;
        int cy = c->y + TEXT_DY + r * rh;
        if (cy + rh < clip_y0 || cy >= clip_y1)
            continue;
        for (int col = 0; col < c->cols; col++) {
            int cx = px0 + col * 8;
            if (cx + 8 < clip_x0 || cx >= clip_x1)
                continue;
            u8 attr = c->attrs ? c->attrs[idx * TERM_COLS + col] : term_default_attr;
            char ch = c->term[idx][col];
            int inv = sel_active && sel_id == c->win_id && idx >= slo && idx <= shi &&
                      col >= clo && col <= chi;
            u8 bg = inv ? (attr & 15) : (attr >> 4);
            u8 fg = inv ? (attr >> 4) : (attr & 15);
            if (UI_HI) {
                if (bg == 0 && term_dark) bg = COL_DARK_WIN;
                if (fg == 0 && !term_dark) fg = COL_TEXT_PRI;
                if (inv) { bg = COL_ACCENT; fg = 15; }
            }
            if (bg != def_bg)
                fill_rect(cx, cy, 8, rh, bg);
            if (ch)
                draw_char(cx, cy, ch, fg, 1);
        }
    }
    scrollbar_draw(c);
    if (focus_win == c->win_id && c->scroll == 0 && caret_on) {
        int row = c->cur - start;
        if (row >= 0 && row < c->rows) {
            u8 cc = term_dark ? 15 : COL_TEXT_PRI;
            fill_rect(px0 + c->col * 8, c->y + TEXT_DY + row * rh + (UI_HI ? 2 : 0),
                      UI_HI ? 2 : 1, UI_HI ? 14 : 8, cc);
        }
    }
}

static void draw_files(void) {
    struct window *w = &wins[WIN_FILES];
    window_frame(WIN_FILES);
    clip_set(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    int x = w->x, y = w->y;
    extern int kernel_readdir_gui(u32 index, char *name, u32 *size, u32 *kind);

    if (UI_HI) {
        const char *btns[4] = { "Open", "Hex", "Delete", "Sync" };
        int bx = x + 14;
        int by = y + TITLE_H + 10;
        for (int i = 0; i < 4; i++) {
            int bw = (i == 2) ? 74 : 64;
            draw_btn_flat(bx, by, bw, 26, btns[i], HIT_FILES_BTN_BASE + i, i == 0);
            bx += bw + 8;
        }
        int cx = x + 14;
        int cy = by + 36;
        int cw = w->w - 28;
        int ch = w->h - (cy - y) - 14;
        if (ch < 40) ch = 40;
        draw_card(cx, cy, cw, ch, COL_CARD_SURF, COL_BORDER);
        fill_rect(cx + 1, cy + 1, cw - 2, 24, COL_CARD_BG);
        fill_rect(cx + 1, cy + 25, cw - 2, 1, COL_BORDER_IN);
        text(cx + 12, cy + 5, "NAME", COL_TEXT_SEC);
        text(cx + cw - 154, cy + 5, "STORE", COL_TEXT_SEC);
        text(cx + cw - 72, cy + 5, "SIZE", COL_TEXT_SEC);

        int row_h = 22;
        int rows = (ch - 30) / row_h;
        for (int r = 0; r < rows; r++) {
            char name[17];
            u32 size = 0, kind = 0;
            if (!kernel_readdir_gui((u32)(files_scroll + r), name, &size, &kind))
                break;
            int ry = cy + 28 + r * row_h;
            if (r == files_sel)
                fill_rect(cx + 2, ry, cw - 4, row_h, COL_ACCENT_SOFT);
            text_clip(cx + 12, ry + 3, name,
                      (r == files_sel) ? COL_ACCENT : COL_TEXT_PRI, cx + cw - 160);
            /* Compact RAM/ROM badge */
            u8 bcol = (kind == 2) ? 2 : COL_ACCENT;
            fill_rect(cx + cw - 154, ry + 3, 36, 16, bcol);
            text(cx + cw - 148, ry + 3, (kind == 2) ? "RAM" : "ROM", 15);
            int n = 0;
            char sz[16];
            u32 v = size;
            do { sz[n++] = (char)('0' + v % 10); v /= 10; } while (v);
            int sx = cx + cw - 12 - n * 8;
            for (int k = 0; k < n; k++)
                draw_char(sx + k * 8, ry + 3, sz[n - 1 - k], COL_TEXT_SEC, 1);
        }
        return;
    }

    const char *btns[4] = { "Open", "Hex", "Del", "Sync" };
    int bx = x + 6;
    for (int i = 0; i < 4; i++) {
        int bw = (i == 1 || i == 2) ? 30 : 38;
        fill_rect(bx, y + 19, bw, 12, 7);
        fill_rect(bx + 1, y + 20, bw - 2, 1, 15);
        fill_rect(bx + 1, y + 30, bw - 2, 1, 8);
        text(bx + 4, y + 21, btns[i], 0);
        bx += bw + 4;
    }
    int rows = (w->h - 41) / 9;
    for (int r = 0; r < rows; r++) {
        char name[17];
        u32 size = 0, kind = 0;
        if (!kernel_readdir_gui((u32)(files_scroll + r), name, &size, &kind))
            break;
        int ry = y + 35 + r * 9;
        if (r == files_sel)
            fill_rect(x + 2, ry - 1, w->w - 4, 9, 11);
        int c = (r == files_sel) ? 0 : ((kind == 2) ? 10 : 3);
        text_clip(x + 6, ry, name, c, x + w->w - 64);
        int n = 0;
        char sz[16];
        u32 v = size;
        do { sz[n++] = (char)('0' + v % 10); v /= 10; } while (v);
        int sx = x + w->w - 8 - n * 8;
        for (int k = 0; k < n; k++)
            draw_char(sx + k * 8, ry, sz[n - 1 - k], 8, 1);
    }
}

static void num_text(int x, int y, u32 v, u8 col) {
    char b[12];
    int n = 0;
    do { b[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    for (int k = 0; k < n; k++)
        draw_char(x + k * 8, y, b[n - 1 - k], col, 1);
}

static int name_ext_is(const char *name, const char *ext) {
    int n = 0, e = 0;
    while (name[n]) n++;
    while (ext[e]) e++;
    if (n < e)
        return 0;
    for (int i = 0; i < e; i++) {
        char a = name[n - e + i];
        char b = ext[i];
        if (a >= 'a' && a <= 'z') a = (char)(a - 'a' + 'A');
        if (b >= 'a' && b <= 'z') b = (char)(b - 'a' + 'A');
        if (a != b)
            return 0;
    }
    return 1;
}

/* Phase 2A/3B: first-class Files-window open behaviour via SHELL.MEX. */
static void open_file_entry(const char *name) {
    char cmd[64];
    const char *pre = "";
    if (name_ext_is(name, ".PY"))
        pre = "py ";
    else if (name_ext_is(name, ".SH"))
        pre = "sh ";
    else if (name_ext_is(name, ".C") || name_ext_is(name, ".H") ||
             name_ext_is(name, ".TXT") || name_ext_is(name, ".MD") ||
             name_ext_is(name, ".LOG"))
        pre = "edit ";
    else if (!name_ext_is(name, ".MEX"))
        pre = "exec ";
    int n = 0;
    while (pre[n] && n < 16) {
        cmd[n] = pre[n];
        n++;
    }
    for (int i = 0; name[i] && n < 62; i++)
        cmd[n++] = name[i];
    cmd[n] = 0;
    gui_shell_exec(cmd);
}

static void files_open_selected(void) {
    extern int kernel_readdir_gui(u32 index, char *name, u32 *size, u32 *kind);
    char name[17];
    u32 size = 0, kind = 0;
    if (!kernel_readdir_gui((u32)(files_scroll + files_sel), name, &size, &kind))
        return;
    open_file_entry(name);
}

static void draw_system(void) {
    struct window *w = &wins[WIN_SYS];
    window_frame(WIN_SYS);
    clip_set(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    int x = w->x, y = w->y;
    const char *tabs[3] = { "Overview", "Tasks", "Memory" };

    if (UI_HI) {
        int tab_y = y + TITLE_H;
        fill_rect(x + 1, tab_y, w->w - 2, 32, COL_CARD_SURF);
        fill_rect(x + 1, tab_y + 31, w->w - 2, 1, COL_BORDER_IN);
        for (int i = 0; i < 3; i++) {
            int tx = x + 14 + i * 100;
            int active = (sys_tab == i);
            text(tx + 8, tab_y + 8, tabs[i], active ? COL_ACCENT : COL_TEXT_SEC);
            if (active)
                fill_rect(tx + 4, tab_y + 29, 80, 2, COL_ACCENT);
        }
        int cx = x + 14;
        int cy = tab_y + 44;
        int cw = w->w - 28;
        int ch = w->h - (cy - y) - 14;
        if (sys_tab == 0) {
            /* Two stacked clean MiniOS cards */
            int h1 = 128;
            draw_card(cx, cy, cw, h1, COL_CARD_SURF, COL_BORDER);
            text(cx + 14, cy + 12, "Device & Display", COL_ACCENT);
            fill_rect(cx + 14, cy + 32, cw - 28, 1, COL_BORDER_IN);
            text(cx + 14, cy + 40, "System:", COL_TEXT_SEC);
            text(cx + 96, cy + 40, "MiniOS 2.0 (32-bit Ring 3)", COL_TEXT_PRI);
            text(cx + 14, cy + 62, "CPU:", COL_TEXT_SEC);
            text(cx + 96, cy + 62, cpu, COL_TEXT_PRI);
            text(cx + 14, cy + 84, "Display:", COL_TEXT_SEC);
            num_text(cx + 96, cy + 84, (u32)scr_w, COL_TEXT_PRI);
            int dx = cx + 96 + (scr_w >= 1000 ? 32 : 24);
            text(dx, cy + 84, "x", COL_TEXT_PRI);
            num_text(dx + 8, cy + 84, (u32)scr_h, COL_TEXT_PRI);
            text(dx + 36, cy + 84, vbe_active ? (vbe_bpp == 32 ? " x32 VBE LFB" : " x8 VBE LFB") : " x8 VGA", COL_TEXT_SEC);
            text(cx + 14, cy + 104, "Boot:", COL_TEXT_SEC);
            text(cx + 96, cy + 104, "1.44 MB Floppy (MiniFS + SaveFS)", COL_TEXT_PRI);

            int cy2 = cy + h1 + 12;
            int h2 = ch - h1 - 12;
            if (h2 < 70) h2 = 70;
            draw_card(cx, cy2, cw, h2, COL_CARD_SURF, COL_BORDER);
            text(cx + 14, cy2 + 12, "Runtime", COL_ACCENT);
            text(cx + 14, cy2 + 36, "Uptime:", COL_TEXT_SEC);
            text(cx + 96, cy2 + 36, uptime_str, COL_TEXT_PRI);
            text(cx + 240, cy2 + 36, "Heap:", COL_TEXT_SEC);
            num_text(cx + 292, cy2 + 36, heap_used, COL_TEXT_PRI);
            extern u32 kernel_free_frames(void);
            extern u32 kernel_total_frames(void);
            u32 ft = kernel_total_frames(), ff = kernel_free_frames();
            int bw = cw - 28;
            fill_rect(cx + 14, cy2 + 62, bw, 8, COL_CARD_HOV);
            u32 used = ft ? (ft - ff) * (u32)bw / ft : 0;
            if (used < 4) used = 4;
            fill_rect(cx + 14, cy2 + 62, (int)used, 8, COL_ACCENT);
        } else if (sys_tab == 1) {
            int th = ch - 38;
            if (th < 120) th = 120;
            draw_card(cx, cy, cw, th, COL_CARD_SURF, COL_BORDER);
            fill_rect(cx + 1, cy + 1, cw - 2, 24, COL_CARD_BG);
            fill_rect(cx + 1, cy + 25, cw - 2, 1, COL_BORDER_IN);
            text(cx + 12, cy + 5, "PID", COL_TEXT_SEC);
            text(cx + 56, cy + 5, "CON", COL_TEXT_SEC);
            text(cx + 100, cy + 5, "STATE", COL_TEXT_SEC);
            text(cx + 162, cy + 5, "PAGES", COL_TEXT_SEC);
            text(cx + 230, cy + 5, "PROCESS", COL_TEXT_SEC);
            extern int kernel_task_snapshot(int, u32 *, int *, u32 *, u32 *, char *);
            for (int i = 0; i < 8; i++) {
                u32 pid, state, pages;
                int con;
                char name[16];
                if (!kernel_task_snapshot(i, &pid, &con, &state, &pages, name))
                    break;
                int ry = cy + 28 + i * 22;
                if (ry + 20 > cy + th - 2)
                    break;
                if (i == sys_task_sel)
                    fill_rect(cx + 2, ry, cw - 4, 22, COL_ACCENT_SOFT);
                num_text(cx + 12, ry + 3, pid, COL_TEXT_PRI);
                num_text(cx + 56, ry + 3, (u32)con, COL_TEXT_SEC);
                text(cx + 100, ry + 3, state == 2 ? "RUN" : (state == 4 ? "BLK" :
                                  (state == 5 ? "STP" : "RDY")),
                     state == 2 ? 2 : COL_TEXT_SEC);
                num_text(cx + 162, ry + 3, pages, COL_TEXT_SEC);
                text_clip(cx + 230, ry + 3, name, COL_TEXT_PRI, cx + cw - 8);
            }
            draw_btn_flat(cx + cw - 108, cy + th + 10, 108, 28, "End Task", HIT_SYS_KILL, 0);
        } else {
            extern u32 kernel_free_frames(void);
            extern u32 kernel_total_frames(void);
            u32 ft = kernel_total_frames();
            u32 ff = kernel_free_frames();
            draw_card(cx, cy, cw, ch, COL_CARD_SURF, COL_BORDER);
            text(cx + 16, cy + 16, "Physical Memory Pool", COL_ACCENT);
            fill_rect(cx + 16, cy + 38, cw - 32, 1, COL_BORDER_IN);
            text(cx + 16, cy + 52, "Free frames:", COL_TEXT_SEC);
            num_text(cx + 132, cy + 52, ff, COL_TEXT_PRI);
            text(cx + 196, cy + 52, "/ ", COL_TEXT_SEC);
            num_text(cx + 212, cy + 52, ft, COL_TEXT_PRI);

            int bw = cw - 32;
            draw_card(cx + 16, cy + 84, bw, 18, COL_CARD_BG, COL_BORDER);
            u32 used = ft ? (ft - ff) * (u32)(bw - 2) / ft : 0;
            if (used < 4) used = 4;
            fill_rect(cx + 17, cy + 85, (int)used, 16, COL_ACCENT);

            text(cx + 16, cy + 122, "Kernel heap:", COL_TEXT_SEC);
            num_text(cx + 132, cy + 122, heap_used, COL_TEXT_PRI);
            text(cx + 16, cy + 150, "RAMFS & Ring-3 address spaces share the 4 KB frame pool.", COL_TEXT_SEC);
        }
        return;
    }

    int tw = (w->w >= 300) ? 76 : 72;
    for (int i = 0; i < 3; i++) {
        int tx = x + 6 + i * (tw + 4);
        fill_rect(tx, y + 18, tw, 13, sys_tab == i ? 1 : 8);
        fill_rect(tx, y + 18, tw, 1, 15);
        text(tx + 5, y + 20, tabs[i], 15);
    }
    if (sys_tab == 0) {
        text(x + 6, y + 35, "MiniOS 2.0 - System Info", 1);
        text(x + 6, y + 46, "CPU:", 0); text(x + 46, y + 46, cpu, 0);
        text(x + 6, y + 55, "Heap:", 0); num_text(x + 46, y + 55, heap_used, 0);
        text(x + 6, y + 64,
             vbe_active ? "Video: VBE LFB" : "Video: VGA 320x200x256", 0);
        text(x + 6, y + 73, "Boot: 1.44MB floppy", 0);
        text(x + 6, y + 81, "Uptime:", 0);
        text(x + 70, y + 81, uptime_str, 0);
    } else if (sys_tab == 1) {
        text(x + 6, y + 35, "PID", 8);
        text(x + 34, y + 35, "CON", 8);
        text(x + 64, y + 35, "ST", 8);
        text(x + 84, y + 35, "PGS", 8);
        text(x + 136, y + 35, "NAME", 8);
        extern int kernel_task_snapshot(int, u32 *, int *, u32 *, u32 *, char *);
        for (int i = 0; i < 8; i++) {
            u32 pid, state, pages;
            int con;
            char name[16];
            if (!kernel_task_snapshot(i, &pid, &con, &state, &pages, name))
                break;
            int ry = y + 45 + i * 9;
            if (i == sys_task_sel) fill_rect(x + 2, ry - 1, w->w - 4, 9, 11);
            num_text(x + 6, ry, pid, 0);
            num_text(x + 34, ry, (u32)con, 0);
            text(x + 64, ry, state == 2 ? "R" : (state == 4 ? "B" :
                              (state == 5 ? "T" : "S")), 0);
            num_text(x + 84, ry, pages, 0);
            text(x + 136, ry, name, 0);
        }
        fill_rect(x + w->w - 90, y + w->h - 18, 84, 12, 7);
        text(x + w->w - 84, y + w->h - 16, "Kill Task", 0);
    } else {
        extern u32 kernel_free_frames(void);
        extern u32 kernel_total_frames(void);
        text(x + 6, y + 39, "Frame pool:", 0);
        num_text(x + 94, y + 39, kernel_free_frames(), 0);
        text(x + 130, y + 39, "/", 0);
        num_text(x + 140, y + 39, kernel_total_frames(), 0);
        int bw = w->w - 16;
        fill_rect(x + 6, y + 53, bw, 12, 0);
        u32 ft = kernel_total_frames();
        u32 used = ft ? (ft - kernel_free_frames()) * (u32)(bw - 2) / ft : 0;
        fill_rect(x + 7, y + 54, used, 10, 2);
        text(x + 6, y + 75, "Kernel heap:", 0);
        num_text(x + 110, y + 75, heap_used, 0);
        text(x + 6, y + 87, "RAMFS lives in the frame pool.", 8);
    }
}

static void draw_canvas(int id) {
    int slot = canvas_slot_for_window(id);
    if (slot < 0)
        return;
    const struct canvas_state *cs = &canvases[slot];
    struct window *w = &wins[id];
    window_frame(id);
    clip_set(w->x + 2, w->y + TITLE_H, min_i(cs->w, w->w - 4),
             min_i(cs->h, w->h - TITLE_H - 2));
    int cx = w->x + 2;
    int cy = w->y + TITLE_H;
    if (!cs->buf) {
        fill_rect(cx, cy, cs->w, cs->h, 0);
        return;
    }
    int sx0 = 0, sx1 = cs->w;
    int sy0 = 0, sy1 = cs->h;
    if (cx < clip_x0) sx0 = clip_x0 - cx;
    if (cy < clip_y0) sy0 = clip_y0 - cy;
    if (cx + cs->w > clip_x1) sx1 = clip_x1 - cx;
    if (cy + cs->h > clip_y1) sy1 = clip_y1 - cy;
    if (sx1 > cs->w) sx1 = cs->w;
    if (sy1 > cs->h) sy1 = cs->h;
    if (sx0 < 0) sx0 = 0;
    if (sy0 < 0) sy0 = 0;
    int span = sx1 - sx0;
    if (span > 0) {
        if (vbe_bpp == 32 && fb32) {
            for (int y = sy0; y < sy1; y++) {
                int py = cy + y;
                u32 *dst = fb32 + py * scr_w + cx + sx0;
                const u32 *src = (const u32 *)cs->buf + y * CANVAS_MAX_W + sx0;
                for (int i = 0; i < span; i++)
                    dst[i] = src[i];
            }
            return;
        }
        for (int y = sy0; y < sy1; y++) {
            int py = cy + y;
            u8 *dst = fb + py * scr_w + cx + sx0;
            const u8 *src = cs->buf + y * CANVAS_MAX_W + sx0;
            int i = 0;
            for (; i + 4 <= span; i += 4)
                *(u32 *)(dst + i) = *(const u32 *)(src + i);
            while (i < span) {
                dst[i] = src[i];
                i++;
            }
        }
    }
}

static void draw_about(void) {
    struct window *w = &wins[WIN_ABOUT];
    window_frame(WIN_ABOUT);
    clip_set(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    int x = w->x, y = w->y;
    if (UI_HI) {
        int cx = x + 16, cy = y + TITLE_H + 14, cw = w->w - 32;
        draw_card(cx, cy, cw, 128, COL_CARD_SURF, COL_BORDER);
        draw_minios_logo(cx + 18, cy + 18, 26, 24, COL_ACCENT);
        text(cx + 56, cy + 16, "MiniOS 2.0", COL_TEXT_PRI);
        text(cx + 56, cy + 36, "32-bit Protected-Mode OS", COL_TEXT_SEC);
        fill_rect(cx + 16, cy + 62, cw - 32, 1, COL_BORDER_IN);
        text(cx + 16, cy + 72, "Native .MEX + MiniCC + MicroPython", COL_TEXT_PRI);
        text(cx + 16, cy + 96, "1.44 MB Floppy  |  (c) 2026 MiniOS", COL_TEXT_SEC);
        draw_btn_flat(x + (w->w - 96) / 2, y + w->h - 42, 96, 28, "OK", HIT_OK, 1);
        return;
    }
    text2(x + 56, y + 21, "MiniOS", 1);
    text(x + 12, y + 47, "C + MicroPython in 1.44MB", 0);
    text(x + 28, y + 58, "32-bit Ring 3 desktop", 0);
    text(x + 12, y + 69, "(c) 2026 MiniOS Project", 8);
    if (is_pressed(HIT_OK))
        sunken_box(x + 84, y + 85, 40, 14);
    else
        raise_box_col(x + 84, y + 85, 40, 14, 7);
    text(x + 96, y + 88, "OK", 0);
}

static void draw_menu(void) {
    if (!menu_open)
        return;
    const char *items[MENU_ITEMS] = {
        "Terminal", "Files", "Editor", "Paint", "Python",
        "Task Monitor", "Games", "System Info", "About MiniOS",
        "Reboot", "Shut Down"
    };
    static const u8 mcols[MENU_ITEMS] = {
        COL_DARK_WIN, 14, COL_ACCENT, 12, COL_ACCENT_HOV,
        3, 2, COL_TEXT_SEC, COL_ACCENT, 6, 4
    };
    if (UI_HI && desktop_theme == 3) {
        classic_bevel(MENU_X, MENU_Y, MENU_W, MENU_H, 0);
        if (vbe_bpp == 32 && fb32)
            fill_rect32(MENU_X + 3, MENU_Y + 3, MENU_W - 6, MENU_HDR_H - 3, 0x00000080u);
        else
            fill_rect(MENU_X + 3, MENU_Y + 3, MENU_W - 6, MENU_HDR_H - 3, 1);
        draw_minios_logo(MENU_X + 12, MENU_Y + 11, 12, 11, 15);
        text(MENU_X + 32, MENU_Y + 9, "MiniOS 2.0", 15);
        for (int i = 0; i < MENU_ITEMS; i++) {
            int iy = MENU_Y + MENU_HDR_H + 6 + i * MENU_ITEM_H;
            if ((i == 7 || i == 9) && vbe_bpp == 32 && fb32) {
                fill_rect32(MENU_X + 8, iy - 2, MENU_W - 16, 1, 0x00808080u);
                fill_rect32(MENU_X + 8, iy - 1, MENU_W - 16, 1, 0x00FFFFFFu);
            }
            int hov = inside(pointer_x, pointer_y, MENU_X + 6, iy, MENU_W - 12, MENU_ITEM_H);
            int hit = HIT_MENU_BASE + i;
            if (is_pressed(hit) || hov) {
                if (vbe_bpp == 32 && fb32)
                    fill_rect32(MENU_X + 6, iy, MENU_W - 12, MENU_ITEM_H, 0x00000080u);
                else
                    fill_rect(MENU_X + 6, iy, MENU_W - 12, MENU_ITEM_H, 1);
                fill_rect(MENU_X + 14, iy + 9, 10, 10, mcols[i]);
                text(MENU_X + 34, iy + 6, items[i], 15);
            } else {
                fill_rect(MENU_X + 14, iy + 9, 10, 10, mcols[i]);
                text(MENU_X + 34, iy + 6, items[i], 0);
            }
        }
        return;
    }
    if (UI_HI) {
        int dm = (desktop_theme == 1);
        u8 bg = dm ? COL_DARK_CARD : COL_CARD_SURF;
        u8 hbg = dm ? COL_DARK_WIN : COL_CARD_BG;
        u8 bdr = dm ? COL_DARK_BDR : COL_BORDER;
        u8 sep = dm ? COL_DARK_BDR : COL_BORDER_IN;
        u8 fg = dm ? 15 : COL_TEXT_PRI;
        u8 hovbg = dm ? COL_TB_ACT : COL_ACCENT_SOFT;
        draw_shadow(MENU_X, MENU_Y, MENU_W, MENU_H);
        draw_card(MENU_X, MENU_Y, MENU_W, MENU_H, bg, bdr);
        fill_rect(MENU_X + 1, MENU_Y + 1, MENU_W - 2, MENU_HDR_H - 1, hbg);
        fill_rect(MENU_X + 1, MENU_Y + MENU_HDR_H, MENU_W - 2, 1, sep);
        draw_minios_logo(MENU_X + 13, MENU_Y + 11, 12, 11, dm ? COL_ACCENT_HOV : COL_ACCENT);
        text(MENU_X + 34, MENU_Y + 9, "MiniOS 2.0", fg);

        for (int i = 0; i < MENU_ITEMS; i++) {
            int iy = MENU_Y + MENU_HDR_H + 6 + i * MENU_ITEM_H;
            if (i == 7 || i == 9)
                fill_rect(MENU_X + 10, iy - 1, MENU_W - 20, 1, sep);
            int hov = inside(pointer_x, pointer_y, MENU_X + 6, iy, MENU_W - 12, MENU_ITEM_H);
            int hit = HIT_MENU_BASE + i;
            if (is_pressed(hit)) {
                fill_rect(MENU_X + 6, iy, MENU_W - 12, MENU_ITEM_H, COL_ACCENT);
                fill_rect(MENU_X + 14, iy + 9, 10, 10, 15);
                text(MENU_X + 34, iy + 6, items[i], 15);
            } else if (hov) {
                fill_rect(MENU_X + 6, iy, MENU_W - 12, MENU_ITEM_H, hovbg);
                fill_rect(MENU_X + 14, iy + 9, 10, 10, mcols[i]);
                text(MENU_X + 34, iy + 6, items[i], fg);
            } else {
                fill_rect(MENU_X + 14, iy + 9, 10, 10, mcols[i]);
                text(MENU_X + 34, iy + 6, items[i], fg);
            }
        }
        return;
    }

    fill_rect(MENU_X + 3, MENU_Y + 3, MENU_W, MENU_H, 8);
    fill_rect(MENU_X, MENU_Y, MENU_W, MENU_H, 0);
    fill_rect(MENU_X + 1, MENU_Y + 1, MENU_W - 2, MENU_H - 2, 7);
    for (int i = 0; i < MENU_ITEMS; i++) {
        int iy = MENU_Y + 2 + i * MENU_ITEM_H;
        int hov = inside(pointer_x, pointer_y, MENU_X + 2, iy, MENU_W - 4, MENU_ITEM_H);
        int hit = HIT_MENU_BASE + i;
        if (is_pressed(hit)) {
            fill_rect(MENU_X + 2, iy, MENU_W - 4, MENU_ITEM_H, 2);
            text(MENU_X + 8, iy + 2, items[i], 15);
        } else if (hov) {
            fill_rect(MENU_X + 2, iy, MENU_W - 4, MENU_ITEM_H, 1);
            text(MENU_X + 8, iy + 2, items[i], 15);
        } else {
            text(MENU_X + 8, iy + 2, items[i], 0);
        }
    }
}

static void draw_list(void) {
    if (!list_open)
        return;
    int ly = list_y(), lh = list_height();
    if (UI_HI) {
        draw_shadow(LIST_X, ly, LIST_W, lh);
        draw_card(LIST_X, ly, LIST_W, lh, COL_CARD_SURF, COL_ACCENT);
        fill_rect(LIST_X + 1, ly + 1, LIST_W - 2, LIST_HDR_H - 1, COL_CARD_BG);
        fill_rect(LIST_X + 1, ly + LIST_HDR_H, LIST_W - 2, 1, COL_BORDER_IN);
        text(LIST_X + 14, ly + 9, "Windows (F4)", COL_TEXT_PRI);

        int list_max = (lh - LIST_HDR_H - 28) / LIST_ITEM_H;
        for (int i = 0; i < win_live && i < list_max; i++) {
            int iy = ly + LIST_HDR_H + 6 + i * LIST_ITEM_H;
            int hit = HIT_LIST_BASE + i;
            int selected = (list_sel == i);
            if (is_pressed(hit)) {
                fill_rect(LIST_X + 6, iy, LIST_W - 12, LIST_ITEM_H - 2, COL_ACCENT);
                text_clip(LIST_X + 14, iy + 5, wins[i].title, 15, LIST_X + LIST_W - 30);
            } else if (selected) {
                fill_rect(LIST_X + 6, iy, LIST_W - 12, LIST_ITEM_H - 2, COL_ACCENT_SOFT);
                fill_rect(LIST_X + 6, iy + 4, 3, LIST_ITEM_H - 10, COL_ACCENT);
                text_clip(LIST_X + 14, iy + 5, wins[i].title, COL_TEXT_PRI, LIST_X + LIST_W - 30);
            } else {
                text_clip(LIST_X + 14, iy + 5, wins[i].title, COL_TEXT_PRI, LIST_X + LIST_W - 30);
            }
            if (focus_win == i)
                text(LIST_X + LIST_W - 24, iy + 5, "*", COL_ACCENT);
            else if (wins[i].minimized)
                text(LIST_X + LIST_W - 24, iy + 5, "m", COL_TEXT_SEC);
            else if (!wins[i].visible)
                text(LIST_X + LIST_W - 24, iy + 5, "-", COL_TEXT_SEC);
        }
        text(LIST_X + 14, ly + lh - 22, "Tab / Enter / Esc", COL_TEXT_SEC);
        return;
    }

    clip_set(LIST_X + 1, ly + 1, LIST_W - 2, lh - 2);
    fill_rect(LIST_X + 3, ly + 3, LIST_W, lh, 8);
    fill_rect(LIST_X, ly, LIST_W, lh, 0);
    fill_rect(LIST_X + 1, ly + 1, LIST_W - 2, lh - 2, 7);
    fill_rect(LIST_X + 1, ly + 1, LIST_W - 2, 10, 1);
    text(LIST_X + 4, ly + 2, "Windows (F4)", 15);

    int list_max = (lh - 28) / 16;
    for (int i = 0; i < win_live && i < list_max; i++) {
        int iy = ly + 14 + i * 16;
        int hit = HIT_LIST_BASE + i;
        int selected = (list_sel == i);
        if (is_pressed(hit) || selected) {
            fill_rect(LIST_X + 3, iy, LIST_W - 6, 14, selected ? 1 : 2);
            text(LIST_X + 8, iy + 3, wins[i].title, 15);
        } else {
            text(LIST_X + 8, iy + 3, wins[i].title, 0);
        }
        if (focus_win == i)
            text(LIST_X + LIST_W - 16, iy + 3, "*", 2);
        else if (wins[i].minimized)
            text(LIST_X + LIST_W - 16, iy + 3, "m", 8);
        else if (!wins[i].visible)
            text(LIST_X + LIST_W - 16, iy + 3, "-", 8);
    }
    text(LIST_X + 6, ly + lh - 12, "Tab/Enter/Esc", 8);
    clip_full();
}



static void cursor_set(int r, int c, u8 col) {
    int px = pointer_x - cursor_hot_x + c;
    int py = pointer_y - cursor_hot_y + r;
    if (compose_active &&
        (px < compose_x0 || py < compose_y0 ||
         px >= compose_x1 || py >= compose_y1))
        return;
    if ((unsigned)px < (unsigned)scr_w && (unsigned)py < (unsigned)scr_h) {
        if (vbe_bpp == 32 && fb32)
            fb32[py * scr_w + px] = pal32[col];
        else
            fb[py * scr_w + px] = col;
    }
}

static void cursor_draw_art(void) {
    int shape = cursor_shape;
    if (shape < 0 || shape > 4)
        shape = 0;
    cursor_hot_x = cursor_hot_x_table[shape];
    cursor_hot_y = cursor_hot_y_table[shape];
    if (shape == 0) {
        for (int r = 0; r < 18; r++)
            for (int c = 0; c < 12; c++) {
                char ch = cursor_art[r][c];
                if (ch != '.')
                    cursor_set(r, c, ch == 'X' ? 0 : 15);
            }
        return;
    }
    if (shape == 1) {
        for (int r = 3; r < 15; r++)
            cursor_set(r, 6, 15);
        for (int i = 0; i < 4; i++) {
            cursor_set(3 + i, 6 - i, 15);
            cursor_set(3 + i, 6 + i, 15);
            cursor_set(14 - i, 6 - i, 15);
            cursor_set(14 - i, 6 + i, 15);
        }
    } else if (shape == 2) {
        for (int c = 2; c < 10; c++)
            cursor_set(9, c, 15);
        for (int i = 0; i < 4; i++) {
            cursor_set(9 - i, 2 + i, 15);
            cursor_set(9 + i, 2 + i, 15);
            cursor_set(9 - i, 9 - i, 15);
            cursor_set(9 + i, 9 - i, 15);
        }
    } else {
        for (int i = 0; i < 10; i++) {
            cursor_set(3 + i, 2 + i, 15);
            if (shape == 4)
                cursor_set(12 - i, 2 + i, 15);
        }
    }
}



static const char *ctx_label(int i) {
    if (ctx_target >= 0) {
        static const char *items[7] = {
            "Scroll top", "Scroll bottom", "Clear", "Minimize", "Close",
            "Copy line", "Paste"
        };
        return (i >= 0 && i < 7) ? items[i] : "";
    }
    static const char *items[9] = {
        "Refresh", "Show Desktop",
        "New Text File", "Open in Terminal", "New Drawing",
        "Theme: Slate", "Theme: Midnight", "Theme: Light",
        "Display & System"
    };
    return (i >= 0 && i < 9) ? items[i] : "";
}

static int ctx_height(void) {
    return ctx_count * CTX_ITEM_H + (UI_HI ? 8 : 4);
}

static void open_context(int x, int y) {
    ctx_target = -1;
    for (int i = win_live - 1; i >= 0; i--) {
        int id = zorder[i];
        if (wins[id].visible &&
            inside(x, y, wins[id].x, wins[id].y, wins[id].w, wins[id].h)) {
            ctx_target = console_index_for_window(id);
            break;
        }
    }
    ctx_count = ctx_target >= 0 ? 7 : 9;
    ctx_x = x + 2;
    ctx_y = y + 2;
    if (ctx_x + CTX_W > scr_w) ctx_x = scr_w - CTX_W;
    if (ctx_y + ctx_height() > TASKBAR_Y - 2)
        ctx_y = TASKBAR_Y - 2 - ctx_height();
    if (ctx_x < 0) ctx_x = 0;
    if (ctx_y < 0) ctx_y = 0;
    ctx_open = 1;
    menu_open = 0;
    list_open = 0;
}

static void activate_context(int idx) {
    int target = ctx_target;
    ctx_open = 0;
    if (target >= 0 && target < console_count) {
        struct console *c = &consoles[target];
        int win_id = c->win_id;
        if (idx == 0) term_scroll_by(c, TERM_ROWS);
        else if (idx == 1) term_scroll_by(c, -TERM_ROWS);
        else if (idx == 2) {
            extern void kernel_kbd_inject(int cid, const char *s);
            extern int kernel_console_has_shell(int cid);
            if (kernel_console_has_shell(target))
                kernel_kbd_inject(target, "\x0c");
            else
                term_clear(c);
        } else if (idx == 3) minimize_window(win_id);
        else if (idx == 4) hide_window(win_id);
        else if (idx == 5) {
            const char *row = c->term[c->cur];
            if (row[0] == 'C' && row[1] == ':' && row[2] == '\\' &&
                row[3] == '>' && row[4] == ' ')
                row += 5;
            clipboard_len = 0;
            while (row[clipboard_len] && clipboard_len < 255) {
                clipboard[clipboard_len] = row[clipboard_len];
                clipboard_len++;
            }
            clipboard[clipboard_len] = 0;
        } else if (idx == 6) {
            extern void kernel_kbd_inject(int cid, const char *s);
            if (clipboard_len > 0) {
                clipboard[clipboard_len] = 0;
                kernel_kbd_inject(target, clipboard);
            }
        }
        return;
    }
    if (idx == 0) {
        gui_mark_dirty();
    } else if (idx == 1) {
        int any_open = 0;
        for (int id = 0; id < win_live; id++) {
            if (wins[id].visible && !wins[id].minimized) {
                minimize_window(id);
                any_open = 1;
            }
        }
        if (!any_open)
            focus_window(WIN_C0);
    } else if (idx == 2) {
        gui_shell_exec("edit NEW.TXT");
    } else if (idx == 3) {
        focus_window(WIN_C0);
    } else if (idx == 4) {
        gui_shell_exec("paint");
    } else if (idx == 5) {
        gui_desktop_theme(0);
    } else if (idx == 6) {
        gui_theme(1);
        gui_desktop_theme(1);
    } else if (idx == 7) {
        gui_theme(0);
        gui_desktop_theme(2);
    } else if (idx == 8) {
        focus_window(WIN_SYS);
    }
}

static void draw_context(void) {
    if (!ctx_open)
        return;
    int w = CTX_W;
    int h = ctx_height();
    int ih = CTX_ITEM_H;
    if (UI_HI) {
        int dm = (desktop_theme == 1);
        u8 bg = dm ? COL_DARK_CARD : COL_CARD_SURF;
        u8 bdr = dm ? COL_DARK_BDR : COL_BORDER;
        u8 sep = dm ? COL_DARK_BDR : COL_BORDER_IN;
        u8 fg = dm ? 15 : COL_TEXT_PRI;
        u8 hovbg = dm ? COL_TB_ACT : COL_ACCENT_SOFT;
        draw_shadow(ctx_x, ctx_y, w, h);
        draw_card(ctx_x, ctx_y, w, h, bg, bdr);
        for (int i = 0; i < ctx_count; i++) {
            int iy = ctx_y + 4 + i * ih;
            if (ctx_target < 0 && (i == 2 || i == 5 || i == 8))
                fill_rect(ctx_x + 10, iy - 1, w - 20, 1, sep);
            int hit = HIT_CTX_BASE + i;
            if (is_pressed(hit)) {
                fill_rect(ctx_x + 4, iy, w - 8, ih, COL_ACCENT);
                text(ctx_x + 14, iy + 5, ctx_label(i), 15);
            } else if (inside(pointer_x, pointer_y, ctx_x + 4, iy, w - 8, ih)) {
                fill_rect(ctx_x + 4, iy, w - 8, ih, hovbg);
                text(ctx_x + 14, iy + 5, ctx_label(i), fg);
            } else {
                text(ctx_x + 14, iy + 5, ctx_label(i), fg);
            }
        }
        return;
    }
    fill_rect(ctx_x + 3, ctx_y + 3, w, h, 8);
    fill_rect(ctx_x, ctx_y, w, h, 0);
    fill_rect(ctx_x + 1, ctx_y + 1, w - 2, h - 2, 7);
    for (int i = 0; i < ctx_count; i++) {
        int iy = ctx_y + 2 + i * 12;
        int hit = HIT_CTX_BASE + i;
        if (is_pressed(hit)) {
            fill_rect(ctx_x + 2, iy, w - 4, 12, 2);
            text(ctx_x + 8, iy + 2, ctx_label(i), 15);
        } else if (inside(pointer_x, pointer_y, ctx_x + 2, iy, w - 4, 12)) {
            fill_rect(ctx_x + 2, iy, w - 4, 12, 1);
            text(ctx_x + 8, iy + 2, ctx_label(i), 15);
        } else {
            text(ctx_x + 8, iy + 2, ctx_label(i), 0);
        }
    }
}

static u32 canvas_col32(u32 c) {
    return (c & 0x01000000u) ? (c & 0x00FFFFFFu) : pal32[c & 255u];
}
static u8 canvas_col8(u32 c) {
    if (c & 0x01000000u) {
        u32 r = (c >> 16) & 255u, g = (c >> 8) & 255u, b = c & 255u;
        return (u8)(16u + ((r * 5u + 127u) / 255u) * 36u +
                    ((g * 5u + 127u) / 255u) * 6u + ((b * 5u + 127u) / 255u));
    }
    return (u8)c;
}
static u32 canvas_buf_pages(void) {
    u32 bytes = (u32)(CANVAS_MAX_W * CANVAS_MAX_H) * (vbe_bpp == 32 ? 4u : 1u);
    return (bytes + 4095u) / 4096u;
}
static void canvas_pixel(int x, int y, u32 color);

/* Canvas coordinates are half-open and always clipped before being queued. */
static void canvas_damage_rect(struct canvas_state *cs,
                               int x, int y, int w, int h) {
    if (!cs || w <= 0 || h <= 0)
        return;
    long long x1 = (long long)x + w;
    long long y1 = (long long)y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > cs->w) x1 = cs->w;
    if (y1 > cs->h) y1 = cs->h;
    if (x >= x1 || y >= y1 || x >= cs->w || y >= cs->h)
        return;
    damage_add(&cs->unpublished,
               (struct rect){x, y, (int)x1, (int)y1}, cs->w, cs->h);
}

static struct rect canvas_visible_bounds(struct canvas_state *cs) {
    if (!cs || cs->win_id < 0 || cs->win_id >= win_live || !wins[cs->win_id].visible)
        return (struct rect){0};
    struct window *w = &wins[cs->win_id];
    int cw = min_i(cs->w, w->w - 4);
    int ch = min_i(cs->h, w->h - TITLE_H - 2);
    if (cw <= 0 || ch <= 0)
        return (struct rect){0};
    return (struct rect){w->x + 2, w->y + TITLE_H,
                         w->x + 2 + cw, w->y + TITLE_H + ch};
}

static void canvas_mark_screen(struct canvas_state *cs, struct rect r) {
    if (!cs)
        return;
    r = rect_clip(r, cs->w, cs->h);
    if (r.x0 >= r.x1 || r.y0 >= r.y1)
        return;
    struct rect vis = canvas_visible_bounds(cs);
    if (vis.x0 >= vis.x1 || vis.y0 >= vis.y1)
        return;
    int x0 = vis.x0 + r.x0;
    int y0 = vis.y0 + r.y0;
    int x1 = vis.x0 + r.x1;
    int y1 = vis.y0 + r.y1;
    if (x0 < vis.x0) x0 = vis.x0;
    if (y0 < vis.y0) y0 = vis.y0;
    if (x1 > vis.x1) x1 = vis.x1;
    if (y1 > vis.y1) y1 = vis.y1;
    if (x0 < x1 && y0 < y1)
        mark_bounds((struct rect){x0, y0, x1, y1});
}

static void canvas_publish_now(struct canvas_state *cs) {
    if (!cs)
        return;
    struct damage d = cs->unpublished;
    cs->unpublished.count = 0;
    for (int i = 0; i < d.count; i++)
        canvas_mark_screen(cs, d.rects[i]);
}

static void canvas_circle(int cx, int cy, int r, u32 color, int fill) {
    if (!canvas_target || r < 0)
        return;
    if (r > canvas_w + canvas_h)
        r = canvas_w + canvas_h;
    canvas_damage_rect(canvas_active, cx - r, cy - r, r * 2 + 1, r * 2 + 1);
    int x = r;
    for (int yy = 0; yy <= r; yy++) {
        while (x > 0 && x * x + yy * yy > r * r)
            x--;
        int ys[2] = { cy + yy, cy - yy };
        int nys = yy ? 2 : 1;
        for (int k = 0; k < nys; k++) {
            int py = ys[k];
            if ((unsigned)py >= (unsigned)canvas_h)
                continue;
            if (fill) {
                int x0 = cx - x, x1 = cx + x;
                if (x0 < 0) x0 = 0;
                if (x1 >= canvas_w) x1 = canvas_w - 1;
                for (int px = x0; px <= x1; px++)
                    canvas_pixel(px, py, color);
            } else {
                canvas_pixel(cx - x, py, color);
                canvas_pixel(cx + x, py, color);
                canvas_pixel(cx - yy, cy + x, color);
                canvas_pixel(cx + yy, cy + x, color);
                canvas_pixel(cx - yy, cy - x, color);
                canvas_pixel(cx + yy, cy - x, color);
            }
        }
    }
}

static void canvas_pixel(int x, int y, u32 color) {
    if (!canvas_target || (unsigned)x >= (unsigned)canvas_w ||
        (unsigned)y >= (unsigned)canvas_h)
        return;
    if (vbe_bpp == 32)
        ((u32 *)canvas_target)[y * CANVAS_MAX_W + x] = canvas_col32(color);
    else
        canvas_target[y * CANVAS_MAX_W + x] = canvas_col8(color);
}

static void canvas_push_event(u32 type, int x, int y, u32 buttons, u32 key) {
    u8 next = (u8)((canvas_qhead + 1) & 31);
    if (next == canvas_qtail)
        canvas_qtail = (u8)((canvas_qtail + 1) & 31);
    struct gui_canvas_event *e = &canvas_queue[canvas_qhead];
    e->type = type;
    e->x = x;
    e->y = y;
    e->buttons = buttons;
    e->key = key;
    e->closed = 0;
    e->width = (u32)canvas_w;
    e->height = (u32)canvas_h;
    canvas_qhead = next;
}

int gui_canvas_w(void) {
    canvas_current_slot();
    return canvas_w;
}

int gui_canvas_h(void) {
    canvas_current_slot();
    return canvas_h;
}

static void canvas_rect(int x, int y, int w, int h, u32 color) {
    if (!canvas_target || w <= 0 || h <= 0)
        return;
    long long x1 = (long long)x + w;
    long long y1 = (long long)y + h;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    if (x1 > canvas_w) x1 = canvas_w;
    if (y1 > canvas_h) y1 = canvas_h;
    if (x0 >= x1 || y0 >= y1)
        return;
    for (int yy = y0; yy < y1; yy++)
        for (int xx = x0; xx < x1; xx++)
            canvas_pixel(xx, yy, color);
    canvas_damage_rect(canvas_active, x0, y0, (int)(x1 - x0), (int)(y1 - y0));
}

static int canvas_line_clip(int *x0, int *y0, int *x1, int *y1) {
    enum { L = 1, R = 2, T = 4, B = 8 };
    int maxx = canvas_w - 1;
    int maxy = canvas_h - 1;
    if (maxx < 0 || maxy < 0)
        return 0;
    #define OUTCODE(px, py) \
        (((px) < 0) ? L : (((px) > maxx) ? R : 0)) | \
        (((py) < 0) ? T : (((py) > maxy) ? B : 0))
    int c0 = OUTCODE(*x0, *y0);
    int c1 = OUTCODE(*x1, *y1);
    for (int guard = 0; guard < 16; guard++) {
        if (!(c0 | c1))
            return 1;
        if (c0 & c1)
            return 0;
        int c = c0 ? c0 : c1;
        int nx, ny;
        if (c & T) {
            ny = 0;
            nx = *x0 + ((*x1 - *x0) * (0 - *y0)) / (*y1 - *y0);
        } else if (c & B) {
            ny = maxy;
            nx = *x0 + ((*x1 - *x0) * (maxy - *y0)) / (*y1 - *y0);
        } else if (c & R) {
            nx = maxx;
            ny = *y0 + ((*y1 - *y0) * (maxx - *x0)) / (*x1 - *x0);
        } else {
            nx = 0;
            ny = *y0 + ((*y1 - *y0) * (0 - *x0)) / (*x1 - *x0);
        }
        if (nx < 0) nx = 0;
        if (nx > maxx) nx = maxx;
        if (ny < 0) ny = 0;
        if (ny > maxy) ny = maxy;
        if (c == c0) {
            *x0 = (int)nx;
            *y0 = (int)ny;
            c0 = OUTCODE(*x0, *y0);
        } else {
            *x1 = (int)nx;
            *y1 = (int)ny;
            c1 = OUTCODE(*x1, *y1);
        }
    }
    return 0;
    #undef OUTCODE
}

static void canvas_line(int x0, int y0, int x1, int y1, u32 color) {
    if (!canvas_target)
        return;
    if (!canvas_line_clip(&x0, &y0, &x1, &y1))
        return;
    int lx0 = x0, ly0 = y0;
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        canvas_pixel(x0, y0, color);
        if (x0 == x1 && y0 == y1)
            break;
        int e2 = err * 2;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
    canvas_damage_rect(canvas_active, min_i(lx0, x1), min_i(ly0, y1),
                       (lx0 > x1 ? lx0 - x1 : x1 - lx0) + 1,
                       (ly0 > y1 ? ly0 - y1 : y1 - ly0) + 1);
}

void gui_canvas_open(const char *title) {
    extern void *kernel_alloc_pages_zero(u32 pages);
    extern u32 kernel_current_pid(void);
    u32 pid = kernel_current_pid();
    int slot = canvas_slot_for_owner(pid);
    if (slot < 0)
        slot = canvas_alloc_slot();
    if (slot < 0)
        return;
    canvas_active = &canvases[slot];
    if (!canvas_buf) {
        extern u32 kernel_free_frames(void);
        extern void kernel_free_pages_ptr(void *p, u32 pages);
        u32 pages = canvas_buf_pages();
        if (kernel_free_frames() < pages * 2 + 32)
            return;
        canvas_buf = (u8 *)kernel_alloc_pages_zero(pages);
        canvas_back = (u8 *)kernel_alloc_pages_zero(pages);
        if (!canvas_buf || !canvas_back) {
            if (canvas_buf)
                kernel_free_pages_ptr(canvas_buf, pages);
            if (canvas_back)
                kernel_free_pages_ptr(canvas_back, pages);
            canvas_buf = canvas_back = 0;
            canvas_target = 0;
            return;
        }
        canvas_target = canvas_buf;
        canvas_qhead = canvas_qtail = 0;
    }
    int id = canvas_active->win_id;
    wins[id].x = UI_HI ? 180 + slot * 28 : ((scr_w >= 640) ? 120 + slot * 24 : 50 + slot * 8);
    wins[id].y = UI_HI ? 72 + slot * 26 : ((scr_w >= 640) ? 34 + slot * 22 : 30 + slot * 6);
    wins[id].w = canvas_w + 4;
    wins[id].h = canvas_h + TITLE_H + 2;
    int i = 0;
    if (title) {
        while (i < 31 && title[i]) {
            canvas_title[i] = title[i];
            i++;
        }
    }
    canvas_title[i] = 0;
    wins[id].title = canvas_title;
    canvas_active->owner_pid = pid;
    canvas_open = 1;
    canvas_batch = 0;
    canvas_key_capture = 0;
    canvas_target = canvas_buf;
    canvas_qhead = canvas_qtail = 0;
    canvas_active->unpublished.count = 0;
    focus_window(id);
    mark_window(id);
    mark_taskbar();
    if (list_open)
        mark_rect(LIST_X, list_y(), LIST_W + SHADOW_PX, list_height() + SHADOW_PX);
}

void gui_canvas_release_owner(u32 pid) {
    extern void kernel_free_pages_ptr(void *p, u32 pages);
    u32 pages = canvas_buf_pages();
    for (int i = 0; i < canvas_live; i++) {
        if (!canvases[i].open || canvases[i].owner_pid != pid)
            continue;
        canvas_active = &canvases[i];
        canvas_open = 0;
        canvas_key_capture = 0;
        hide_window(canvas_active->win_id);
        if (canvas_buf)
            kernel_free_pages_ptr(canvas_buf, pages);
        if (canvas_back)
            kernel_free_pages_ptr(canvas_back, pages);
        canvas_buf = canvas_back = canvas_target = 0;
        canvas_qhead = canvas_qtail = 0;
        canvases[i].unpublished.count = 0;
        canvases[i].owner_pid = 0;
    }
    canvas_active = &canvases[0];
}

void gui_canvas_close(void) {
    extern u32 kernel_current_pid(void);
    extern void kernel_free_pages_ptr(void *p, u32 pages);
    int slot = canvas_slot_for_owner(kernel_current_pid());
    if (slot < 0)
        return;
    canvas_active = &canvases[slot];
    canvas_open = 0;
    canvas_key_capture = 0;
    canvas_push_event(GUI_EV_CLOSE, 0, 0, 0, 0);
    canvas_queue[(u8)((canvas_qhead + 31) & 31)].closed = 1;
    hide_window(canvas_active->win_id);
    u32 pages = canvas_buf_pages();
    if (canvas_buf)
        kernel_free_pages_ptr(canvas_buf, pages);
    if (canvas_back)
        kernel_free_pages_ptr(canvas_back, pages);
    canvas_buf = canvas_back = canvas_target = 0;
    canvas_qhead = canvas_qtail = 0;
    canvas_active->unpublished.count = 0;
    canvas_active->owner_pid = 0;
}

void gui_canvas_batch(int on) {
    if (canvas_current_slot() < 0)
        return;
    struct canvas_state *cs = canvas_active;
    if (on && canvas_buf && canvas_back) {
        if (vbe_bpp == 32) {
            for (int y = 0; y < canvas_h; y++)
                for (int x = 0; x < canvas_w; x++)
                    ((u32 *)canvas_back)[y * CANVAS_MAX_W + x] = ((u32 *)canvas_buf)[y * CANVAS_MAX_W + x];
        } else {
            for (int y = 0; y < canvas_h; y++)
                for (int x = 0; x < canvas_w; x++)
                    canvas_back[y * CANVAS_MAX_W + x] = canvas_buf[y * CANVAS_MAX_W + x];
        }
        cs->unpublished.count = 0;
    }
    canvas_batch = on;
    canvas_target = (on && canvas_back) ? canvas_back : canvas_buf;
    if (!on)
        cs->unpublished.count = 0;
}

void gui_canvas_present(void) {
    perf_canvas_presents++;
    if (canvas_current_slot() < 0)
        return;
    struct canvas_state *cs = canvas_active;
    if (cs->unpublished.count == 0) {
        canvas_target = canvas_batch ? canvas_back : canvas_buf;
        return;
    }

    struct damage pending = cs->unpublished;
    cs->unpublished.count = 0;
    struct damage screen;
    screen.count = 0;

    if (canvas_batch && canvas_buf && canvas_back) {
        /* Only actual changed spans leave the back buffer. This keeps a
         * clear-and-redraw game frame from republishing identical rows. */
        for (int i = 0; i < pending.count; i++) {
            struct rect r = rect_clip(pending.rects[i], canvas_w, canvas_h);
            for (int y = r.y0; y < r.y1; y++) {
                int span = r.x1 - r.x0;
                int same = 1;
                if (vbe_bpp == 32) {
                    u32 *src = (u32 *)canvas_back + y * CANVAS_MAX_W + r.x0;
                    u32 *dst = (u32 *)canvas_buf + y * CANVAS_MAX_W + r.x0;
                    for (int x = 0; x < span; x++)
                        if (src[x] != dst[x]) { same = 0; break; }
                    if (same) continue;
                    for (int x = 0; x < span; x++) dst[x] = src[x];
                } else {
                    u8 *src = canvas_back + y * CANVAS_MAX_W + r.x0;
                    u8 *dst = canvas_buf + y * CANVAS_MAX_W + r.x0;
                    for (int x = 0; x < span; x++)
                        if (src[x] != dst[x]) { same = 0; break; }
                    if (same) continue;
                    for (int x = 0; x < span; x++) dst[x] = src[x];
                }
                damage_add(&screen, (struct rect){r.x0, y, r.x1, y + 1},
                           canvas_w, canvas_h);
            }
        }
    } else {
        screen = pending;
    }

    for (int i = 0; i < screen.count; i++)
        canvas_mark_screen(cs, screen.rects[i]);
    canvas_target = canvas_batch ? canvas_back : canvas_buf;
}

int gui_canvas_cmd(const struct gui_canvas_cmd *cmd) {
    if (canvas_current_slot() < 0)
        return -1;
    if (!cmd || !canvas_buf)
        return -1;
    struct canvas_state *cs = canvas_active;
    if (cmd->op == 0) {
        if (vbe_bpp == 32) {
            u32 c32 = canvas_col32(cmd->color);
            for (int yy = 0; yy < canvas_h; yy++)
                for (int xx = 0; xx < canvas_w; xx++)
                    ((u32 *)canvas_target)[yy * CANVAS_MAX_W + xx] = c32;
        } else {
            u8 c8 = canvas_col8(cmd->color);
            for (int yy = 0; yy < canvas_h; yy++)
                for (int xx = 0; xx < canvas_w; xx++)
                    canvas_target[yy * CANVAS_MAX_W + xx] = c8;
        }
        canvas_damage_rect(cs, 0, 0, canvas_w, canvas_h);
    } else if (cmd->op == 1) {
        int px = (int)cmd->x, py = (int)cmd->y;
        canvas_pixel(px, py, cmd->color);
        if ((unsigned)px < (unsigned)canvas_w &&
            (unsigned)py < (unsigned)canvas_h)
            canvas_damage_rect(cs, px, py, 1, 1);
    } else if (cmd->op == 2) {
        canvas_rect((int)cmd->x, (int)cmd->y, (int)cmd->w, (int)cmd->h,
                    cmd->color);
    } else if (cmd->op == 3) {
        canvas_line((int)cmd->x, (int)cmd->y, (int)cmd->w, (int)cmd->h,
                    cmd->color);
    } else if (cmd->op == 4) {
        if (!cmd->text || cmd->len > 256)
            return -1;
        int px = (int)cmd->x;
        int py = (int)cmd->y;
        for (u32 i = 0; i < cmd->len; i++) {
            const u8 *glyph = FONT + (u8)cmd->text[i] * 8;
            for (int r = 0; r < 8; r++)
                for (int c = 0; c < 8; c++)
                    if (glyph[r] & (0x80u >> c))
                        canvas_pixel(px + c, py + r, cmd->color);
            px += 8;
        }
        canvas_damage_rect(cs, (int)cmd->x, (int)cmd->y,
                           (int)cmd->len * 8, 8);
    } else if (cmd->op == 5) {
        canvas_rect((int)cmd->x, (int)cmd->y, (int)cmd->w, 1, cmd->color);
        canvas_rect((int)cmd->x, (int)cmd->y + (int)cmd->h - 1, (int)cmd->w, 1, cmd->color);
        canvas_rect((int)cmd->x, (int)cmd->y, 1, (int)cmd->h, cmd->color);
        canvas_rect((int)cmd->x + (int)cmd->w - 1, (int)cmd->y, 1, (int)cmd->h, cmd->color);
    } else if (cmd->op == 6) {
        canvas_circle((int)cmd->x, (int)cmd->y, (int)cmd->w,
                      cmd->color, (int)cmd->h);
    } else if (cmd->op == 9) {
        if (!cmd->text || (cmd->len % 20) != 0)
            return -1;
        const u8 *p = (const u8 *)cmd->text;
        for (u32 i = 0; i < cmd->len; i += 20) {
            int cx = (int)(p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24));
            int cy = (int)(p[4] | (p[5] << 8) | (p[6] << 16) | (p[7] << 24));
            int rr = (int)(p[8] | (p[9] << 8) | (p[10] << 16) | (p[11] << 24));
            u32 col = (u32)p[12] | ((u32)p[13] << 8) | ((u32)p[14] << 16) | ((u32)p[15] << 24);
            int fill = (int)(p[16] | (p[17] << 8) | (p[18] << 16) | (p[19] << 24));
            canvas_circle(cx, cy, rr, col, fill);
            p += 20;
        }
    } else if (cmd->op == 7) {
        if (cmd->w > CANVAS_MAX_W || cmd->h > CANVAS_MAX_H)
            return -1;
        if (!cmd->text ||
            (cmd->h && cmd->w > 0xFFFFFFFFu / cmd->h) ||
            cmd->len < cmd->w * cmd->h)
            return -1;
        int bx = (int)cmd->x, by = (int)cmd->y;
        int sx0 = bx < 0 ? -bx : 0;
        int sy0 = by < 0 ? -by : 0;
        int sx1 = (int)cmd->w;
        int sy1 = (int)cmd->h;
        if (sx1 > canvas_w - bx) sx1 = canvas_w - bx;
        if (sy1 > canvas_h - by) sy1 = canvas_h - by;
        if (sx1 < 0) sx1 = 0;
        if (sy1 < 0) sy1 = 0;
        for (int yy = sy0; yy < sy1; yy++) {
            int run = -1;
            for (int xx = sx0; xx < sx1; xx++) {
                u8 c = (u8)cmd->text[(u32)yy * cmd->w + (u32)xx];
                if (c) {
                    canvas_pixel(bx + xx, by + yy, c);
                    if (run < 0)
                        run = xx;
                } else if (run >= 0) {
                    canvas_damage_rect(cs, bx + run, by + yy, xx - run, 1);
                    run = -1;
                }
            }
            if (run >= 0)
                canvas_damage_rect(cs, bx + run, by + yy, sx1 - run, 1);
        }
    } else if (cmd->op == 10) {
        if (cmd->w > CANVAS_MAX_W || cmd->h > CANVAS_MAX_H || !cmd->text ||
            (cmd->h && cmd->w > 0x3FFFFFFFu / cmd->h) ||
            cmd->len < cmd->w * cmd->h * 4u)
            return -1;
        int bx = (int)cmd->x, by = (int)cmd->y;
        int sx0 = bx < 0 ? -bx : 0, sy0 = by < 0 ? -by : 0;
        int sx1 = (int)cmd->w, sy1 = (int)cmd->h;
        if (sx1 > canvas_w - bx) sx1 = canvas_w - bx;
        if (sy1 > canvas_h - by) sy1 = canvas_h - by;
        if (sx0 < sx1 && sy0 < sy1) {
            const u32 *pix = (const u32 *)cmd->text;
            for (int yy = sy0; yy < sy1; yy++)
                for (int xx = sx0; xx < sx1; xx++)
                    canvas_pixel(bx + xx, by + yy, 0x01000000u | pix[(u32)yy * cmd->w + (u32)xx]);
            canvas_damage_rect(cs, bx + sx0, by + sy0, sx1 - sx0, sy1 - sy0);
        }
    } else {
        return -1;
    }
    if (!canvas_batch)
        canvas_publish_now(cs);
    return 0;
}

int gui_canvas_event(struct gui_canvas_event *out) {
    if (canvas_current_slot() < 0)
        return 0;
    if (!out || canvas_qhead == canvas_qtail)
        return 0;
    *out = canvas_queue[canvas_qtail];
    canvas_qtail = (u8)((canvas_qtail + 1) & 31);
    return 1;
}



void gui_alloc_fb(void) {
    extern void *kernel_alloc_pages_zero(u32 pages);
    if (!consoles) {
        u32 n = (u32)(NCONS * sizeof(struct console));
        consoles = (struct console *)kernel_alloc_pages_zero((n + 4095u) / 4096u);
        if (consoles)
            console_cap = NCONS;
    }
    if (vbe_bpp == 32) {
        if (!fb32) {
            u32 pages = ((u32)scr_w * (u32)scr_h * 4u + 4095u) / 4096u;
            fb32 = (u32 *)kernel_alloc_pages_zero(pages);
        }
    } else if (!fb) {
        u32 pages = ((u32)(scr_w * scr_h) + 4095u) / 4096u;
        fb = (u8 *)kernel_alloc_pages_zero(pages);
    }
    if (!term_attrs) {
        u32 n = (u32)(NCONS * TERM_ROWS * TERM_COLS);
        term_attrs = (u8 *)kernel_alloc_pages_zero((n + 4095u) / 4096u);
        if (term_attrs) {
            for (u32 i = 0; i < n; i++)
                term_attrs[i] = term_default_attr;
            for (int i = 0; i < NCONS; i++)
                consoles[i].attrs = term_attrs + i * TERM_ROWS * TERM_COLS;
        }
    }
}

static int rect_nonempty(struct rect r) {
    return r.x0 < r.x1 && r.y0 < r.y1;
}

static int window_zpos(int id) {
    for (int i = 0; i < win_live; i++)
        if (zorder[i] == id)
            return i;
    return -1;
}

static void mark_icon_area(int i) {
    if (i >= 0 && i < 6) {
        if (UI_HI)
            mark_rect(18, 20 + i * 86, 84, 76);
        else
            mark_rect(6, 32 + i * 34, 92, 30);
    }
}

static int is_taskbar_hit(int hit) {
    return hit == HIT_START || hit == HIT_TB_SYS || hit == HIT_TB_WIN ||
           (hit >= HIT_TB_WINDOW_BASE && hit < HIT_TB_WINDOW_BASE + win_live);
}

static void mark_hover_hit(int hit) {
    int id = -1;
    if (hit >= HIT_MIN_BASE && hit < HIT_MIN_BASE + win_live)
        id = hit - HIT_MIN_BASE;
    else if (hit >= HIT_MAX_BASE && hit < HIT_MAX_BASE + win_live)
        id = hit - HIT_MAX_BASE;
    else if (hit >= HIT_CLOSE_BASE && hit < HIT_CLOSE_BASE + win_live)
        id = hit - HIT_CLOSE_BASE;
    if (id >= 0 && id < win_live && wins[id].visible) {
        if (UI_HI)
            mark_rect(wins[id].x + wins[id].w - 1 - CAP_BTN_W * 3,
                      wins[id].y + 1, CAP_BTN_W * 3, CAP_BTN_H);
        else
            mark_rect(wins[id].x + wins[id].w - 42, wins[id].y + 2, 40, 12);
    } else if (hit == HIT_OK && WIN_ABOUT < win_live && wins[WIN_ABOUT].visible) {
        if (UI_HI)
            mark_rect(wins[WIN_ABOUT].x + (wins[WIN_ABOUT].w - 96) / 2,
                      wins[WIN_ABOUT].y + wins[WIN_ABOUT].h - 42, 96, 28);
        else
            mark_rect(wins[WIN_ABOUT].x + 84, wins[WIN_ABOUT].y + 85, 40, 14);
    } else if (hit >= HIT_FILES_BTN_BASE && hit < HIT_FILES_BTN_BASE + 4 &&
               WIN_FILES < win_live && wins[WIN_FILES].visible) {
        mark_window(WIN_FILES);
    } else if (hit == HIT_SYS_KILL && WIN_SYS < win_live && wins[WIN_SYS].visible) {
        mark_window(WIN_SYS);
    }
}

static void mark_pressed_button(int hit, int buttons) {
    if (!(buttons & 1))
        return;
    mark_hover_hit(hit);
}

static int resize_cursor_shape(int d) {
    if (d == 1 || d == 2) return 1;
    if (d == 3 || d == 4) return 2;
    if (d == 5 || d == 6) return 3;
    if (d == 7 || d == 8) return 4;
    return 0;
}

static int cursor_shape_at(int x, int y) {
    if (resize_win >= 0)
        return resize_cursor_shape(resize_dir);
    if (drag_win >= 0)
        return 0;
    int hit = hit_test(x, y);
    if (hit >= HIT_RESIZE_BASE && hit < HIT_RESIZE_BASE + win_live * 9)
        return resize_cursor_shape((hit - HIT_RESIZE_BASE) % 9);
    return 0;
}

static void mark_snap_edges(int mode) {
    if (!mode)
        return;
    int x = 0, y = UI_TOP_Y, w = scr_w, h = TASKBAR_Y - UI_TOP_Y;
    if (mode == 1) {
        w = scr_w / 2;
    } else if (mode == 2) {
        x = scr_w / 2;
        w = scr_w - scr_w / 2;
    }
    if (w <= 0 || h <= 0)
        return;
    mark_rect(x, y, w, 2);
    mark_rect(x, y + h - 2, w, 2);
    mark_rect(x, y, 2, h);
    mark_rect(x + w - 2, y, 2, h);
}

static void mark_menu_area(void) {
    mark_rect(MENU_X, MENU_Y, MENU_W + SHADOW_PX, MENU_H + SHADOW_PX);
}

static void mark_list_area(int y, int h) {
    if (h > 0)
        mark_rect(LIST_X, y, LIST_W + SHADOW_PX, h + SHADOW_PX);
}

static void mark_context_area(int x, int y, int count) {
    if (count > 0)
        mark_rect(x, y, CTX_W + SHADOW_PX,
                  count * CTX_ITEM_H + (UI_HI ? 8 : 4) + SHADOW_PX);
}

static void observe_memory(void) {
    extern u32 kernel_free_frames(void);
    extern u32 kernel_total_frames(void);
    int bw = UI_HI ? 44 : 40;
    u32 ft = kernel_total_frames();
    u32 ff = kernel_free_frames();
    int bar = ft ? (int)(((ft - ff) * (u32)(bw - 2)) / ft) : 0;
    if (bar != memory_bar) {
        memory_bar = bar;
        if (UI_HI)
            mark_rect(scr_w - 126, TASKBAR_Y + 16, 44, 6);
        else
            mark_rect(scr_w - bw - 4, 4, bw, 7);
    }
}

static void observe_clock(void) {
    update_clock(0);
    int same = prev_clock_ok;
    for (int i = 0; i < 6; i++)
        if (clock_hm[i] != prev_clock[i]) {
            same = 0;
            break;
        }
    if (!same) {
        mark_clock_rect();
        for (int i = 0; i < 6; i++)
            prev_clock[i] = clock_hm[i];
        prev_clock_ok = 1;
    }
}

static void observe_caret(void) {
    int valid = 0;
    int cx = 0, cy = 0;
    int rh = UI_ROW_H;
    struct console *c = console_for_window(focus_win);
    if (c && c->win_id >= 0 && c->win_id < win_live && wins[c->win_id].visible &&
        c->scroll == 0) {
        int first = first_console_row(c);
        int row = c->cur - first;
        if (row >= 0 && row < c->rows && c->col >= 0 && c->col < c->cols) {
            cx = c->x + TERM_PAD_X + c->col * 8;
            cy = c->y + TEXT_DY + row * rh;
            valid = 1;
        }
    }
    int on = valid && ((ticks / 50) & 1);
    if (prev_caret_valid && prev_caret_on &&
        (!valid || !on || cx != prev_caret_x || cy != prev_caret_y))
        mark_rect(prev_caret_x, prev_caret_y, 8, rh);
    if (on && (!prev_caret_valid || !prev_caret_on ||
               cx != prev_caret_x || cy != prev_caret_y))
        mark_rect(cx, cy, 8, rh);
    caret_on = on;
    prev_caret_valid = valid;
    prev_caret_on = (u8)on;
    prev_caret_x = cx;
    prev_caret_y = cy;
}

/* Compare every observable piece of desktop state with the last composition.
 * Only differences enqueue damage; idle calls therefore do no drawing. */
static void gui_observe(void) {
    observe_memory();
    observe_clock();

    int shape = cursor_shape_at(pointer_x, pointer_y);
    if (shape < 0 || shape > 4)
        shape = 0;
    cursor_shape = shape;
    cursor_hot_x = cursor_hot_x_table[shape];
    cursor_hot_y = cursor_hot_y_table[shape];

    if (!observer_ready) {
        for (int i = 0; i < win_live; i++) {
            wins[i].previous_bounds = window_bounds(i);
            wins[i].previous_visible = wins[i].visible;
            wins[i].previous_minimized = wins[i].minimized;
            wins[i].previous_maximized = wins[i].maximized;
            wins[i].previous_z = window_zpos(i);
        }
        prev_pointer_x = pointer_x;
        prev_pointer_y = pointer_y;
        prev_cursor_x = pointer_x - cursor_hot_x;
        prev_cursor_y = pointer_y - cursor_hot_y;
        prev_cursor_shape = shape;
        prev_cursor_valid = 1;
        prev_buttons = last_buttons;
        prev_pressed_hit = pressed_hit;
        prev_hover_hit = hit_test(pointer_x, pointer_y);
        prev_focus_win = focus_win;
        prev_icon_sel = icon_sel;
        prev_menu_open = menu_open;
        prev_list_open = list_open;
        prev_list_sel = list_sel;
        prev_list_y = list_y();
        prev_list_h = list_height();
        prev_win_live = win_live;
        prev_ctx_open = ctx_open;
        prev_ctx_x = ctx_x;
        prev_ctx_y = ctx_y;
        prev_ctx_count = ctx_count;
        prev_snap_mode = snap_mode;
        prev_desktop_theme = desktop_theme;
        prev_sys_tab = sys_tab;
        prev_sys_sel = sys_task_sel;
        prev_files_sel = files_sel;
        prev_files_scroll = files_scroll;
        prev_panel_tick = ticks / 100;
        prev_caret_valid = 0;
        prev_caret_on = 0;
        caret_on = 0;
        observer_ready = 1;
        mark_rect(0, 0, scr_w, scr_h);
        return;
    }

    int pointer_moved = pointer_x != prev_pointer_x ||
                        pointer_y != prev_pointer_y;
    int pressed_changed = last_buttons != prev_buttons ||
                          pressed_hit != prev_pressed_hit;
    int input_changed = pointer_moved || pressed_changed;

    int cursor_x = pointer_x - cursor_hot_x;
    int cursor_y = pointer_y - cursor_hot_y;
    if (prev_cursor_valid &&
        (pointer_moved || shape != prev_cursor_shape))
        mark_rect(prev_cursor_x, prev_cursor_y, 12, 18);
    if (pointer_moved || shape != prev_cursor_shape || !prev_cursor_valid)
        mark_rect(cursor_x, cursor_y, 12, 18);

    int list_changed = 0;
    for (int i = 0; i < win_live; i++) {
        struct window *w = &wins[i];
        struct rect now = window_bounds(i);
        int z = window_zpos(i);
        int vis_changed = w->visible != w->previous_visible;
        int min_changed = w->minimized != w->previous_minimized;
        int changed = vis_changed || min_changed ||
                      (w->maximized != w->previous_maximized) ||
                      !rect_equal(now, w->previous_bounds);
        if (changed) {
            if (w->previous_visible && rect_nonempty(w->previous_bounds))
                mark_bounds(w->previous_bounds);
            if (w->visible && rect_nonempty(now))
                mark_bounds(now);
        }
        if (vis_changed || min_changed)
            list_changed = 1;
        if (z >= 0 && z != w->previous_z && w->visible)
            mark_window(i);
        w->previous_bounds = now;
        w->previous_visible = w->visible;
        w->previous_minimized = w->minimized;
        w->previous_maximized = w->maximized;
        w->previous_z = z;
    }

    int focus_changed = focus_win != prev_focus_win;
    if (focus_changed) {
        if (prev_focus_win >= 0 && prev_focus_win < win_live) {
            struct window *ow = &wins[prev_focus_win];
            if (ow->visible)
                mark_window(prev_focus_win);
            else if (rect_nonempty(ow->previous_bounds))
                mark_bounds(ow->previous_bounds);
        }
        if (focus_win >= 0 && focus_win < win_live && wins[focus_win].visible)
            mark_window(focus_win);
    }
    if (list_changed || focus_changed || prev_menu_open != menu_open ||
        prev_list_open != list_open ||
        (UI_HI && pointer_moved &&
         (prev_pointer_y >= TASKBAR_Y || pointer_y >= TASKBAR_Y)) ||
        (pressed_changed &&
         (prev_pointer_y >= TASKBAR_Y || pointer_y >= TASKBAR_Y ||
          is_taskbar_hit(prev_pressed_hit) || is_taskbar_hit(pressed_hit))))
        mark_taskbar();
    if (UI_HI) {
        int h1 = hit_test(pointer_x, pointer_y);
        if (prev_hover_hit != h1) {
            mark_hover_hit(prev_hover_hit);
            mark_hover_hit(h1);
            prev_hover_hit = h1;
        }
    }

    if (prev_menu_open != menu_open) {
        if (prev_menu_open)
            mark_menu_area();
        if (menu_open)
            mark_menu_area();
    } else if (menu_open && input_changed) {
        mark_menu_area();
    }

    int ly = list_y(), lh = list_height();
    if (prev_list_open != list_open) {
        if (prev_list_open)
            mark_list_area(prev_list_y, prev_list_h);
        if (list_open)
            mark_list_area(ly, lh);
    } else if (list_open) {
        if (prev_win_live != win_live)
            mark_list_area(prev_list_y, prev_list_h);
        if (prev_win_live != win_live || list_changed || focus_changed ||
            list_sel != prev_list_sel || input_changed)
            mark_list_area(ly, lh);
    }

    if (prev_ctx_open != ctx_open) {
        if (prev_ctx_open)
            mark_context_area(prev_ctx_x, prev_ctx_y, prev_ctx_count);
        if (ctx_open)
            mark_context_area(ctx_x, ctx_y, ctx_count);
    } else if (ctx_open) {
        int moved = ctx_x != prev_ctx_x || ctx_y != prev_ctx_y ||
                    ctx_count != prev_ctx_count;
        if (moved)
            mark_context_area(prev_ctx_x, prev_ctx_y, prev_ctx_count);
        if (moved || input_changed)
            mark_context_area(ctx_x, ctx_y, ctx_count);
    }

    if (pressed_changed) {
        mark_pressed_button(prev_pressed_hit, prev_buttons);
        mark_pressed_button(pressed_hit, last_buttons);
    }

    if (icon_sel != prev_icon_sel) {
        mark_icon_area(prev_icon_sel);
        mark_icon_area(icon_sel);
    }

    if (snap_mode != prev_snap_mode) {
        mark_snap_edges(prev_snap_mode);
        mark_snap_edges(snap_mode);
    }

    if (desktop_theme != prev_desktop_theme)
        mark_rect(0, 0, scr_w, TASKBAR_Y);

    if (WIN_SYS < win_live && wins[WIN_SYS].visible &&
        (sys_tab != prev_sys_tab || sys_task_sel != prev_sys_sel))
        mark_window(WIN_SYS);
    if (WIN_FILES < win_live && wins[WIN_FILES].visible &&
        (files_sel != prev_files_sel || files_scroll != prev_files_scroll))
        mark_window(WIN_FILES);

    u32 second = ticks / 100;
    if (second != prev_panel_tick) {
        prev_panel_tick = second;
        if (WIN_SYS < win_live && wins[WIN_SYS].visible)
            mark_window(WIN_SYS);
        if (WIN_FILES < win_live && wins[WIN_FILES].visible)
            mark_window(WIN_FILES);
    }

    observe_caret();

    prev_pointer_x = pointer_x;
    prev_pointer_y = pointer_y;
    prev_cursor_x = cursor_x;
    prev_cursor_y = cursor_y;
    prev_cursor_shape = shape;
    prev_cursor_valid = 1;
    prev_buttons = last_buttons;
    prev_pressed_hit = pressed_hit;
    prev_focus_win = focus_win;
    prev_icon_sel = icon_sel;
    prev_menu_open = menu_open;
    prev_list_open = list_open;
    prev_list_sel = list_sel;
    prev_list_y = ly;
    prev_list_h = lh;
    prev_win_live = win_live;
    prev_ctx_open = ctx_open;
    prev_ctx_x = ctx_x;
    prev_ctx_y = ctx_y;
    prev_ctx_count = ctx_count;
    prev_snap_mode = snap_mode;
    prev_desktop_theme = desktop_theme;
    prev_sys_tab = sys_tab;
    prev_sys_sel = sys_task_sel;
    prev_files_sel = files_sel;
    prev_files_scroll = files_scroll;
}

static void gui_compose_rect(struct rect r) {
    compose_active = 1;
    compose_x0 = r.x0;
    compose_y0 = r.y0;
    compose_x1 = r.x1;
    compose_y1 = r.y1;
    clip_full();

    int covered = 0;
    if (win_live > 0) {
        int top = zorder[win_live - 1];
        struct window *tw = &wins[top];
        covered = tw->visible &&
                  r.x0 >= tw->x + 1 && r.y0 >= tw->y + 1 &&
                  r.x1 <= tw->x + tw->w - 1 &&
                  r.y1 <= tw->y + tw->h - 1;
    }
    if (!covered)
        draw_desktop();
    if (r.y1 > TASKBAR_Y)
        draw_taskbar();
    for (int i = 0; i < win_live; i++) {
        int id = zorder[i];
        struct window *w = &wins[id];
        if (!w->visible)
            continue;
        if (!rect_intersects(w->x, w->y, w->w + SHADOW_PX, w->h + SHADOW_PX,
                             r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0))
            continue;
        int ci = console_index_for_window(id);
        if (ci >= 0)
            draw_console(ci);
        else if (id == WIN_SYS)
            draw_system();
        else if (id == WIN_ABOUT)
            draw_about();
        else if (canvas_slot_for_window(id) >= 0)
            draw_canvas(id);
        else if (id == WIN_FILES)
            draw_files();
    }
    clip_set(r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0);
    draw_snap_preview();
    draw_menu();
    draw_list();
    draw_context();
    cursor_draw_art();
    compose_active = 0;
}

void gui_redraw(void) {
    if ((!fb && !fb32) || redraw_busy)
        return;

    u32 flags = damage_lock();
    if (redraw_busy) {
        damage_unlock(flags);
        return;
    }
    redraw_busy = 1;
    damage_unlock(flags);

    gui_observe();

    struct damage work;
    flags = damage_lock();
    work = pending_damage;
    pending_damage.count = 0;
    damage_unlock(flags);

    if (work.count == 0) {
        redraw_busy = 0;
        return;
    }

    u32 t0 = perf_tsc();
    update_clock(0);
    make_uptime();
    u32 frame_pixels = 0;
    perf_redraws++;
    perf_damage_rects += (u32)work.count;
    for (int i = 0; i < work.count; i++) {
        struct rect r = rect_clip(work.rects[i], scr_w, scr_h);
        if (r.x0 >= r.x1 || r.y0 >= r.y1)
            continue;
        frame_pixels += (u32)(r.x1 - r.x0) * (u32)(r.y1 - r.y0);
        gui_compose_rect(r);
        blit_rect(r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0);
    }
    perf_pixels += frame_pixels;
    if (frame_pixels >= (u32)scr_w * (u32)scr_h)
        perf_full_redraws++;
    u32 cycles = perf_tsc() - t0;
    perf_redraw_cycles += cycles;
    if (cycles > perf_max_cycles)
        perf_max_cycles = cycles;
    compose_active = 0;
    redraw_busy = 0;
}

int gui_dirty_pending(void) {
    return pending_damage.count > 0;
}

void gui_mark_dirty(void) {
    mark_rect(0, 0, scr_w, scr_h);
}

void gui_mark_cursor_dirty(void) {
    mark_rect(pointer_x - cursor_hot_x, pointer_y - cursor_hot_y, 12, 18);
}

void gui_mark_focus_console_dirty(void) {
    int ci = console_index_for_window(focus_win);
    if (ci >= 0)
        mark_console_rect(&consoles[ci]);
}

void gui_mark_clock_dirty(void) {
    mark_clock_rect();
}

void gui_flush(void) {
    gui_redraw();
}

/* -----------------------------------------------------------------------------
 * Hit testing / focus / actions
 * ----------------------------------------------------------------------------- */
static int inside(int x, int y, int rx, int ry, int rw, int rh) {
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static int hit_test(int x, int y) {
    if (ctx_open) {
        int pad = UI_HI ? 4 : 2;
        int ih = CTX_ITEM_H;
        for (int i = 0; i < ctx_count; i++) {
            int iy = ctx_y + pad + i * ih;
            if (inside(x, y, ctx_x + pad, iy, CTX_W - pad * 2, ih))
                return HIT_CTX_BASE + i;
        }
        return HIT_NONE;
    }
    if (list_open) {
        int ly = list_y(), lh = list_height();
        int list_max = UI_HI ? ((lh - LIST_HDR_H - 28) / LIST_ITEM_H)
                             : ((lh - 28) / 16);
        for (int i = 0; i < win_live && i < list_max; i++) {
            int iy = ly + (UI_HI ? LIST_HDR_H + 6 + i * LIST_ITEM_H : 14 + i * 16);
            int ih = UI_HI ? LIST_ITEM_H - 2 : 14;
            int px = UI_HI ? 6 : 3;
            if (inside(x, y, LIST_X + px, iy, LIST_W - px * 2, ih))
                return HIT_LIST_BASE + i;
        }
        return HIT_NONE;
    }
    if (menu_open) {
        int top = UI_HI ? (MENU_HDR_H + 6) : 2;
        int px = UI_HI ? 6 : 2;
        for (int i = 0; i < MENU_ITEMS; i++) {
            int iy = MENU_Y + top + i * MENU_ITEM_H;
            if (inside(x, y, MENU_X + px, iy, MENU_W - px * 2, MENU_ITEM_H))
                return HIT_MENU_BASE + i;
        }
        return HIT_NONE;
    }

    if (y >= TASKBAR_Y) {
        if (UI_HI) {
            if (inside(x, y, 0, TASKBAR_Y, 48, TASKBAR_H)) return HIT_START;
            if (inside(x, y, 50, TASKBAR_Y, 52, TASKBAR_H)) return HIT_TB_SYS;
            if (inside(x, y, 104, TASKBAR_Y, 56, TASKBAR_H)) return HIT_TB_WIN;
            int id = taskbar_dynamic_hit(x, y);
            return id >= 0 ? (HIT_TB_WINDOW_BASE + id) : HIT_NONE;
        }
        if (inside(x, y, 2, TASKBAR_Y, 44, 14)) return HIT_START;
        if (inside(x, y, 48, TASKBAR_Y, 50, 14)) return HIT_TB_SYS;
        if (inside(x, y, 100, TASKBAR_Y, 56, 14)) return HIT_TB_WIN;
        int id = taskbar_dynamic_hit(x, y);
        return id >= 0 ? (HIT_TB_WINDOW_BASE + id) : HIT_NONE;
    }

    for (int i = win_live - 1; i >= 0; i--) {
        int id = zorder[i];
        struct window *w = &wins[id];
        if (!w->visible || !inside(x, y, w->x, w->y, w->w, w->h))
            continue;
        if (UI_HI) {
            int cap_x0 = w->x + w->w - 1 - CAP_BTN_W * 3;
            if (inside(x, y, cap_x0, w->y + 1, CAP_BTN_W, CAP_BTN_H))
                return HIT_MIN_BASE + id;
            if (inside(x, y, cap_x0 + CAP_BTN_W, w->y + 1, CAP_BTN_W, CAP_BTN_H))
                return HIT_MAX_BASE + id;
            if (inside(x, y, cap_x0 + CAP_BTN_W * 2, w->y + 1, CAP_BTN_W, CAP_BTN_H))
                return HIT_CLOSE_BASE + id;
            if (id == WIN_ABOUT &&
                inside(x, y, w->x + (w->w - 96) / 2, w->y + w->h - 42, 96, 28))
                return HIT_OK;
            if (id == WIN_FILES) {
                int bx = w->x + 14;
                int by = w->y + TITLE_H + 10;
                for (int b = 0; b < 4; b++) {
                    int bw = (b == 2) ? 74 : 64;
                    if (inside(x, y, bx, by, bw, 26))
                        return HIT_FILES_BTN_BASE + b;
                    bx += bw + 8;
                }
                int cy = by + 36;
                int ch = w->h - (cy - w->y) - 14;
                int rows = (ch - 30) / 22;
                for (int r = 0; r < rows; r++)
                    if (inside(x, y, w->x + 16, cy + 28 + r * 22, w->w - 32, 22))
                        return HIT_FILES_ROW_BASE + r;
            }
            if (id == WIN_SYS) {
                int tab_y = w->y + TITLE_H;
                for (int t = 0; t < 3; t++)
                    if (inside(x, y, w->x + 14 + t * 100, tab_y, 92, 32))
                        return HIT_SYS_TAB_BASE + t;
                if (sys_tab == 1) {
                    int cx = w->x + 14;
                    int cy = tab_y + 44;
                    int cw = w->w - 28;
                    int ch = w->h - (cy - w->y) - 14;
                    int th = ch - 38;
                    if (th < 120) th = 120;
                    for (int r = 0; r < 8; r++)
                        if (inside(x, y, cx + 2, cy + 28 + r * 22, cw - 4, 22))
                            return HIT_SYS_ROW_BASE + r;
                    if (inside(x, y, cx + cw - 108, cy + th + 10, 108, 28))
                        return HIT_SYS_KILL;
                }
            }
        } else {
            if (inside(x, y, w->x + w->w - 42, w->y + 2, 12, 12))
                return HIT_MIN_BASE + id;
            if (inside(x, y, w->x + w->w - 28, w->y + 2, 12, 12))
                return HIT_MAX_BASE + id;
            if (inside(x, y, w->x + w->w - 14, w->y + 2, 12, 12))
                return HIT_CLOSE_BASE + id;
            if (id == WIN_ABOUT && inside(x, y, w->x + 80, w->y + 82, 48, 20))
                return HIT_OK;
            if (id == WIN_FILES) {
                int bx = w->x + 6;
                for (int b = 0; b < 4; b++) {
                    int bw = (b == 1 || b == 2) ? 30 : 38;
                    if (inside(x, y, bx, w->y + 19, bw, 12))
                        return HIT_FILES_BTN_BASE + b;
                    bx += bw + 4;
                }
                int rows = (w->h - 41) / 9;
                for (int r = 0; r < rows; r++)
                    if (inside(x, y, w->x + 2, w->y + 34 + r * 9, w->w - 4, 9))
                        return HIT_FILES_ROW_BASE + r;
            }
            if (id == WIN_SYS) {
                int tw = (w->w >= 300) ? 76 : 72;
                for (int t = 0; t < 3; t++)
                    if (inside(x, y, w->x + 6 + t * (tw + 4), w->y + 18, tw, 13))
                        return HIT_SYS_TAB_BASE + t;
                if (sys_tab == 1) {
                    for (int r = 0; r < 8; r++)
                        if (inside(x, y, w->x + 2, w->y + 44 + r * 9, w->w - 4, 9))
                            return HIT_SYS_ROW_BASE + r;
                    if (inside(x, y, w->x + w->w - 90, w->y + w->h - 18, 84, 12))
                        return HIT_SYS_KILL;
                }
            }
        }
        if (!w->maximized) {
            int edge = UI_HI ? 4 : 2;
            int n = (y >= w->y - edge && y <= w->y + edge);
            int s = (y >= w->y + w->h - edge && y <= w->y + w->h + edge);
            int l = (x >= w->x - edge && x <= w->x + edge);
            int r = (x >= w->x + w->w - edge && x <= w->x + w->w + edge);
            if ((n || s || l || r) &&
                x >= w->x - edge && x <= w->x + w->w + edge &&
                y >= w->y - edge && y <= w->y + w->h + edge) {
                int d = 0;
                if (n) d = 1;
                else if (s) d = 2;
                else if (r) d = 3;
                else d = 4;
                if (n && r) d = 5;
                else if (n && l) d = 6;
                else if (s && r) d = 7;
                else if (s && l) d = 8;
                return HIT_RESIZE_BASE + id * 9 + d;
            }
        }
        if (inside(x, y, w->x + 1, w->y + 1, w->w - 2, TITLE_H - 2))
            return HIT_TITLE_BASE + id;
        int sci = console_index_for_window(id);
        if (sci >= 0 && scrollbar_hit(&consoles[sci], x, y))
            return HIT_SCROLL_BASE + id;
        return HIT_BODY_BASE + id;
    }
    for (int i = 0; i < 6; i++) {
        if (UI_HI) {
            if (inside(x, y, 18, 20 + i * 86, 84, 76))
                return HIT_ICON_BASE + i;
        } else {
            if (inside(x, y, 6, 32 + i * 34, 92, 30))
                return HIT_ICON_BASE + i;
        }
    }
    return HIT_NONE;
}

void gui_toggle_maximize(int id) {
    struct window *w = &wins[id];
    if (!w->maximized) {
        w->saved_x = w->x;
        w->saved_y = w->y;
        w->saved_w = w->w;
        w->saved_h = w->h;
        int top = UI_TOP_Y;
        int tby = TASKBAR_Y;
        w->x = 0;
        w->y = top;
        w->w = scr_w;
        w->h = tby - top;
        w->maximized = 1;
    } else {
        w->x = w->saved_x;
        w->y = w->saved_y;
        w->w = w->saved_w;
        w->h = w->saved_h;
        w->maximized = 0;
    }
    int cid = console_index_for_window(id);
    if (cid >= 0) {
        sync_console_layout(cid);
    } else if (canvas_slot_for_window(id) >= 0) {
        canvas_active = &canvases[canvas_slot_for_window(id)];
        canvas_w = w->w - 4;
        canvas_h = w->h - TITLE_H - 2;
        if (canvas_w < 160) canvas_w = 160;
        if (canvas_h < 110) canvas_h = 110;
        if (canvas_w > CANVAS_MAX_W) canvas_w = CANVAS_MAX_W;
        if (canvas_h > CANVAS_MAX_H) canvas_h = CANVAS_MAX_H;
        w->w = canvas_w + 4;
        w->h = canvas_h + TITLE_H + 2;
    }
    focus_window(id);
}

static void start_drag(int id, int x, int y) {
    snap_mode = 0;
    if (wins[id].maximized)
        gui_toggle_maximize(id);
    drag_win = id;
    drag_dx = x - wins[id].x;
    drag_dy = y - wins[id].y;
}

static void drag_move(int x, int y) {
    if (drag_win < 0)
        return;
    struct window *w = &wins[drag_win];
    int nx = x - drag_dx;
    int ny = y - drag_dy;
    int minx = -(w->w - 40);
    if (nx < minx) nx = minx;
    if (nx > scr_w - 40) nx = scr_w - 40;
    if (ny < UI_TOP_Y) ny = UI_TOP_Y;
    if (ny > TASKBAR_Y - 16) ny = TASKBAR_Y - 16;
    snap_mode = 0;
    w->x = nx;
    w->y = ny;
    int ci = console_index_for_window(drag_win);
    if (ci >= 0) {
        consoles[ci].x = nx;
        consoles[ci].y = ny;
    }
}

static void resize_move(int x, int y) {
    if (resize_win < 0)
        return;
    struct window *w = &wins[resize_win];
    int left = resize_sx;
    int top = resize_sy;
    int right = resize_sx + resize_sw;
    int bottom = resize_sy + resize_sh;
    int d = resize_dir;
    int west = (d == 4 || d == 6 || d == 8);
    int east = (d == 3 || d == 5 || d == 7);
    int north = (d == 1 || d == 5 || d == 6);
    int south = (d == 2 || d == 7 || d == 8);
    if (west) left = x;
    if (east) right = x;
    if (north) top = y;
    if (south) bottom = y;
    int rci = console_index_for_window(resize_win);
    int minw = UI_HI ? ((rci >= 0) ? 320 : 280) : ((rci >= 0) ? 208 : 160);
    if (resize_win == WIN_SYS && minw < (UI_HI ? 380 : 232))
        minw = UI_HI ? 380 : 232;
    int minh = UI_HI ? 180 : ((rci >= 0) ? 96 :
               (canvas_slot_for_window(resize_win) >= 0 ? 110 : 90));
    if (right - left < minw) {
        if (west) left = right - minw;
        else right = left + minw;
    }
    if (bottom - top < minh) {
        if (north) top = bottom - minh;
        else bottom = top + minh;
    }
    if (left < 0) left = 0;
    if (top < UI_TOP_Y) top = UI_TOP_Y;
    if (right > scr_w) right = scr_w;
    if (bottom > TASKBAR_Y) bottom = TASKBAR_Y;
    w->x = left;
    w->y = top;
    w->w = right - left;
    w->h = bottom - top;
    if (rci >= 0) {
        struct console *c = &consoles[rci];
        c->x = w->x;
        c->y = w->y;
        c->w = w->w;
        c->h = w->h;
        int cols = (w->w - (UI_HI ? 28 : 16)) / 8;
        int rows = (w->h - TITLE_H - (UI_HI ? 14 : 3)) / UI_ROW_H;
        if (cols < 24) cols = 24;
        if (cols > TERM_COLS - 2) cols = TERM_COLS - 2;
        if (rows < 6) rows = 6;
        if (rows > 46) rows = 46;
        c->cols = cols;
        c->rows = rows;
    } else if (canvas_slot_for_window(resize_win) >= 0) {
        canvas_active = &canvases[canvas_slot_for_window(resize_win)];
        canvas_w = w->w - 4;
        canvas_h = w->h - TITLE_H - 2;
        if (canvas_w < 160) canvas_w = 160;
        if (canvas_w > CANVAS_MAX_W) canvas_w = CANVAS_MAX_W;
        if (canvas_h < 110) canvas_h = 110;
        if (canvas_h > CANVAS_MAX_H) canvas_h = CANVAS_MAX_H;
        w->w = canvas_w + 4;
        w->h = canvas_h + TITLE_H + 2;
        canvas_push_event(GUI_EV_RESIZE, 0, 0, 0, 0);
        canvas_queue[(u8)((canvas_qhead + 31) & 31)].width = (u32)canvas_w;
        canvas_queue[(u8)((canvas_qhead + 31) & 31)].height = (u32)canvas_h;
    }
}

static void sync_console_layout(int id) {
    if (id < 0 || id >= console_count)
        return;
    int win_id = consoles[id].win_id;
    if (win_id < 0 || win_id >= win_live)
        return;
    struct window *w = &wins[win_id];
    struct console *c = &consoles[id];
    c->x = w->x;
    c->y = w->y;
    c->w = w->w;
    c->h = w->h;
    int cols = (w->w - (UI_HI ? 28 : 16)) / 8;
    int rows = (w->h - TITLE_H - (UI_HI ? 14 : 3)) / UI_ROW_H;
    if (cols < 24) cols = 24;
    if (cols > TERM_COLS - 2) cols = TERM_COLS - 2;
    if (rows < 6) rows = 6;
    if (rows > 46) rows = 46;
    c->cols = cols;
    c->rows = rows;
}

static void __attribute__((unused)) snap_window(int id, int mode) {
    struct window *w = &wins[id];
    if (!w->maximized) {
        w->saved_x = w->x;
        w->saved_y = w->y;
        w->saved_w = w->w;
        w->saved_h = w->h;
    }
    int top = UI_TOP_Y;
    int bottom = TASKBAR_Y;
    if (mode == 1) {
        w->x = 0; w->y = top;
        w->w = scr_w / 2; w->h = bottom - top;
        w->maximized = 0;
    } else if (mode == 2) {
        w->x = scr_w / 2; w->y = top;
        w->w = scr_w - scr_w / 2; w->h = bottom - top;
        w->maximized = 0;
    } else {
        gui_toggle_maximize(id);
        return;
    }
    sync_console_layout(id);
    focus_window(id);
}

static void draw_snap_preview(void) {
    if (!snap_mode)
        return;
    int x = 0, y = UI_TOP_Y, w = scr_w, h = TASKBAR_Y - UI_TOP_Y;
    if (snap_mode == 1) {
        w = scr_w / 2;
    } else if (snap_mode == 2) {
        x = scr_w / 2;
        w = scr_w - scr_w / 2;
    }
    fill_rect(x, y, w, 2, COL_ACCENT_HOV);
    fill_rect(x, y + h - 2, w, 2, COL_ACCENT_HOV);
    fill_rect(x, y, 2, h, COL_ACCENT_HOV);
    fill_rect(x + w - 2, y, 2, h, COL_ACCENT_HOV);
}

static void taskbar_window(int id) {
    if (focus_win == id && wins[id].visible)
        minimize_window(id);
    else
        focus_window(id);
}

static void activate_hit(int hit) {
    if (hit == HIT_START) {
        menu_open = !menu_open;
        list_open = 0;
        return;
    }
    if (hit >= HIT_TB_WINDOW_BASE && hit < HIT_TB_WINDOW_BASE + win_live) {
        taskbar_window(hit - HIT_TB_WINDOW_BASE);
        return;
    }
    if (hit >= HIT_SYS_TAB_BASE && hit < HIT_SYS_TAB_BASE + 3) {
        sys_tab = hit - HIT_SYS_TAB_BASE;
        focus_window(WIN_SYS);
        mark_window(WIN_SYS);
        return;
    }
    if (hit >= HIT_SYS_ROW_BASE && hit < HIT_SYS_ROW_BASE + 8) {
        sys_task_sel = hit - HIT_SYS_ROW_BASE;
        mark_window(WIN_SYS);
        return;
    }
    if (hit >= HIT_FILES_ROW_BASE && hit < HIT_FILES_ROW_BASE + 32) {
        static u32 last_file_tick;
        static int last_file_row = -1;
        int row = hit - HIT_FILES_ROW_BASE;
        if (last_file_row == row && (u32)(ticks - last_file_tick) < 20) {
            extern int kernel_runtime_busy(void);
            last_file_row = -1;
            files_sel = row;
            if (!kernel_runtime_busy())
                files_open_selected();
        } else {
            last_file_row = row;
            last_file_tick = ticks;
            files_sel = row;
            mark_window(WIN_FILES);
        }
        return;
    }
    if (hit >= HIT_FILES_BTN_BASE && hit < HIT_FILES_BTN_BASE + 4) {
        extern int kernel_readdir_gui(u32 index, char *name, u32 *size, u32 *kind);
        extern int kernel_unlink_gui(const char *name);
        extern int run_user_module(const char *name);
        extern void sync_savefs(void);
        extern int kernel_runtime_busy(void);
        if (kernel_runtime_busy())
            return;
        char name[17];
        u32 size = 0, kind = 0;
        if (!kernel_readdir_gui((u32)(files_scroll + files_sel), name, &size, &kind))
            return;
        int b = hit - HIT_FILES_BTN_BASE;
        if (b == 0) {
            open_file_entry(name);
        } else if (b == 1) {
            char cmd[32];
            cmd[0] = 'x'; cmd[1] = 'x'; cmd[2] = 'd'; cmd[3] = ' ';
            int cn = 4;
            for (int i = 0; name[i] && cn < 30; i++)
                cmd[cn++] = name[i];
            cmd[cn] = 0;
            gui_shell_exec(cmd);
        } else if (b == 2) {
            kernel_unlink_gui(name);
            mark_window(WIN_FILES);
        } else {
            sync_savefs();
        }
        return;
    }
    if (hit == HIT_SYS_KILL) {
        extern int kernel_task_snapshot(int, u32 *, int *, u32 *, u32 *, char *);
        extern int task_kill_pid(u32 pid);
        u32 pid, state, pages;
        int con;
        char name[16];
        if (kernel_task_snapshot(sys_task_sel, &pid, &con, &state, &pages, name))
            task_kill_pid(pid);
        mark_window(WIN_SYS);
        return;
    }
    if (hit == HIT_TB_SYS) { taskbar_window(WIN_SYS); return; }
    if (hit == HIT_TB_WIN) {
        list_open = !list_open;
        list_sel = focus_win >= 0 ? focus_win : 0;
        menu_open = 0;
        return;
    }
    if (hit >= HIT_MAX_BASE && hit < HIT_MAX_BASE + win_live) {
        extern void gui_toggle_maximize(int id);
        gui_toggle_maximize(hit - HIT_MAX_BASE);
        return;
    }
    if (hit >= HIT_MIN_BASE && hit < HIT_MIN_BASE + win_live) {
        minimize_window(hit - HIT_MIN_BASE);
        return;
    }
    if (hit >= HIT_CLOSE_BASE && hit < HIT_CLOSE_BASE + win_live) {
        int id = hit - HIT_CLOSE_BASE;
        int cslot = canvas_slot_for_window(id);
        if (cslot >= 0) {
            canvas_active = &canvases[cslot];
            canvas_key_capture = 0;
            canvas_push_event(GUI_EV_CLOSE, 0, 0, 0, 0);
            canvas_queue[(u8)((canvas_qhead + 31) & 31)].closed = 1;
        }
        hide_window(id);
        return;
    }
    if (hit == HIT_OK) {
        hide_window(WIN_ABOUT);
        focus_window(WIN_C0);
        return;
    }
    if (hit >= HIT_LIST_BASE && hit < HIT_LIST_BASE + win_live) {
        int id = hit - HIT_LIST_BASE;
        list_open = 0;
        focus_window(id);
        return;
    }
    if (hit >= HIT_ICON_BASE && hit < HIT_ICON_BASE + 6) {
        static u32 last_icon_tick;
        static int last_icon = -1;
        int icon = hit - HIT_ICON_BASE;
        icon_sel = icon;
        if (last_icon == icon && (u32)(ticks - last_icon_tick) < 40) {
            last_icon = -1;
            if (icon == 0) {
                focus_window(WIN_C0);
            } else if (icon == 1) {
                gui_shell_exec("py");
            } else if (icon == 2) {
                focus_window(WIN_FILES);
            } else if (icon == 3) {
                gui_shell_exec("edit NOTES.TXT");
            } else if (icon == 4) {
                gui_shell_exec("paint");
            } else {
                focus_window(WIN_SYS);
            }
        } else {
            last_icon = icon;
            last_icon_tick = ticks;
        }
        return;
    }
    if (hit >= HIT_MENU_BASE && hit < HIT_MENU_BASE + MENU_ITEMS) {
        int idx = hit - HIT_MENU_BASE;
        menu_open = 0;
        if (idx == 0) focus_window(WIN_C0);
        else if (idx == 1) focus_window(WIN_FILES);
        else if (idx == 2) gui_shell_exec("edit NOTES.TXT");
        else if (idx == 3) gui_shell_exec("paint");
        else if (idx == 4) gui_shell_exec("py");
        else if (idx == 5) gui_shell_exec("top -g");
        else if (idx == 6) gui_shell_exec("snake");
        else if (idx == 7) focus_window(WIN_SYS);
        else if (idx == 8) focus_window(WIN_ABOUT);
        else if (idx == 9) {
            extern void machine_reboot(void);
            machine_reboot();
        } else {
            extern void machine_shutdown(void);
            machine_shutdown();
        }
    }
}

void gui_mouse_wheel(int dz) {
    if (list_open) {
        list_sel -= dz;
        if (list_sel < 0) list_sel = 0;
        if (list_sel >= win_live) list_sel = win_live - 1;
        return;
    }
    struct console *fcw = console_for_window(focus_win);
    if (fcw) {
        term_scroll_by(fcw, dz * 3);
    } else if (focus_win == WIN_FILES) {
        files_scroll -= dz;
        if (files_scroll < 0) files_scroll = 0;
        if (files_scroll > 24) files_scroll = 24;
        mark_window(WIN_FILES);
    }
}

void gui_mouse_event(int x, int y, int buttons) {
    perf_mouse_events++;
    pointer_x = x;
    pointer_y = y;
    int press = (buttons & 1) && !(last_buttons & 1);
    int release = !(buttons & 1) && (last_buttons & 1);
    int rpress = (buttons & 2) && !(last_buttons & 2);
    int hit = hit_test(x, y);

    if (ctx_open) {
        if (rpress) {
            ctx_open = 0;
            last_buttons = buttons;
            return;
        }
        if (press) {
            if (hit >= HIT_CTX_BASE && hit < HIT_CTX_BASE + ctx_count)
                pressed_hit = hit;
            else
                ctx_open = 0;
        }
        if (release) {
            if (pressed_hit >= HIT_CTX_BASE &&
                pressed_hit < HIT_CTX_BASE + ctx_count &&
                hit == pressed_hit)
                activate_context(pressed_hit - HIT_CTX_BASE);
            pressed_hit = HIT_NONE;
        }
        last_buttons = buttons;
        return;
    }

    if (rpress) {
        open_context(x, y);
        last_buttons = buttons;
        return;
    }

    if (list_open) {
        if (!(buttons & 1) && hit >= HIT_LIST_BASE && hit < HIT_LIST_BASE + win_live)
            list_sel = hit - HIT_LIST_BASE;
        if (press) {
            if (hit >= HIT_LIST_BASE && hit < HIT_LIST_BASE + win_live) {
                list_sel = hit - HIT_LIST_BASE;
                pressed_hit = hit;
            } else {
                list_open = 0;
                pressed_hit = HIT_NONE;
            }
        }
        if (release) {
            if (pressed_hit != HIT_NONE && hit == pressed_hit)
                activate_hit(pressed_hit);
            pressed_hit = HIT_NONE;
        }
        last_buttons = buttons;
        return;
    }

    if (menu_open) {
        if (press) {
            if (hit >= HIT_MENU_BASE && hit < HIT_MENU_BASE + MENU_ITEMS)
                pressed_hit = hit;
            else {
                menu_open = 0;
                pressed_hit = HIT_NONE;
            }
        }
        if (release) {
            if (pressed_hit != HIT_NONE && hit == pressed_hit)
                activate_hit(pressed_hit);
            pressed_hit = HIT_NONE;
        }
        last_buttons = buttons;
        return;
    }

    for (int ci = 0; ci < canvas_live; ci++) {
        int cid = canvases[ci].win_id;
        if (cid < 0 || !wins[cid].visible)
            continue;
        canvas_active = &canvases[ci];
        if (inside(x, y, wins[cid].x + 2, wins[cid].y + TITLE_H,
                   canvas_w, canvas_h)) {
            int evx = x - (wins[cid].x + 2);
            int evy = y - (wins[cid].y + TITLE_H);
            if (press)
                canvas_push_event(GUI_EV_MOUSE_DOWN, evx, evy, (u32)buttons, 0);
            else if (release)
                canvas_push_event(GUI_EV_MOUSE_UP, evx, evy, (u32)buttons, 0);
            else
                canvas_push_event(GUI_EV_MOUSE_MOVE, evx, evy, (u32)buttons, 0);
        }
    }

    if (press) {
        pressed_hit = hit;
        if (hit >= HIT_SCROLL_BASE && hit < HIT_SCROLL_BASE + win_live) {
            int id = hit - HIT_SCROLL_BASE;
            int cidx = console_index_for_window(id);
            if (cidx >= 0) {
                focus_window(id);
                scroll_drag = cidx;
                scrollbar_set_from_y(&consoles[cidx], y);
            }
        } else if (hit >= HIT_RESIZE_BASE && hit < HIT_RESIZE_BASE + win_live * 9) {
            int off = hit - HIT_RESIZE_BASE;
            int id = off / 9;
            int d = off % 9;
            focus_window(id);
            resize_win = id;
            resize_dir = d;
            resize_sx = wins[id].x;
            resize_sy = wins[id].y;
            resize_sw = wins[id].w;
            resize_sh = wins[id].h;
        } else if (hit >= HIT_TITLE_BASE && hit < HIT_TITLE_BASE + win_live) {
            static u32 last_title_tick;
            static int last_title_id = -1;
            int id = hit - HIT_TITLE_BASE;
            if (last_title_id == id && (u32)(ticks - last_title_tick) < 20) {
                last_title_id = -1;
                gui_toggle_maximize(id);
            } else {
                last_title_id = id;
                last_title_tick = ticks;
                focus_window(id);
                start_drag(id, x, y);
            }
        } else if (hit >= HIT_BODY_BASE && hit < HIT_BODY_BASE + win_live) {
            int id = hit - HIT_BODY_BASE;
            focus_window(id);
            int ctx_ci = console_index_for_window(id);
            if (ctx_ci >= 0) {
                struct console *c = &consoles[ctx_ci];
                int start = c->n > c->rows ? c->n - c->rows - c->scroll : 0;
                int rr = (y - (c->y + TEXT_DY)) / UI_ROW_H;
                int cc = (x - (c->x + TERM_PAD_X)) / 8;
                if (rr < 0) rr = 0;
                if (rr >= c->rows) rr = c->rows - 1;
                if (cc < 0) cc = 0;
                if (cc >= c->cols) cc = c->cols - 1;
                sel_id = id;
                sel_active = 0;
                sel_r0 = sel_r1 = start + rr;
                sel_c0 = sel_c1 = cc;
            }
        } else if (hit == HIT_NONE) {
            focus_win = -1;
        }
    }

    if ((buttons & 1) && sel_id >= 0) {
        struct console *c = console_for_window(sel_id);
        if (c) {
            int old_r = sel_r1, old_c = sel_c1;
            int start = c->n > c->rows ? c->n - c->rows - c->scroll : 0;
            int rr = (y - (c->y + TEXT_DY)) / UI_ROW_H;
            int cc = (x - (c->x + TERM_PAD_X)) / 8;
            if (rr < 0) rr = 0;
            if (rr >= c->rows) rr = c->rows - 1;
            if (cc < 0) cc = 0;
            if (cc >= c->cols) cc = c->cols - 1;
            sel_r1 = start + rr;
            sel_c1 = cc;
            if (sel_r1 != sel_r0 || sel_c1 != sel_c0)
                sel_active = 1;
            if (old_r != sel_r1 || old_c != sel_c1)
                mark_console_rect(c);
        }
    }
    if ((buttons & 1) && resize_win >= 0) {
        resize_move(x, y);
    } else if ((buttons & 1) && scroll_drag >= 0) {
        scrollbar_set_from_y(&consoles[scroll_drag], y);
    } else if ((buttons & 1) && drag_win >= 0) {
        drag_move(x, y);
    }

    if (release) {
        if (sel_id >= 0 && sel_active) {
            int slo = sel_r0 < sel_r1 ? sel_r0 : sel_r1;
            int shi = sel_r0 < sel_r1 ? sel_r1 : sel_r0;
            int clo = sel_c0 < sel_c1 ? sel_c0 : sel_c1;
            int chi = sel_c0 < sel_c1 ? sel_c1 : sel_c0;
            struct console *c = console_for_window(sel_id);
            mark_console_rect(c);
            clipboard_len = 0;
            for (int r = slo; r <= shi && clipboard_len < 255; r++) {
                for (int col = clo; col <= chi && clipboard_len < 255; col++) {
                    char ch = c->term[r][col];
                    if (ch)
                        clipboard[clipboard_len++] = ch;
                }
                if (clipboard_len < 255)
                    clipboard[clipboard_len++] = '\n';
            }
            while (clipboard_len > 0 &&
                   (clipboard[clipboard_len - 1] == '\n' ||
                    clipboard[clipboard_len - 1] == ' '))
                clipboard_len--;
        }
        sel_id = -1;
        sel_active = 0;
        snap_mode = 0;
        if (pressed_hit != HIT_NONE && hit == pressed_hit)
            activate_hit(pressed_hit);
        pressed_hit = HIT_NONE;
        drag_win = -1;
        resize_win = -1;
        scroll_drag = -1;
    }
    last_buttons = buttons;
}

/* -----------------------------------------------------------------------------
 * Keyboard
 * ----------------------------------------------------------------------------- */
void gui_key(char ch) {
    u8 key = (u8)ch;
    if (ctx_open) {
        if (key == 27)
            ctx_open = 0;
        return;
    }
    if (list_open) {
        if (ch == 27) {
            list_open = 0;
        } else if (ch == '\t') {
            list_sel = (list_sel + 1) % win_live;
        } else if (ch == '\n') {
            int id = list_sel;
            list_open = 0;
            focus_window(id);
        }
        return;
    }
    if (menu_open) {
        if (ch == 27)
            menu_open = 0;
        return;
    }
    if (ch == 27) {
        if (focus_win == WIN_ABOUT)
            hide_window(WIN_ABOUT);
        else if (focus_win == WIN_SYS)
            hide_window(WIN_SYS);
        if (console_index_for_window(focus_win) < 0)
            focus_window(WIN_C0);
        return;
    }
    if (focus_win == WIN_ABOUT) {
        if (ch == '\n') {
            hide_window(WIN_ABOUT);
            focus_window(WIN_C0);
        }
        return;
    }
    if (canvas_slot_for_window(focus_win) >= 0) {
        int ci = canvas_slot_for_window(focus_win);
        if (ci >= 0) {
            canvas_active = &canvases[ci];
            canvas_push_event(GUI_EV_KEY, 0, 0, 0, (u32)key);
        }
        return;
    }
    if (focus_win == WIN_FILES) {
        extern int kernel_readdir_gui(u32 index, char *name, u32 *size, u32 *kind);
        extern int kernel_unlink_gui(const char *name);
        extern void sync_savefs(void);
        extern int kernel_runtime_busy(void);
        if (kernel_runtime_busy() &&
            (ch == '\n' || ch == 'x' || ch == 'X' || ch == 's' || ch == 'S'))
            return;
        if (key == GUI_KEY_UP) {
            if (files_sel > 0) files_sel--;
            mark_window(WIN_FILES);
        } else if (key == GUI_KEY_DOWN) {
            char n[17]; u32 s, k;
            if (kernel_readdir_gui((u32)(files_scroll + files_sel + 1), n, &s, &k))
                files_sel++;
            mark_window(WIN_FILES);
        } else if (ch == '\n') {
            files_open_selected();
        } else if (ch == 'x' || ch == 'X') {
            char n[17]; u32 s, k;
            if (kernel_readdir_gui((u32)(files_scroll + files_sel), n, &s, &k)) {
                char cmd[32];
                cmd[0] = 'x'; cmd[1] = 'x'; cmd[2] = 'd'; cmd[3] = ' ';
                int cn = 4;
                for (int i = 0; n[i] && cn < 30; i++)
                    cmd[cn++] = n[i];
                cmd[cn] = 0;
                gui_shell_exec(cmd);
            }
        } else if (ch == 'd' || ch == 'D') {
            char n[17]; u32 s, k;
            if (kernel_readdir_gui((u32)(files_scroll + files_sel), n, &s, &k)) {
                kernel_unlink_gui(n);
                mark_window(WIN_FILES);
            }
        } else if (ch == 's' || ch == 'S') {
            sync_savefs();
        }
        return;
    }
    struct console *fck = console_for_window(focus_win);
    if (fck) {
        if (key == GUI_KEY_PGUP) {
            term_scroll_by(fck, fck->rows - 1);
            return;
        }
        if (key == GUI_KEY_PGDN) {
            term_scroll_by(fck, -(fck->rows - 1));
            return;
        }
    }
}

static void gui_cycle_window(int dir) {
    int start = focus_win;
    for (int k = 1; k <= win_live; k++) {
        int id = start + dir * k;
        while (id < 0) id += win_live;
        id %= win_live;
        if (!wins[id].visible || wins[id].minimized)
            continue;
        focus_window(id);
        menu_open = 0;
        list_open = 0;
        return;
    }
}

void gui_special(int key) {
    if (key == 7 || key == 8) {
        gui_cycle_window(key == 7 ? 1 : -1);
    } else if (key == 1) {
        focus_window(WIN_ABOUT);
        menu_open = 0;
        list_open = 0;
    } else if (key == 2) {
        focus_window(WIN_SYS);
        menu_open = 0;
        list_open = 0;
    } else if (key == 3) {
        focus_window(WIN_C0);
        menu_open = 0;
        list_open = 0;
    } else if (key == 4) {
        list_open = !list_open;
        list_sel = focus_win >= 0 ? focus_win : 0;
        menu_open = 0;
    } else if (key == 5) {
        focus_window(WIN_C1);
        menu_open = 0;
        list_open = 0;
    } else if (key == 6) {
        focus_window(WIN_C2);
        menu_open = 0;
        list_open = 0;
    } else if (key == 9) {
        focus_window(WIN_C3);
        menu_open = 0;
        list_open = 0;
    } else if (key == 10) {
        if (console_count > 4)
            focus_window(consoles[4].win_id);
        menu_open = 0;
        list_open = 0;
    }
}

void gui_sys_write(const char *s, u32 len) {
    struct console *c = active_console();
    for (u32 i = 0; i < len; i++)
        term_putc(c, s[i]);
}

void gui_prompt_console(int cid) {
    /* Ring-3 SHELL.MEX owns its own prompt; keep symbol for kernel callers. */
    if (cid >= 0 && cid < console_count)
        mark_console_rect(&consoles[cid]);
}

void gui_sys_print(const char *s) {
    struct console *c = active_console();
    while (*s)
        term_putc(c, *s++);
}

void gui_sys_write_console(int console, const char *s, u32 len) {
    if (console < 0 || console >= console_count)
        return;
    struct console *c = &consoles[console];
    for (u32 i = 0; i < len; i++)
        term_putc(c, s[i]);
}

void gui_sys_print_console(int console, const char *s) {
    if (console < 0 || console >= console_count)
        return;
    struct console *c = &consoles[console];
    while (*s)
        term_putc(c, *s++);
}

void gui_init(void) {
    set_palette();
    observer_ready = 0;
    caret_on = 0;
    pointer_x = mouse_x;
    pointer_y = mouse_y;
    if (UI_HI) {
        term_dark = 1;
        term_default_attr = 0x0F;
        if (term_attrs) {
            u32 n = (u32)(term_attrs_cap * TERM_ROWS * TERM_COLS);
            for (u32 i = 0; i < n; i++)
                term_attrs[i] = term_default_attr;
        }
    }
    gui_mark_dirty();
    init_windows();
    for (int i = 0; i < NCONS; i++) {
        consoles[i].x = wins[i].x;
        consoles[i].y = wins[i].y;
        consoles[i].w = wins[i].w;
        consoles[i].h = wins[i].h;
        consoles[i].cols = term_width;
        consoles[i].rows = term_vis;
        term_init(&consoles[i], i);
    }
    sys_output = &consoles[0];
    focus_win = WIN_C0;
    last_console = WIN_C0;
    menu_open = 0;
    list_open = 0;
    list_sel = 0;
    pressed_hit = HIT_NONE;
    drag_win = -1;
    last_buttons = 0;
}



























