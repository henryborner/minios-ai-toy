#include "gui.h"
#include "gui_damage.h"
#include "gui_font.h"
#include "sb16.h"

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

#define TERM_ROWS 384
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

#define NCONS 8
#define WIN_C0 0
#define WIN_C1 1
#define WIN_C2 2
#define WIN_C3 3
#define WIN_C4 4
#define WIN_C5 5
#define WIN_C6 6
#define WIN_C7 7
#define WIN_SYS_COUNT 8
#define WIN_CANVAS_BASE WIN_SYS_COUNT

#define MENU_X (UI_HI ? 8 : 2)
#define MENU_W (UI_HI ? 232 : 120)
#define MENU_ITEM_H (UI_HI ? 28 : 12)
#define MENU_HDR_H (UI_HI ? 34 : 0)
#define MENU_ITEMS 13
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
#define HIT_TB_CLOCK 6
#define HIT_TB_VOL 7
#define HIT_VOL_SLIDER 8
#define HIT_VOL_MUTE 9
#define HIT_VOL_SETTINGS 10
#define HIT_TB_WINDOW_BASE 400000
#define HIT_MENU_BASE 100
#define HIT_CTX_BASE 1000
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
#define CANVAS_MAX_W 1024
#define CANVAS_MAX_H 768

struct console {
    int x, y, w, h;
    int win_id;
    char title[32];
    char term[TERM_ROWS][TERM_COLS];
    int head;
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
    u32 flags;
    int min_w, min_h;
    const char *title;
};

struct canvas_state {
    struct damage unpublished;
    u8 *buf, *back, *target;
    int w, h;
    int buf_w, buf_h;
    u32 buf_pages;
    int open, batch, key_capture, mouse_lock;
    int win_id;
    u32 owner_pid;
    u32 handle;        /* v2.1 multi-window handle; 0 = legacy default */
    u32 parent;        /* owner window handle; 0 = top-level */
    u16 gen;           /* generation for handle validation */
    u16 refs;          /* compositor/draw borrow count */
    u8  closed;        /* open=0 and waiting for refs to hit zero */
    u8  close_pending;  /* WM asked; app decides when to destroy/hide */
    u8  modal_saved;    /* hidden modal restores its modal bit on show */
    u8  deferred_close; /* owner exit: task0 finishes hide/focus/wake */
    u8  reaping;        /* task0 is freeing this slot's buffers */
    u8  type;          /* GUI_WIN_* kind */
    u32 key_bits[8];   /* keys currently delivered down to this canvas */
    int fs_active;     /* window is currently expanded to the whole screen */
    int fs_x, fs_y, fs_w, fs_h; /* normal-window rect to restore on exit */
    int fs_maximized;
    char title[32];
    struct gui_canvas_event queue[32];
    u8 qhead, qtail;
};
static struct canvas_state *canvases;
static int canvas_cap, canvas_live;
static struct canvas_state *canvas_active;
static u32 gui_contract_errors;
static u32 gui_contract_last;
static u32 gui_event_drops;

static void gui_contract_fail(u32 code) {
    if (gui_contract_errors != 0xFFFFFFFFu)
        gui_contract_errors++;
    gui_contract_last = code;
}

u32 gui_contract_last_code(void) {
    return gui_contract_last;
}

u32 gui_event_drop_count(void) {
    return gui_event_drops;
}

static int canvas_active_matches(int slot) {
    return slot >= 0 && slot < canvas_live &&
           canvas_active == &canvases[slot];
}
static struct window *wins;
static int *zorder;
static int win_cap, win_live;

static int console_index_for_window(int wid);
static int canvas_slot_for_window(int id);

static int list_show(int id) {
    if (id < 0 || id >= win_live || (wins[id].flags & GUI_CANVAS_DESKTOP))
        return 0;
    if (wins[id].flags & (GUI_WIN_TOOL | GUI_WIN_DIALOG | GUI_WIN_POPUP |
                          GUI_WIN_MODAL | GUI_WIN_NO_TASKBAR))
        return 0;
    if (console_index_for_window(id) >= 0)
        return 1;
    int cs = canvas_slot_for_window(id);
    return cs >= 0 && canvases[cs].open;
}

static int list_count(void) {
    int n = 0;
    for (int i = 0; i < win_live; i++)
        if (list_show(i)) n++;
    return n;
}

static int list_first(void) {
    for (int i = 0; i < win_live; i++)
        if (list_show(i)) return i;
    return 0;
}

static int list_step(int cur, int delta) {
    if (win_live <= 0) return 0;
    if (!list_show(cur)) return list_first();
    int dir = (delta >= 0) ? 1 : -1;
    int steps = (delta >= 0) ? delta : -delta;
    int id = cur;
    while (steps-- > 0) {
        int next = id;
        for (int tries = 0; tries < win_live; tries++) {
            next = (next + dir + win_live) % win_live;
            if (list_show(next)) { id = next; break; }
        }
    }
    return id;
}

static int list_height(void) {
    int pad = UI_HI ? 62 : 28;
    int h = pad + list_count() * LIST_ITEM_H;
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
#define canvas_mouse_lock  (canvas_active->mouse_lock)
#define canvas_title     (canvas_active->title)

static u8 *fb;
static u32 *fb32;
static u32 pal32[256];

const u8 *gui_font8_glyph(u8 ch) {
    if (ch < 32u || ch > 126u)
        ch = (u8)'?';
    return gui_font_8x8[ch - 32u];
}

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
static int menu_sel = -1;
static int list_open;
static int vol_open;
static int vol_drag;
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
void gui_desktop_theme(int t);
static int icon_sel = -1;
static int desktop_theme;
static int canvas_slot_for_window(int id);
static char clipboard[4096];
static int clipboard_len;
static int sel_id = -1;
static int sel_active;
static int sel_dragging;
static int sel_r0, sel_c0, sel_r1, sel_c1;
static u32 sel_last_tick;
static int sel_last_win = -1, sel_last_r, sel_last_c;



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
static int prev_menu_open, prev_list_open, prev_ctx_open, prev_vol_open;
static unsigned int prev_vol_val, prev_vol_muted;
static int prev_menu_sel = -1;
static int prev_list_sel;
static int prev_list_y, prev_list_h, prev_win_live;
static int prev_ctx_x, prev_ctx_y, prev_ctx_count;
static int prev_snap_mode;
static int prev_desktop_theme;
static int prev_clock_ok;
static char prev_clock[6];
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
        mark_rect(scr_w - 160, TASKBAR_Y, 160, TASKBAR_H);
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
    const u8 *glyph = gui_font8_glyph((u8)ch);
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
static void two_digits(char *out, int value) {
    out[0] = (char)('0' + (value / 10) % 10);
    out[1] = (char)('0' + value % 10);
}

static void update_clock(int force) {
    if (!force && rtc_valid && (u32)(ticks - rtc_last_tick) < 50)
        return;
    rtc_last_tick = ticks;
    rtc_valid = 1;
    struct kernel_rtc r;
    kernel_rtc_read(&r);

    two_digits(&clock_hm[0], (int)r.hour);
    clock_hm[2] = ':';
    two_digits(&clock_hm[3], (int)r.minute);
    clock_hm[5] = 0;

    two_digits(&clock_hms[0], (int)r.hour);
    clock_hms[2] = ':';
    two_digits(&clock_hms[3], (int)r.minute);
    clock_hms[5] = ':';
    two_digits(&clock_hms[6], (int)r.second);
    clock_hms[8] = 0;

    two_digits(&date_str[0], (int)(r.year / 100u));
    two_digits(&date_str[2], (int)(r.year % 100u));
    date_str[4] = '-';
    two_digits(&date_str[5], (int)r.month);
    date_str[7] = '-';
    two_digits(&date_str[8], (int)r.day);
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
static void send_to_back(int id) {
    int pos = -1;
    for (int i = 0; i < win_live; i++) {
        if (zorder[i] == id) { pos = i; break; }
    }
    if (pos <= 0)
        return;
    for (int i = pos; i > 0; i--)
        zorder[i] = zorder[i - 1];
    zorder[0] = id;
    mark_window(id);
}

static void bring_front(int id) {
    if (id >= 0 && id < win_live && (wins[id].flags & GUI_CANVAS_DESKTOP))
        return;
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

/* Forward declarations: these need canvas_push_event(), which is defined
 * further down next to the canvas queue. */
static void canvas_notify_focus(struct canvas_state *cs, int gained);
static void canvas_notify_capture_lost(struct canvas_state *cs);
static void canvas_release_keys(struct canvas_state *cs);
static int canvas_fullscreen_slot(void);
static void canvas_set_fullscreen_window(int id, int on);
static int canvas_fullscreen_geom(const struct canvas_state *cs,
                                  int *ox, int *oy, int *scale);

static void canvas_mouse_clear(struct canvas_state *cs, int notify) {
    if (!cs->mouse_lock)
        return;
    cs->mouse_lock = 0;
    if (notify)
        canvas_notify_capture_lost(cs);
    gui_mark_cursor_dirty();
}

/* Drop a relative-mouse grab.  The cursor was hidden while grabbed, so any
 * change of grab state has to repaint the saved cursor rectangle. */
static void canvas_mouse_unlock_all(int notify) {
    for (int i = 0; i < canvas_live; i++)
        canvas_mouse_clear(&canvases[i], notify);
}

static void canvas_mouse_unlock_window(int wid, int notify) {
    for (int i = 0; i < canvas_live; i++)
        if (canvases[i].win_id == wid)
            canvas_mouse_clear(&canvases[i], notify);
}

/* Called before focus_win changes: the old canvas loses focus, so give it a
 * FOCUS(0), release every key it still thinks is held, then report a mouse
 * grab loss. */
static void canvas_focus_leave(void) {
    int old = canvas_slot_for_window(focus_win);
    if (old >= 0) {
        if (canvases[old].fs_active)
            canvas_set_fullscreen_window(focus_win, 0);
        if (canvases[old].open) {
            canvas_active = &canvases[old];
            canvas_notify_focus(&canvases[old], 0);
            canvas_release_keys(&canvases[old]);
            canvas_mouse_clear(&canvases[old], 1);
        }
    }
    /* Clear stale grabs that no longer belong to the focused window. */
    canvas_mouse_unlock_all(0);
}

static int canvas_slot_for_handle(u32 h, u32 pid);
extern u32 kernel_current_pid(void);
extern u32 kernel_current_modal_handle(void);

static int canvas_handle_descends_pid(u32 h, u32 ancestor, u32 pid) {
    for (int depth = 0; h && depth < 8; depth++) {
        if (h == ancestor)
            return 1;
        int s = canvas_slot_for_handle(h, pid);
        if (s < 0)
            break;
        h = canvases[s].parent;
    }
    return 0;
}

extern u32 kernel_modal_for_pid(u32 pid);

static int modal_slot_for_owner(u32 pid) {
    u32 h = kernel_modal_for_pid(pid);
    if (h == 0u)
        return -1;
    return canvas_slot_for_handle(h, pid);
}

static int hit_window_id(int hit) {
    if (hit >= HIT_TITLE_BASE && hit < HIT_TITLE_BASE + win_live)
        return hit - HIT_TITLE_BASE;
    if (hit >= HIT_BODY_BASE && hit < HIT_BODY_BASE + win_live)
        return hit - HIT_BODY_BASE;
    if (hit >= HIT_SCROLL_BASE && hit < HIT_SCROLL_BASE + win_live)
        return hit - HIT_SCROLL_BASE;
    if (hit >= HIT_CLOSE_BASE && hit < HIT_CLOSE_BASE + win_live)
        return hit - HIT_CLOSE_BASE;
    if (hit >= HIT_MIN_BASE && hit < HIT_MIN_BASE + win_live)
        return hit - HIT_MIN_BASE;
    if (hit >= HIT_MAX_BASE && hit < HIT_MAX_BASE + win_live)
        return hit - HIT_MAX_BASE;
    if (hit >= HIT_RESIZE_BASE && hit < HIT_RESIZE_BASE + win_live * 9) {
        int id = (hit - HIT_RESIZE_BASE) / 9;
        if (id >= 0 && id < win_live)
            return id;
    }
    if (hit >= HIT_TB_WINDOW_BASE && hit < HIT_TB_WINDOW_BASE + win_live)
        return hit - HIT_TB_WINDOW_BASE;
    return -1;
}

static int window_blocked_by_modal(int id) {
    if (id < 0 || id >= win_live)
        return 0;
    int ts = canvas_slot_for_window(id);
    if (ts < 0 || !canvases[ts].open)
        return 0; /* consoles/desktop are not app-modal targets */
    u32 owner = canvases[ts].owner_pid;
    int ms = modal_slot_for_owner(owner);
    if (ms < 0 || ms == ts)
        return 0;
    if (canvases[ms].win_id == id)
        return 0;
    return !canvas_handle_descends_pid(canvases[ts].handle,
                                      canvases[ms].handle, owner);
}

static void gui_lock(void);
static void gui_unlock(void);

static void focus_window(int id) {
    if (id < 0 || id >= win_live)
        return;
    gui_lock();
    int ts0 = canvas_slot_for_window(id);
    if (ts0 >= 0) {
        u32 owner = canvases[ts0].owner_pid;
        int ms = modal_slot_for_owner(owner);
        if (ms >= 0) {
            u32 target = canvases[ts0].handle;
            u32 modal = canvases[ms].handle;
            if (!canvas_handle_descends_pid(target, modal, owner))
                id = canvases[ms].win_id;
        }
    }
    int was_fs = canvas_fullscreen_slot() >= 0;
    if (focus_win != id)
        canvas_focus_leave();
    wins[id].visible = 1;
    wins[id].minimized = 0;
    focus_win = id;
    bring_front(id);
    int ci = console_index_for_window(id);
    if (ci >= 0) {
        sys_output = &consoles[ci];
        last_console = ci;
    }
    int slot = canvas_slot_for_window(id);
    if (slot >= 0 && canvases[slot].open) {
        canvas_active = &canvases[slot];
        if (wins[id].flags & GUI_CANVAS_FULLSCREEN)
            canvas_set_fullscreen_window(id, 1);
        canvas_notify_focus(canvases + slot, 1);
    }
    if (was_fs != (canvas_fullscreen_slot() >= 0))
        gui_mark_dirty();
    gui_unlock();
}

int gui_focused_console(void) {
    int ci = console_index_for_window(focus_win);
    return ci >= 0 ? ci : last_console;
}

int gui_runtime_keyboard_wanted(void) {
    if (ctx_open || menu_open || list_open || vol_open)
        return 1;
    int ci = canvas_slot_for_window(focus_win);
    if (ci >= 0)
        return canvases[ci].open &&
               (canvases[ci].key_capture || canvases[ci].mouse_lock);
    return 0;
}

extern u32 kernel_current_pid(void);
extern u32 kernel_current_canvas_handle(void);
extern void kernel_free_pages_ptr(void *p, u32 pages);

static int canvas_slot_for_window(int id) {
    for (int i = 0; i < canvas_live; i++)
        if (canvases[i].win_id == id)
            return i;
    return -1;
}

static int canvas_slot_for_owner(u32 pid) {
    /* Legacy default canvas only: v2 windows carry a handle and must never be
     * reused/reset by an old minios_canvas_open()/close() call. */
    for (int i = 0; i < canvas_live; i++)
        if (canvases[i].open && canvases[i].owner_pid == pid &&
            canvases[i].handle == 0u)
            return i;
    return -1;
}

/* v2.1 handle -> slot.  A handle is (gen << 16) | (slot + 1); slot 0 is
 * valid, so 0 is never a handle. */
static int canvas_slot_for_handle(u32 h, u32 pid) {
    if (h == 0u || h == 0xFFFFFFFFu)
        return -1;
    u32 s = (h & 0xFFFFu) - 1u;
    u16 g = (u16)(h >> 16);
    if (s >= (u32)canvas_live || g == 0u)
        return -1;
    if (!canvases[s].open || canvases[s].gen != g)
        return -1;
    if (canvases[s].handle != h)
        return -1;
    if (canvases[s].owner_pid != pid)
        return -1;
    return (int)s;
}

/* Kernel bind validation: current task may only bind its own live canvas. */
int gui_canvas_handle_ok(u32 h) {
    u32 pid = kernel_current_pid();
    if (h == 0u)
        return 1;
    return canvas_slot_for_handle(h, pid) >= 0;
}

static void canvas_close_slot(int slot, int notify);
static void canvas_free_bufs(int slot) {
    if (slot < 0 || slot >= canvas_live)
        return;
    struct canvas_state *cs = &canvases[slot];
    if (cs->refs) {
        gui_contract_fail(3);
        return;
    }
    if (cs->buf)
        kernel_free_pages_ptr(cs->buf, cs->buf_pages);
    if (cs->back)
        kernel_free_pages_ptr(cs->back, cs->buf_pages);
    cs->buf = cs->back = cs->target = 0;
    cs->buf_w = cs->buf_h = 0;
    cs->buf_pages = 0;
    cs->batch = 0;
}

static u32 gui_irq_save(void);
static void gui_irq_restore(u32 flags);
static void gui_lock(void);
static void gui_unlock(void);

/* Release one compositor/draw borrow.  When the last borrow goes away after
 * close, the buffers are safe to free. */
static void canvas_put(int slot) {
    if (slot < 0 || slot >= canvas_live)
        return;
    u32 flags = gui_irq_save();
    struct canvas_state *cs = &canvases[slot];
    if (cs->refs)
        cs->refs--;
    else
        gui_contract_fail(3);
    gui_irq_restore(flags);
}

/* Close/exit paths only mark the slot closed; page frees happen here in task
 * 0 context, never in IRQ context. */
/* Kernel-internal synchronous reclaim (selftest/diagnostic syscall context).
 * IF=0 means task0 cannot compose concurrently; only closed, unborrowed slots
 * are freed.  Normal application teardown still goes through the task0 path. */
void gui_reap_closed_now(void) {
    for (int i = 0; i < canvas_live; i++) {
        struct canvas_state *cs = &canvases[i];
        if (cs->open || cs->refs != 0 || (!cs->buf && !cs->back))
            continue;
        gui_lock();
        if (cs->reaping || cs->open || cs->refs != 0) {
            gui_unlock();
            continue;
        }
        cs->reaping = 1;
        gui_unlock();
        canvas_free_bufs(i);
        gui_lock();
        cs->reaping = 0;
        gui_unlock();
    }
}

void gui_reap_canvases(void) {
    extern int kernel_current_task_slot(void);
    if (kernel_current_task_slot() != 0) {
        gui_contract_fail(4);
        return;
    }
    for (int i = 0; i < canvas_live; i++) {
        if (canvases[i].deferred_close && canvases[i].open)
            canvas_close_slot(i, 0);
    }
    for (int i = 0; i < canvas_live; i++) {
        struct canvas_state *cs = &canvases[i];
        if (cs->open || cs->refs != 0 || (!cs->buf && !cs->back))
            continue;
        gui_lock();
        if (cs->reaping || cs->open || cs->refs != 0) {
            gui_unlock();
            continue;
        }
        cs->reaping = 1;
        gui_unlock();
        canvas_free_bufs(i);
        gui_lock();
        cs->reaping = 0;
        gui_unlock();
    }
}

static int canvas_fullscreen_slot(void) {
    if (focus_win < 0 || focus_win >= win_live)
        return -1;
    int s = canvas_slot_for_window(focus_win);
    if (s < 0 || !canvases[s].open || !canvases[s].fs_active)
        return -1;
    struct window *w = &wins[focus_win];
    if (!w->visible || w->minimized ||
        !(w->flags & GUI_CANVAS_FULLSCREEN))
        return -1;
    return s;
}

/* Largest integer scale that fits, with the scaled image centered. */
static int canvas_fullscreen_geom(const struct canvas_state *cs,
                                  int *ox, int *oy, int *scale) {
    if (!cs || cs->w <= 0 || cs->h <= 0)
        return 0;
    int sx = scr_w / cs->w;
    int sy = scr_h / cs->h;
    int s = (sx < sy) ? sx : sy;
    if (s < 1)
        s = 1;
    if (ox) *ox = (scr_w - cs->w * s) / 2;
    if (oy) *oy = (scr_h - cs->h * s) / 2;
    if (scale) *scale = s;
    return 1;
}

/* Fullscreen is a window-layout state: save the normal rect when entering and
 * put it back on focus loss / close, so the background desktop is not left
 * looking at a screen-sized invisible window. */
static void canvas_set_fullscreen_window(int id, int on) {
    int slot = canvas_slot_for_window(id);
    if (slot < 0)
        return;
    struct canvas_state *cs = &canvases[slot];
    struct window *w = &wins[id];
    if (on) {
        if (!(w->flags & GUI_CANVAS_FULLSCREEN) || cs->fs_active)
            return;
        cs->fs_x = w->x;
        cs->fs_y = w->y;
        cs->fs_w = w->w;
        cs->fs_h = w->h;
        cs->fs_maximized = w->maximized;
        cs->fs_active = 1;
        w->x = 0;
        w->y = 0;
        w->w = scr_w;
        w->h = scr_h;
        w->maximized = 0;
    } else if (cs->fs_active) {
        w->x = cs->fs_x;
        w->y = cs->fs_y;
        w->w = cs->fs_w;
        w->h = cs->fs_h;
        w->maximized = cs->fs_maximized;
        cs->fs_active = 0;
    }
}

/* A mouse grab is only honoured for the focused canvas.  Focus changes clear
 * the flag (see focus_window), so a background app can never keep grabbing. */
static int canvas_mouse_lock_slot(void) {
    int s = canvas_slot_for_window(focus_win);
    if (s >= 0 && canvases[s].open && canvases[s].mouse_lock)
        return s;
    return -1;
}

int gui_canvas_mouse_locked(void) {
    return canvas_mouse_lock_slot() >= 0;
}

static int __attribute__((unused)) canvas_first_window(void) {
    for (int i = 0; i < canvas_live; i++)
        if (canvases[i].open)
            return canvases[i].win_id;
    return -1;
}

static int canvas_alloc_slot(void) {
    for (int i = 0; i < canvas_live; i++) {
        if (!canvases[i].open && canvases[i].owner_pid == 0 &&
            canvases[i].refs == 0 && !canvases[i].reaping &&
            !canvases[i].buf && !canvases[i].back) {
            /* Reuse a fully reclaimed slot only.  A closed slot with buffers is
             * left for gui_reap_canvases() in task 0; a syscall must never free
             * pages while the compositor may still hold a borrow. */
            struct canvas_state *cs = &canvases[i];
            u16 gen = cs->gen;
            int wid = cs->win_id;
            for (u32 k = 0; k < sizeof(*cs); k++)
                ((u8 *)cs)[k] = 0;
            cs->gen = gen;
            cs->win_id = wid;
            cs->w = UI_HI ? 480 : ((scr_w >= 640) ? 300 : 180);
            cs->h = UI_HI ? 320 : ((scr_w >= 640) ? 200 : 120);
            return i;
        }
    }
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

static int canvas_current_slot_only(void) {
    u32 h = kernel_current_canvas_handle();
    int s;
    if (h) {
        s = canvas_slot_for_handle(h, kernel_current_pid());
        if (s < 0)
            return -1;
    } else {
        s = canvas_slot_for_owner(kernel_current_pid());
        if (s < 0)
            return -1;
    }
    return s;
}

static int canvas_current_slot(void) {
    int s = canvas_current_slot_only();
    if (s < 0)
        return -1;
    canvas_active = &canvases[s];
    return s;
}

int gui_canvas_keyboard(void) {
    int s = canvas_slot_for_window(focus_win);
    if (s < 0)
        return 0;
    return canvases[s].open && canvases[s].key_capture;
}

int gui_canvas_is_open(void) {
    for (int i = 0; i < canvas_live; i++)
        if (canvases[i].open)
            return 1;
    return 0;
}

int gui_canvas_capture_state(void) {
    int slot = canvas_current_slot_only();
    if (slot < 0)
        return 0;
    return (canvases[slot].key_capture ? GUI_CAPTURE_KEYBOARD : 0) |
           (canvases[slot].mouse_lock ? GUI_CAPTURE_MOUSE : 0);
}

void gui_canvas_capture(int flags) {
    int slot = canvas_current_slot_only();
    if (slot < 0)
        return;
    gui_lock();
    struct canvas_state *cs = &canvases[slot];
    if (!cs->open) {
        gui_unlock();
        return;
    }
    int old_lock = cs->mouse_lock;
    int old_keys = cs->key_capture;
    int new_lock = ((flags & GUI_CAPTURE_MOUSE) != 0) &&
                   (cs->win_id == focus_win);
    cs->key_capture = (flags & GUI_CAPTURE_KEYBOARD) ? 1 : 0;
    if (old_keys && !cs->key_capture)
        canvas_release_keys(cs);
    int changed = 0;
    if (new_lock) {
        for (int i = 0; i < canvas_live; i++) {
            if (&canvases[i] != cs && canvases[i].mouse_lock) {
                canvas_mouse_clear(&canvases[i], 1);
                changed = 1;
            }
        }
    }
    cs->mouse_lock = new_lock;
    if (old_lock != new_lock || changed)
        gui_mark_cursor_dirty();
    gui_unlock();
}

static void focus_fallback(void) {
    int fallback = -1;
    for (int i = win_live - 1; i >= 0; i--) {
        int id = zorder[i];
        if (!wins[id].visible || (wins[id].flags & GUI_CANVAS_DESKTOP))
            continue;
        /* Tool windows created with NO_FOCUS must not steal keyboard focus
         * when a modal/find/confirm window closes. */
        if (wins[id].flags & GUI_WIN_NO_FOCUS) {
            if (fallback < 0)
                fallback = id;
            continue;
        }
        focus_window(id);
        return;
    }
    if (fallback >= 0) {
        focus_window(fallback);
        return;
    }
    canvas_focus_leave();
    focus_win = -1;
}

static void hide_window(int id) {
    int slot = canvas_slot_for_window(id);
    if (slot >= 0 && canvases[slot].fs_active) {
        canvas_set_fullscreen_window(id, 0);
        gui_mark_dirty();
    }
    canvas_mouse_unlock_window(id, 1);
    mark_window(id);
    wins[id].visible = 0;
    wins[id].minimized = 0;
    if (drag_win == id) drag_win = -1;
    if (resize_win == id) resize_win = -1;
    if (focus_win == id)
        focus_fallback();
    mark_taskbar();
}

static void minimize_window(int id) {
    int slot = canvas_slot_for_window(id);
    if (slot >= 0 && canvases[slot].fs_active) {
        canvas_set_fullscreen_window(id, 0);
        gui_mark_dirty();
    }
    canvas_mouse_unlock_window(id, 1);
    mark_window(id);
    wins[id].visible = 0;
    wins[id].minimized = 1;
    if (drag_win == id) drag_win = -1;
    if (resize_win == id) resize_win = -1;
    if (focus_win == id)
        focus_fallback();
    mark_taskbar();
}

extern void *kernel_alloc_pages_zero(u32 pages);
extern void kernel_free_pages_ptr(void *p, u32 pages);

static u32 gui_irq_save(void) {
    u32 flags;
    __asm__ __volatile__("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static void gui_irq_restore(u32 flags) {
    __asm__ __volatile__("pushl %0; popfl" : : "r"(flags) : "memory");
}

/* Recursive IRQ-off lock for window table / event queue / focus state.  It is
 * a leaf lock: never sleep, allocate, free pages or copy user memory while
 * holding it. */
static int gui_lock_depth;
static u32 gui_lock_flags;

int gui_lock_depth_now(void) {
    return gui_lock_depth;
}

u32 gui_contract_error_count(void) {
    return gui_contract_errors;
}

static void gui_lock(void) {
    u32 flags;
    __asm__ __volatile__("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    if (gui_lock_depth >= 8)
        gui_contract_fail(8);
    if (gui_lock_depth++ == 0)
        gui_lock_flags = flags;
}

static void gui_unlock(void) {
    if (gui_lock_depth <= 0) {
        gui_contract_fail(9);
        return;
    }
    if (--gui_lock_depth == 0)
        gui_irq_restore(gui_lock_flags);
}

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
    u32 flags = gui_irq_save();
    struct window *old_w = wins;
    int *old_z = zorder;
    int old_cap = win_cap;
    for (int i = 0; i < win_live; i++) {
        nw[i] = wins[i];
        nz[i] = zorder[i];
    }
    wins = nw;
    zorder = nz;
    win_cap = ncap;
    gui_irq_restore(flags);
    if (old_w) {
        u32 oldp = ((u32)(old_cap * sizeof(struct window)) + 4095u) / 4096u;
        kernel_free_pages_ptr(old_w, oldp);
    }
    if (old_z) {
        u32 oldp = ((u32)(old_cap * sizeof(int)) + 4095u) / 4096u;
        kernel_free_pages_ptr(old_z, oldp);
    }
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
    u32 flags = gui_irq_save();
    struct canvas_state *old_c = canvases;
    int old_cap = canvas_cap;
    int active_idx = (canvas_active && canvases) ? (int)(canvas_active - canvases) : -1;
    for (int i = 0; i < canvas_live; i++)
        nc[i] = canvases[i];
    canvases = nc;
    canvas_cap = ncap;
    for (int i = 0; i < canvas_live; i++)
        if (nc[i].win_id >= 0)
            wins[nc[i].win_id].title = nc[i].title;
    canvas_active = (active_idx >= 0) ? &canvases[active_idx] : &canvases[0];
    if (canvas_live > 0 &&
        (canvas_active < canvases || canvas_active >= canvases + canvas_live))
        gui_contract_fail(6);
    gui_irq_restore(flags);
    if (old_c) {
        u32 oldp = ((u32)(old_cap * sizeof(struct canvas_state)) + 4095u) / 4096u;
        kernel_free_pages_ptr(old_c, oldp);
    }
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



    win_live = WIN_SYS_COUNT;
    for (int i = 0; i < win_live; i++)
        zorder[i] = i;
    focus_win = WIN_C0;
}

/* -----------------------------------------------------------------------------
 * Terminal / shell
 * ----------------------------------------------------------------------------- */
static inline int term_phys(const struct console *c, int logical_row) {
    if (logical_row < 0)
        logical_row = 0;
    if (logical_row >= TERM_ROWS)
        logical_row = TERM_ROWS - 1;
    int r = c->head + logical_row;
    if (r >= TERM_ROWS)
        r -= TERM_ROWS;
    return r;
}

static void sel_normalize(int *sr0, int *sc0, int *sr1, int *sc1) {
    int r0 = sel_r0, c0 = sel_c0, r1 = sel_r1, c1 = sel_c1;
    if (r0 > r1 || (r0 == r1 && c0 > c1)) {
        int tr = r0, tc = c0;
        r0 = r1; c0 = c1;
        r1 = tr; c1 = tc;
    }
    *sr0 = r0; *sc0 = c0;
    *sr1 = r1; *sc1 = c1;
}

static int sel_row_cols(const struct console *c, int r,
                        int sr0, int sc0, int sr1, int sc1,
                        int *c0, int *c1) {
    if (r < sr0 || r > sr1)
        return 0;
    *c0 = (r == sr0) ? sc0 : 0;
    *c1 = (r == sr1) ? sc1 : (c->cols - 1);
    if (*c0 < 0) *c0 = 0;
    if (*c1 >= c->cols) *c1 = c->cols - 1;
    return *c0 <= *c1;
}

static void sel_clear(void) {
    if (sel_id >= 0) {
        struct console *sc = console_for_window(sel_id);
        if (sc)
            mark_console_rect(sc);
    }
    sel_id = -1;
    sel_active = 0;
    sel_dragging = 0;
}

static void term_copy_selection(const struct console *c) {
    if (!c || !sel_active || sel_id != c->win_id)
        return;
    int sr0, sc0, sr1, sc1;
    sel_normalize(&sr0, &sc0, &sr1, &sc1);
    if (sr0 < 0) sr0 = 0;
    if (sr1 >= c->n) sr1 = c->n - 1;
    if (sr0 > sr1) {
        clipboard_len = 0;
        clipboard[0] = 0;
        return;
    }
    int max_len = (int)sizeof(clipboard) - 1;
    clipboard_len = 0;
    for (int r = sr0; r <= sr1 && clipboard_len < max_len; r++) {
        int c0, c1;
        if (!sel_row_cols(c, r, sr0, sc0, sr1, sc1, &c0, &c1))
            continue;
        int pr = term_phys(c, r);
        int last = c1;
        while (last >= c0) {
            char ch = c->term[pr][last];
            if (ch != 0 && ch != ' ')
                break;
            last--;
        }
        for (int col = c0; col <= last && clipboard_len < max_len; col++) {
            char ch = c->term[pr][col];
            clipboard[clipboard_len++] = ch ? ch : ' ';
        }
        if (r < sr1 && clipboard_len < max_len)
            clipboard[clipboard_len++] = '\n';
    }
    clipboard[clipboard_len] = 0;
}

static void term_copy_line(const struct console *c) {
    if (!c || c->cur < 0 || c->cur >= c->n)
        return;
    const char *row = c->term[term_phys(c, c->cur)];
    if (row[0] == 'C' && row[1] == ':' && row[2] == '\\' &&
        row[3] == '>' && row[4] == ' ')
        row += 5;
    int max_len = (int)sizeof(clipboard) - 1;
    clipboard_len = 0;
    while (clipboard_len < max_len && row[clipboard_len]) {
        clipboard[clipboard_len] = row[clipboard_len];
        clipboard_len++;
    }
    clipboard[clipboard_len] = 0;
}

static void term_paste(int cid) {
    extern void kernel_kbd_inject(int cid, const char *s);
    if (cid < 0 || cid >= console_count || clipboard_len <= 0)
        return;
    clipboard[clipboard_len] = 0;
    if (consoles[cid].scroll > 0) {
        consoles[cid].scroll = 0;
        mark_console_rect(&consoles[cid]);
    }
    kernel_kbd_inject(cid, clipboard);
}

void gui_console_on_input(int cid) {
    if (cid < 0 || cid >= console_count || !consoles)
        return;
    struct console *c = &consoles[cid];
    if (focus_win != c->win_id)
        return;
    if (c->scroll > 0) {
        c->scroll = 0;
        mark_console_rect(c);
    }
    if (sel_active && sel_id == c->win_id) {
        sel_active = 0;
        sel_dragging = 0;
        sel_id = -1;
        mark_console_rect(c);
    }
}

static int line_len(struct console *c, int index) {
    int pr = term_phys(c, index);
    int n = 0;
    while (n < TERM_COLS - 1 && c->term[pr][n])
        n++;
    return n;
}

static void term_clear(struct console *c) {
    mark_console_rect(c);
    c->head = 0;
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
    if (sel_id == c->win_id) {
        sel_id = -1;
        sel_active = 0;
        sel_dragging = 0;
    }
}

static void term_newline(struct console *c) {
    int was_scrolled = c->scroll > 0;
    if (c->n >= c->rows)
        mark_console_rect(c);
    else
        mark_cells(c, c->n, 0, c->cols);
    if (c->n < TERM_ROWS) {
        int pr = term_phys(c, c->n);
        for (int col = 0; col < TERM_COLS; col++) {
            c->term[pr][col] = 0;
            if (c->attrs)
                c->attrs[pr * TERM_COLS + col] = term_default_attr;
        }
        c->cur = c->n;
        c->n++;
    } else {
        c->head++;
        if (c->head >= TERM_ROWS)
            c->head -= TERM_ROWS;
        int pr = term_phys(c, TERM_ROWS - 1);
        for (int col = 0; col < TERM_COLS; col++) {
            c->term[pr][col] = 0;
            if (c->attrs)
                c->attrs[pr * TERM_COLS + col] = term_default_attr;
        }
        c->cur = TERM_ROWS - 1;
        if (sel_id == c->win_id && (sel_active || sel_dragging)) {
            sel_r0--;
            sel_r1--;
            if (sel_r0 < 0 && sel_r1 < 0) {
                sel_active = 0;
                sel_dragging = 0;
                sel_id = -1;
            } else {
                if (sel_r0 < 0) { sel_r0 = 0; sel_c0 = 0; }
                if (sel_r1 < 0) { sel_r1 = 0; sel_c1 = 0; }
            }
        }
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
    if (c->attrs && row >= 0 && row < TERM_ROWS && col >= 0 && col < TERM_COLS) {
        int pr = term_phys(c, row);
        c->attrs[pr * TERM_COLS + col] = attr;
    }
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
    /* Private-mode sequences (e.g. CSI ?25l / ?25h) are consumed silently. */
    if (c->ansi_len > 0 && (c->ansi_buf[0] == '?' || c->ansi_buf[0] == '<' ||
                            c->ansi_buf[0] == '=' || c->ansi_buf[0] == '>'))
        return 1;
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
            if (i < c->ansi_len || any || pn > 0) pn++;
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
        int top = c->n > c->rows ? c->n - c->rows : 0;
        int r = top + (p0 > 0 ? p0 - 1 : 0);
        int col = (p1 > 0) ? p1 - 1 : 0;
        if (r >= c->n) r = c->n - 1;
        if (r < 0) r = 0;
        if (col >= c->cols) col = c->cols - 1;
        if (col < 0) col = 0;
        c->cur = r;
        c->col = col;
        mark_console_rect(c);
    } else if (ch == 'K') {
        int pr = term_phys(c, c->cur);
        int start = (p0 == 2 || p0 == 1) ? 0 : c->col;
        int end = (p0 == 1) ? (c->col + 1) : TERM_COLS;
        if (end > TERM_COLS) end = TERM_COLS;
        mark_cells(c, c->cur, start, (p0 == 1) ? (c->col + 1) : c->cols);
        for (int i = start; i < end; i++) {
            c->term[pr][i] = 0;
            term_attr_put(c, c->cur, i, c->cur_attr);
        }
    } else if (ch == 'J') {
        if (p0 == 2 || p0 == 3) {
            term_clear(c);
        } else if (p0 == 1) {
            int top = c->n > c->rows ? c->n - c->rows : 0;
            for (int r = top; r <= c->cur && r < c->n; r++) {
                int pr = term_phys(c, r);
                int end = (r == c->cur) ? (c->col + 1) : TERM_COLS;
                if (end > TERM_COLS) end = TERM_COLS;
                for (int i = 0; i < end; i++) {
                    c->term[pr][i] = 0;
                    term_attr_put(c, r, i, c->cur_attr);
                }
            }
            mark_console_rect(c);
        } else {
            for (int r = c->cur; r < c->n; r++) {
                int pr = term_phys(c, r);
                int start = (r == c->cur) ? c->col : 0;
                for (int i = start; i < TERM_COLS; i++) {
                    c->term[pr][i] = 0;
                    term_attr_put(c, r, i, c->cur_attr);
                }
            }
            mark_console_rect(c);
        }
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
            if ((ch >= '0' && ch <= '9') || ch == ';' ||
                (c->ansi_len == 0 && (ch == '?' || ch == '<' || ch == '=' || ch == '>'))) {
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
            int pr = term_phys(c, c->cur);
            mark_cells(c, c->cur, c->col - 1, len);
            for (int i = c->col - 1; i < len - 1; i++) {
                c->term[pr][i] = c->term[pr][i + 1];
                if (c->attrs)
                    c->attrs[pr * TERM_COLS + i] = c->attrs[pr * TERM_COLS + i + 1];
            }
            c->term[pr][len > 0 ? len - 1 : 0] = 0;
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
    int pr = term_phys(c, c->cur);
    int len = line_len(c, c->cur);
    mark_cells(c, c->cur, min_i(c->col, len),
               insert && c->col < len ? len + 1 : c->col + 1);
    if (insert && c->col < len && len < TERM_COLS - 2) {
        for (int i = len; i > c->col; i--) {
            c->term[pr][i] = c->term[pr][i - 1];
            if (c->attrs)
                c->attrs[pr * TERM_COLS + i] = c->attrs[pr * TERM_COLS + i - 1];
        }
        c->term[pr][len + 1] = 0;
    } else if (c->col > len) {
        for (int i = len; i < c->col; i++) {
            c->term[pr][i] = ' ';
            term_attr_put(c, c->cur, i, term_default_attr);
        }
    }
    c->term[pr][c->col] = ch;
    term_attr_put(c, c->cur, c->col, c->cur_attr);
    c->col++;
    if (c->col >= len)
        c->term[pr][c->col] = 0;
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
    u32 flags = gui_irq_save();
    u8 *old_a = term_attrs;
    u32 old_bytes = (u32)term_attrs_cap * TERM_ROWS * TERM_COLS;
    if (old_a) {
        for (u32 i = 0; i < old_bytes; i++)
            na[i] = old_a[i];
    }
    term_attrs = na;
    term_attrs_cap = ncap;
    for (int i = 0; i < console_count; i++)
        consoles[i].attrs = term_attrs + i * TERM_ROWS * TERM_COLS;
    gui_irq_restore(flags);
    if (old_a)
        kernel_free_pages_ptr(old_a, (old_bytes + 4095u) / 4096u);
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
    u32 flags = gui_irq_save();
    struct console *old_c = consoles;
    int old_cap = console_cap;
    int sys_idx = (sys_output && consoles) ? (int)(sys_output - consoles) : -1;
    for (int i = 0; i < console_count; i++)
        nc[i] = consoles[i];
    consoles = nc;
    console_cap = ncap;
    for (int i = 0; i < console_count; i++)
        if (consoles[i].win_id >= 0)
            wins[consoles[i].win_id].title = consoles[i].title;
    if (sys_idx >= 0 && sys_idx < console_count)
        sys_output = &consoles[sys_idx];
    gui_irq_restore(flags);
    if (old_c)
        kernel_free_pages_ptr(old_c,
            ((u32)(old_cap * sizeof(struct console)) + 4095u) / 4096u);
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
    if (console_count >= 32)
        return 0;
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
    extern int kernel_spawn_desktop(void);
    extern u32 kernel_free_frames(void);
    if (console_count <= 0)
        return;
    if (UI_HI && !safe_mode && kernel_free_frames() >= 4096u)
        (void)kernel_spawn_desktop();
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
        gui_shell_exec("files");
    else if (which == 1)
        gui_shell_exec("settings system");
    else if (which == 2)
        gui_shell_exec("settings about");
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
        run_module("D:/MODTEST.BIN");
    } else if (starts_with(line, "mod ")) {
        extern int run_module(const char *name);
        run_module(line + 4);
    } else if (streq(line, "big512")) {
        extern int run_user_module(const char *name);
        if (!run_user_module("D:/BIG512.BIN"))
            term_puts(c, "big512 failed.\n");
    } else if (streq(line, "utest")) {
        extern int run_user_module(const char *name);
        run_user_module("D:/UMTEST.BIN");
    } else if (streq(line, "uargs")) {
        extern int run_user_module_args(const char *name, int argc,
                                        const char *const *argv);
        static const char *args[2] = { "alpha", "beta" };
        if (!run_user_module_args("D:/BIGARG.BIN", 2, args))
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
        list_sel = list_show(focus_win) ? focus_win : list_first();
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
        gui_shell_exec("settings system");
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

static void draw_icons(void) {
    if (UI_HI) return;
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
        /* reclaim the closed slot before the next iteration so 16 MiB boots
         * do not accumulate three full buffers. */
        gui_reap_closed_now();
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
            u32 col = (desktop_theme == 1) ? 0x00181D28u
                    : (desktop_theme == 2) ? 0x00E4ECF5u
                    : (desktop_theme == 3) ? 0x00008080u
                                           : 0x00132A4Fu;
            fill_rect32(0, 0, scr_w, h, col);
        } else {
            u8 col = (desktop_theme == 1) ? COL_DARK_WIN
                   : (desktop_theme == 2) ? COL_CARD_BG
                   : (desktop_theme == 3) ? 3
                                          : COL_WP_MID1;
            fill_rect(0, 0, scr_w, h, col);
        }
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
    if (wins[id].flags & GUI_CANVAS_DESKTOP)
        return 0;
    if (wins[id].flags & (GUI_WIN_TOOL | GUI_WIN_DIALOG | GUI_WIN_POPUP |
                          GUI_WIN_MODAL | GUI_WIN_NO_TASKBAR))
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
    int lim = UI_HI ? 12 : 8;
    int full = 0;
    while (s && s[full] && full <= lim)
        full++;
    if (full <= lim) {
        for (int i = 0; i < full; i++)
            buf[i] = s[i];
        buf[full] = 0;
        return full;
    }
    int keep = (lim >= 4) ? (lim - 2) : lim;
    for (int i = 0; i < keep; i++)
        buf[i] = s[i];
    if (lim >= 4) {
        buf[keep] = '.';
        buf[keep + 1] = '.';
        buf[keep + 2] = 0;
        return keep + 2;
    }
    buf[keep] = 0;
    return keep;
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
    struct audio_info ai;
    sb16_get_info(&ai);
    if (UI_HI) {
        int dx = 166;
        int limit = scr_w - (ai.present ? 168 : 140);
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
    int limit = scr_w - (ai.present ? 78 : 60);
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

static int vol_w(void) { return UI_HI ? 172 : 136; }
static int vol_h(void) { return UI_HI ? 84 : 52; }
static int vol_x(void) { return scr_w - vol_w() - (UI_HI ? 8 : 4); }
static int vol_y(void) { return TASKBAR_Y - vol_h() - (UI_HI ? 6 : 2); }

static void mark_vol_area(void) {
    int vx = vol_x(), vy = vol_y(), vw = vol_w(), vh = vol_h();
    mark_rect(vx - 1, vy - 1, vw + SHADOW_PX + 2, vh + SHADOW_PX + 2);
}

static void draw_speaker_icon(int x, int y, unsigned int vol, unsigned int muted, u8 fg) {
    /* Compact 14x12 speaker glyph */
    fill_rect(x + 1, y + 4, 3, 4, fg);
    fill_rect(x + 4, y + 3, 2, 6, fg);
    fill_rect(x + 6, y + 2, 2, 8, fg);
    if (muted || vol == 0u) {
        u8 xc = 4; /* red X */
        for (int i = 0; i < 5; i++) {
            fill_rect(x + 9 + i, y + 3 + i, 1, 1, xc);
            fill_rect(x + 13 - i, y + 3 + i, 1, 1, xc);
        }
    } else {
        fill_rect(x + 10, y + 4, 1, 4, fg);
        if (vol >= 128u) {
            fill_rect(x + 12, y + 2, 1, 8, fg);
        }
    }
}

static void vol_apply_from_x(int mx) {
    int vx = vol_x(), vw = vol_w();
    int sx = vx + (UI_HI ? 14 : 10);
    int sw = vw - (UI_HI ? 28 : 20);
    int rel = mx - sx;
    if (rel < 0) rel = 0;
    if (rel > sw) rel = sw;
    unsigned int v = (unsigned int)((rel * 255 + sw / 2) / sw);
    (void)sb16_ctl(4u, 0u);
    (void)sb16_ctl(3u, v);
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

        taskbar_button(52, ty + 1, 50, "Sys", HIT_TB_SYS, 0);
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
        struct audio_info ai;
        sb16_get_info(&ai);
        if (ai.present) {
            int vp = vol_open || is_pressed(HIT_TB_VOL);
            classic_bevel(scr_w - 106, ty + 5, 26, TASKBAR_H - 9, vp);
            draw_speaker_icon(scr_w - 100 + (vp ? 1 : 0), ty + 13 + (vp ? 1 : 0),
                              ai.volume, ai.muted, 0);
        }
        int cpress = is_pressed(HIT_TB_CLOCK);
        classic_bevel(scr_w - 76, ty + 5, 70, TASKBAR_H - 9, 1);
        if (cpress)
            fill_rect(scr_w - 74, ty + 7, 66, TASKBAR_H - 13, 8);
        text(scr_w - 60, ty + 11, clock_hm, cpress ? 15 : 0);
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

        taskbar_button(50, ty + 1, 52, "Sys", HIT_TB_SYS, 0);
        taskbar_button(104, ty + 1, 56, "Wins", HIT_TB_WIN, list_open);

        struct audio_info ai;
        sb16_get_info(&ai);
        int dx = 166;
        int limit = scr_w - (ai.present ? 168 : 140);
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

        /* Minimalist right tray: subtle RAM meter + speaker + clean clock */
        int rx = scr_w - (ai.present ? 156 : 126);
        fill_rect(rx, ty + 16, 44, 6, COL_TB_LINE);
        int fill = memory_bar;
        if (fill < 2) fill = 2;
        if (fill > 42) fill = 42;
        fill_rect(rx + 1, ty + 17, fill, 4, COL_ACCENT_HOV);
        if (ai.present) {
            int vx = scr_w - 106;
            int v_hov = inside(pointer_x, pointer_y, vx, ty + 1, 28, TASKBAR_H - 1);
            if (vol_open || is_pressed(HIT_TB_VOL))
                fill_rect(vx, ty + 1, 28, TASKBAR_H - 1, COL_TB_ACT);
            else if (v_hov)
                fill_rect(vx, ty + 1, 28, TASKBAR_H - 1, COL_TB_HOV);
            draw_speaker_icon(vx + 7, ty + 13, ai.volume, ai.muted,
                              (vol_open || v_hov) ? COL_ACCENT_HOV : 15);
            if (vol_open)
                fill_rect(vx + 5, ty + TASKBAR_H - 2, 18, 2, COL_ACCENT_HOV);
        }
        int c_hov = inside(pointer_x, pointer_y, scr_w - 76, ty + 1, 74, TASKBAR_H - 1);
        if (is_pressed(HIT_TB_CLOCK))
            fill_rect(scr_w - 76, ty + 1, 74, TASKBAR_H - 1, COL_TB_ACT);
        else if (c_hov)
            fill_rect(scr_w - 76, ty + 1, 74, TASKBAR_H - 1, COL_TB_HOV);
        text(scr_w - 64, ty + 11, clock_hm, 15);
        return;
    }

    fill_rect(0, ty, scr_w, 14, 7);
    fill_rect(0, ty, scr_w, 1, 15);
    fill_rect(0, ty + 1, scr_w, 1, 8);

    taskbar_button(2, ty + 2, 44, "Start", HIT_START, menu_open);
    taskbar_button(48, ty + 2, 50, "Sys", HIT_TB_SYS, 0);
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

    {
        struct audio_info ai;
        sb16_get_info(&ai);
        if (ai.present) {
            int vx = scr_w - 76;
            int vp = vol_open || is_pressed(HIT_TB_VOL);
            fill_rect(vx, ty + 2, 18, 10, 0);
            fill_rect(vx + 1, ty + 3, 16, 8, vp ? 1 : 15);
            text(vx + 5, ty + 3, ai.muted ? "x" : "V", vp ? 15 : 0);
        }
    }
    int cx = scr_w - 56;
    int cpress = is_pressed(HIT_TB_CLOCK);
    fill_rect(cx, ty + 2, 52, 10, 0);
    fill_rect(cx + 1, ty + 3, 50, 8, cpress ? 1 : 15);
    text(cx + 10, ty + 3, clock_hm, cpress ? 15 : 0);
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
            int dis = (bi == 1 && (w->flags & GUI_CANVAS_FIXED_SIZE));
            int pr = dis ? 0 : is_pressed(hits[bi]);
            classic_bevel(xs[bi], by, CAP_BTN_W - 4, bh, pr);
            title_icon_col(kinds[bi], xs[bi] - 2 + (pr ? 1 : 0), w->y + 1 + (pr ? 1 : 0),
                           bi == 1 ? w->maximized : 0, dis ? 8 : 0);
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

        if (!(w->flags & GUI_CANVAS_FIXED_SIZE)) {
            if (is_pressed(HIT_MAX_BASE + id) ||
                inside(pointer_x, pointer_y, max_x, by, CAP_BTN_W, CAP_BTN_H))
                fill_rect(max_x, by, CAP_BTN_W, CAP_BTN_H, hov_bg);
            title_icon_col(0, max_x, by, w->maximized, tfg);
        }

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
    int start = first_console_row(c);
    int sr0 = 0, sc0 = 0, sr1 = 0, sc1 = 0;
    int has_sel = sel_active && sel_id == c->win_id;
    if (has_sel)
        sel_normalize(&sr0, &sc0, &sr1, &sc1);
    int rh = UI_ROW_H;
    int px0 = c->x + TERM_PAD_X;
    for (int r = 0; r < c->rows; r++) {
        int idx = start + r;
        if (idx < 0 || idx >= c->n)
            continue;
        int cy = c->y + TEXT_DY + r * rh;
        if (cy + rh < clip_y0 || cy >= clip_y1)
            continue;
        int pr = term_phys(c, idx);
        int rc0 = 0, rc1 = -1;
        int row_sel = has_sel && sel_row_cols(c, idx, sr0, sc0, sr1, sc1, &rc0, &rc1);
        for (int col = 0; col < c->cols; col++) {
            int cx = px0 + col * 8;
            if (cx + 8 < clip_x0 || cx >= clip_x1)
                continue;
            u8 attr = c->attrs ? c->attrs[pr * TERM_COLS + col] : term_default_attr;
            char ch = c->term[pr][col];
            int inv = row_sel && col >= rc0 && col <= rc1;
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

static int canvas_content_x(const struct window *w) {
    return (w->flags & GUI_CANVAS_DESKTOP) ? w->x : (w->x + 2);
}
static int canvas_content_y(const struct window *w) {
    return (w->flags & GUI_CANVAS_DESKTOP) ? w->y : (w->y + TITLE_H);
}
static int canvas_content_w(const struct window *w) {
    return (w->flags & GUI_CANVAS_DESKTOP) ? w->w : (w->w - 4);
}
static int canvas_content_h(const struct window *w) {
    return (w->flags & GUI_CANVAS_DESKTOP) ? w->h : (w->h - TITLE_H - 2);
}

static void draw_canvas(int id) {
    int slot = canvas_slot_for_window(id);
    if (slot < 0)
        return;
    struct canvas_state *cs = &canvases[slot];
    struct window *w = &wins[id];
    if (!cs->open || cs->reaping)
        return;
    u32 borrow = gui_irq_save();
    cs->refs++;
    gui_irq_restore(borrow);
    if (!(w->flags & GUI_CANVAS_DESKTOP))
        window_frame(id);
    int cx = canvas_content_x(w);
    int cy = canvas_content_y(w);
    clip_set(cx, cy, min_i(cs->w, canvas_content_w(w)),
             min_i(cs->h, canvas_content_h(w)));
    if (!cs->buf) {
        fill_rect(cx, cy, cs->w, cs->h, 0);
        canvas_put(slot);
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
                const u32 *src = (const u32 *)cs->buf + y * cs->buf_w + sx0;
                for (int i = 0; i < span; i++)
                    dst[i] = src[i];
            }
            canvas_put(slot);
            return;
        }
        for (int y = sy0; y < sy1; y++) {
            int py = cy + y;
            u8 *dst = fb + py * scr_w + cx + sx0;
            const u8 *src = cs->buf + y * cs->buf_w + sx0;
            int i = 0;
            for (; i + 4 <= span; i += 4)
                *(u32 *)(dst + i) = *(const u32 *)(src + i);
            while (i < span) {
                dst[i] = src[i];
                i++;
            }
        }
    }
    canvas_put(slot);
}

static void fs_black_rect(int x, int y, int w, int h) {
    if (w <= 0 || h <= 0)
        return;
    if (vbe_bpp == 32 && fb32)
        fill_rect32(x, y, w, h, 0x00000000u);
    else
        fill_rect(x, y, w, h, 16); /* palette 16 is true (0,0,0) */
}

static void draw_fullscreen_canvas_rect(struct rect r) {
    int slot = canvas_fullscreen_slot();
    if (slot < 0)
        return;
    struct canvas_state *cs = &canvases[slot];
    if (!cs->open || cs->reaping)
        return;
    u32 borrow = gui_irq_save();
    cs->refs++;
    gui_irq_restore(borrow);
    int ox, oy, scale;
    if (!canvas_fullscreen_geom(cs, &ox, &oy, &scale)) {
        canvas_put(slot);
        return;
    }

    int ix0 = ox;
    int iy0 = oy;
    int ix1 = ox + cs->w * scale;
    int iy1 = oy + cs->h * scale;

    /* Fill only the four letterbox strips.  Filling the whole damage rect
     * first would black out every scaled pixel right before overwriting it. */
    int top = (r.y1 < iy0) ? r.y1 : iy0;
    if (r.y0 < top)
        fs_black_rect(r.x0, r.y0, r.x1 - r.x0, top - r.y0);
    int bot = (r.y0 > iy1) ? r.y0 : iy1;
    if (bot < r.y1)
        fs_black_rect(r.x0, bot, r.x1 - r.x0, r.y1 - bot);
    int vy0 = (r.y0 > iy0) ? r.y0 : iy0;
    int vy1 = (r.y1 < iy1) ? r.y1 : iy1;
    if (vy0 < vy1) {
        int lx1 = (ix0 < r.x1) ? ix0 : r.x1;
        if (r.x0 < lx1)
            fs_black_rect(r.x0, vy0, lx1 - r.x0, vy1 - vy0);
        int rx0 = (ix1 > r.x0) ? ix1 : r.x0;
        if (rx0 < r.x1)
            fs_black_rect(rx0, vy0, r.x1 - rx0, vy1 - vy0);
    }
    if (!cs->buf) {
        canvas_put(slot);
        return;
    }

    int x0 = (r.x0 > ix0) ? r.x0 : ix0;
    int y0 = (r.y0 > iy0) ? r.y0 : iy0;
    int x1 = (r.x1 < ix1) ? r.x1 : ix1;
    int y1 = (r.y1 < iy1) ? r.y1 : iy1;
    if (x0 >= x1 || y0 >= y1) {
        canvas_put(slot);
        return;
    }

    /* One division per source row, none per pixel.  Each source row is
     * expanded once and copied scale-1 times instead of re-expanding it. */
    int sy0 = (y0 - oy) / scale;
    int sy1 = (y1 - oy + scale - 1) / scale;
    if (sy0 < 0) sy0 = 0;
    if (sy1 > cs->h) sy1 = cs->h;
    int sx0 = (x0 - ox) / scale;
    int sx1 = (x1 - ox + scale - 1) / scale;
    if (sx0 < 0) sx0 = 0;
    if (sx1 > cs->w) sx1 = cs->w;

    if (vbe_bpp == 32 && fb32) {
        for (int sy = sy0; sy < sy1; sy++) {
            int dy0 = oy + sy * scale;
            int d0 = (dy0 < y0) ? y0 : dy0;
            int d1 = dy0 + scale;
            if (d1 > y1) d1 = y1;
            if (d0 >= d1)
                continue;
            const u32 *src = (const u32 *)cs->buf + sy * cs->buf_w;
            u32 *first = fb32 + d0 * scr_w;
            for (int sx = sx0; sx < sx1; sx++) {
                int dx0 = ox + sx * scale;
                int dx1 = dx0 + scale;
                if (dx0 < x0) dx0 = x0;
                if (dx1 > x1) dx1 = x1;
                u32 v = src[sx];
                for (int dx = dx0; dx < dx1; dx++)
                    first[dx] = v;
            }
            for (int dy = d0 + 1; dy < d1; dy++) {
                u32 *row = fb32 + dy * scr_w;
                for (int dx = x0; dx < x1; dx++)
                    row[dx] = first[dx];
            }
        }
        canvas_put(slot);
        return;
    }

    for (int sy = sy0; sy < sy1; sy++) {
        int dy0 = oy + sy * scale;
        int d0 = (dy0 < y0) ? y0 : dy0;
        int d1 = dy0 + scale;
        if (d1 > y1) d1 = y1;
        if (d0 >= d1)
            continue;
        const u8 *src = cs->buf + sy * cs->buf_w;
        u8 *first = fb + d0 * scr_w;
        for (int sx = sx0; sx < sx1; sx++) {
            int dx0 = ox + sx * scale;
            int dx1 = dx0 + scale;
            if (dx0 < x0) dx0 = x0;
            if (dx1 > x1) dx1 = x1;
            u8 v = src[sx];
            for (int dx = dx0; dx < dx1; dx++)
                first[dx] = v;
        }
        for (int dy = d0 + 1; dy < d1; dy++) {
            u8 *row = fb + dy * scr_w;
            for (int dx = x0; dx < x1; dx++)
                row[dx] = first[dx];
        }
    }
    canvas_put(slot);
}

static void draw_menu(void) {
    if (!menu_open)
        return;
    const char *items[MENU_ITEMS] = {
        "Terminal", "Files", "Editor", "Paint", "Python",
        "Task Monitor", "Calculator", "Clock", "Games", "Settings",
        "About MiniOS", "Reboot", "Shut Down"
    };
    static const u8 mcols[MENU_ITEMS] = {
        COL_DARK_WIN, 14, COL_ACCENT, 12, COL_ACCENT_HOV,
        3, 9, 11, 2, COL_TEXT_SEC, COL_ACCENT, 6, 4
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
            if ((i == 9 || i == 11) && vbe_bpp == 32 && fb32) {
                fill_rect32(MENU_X + 8, iy - 2, MENU_W - 16, 1, 0x00808080u);
                fill_rect32(MENU_X + 8, iy - 1, MENU_W - 16, 1, 0x00FFFFFFu);
            }
            int hov = inside(pointer_x, pointer_y, MENU_X + 6, iy, MENU_W - 12, MENU_ITEM_H);
            int active_row = hov || (i == menu_sel);
            int hit = HIT_MENU_BASE + i;
            if (is_pressed(hit) || active_row) {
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
            if (i == 9 || i == 11)
                fill_rect(MENU_X + 10, iy - 1, MENU_W - 20, 1, sep);
            int hov = inside(pointer_x, pointer_y, MENU_X + 6, iy, MENU_W - 12, MENU_ITEM_H);
            int active_row = hov || (i == menu_sel);
            int hit = HIT_MENU_BASE + i;
            if (is_pressed(hit)) {
                fill_rect(MENU_X + 6, iy, MENU_W - 12, MENU_ITEM_H, COL_ACCENT);
                fill_rect(MENU_X + 14, iy + 9, 10, 10, 15);
                text(MENU_X + 34, iy + 6, items[i], 15);
            } else if (active_row) {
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
        int active_row = hov || (i == menu_sel);
        int hit = HIT_MENU_BASE + i;
        if (is_pressed(hit)) {
            fill_rect(MENU_X + 2, iy, MENU_W - 4, MENU_ITEM_H, 2);
            text(MENU_X + 8, iy + 2, items[i], 15);
        } else if (active_row) {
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
        int row = 0;
        for (int i = 0; i < win_live && row < list_max; i++) {
            if (!list_show(i)) continue;
            int iy = ly + LIST_HDR_H + 6 + row * LIST_ITEM_H;
            row++;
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
    int row = 0;
    for (int i = 0; i < win_live && row < list_max; i++) {
        if (!list_show(i)) continue;
        int iy = ly + 14 + row * 16;
        row++;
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

static void draw_vol_popup(void) {
    if (!vol_open)
        return;
    struct audio_info ai;
    sb16_get_info(&ai);
    int vx = vol_x(), vy = vol_y(), vw = vol_w(), vh = vol_h();
    int pct = (int)((ai.volume * 100u + 127u) / 255u);
    char pbuf[10];
    if (ai.muted) {
        pbuf[0] = 'M'; pbuf[1] = 'u'; pbuf[2] = 't'; pbuf[3] = 'e'; pbuf[4] = 'd'; pbuf[5] = 0;
    } else {
        int n = 0;
        if (pct >= 100) { pbuf[n++] = '1'; pbuf[n++] = '0'; pbuf[n++] = '0'; }
        else if (pct >= 10) { pbuf[n++] = (char)('0' + pct / 10); pbuf[n++] = (char)('0' + pct % 10); }
        else { pbuf[n++] = (char)('0' + pct); }
        pbuf[n++] = '%'; pbuf[n] = 0;
    }

    if (UI_HI) {
        draw_shadow(vx, vy, vw, vh);
        if (desktop_theme == 3) {
            classic_bevel(vx, vy, vw, vh, 0);
            text(vx + 12, vy + 10, "Volume", 0);
            text(vx + vw - 48, vy + 10, pbuf, ai.muted ? 4 : 0);
        } else {
            draw_card(vx, vy, vw, vh, COL_CARD_SURF, COL_ACCENT);
            fill_rect(vx + 1, vy + 1, vw - 2, 26, COL_CARD_BG);
            fill_rect(vx + 1, vy + 27, vw - 2, 1, COL_BORDER_IN);
            text(vx + 12, vy + 6, "Volume", COL_TEXT_PRI);
            text(vx + vw - 50, vy + 6, pbuf, ai.muted ? 4 : COL_ACCENT);
        }

        int sx = vx + 14, sy = vy + 38, sw = vw - 28;
        int fill_w = (int)((ai.volume * (unsigned int)sw) / 255u);
        fill_rect(sx, sy, sw, 6, desktop_theme == 3 ? 8 : COL_BORDER);
        if (fill_w > 0)
            fill_rect(sx, sy, fill_w, 6, ai.muted ? 8 : (desktop_theme == 3 ? 1 : COL_ACCENT));
        int kx = sx + (int)((ai.volume * (unsigned int)(sw - 8)) / 255u);
        fill_rect(kx, sy - 4, 8, 14, desktop_theme == 3 ? 15 : COL_TEXT_PRI);
        fill_rect(kx + 1, sy - 3, 6, 12, ai.muted ? 8 : COL_ACCENT_HOV);

        int by = vy + 56, bh = 20;
        int m_hov = inside(pointer_x, pointer_y, vx + 12, by, 68, bh);
        int s_hov = inside(pointer_x, pointer_y, vx + vw - 80, by, 68, bh);
        if (desktop_theme == 3) {
            classic_bevel(vx + 12, by, 68, bh, is_pressed(HIT_VOL_MUTE) || ai.muted);
            text(vx + 20, by + 2, ai.muted ? "Unmute" : "Mute", 0);
            classic_bevel(vx + vw - 80, by, 68, bh, is_pressed(HIT_VOL_SETTINGS));
            text(vx + vw - 72, by + 2, "Sound", 0);
        } else {
            u8 mbg = ai.muted ? COL_ACCENT : (m_hov ? COL_CARD_HOV : COL_CARD_BG);
            u8 mfg = ai.muted ? 15 : COL_TEXT_PRI;
            draw_card(vx + 12, by, 68, bh, mbg, COL_BORDER);
            text(vx + (ai.muted ? 20 : 28), by + 2, ai.muted ? "Unmute" : "Mute", mfg);
            draw_card(vx + vw - 80, by, 68, bh, s_hov ? COL_CARD_HOV : COL_CARD_BG, COL_BORDER);
            text(vx + vw - 66, by + 2, "Sound", COL_TEXT_PRI);
        }
        return;
    }

    fill_rect(vx + 2, vy + 2, vw, vh, 8);
    fill_rect(vx, vy, vw, vh, 0);
    fill_rect(vx + 1, vy + 1, vw - 2, vh - 2, 7);
    text(vx + 6, vy + 4, "Vol", 0);
    text(vx + vw - 42, vy + 4, pbuf, ai.muted ? 4 : 1);
    int sx = vx + 10, sy = vy + 20, sw = vw - 20;
    int fill_w = (int)((ai.volume * (unsigned int)sw) / 255u);
    fill_rect(sx, sy, sw, 4, 8);
    if (fill_w > 0) fill_rect(sx, sy, fill_w, 4, ai.muted ? 8 : 1);
    fill_rect(vx + 10, vy + 32, 52, 14, ai.muted ? 4 : 15);
    text(vx + 16, vy + 35, ai.muted ? "Unm" : "Mute", ai.muted ? 15 : 0);
    fill_rect(vx + vw - 62, vy + 32, 52, 14, 15);
    text(vx + vw - 56, vy + 35, "Sound", 0);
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
    static const char *items[7] = {
        "Scroll top", "Scroll bottom", "Clear", "Minimize", "Close",
        "Copy", "Paste"
    };
    return (i >= 0 && i < 7) ? items[i] : "";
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
    if (ctx_target < 0)
        return;
    ctx_count = 7;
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
    vol_open = 0;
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
            if (sel_active && sel_id == win_id)
                term_copy_selection(c);
            else
                term_copy_line(c);
        } else if (idx == 6) {
            term_paste(target);
        }
        return;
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
        u8 fg = dm ? 15 : COL_TEXT_PRI;
        u8 hovbg = dm ? COL_TB_ACT : COL_ACCENT_SOFT;
        draw_shadow(ctx_x, ctx_y, w, h);
        draw_card(ctx_x, ctx_y, w, h, bg, bdr);
        for (int i = 0; i < ctx_count; i++) {
            int iy = ctx_y + 4 + i * ih;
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
static u32 canvas_buf_pages_for(int w, int h) {
    u32 bytes = (u32)w * (u32)h * (vbe_bpp == 32 ? 4u : 1u);
    return (bytes + 4095u) / 4096u;
}

static int canvas_ensure_buf(struct canvas_state *cs, int nw, int nh) {
    extern void *kernel_alloc_pages_zero(u32 pages);
    extern u32 kernel_free_frames(void);
    extern void kernel_free_pages_ptr(void *p, u32 pages);
    if (!cs || nw <= 0 || nh <= 0)
        return 0;
    /* The compositor may be reading the current front buffer after being
     * preempted; never reallocate underneath a live borrow. */
    if (cs->refs)
        return 0;
    if (cs->buf && cs->buf_w >= nw && cs->buf_h >= nh)
        return 1;
    int aw = (cs->buf_w > nw) ? cs->buf_w : nw;
    int ah = (cs->buf_h > nh) ? cs->buf_h : nh;
    u32 pages = canvas_buf_pages_for(aw, ah);
    if (kernel_free_frames() < pages * 2u + 32u)
        return 0;
    u8 *nbuf = (u8 *)kernel_alloc_pages_zero(pages);
    u8 *nback = (u8 *)kernel_alloc_pages_zero(pages);
    if (!nbuf || !nback) {
        if (nbuf) kernel_free_pages_ptr(nbuf, pages);
        if (nback) kernel_free_pages_ptr(nback, pages);
        return 0;
    }
    if (cs->buf && cs->back && cs->buf_w > 0 && cs->buf_h > 0) {
        int cw = (cs->buf_w < aw) ? cs->buf_w : aw;
        int ch = (cs->buf_h < ah) ? cs->buf_h : ah;
        int bpp = (vbe_bpp == 32) ? 4 : 1;
        for (int y = 0; y < ch; y++) {
            u8 *db = nbuf + (u32)y * (u32)aw * (u32)bpp;
            const u8 *sb = cs->buf + (u32)y * (u32)cs->buf_w * (u32)bpp;
            u8 *dk = nback + (u32)y * (u32)aw * (u32)bpp;
            const u8 *sk = cs->back + (u32)y * (u32)cs->buf_w * (u32)bpp;
            for (int i = 0; i < cw * bpp; i++) {
                db[i] = sb[i];
                dk[i] = sk[i];
            }
        }
        kernel_free_pages_ptr(cs->buf, cs->buf_pages);
        kernel_free_pages_ptr(cs->back, cs->buf_pages);
    }
    cs->buf = nbuf;
    cs->back = nback;
    cs->target = cs->batch ? nback : nbuf;
    cs->buf_w = aw;
    cs->buf_h = ah;
    cs->buf_pages = pages;
    return 1;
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
    int cx = canvas_content_x(w);
    int cy = canvas_content_y(w);
    int cw = min_i(cs->w, canvas_content_w(w));
    int ch = min_i(cs->h, canvas_content_h(w));
    if (cw <= 0 || ch <= 0)
        return (struct rect){0};
    return (struct rect){cx, cy, cx + cw, cy + ch};
}

static void canvas_mark_screen(struct canvas_state *cs, struct rect r) {
    if (!cs)
        return;
    r = rect_clip(r, cs->w, cs->h);
    if (r.x0 >= r.x1 || r.y0 >= r.y1)
        return;
    int slot = (int)(cs - canvases);
    if (slot >= 0 && canvas_fullscreen_slot() == slot) {
        int ox, oy, scale;
        if (canvas_fullscreen_geom(cs, &ox, &oy, &scale)) {
            int x0 = ox + r.x0 * scale;
            int y0 = oy + r.y0 * scale;
            int x1 = ox + r.x1 * scale;
            int y1 = oy + r.y1 * scale;
            if (x0 < 0) x0 = 0;
            if (y0 < 0) y0 = 0;
            if (x1 > scr_w) x1 = scr_w;
            if (y1 > scr_h) y1 = scr_h;
            if (x0 < x1 && y0 < y1)
                mark_bounds((struct rect){x0, y0, x1, y1});
        }
        return;
    }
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
            }
        }
        if (!fill) {
            canvas_pixel(cx - yy, cy + x, color);
            canvas_pixel(cx + yy, cy + x, color);
            canvas_pixel(cx - yy, cy - x, color);
            canvas_pixel(cx + yy, cy - x, color);
        }
    }
}

static void canvas_pixel(int x, int y, u32 color) {
    if (!canvas_target || (unsigned)x >= (unsigned)canvas_w ||
        (unsigned)y >= (unsigned)canvas_h)
        return;
    if (vbe_bpp == 32)
        ((u32 *)canvas_target)[y * canvas_active->buf_w + x] = canvas_col32(color);
    else
        canvas_target[y * canvas_active->buf_w + x] = canvas_col8(color);
}

extern void kernel_wake_canvas_owner(u32 pid);

static void canvas_push_event(struct canvas_state *cs, u32 type,
                              int x, int y, u32 buttons, u32 key) {
    if (!cs)
        return;
    gui_lock();
    u8 next = (u8)((cs->qhead + 1) & 31);
    if (next == cs->qtail) {
        cs->qtail = (u8)((cs->qtail + 1) & 31);
        if (gui_event_drops != 0xFFFFFFFFu)
            gui_event_drops++;
    }
    struct gui_canvas_event *e = &cs->queue[cs->qhead];
    e->type = type;
    e->x = x;
    e->y = y;
    e->buttons = buttons;
    e->key = key;
    e->closed = 0;
    e->width = (u32)cs->w;
    e->height = (u32)cs->h;
    cs->qhead = next;
    u32 owner = cs->owner_pid;
    gui_unlock();
    if (owner)
        kernel_wake_canvas_owner(owner);
}

static int canvas_key_down(const struct canvas_state *cs, u8 key) {
    return (cs->key_bits[key >> 5] & (1u << (key & 31u))) != 0;
}

static void canvas_key_set(struct canvas_state *cs, u8 key) {
    cs->key_bits[key >> 5] |= 1u << (key & 31u);
}

static void canvas_key_clear(struct canvas_state *cs, u8 key) {
    cs->key_bits[key >> 5] &= ~(1u << (key & 31u));
}

/* Synthesize KEY_UP for every key the app still believes is held.  Called
 * when the canvas loses focus or disables keyboard capture, so a held W/Shift
 * cannot leave the character running forever. */
static void canvas_release_keys(struct canvas_state *cs) {
    if (!cs)
        return;
    if (!cs->open) {
        for (int i = 0; i < 8; i++)
            cs->key_bits[i] = 0;
        return;
    }
    for (int w = 0; w < 8; w++) {
        u32 bits = cs->key_bits[w];
        while (bits) {
            int b = 0;
            while (!(bits & (1u << b)))
                b++;
            u8 key = (u8)(w * 32 + b);
            bits &= bits - 1u;
            canvas_key_clear(cs, key);
            canvas_push_event(cs, GUI_EV_KEY_UP, 0, 0, 0, (u32)key);
        }
    }
}

static void canvas_notify_focus(struct canvas_state *cs, int gained) {
    if (!cs || !cs->open)
        return;
    canvas_push_event(cs, GUI_EV_FOCUS, 0, 0, 0, gained ? 1u : 0u);
}

static void canvas_notify_capture_lost(struct canvas_state *cs) {
    if (!cs || !cs->open)
        return;
    canvas_push_event(cs, GUI_EV_CAPTURE_LOST, 0, 0, 0, 0);
}

int gui_canvas_has_event(void) {
    int slot = canvas_current_slot_only();
    if (slot < 0)
        return 0;
    gui_lock();
    struct canvas_state *cs = &canvases[slot];
    int has = (cs->open && cs->qhead != cs->qtail) ? 1 : 0;
    gui_unlock();
    return has;
}

int gui_canvas_has_event_any(u32 pid) {
    gui_lock();
    int has = 0;
    for (int i = 0; i < canvas_live; i++) {
        if (canvases[i].open && canvases[i].owner_pid == pid &&
            canvases[i].qhead != canvases[i].qtail) {
            has = 1;
            break;
        }
    }
    gui_unlock();
    return has;
}

int gui_canvas_w(void) {
    int slot = canvas_current_slot_only();
    return slot >= 0 ? canvases[slot].w : 0;
}

int gui_canvas_h(void) {
    int slot = canvas_current_slot_only();
    return slot >= 0 ? canvases[slot].h : 0;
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

/* (a * b) / d, exact, computed without any 64-bit compile-time helper.
 *
 * A freestanding kernel linked straight with lld has no libgcc/compiler-rt,
 * so `long long` division becomes __divdi3 and `long long` shifts by a
 * variable become __lshrdi3/__ashldi3 - all three fail to link.  The classic
 * 32-bit form this replaced could also raise #DE from Ring 3 (numerator
 * INT_MIN over a divisor of -1).  Here the multiply is a plain u64 product
 * (no helper), and the division is restoring division done on 32-bit halves
 * of the remainder and divisor, so every shift is a 32-bit shift. */
static long long muldiv_s64(long long a, long long b, long long d) {
    union u64_split {
        unsigned long long u;
        struct { unsigned int lo, hi; } w; /* i386 is little-endian */
    } num_s, den_s, q_s;
    int neg = 0;
    unsigned long long ua, ub, ud, num;
    unsigned int n_hi, n_lo, d_hi, d_lo;
    unsigned int r_hi = 0u, r_lo = 0u;
    unsigned int q_hi = 0u, q_lo = 0u;

    if (d == 0)
        return 0;
    ua = (a < 0) ? (neg ^= 1, (unsigned long long)(-a)) : (unsigned long long)a;
    ub = (b < 0) ? (neg ^= 1, (unsigned long long)(-b)) : (unsigned long long)b;
    ud = (d < 0) ? (neg ^= 1, (unsigned long long)(-d)) : (unsigned long long)d;

    num = ua * ub;
    num_s.u = num;
    den_s.u = ud;
    n_lo = num_s.w.lo; n_hi = num_s.w.hi;
    d_lo = den_s.w.lo; d_hi = den_s.w.hi;

    for (int i = 63; i >= 0; i--) {
        unsigned int bit = (i >= 32) ? ((n_hi >> (unsigned int)(i - 32)) & 1u)
                                     : ((n_lo >> (unsigned int)i) & 1u);
        r_hi = (r_hi << 1) | (r_lo >> 31);
        r_lo = (r_lo << 1) | bit;
        if (r_hi > d_hi || (r_hi == d_hi && r_lo >= d_lo)) {
            unsigned int borrow = (r_lo < d_lo) ? 1u : 0u;
            r_lo = r_lo - d_lo;
            r_hi = r_hi - d_hi - borrow;
            if (i >= 32) q_hi |= (1u << (unsigned int)(i - 32));
            else         q_lo |= (1u << (unsigned int)i);
        }
    }
    q_s.w.lo = q_lo;
    q_s.w.hi = q_hi;
    if (q_s.u > 0x7FFFFFFFFFFFFFFFULL)
        q_s.u = 0x7FFFFFFFFFFFFFFFULL;
    return neg ? -(long long)q_s.u : (long long)q_s.u;
}

static int canvas_line_clip(int *px0, int *py0, int *px1, int *py1) {
    enum { L = 1, R = 2, T = 4, B = 8 };
    long long maxx = (long long)canvas_w - 1;
    long long maxy = (long long)canvas_h - 1;
    if (maxx < 0 || maxy < 0)
        return 0;

    long long x0 = *px0, y0 = *py0, x1 = *px1, y1 = *py1;
    #define OUTCODE(px, py) \
        (((px) < 0) ? L : (((px) > maxx) ? R : 0)) | \
        (((py) < 0) ? T : (((py) > maxy) ? B : 0))
    int c0 = OUTCODE(x0, y0);
    int c1 = OUTCODE(x1, y1);
    for (int guard = 0; guard < 16; guard++) {
        if (!(c0 | c1)) {
            *px0 = (int)x0;
            *py0 = (int)y0;
            *px1 = (int)x1;
            *py1 = (int)y1;
            return 1;
        }
        if (c0 & c1)
            return 0;
        int c = c0 ? c0 : c1;
        long long nx, ny;
        if (c & T) {
            ny = 0;
            nx = x0 + muldiv_s64(x1 - x0, -y0, y1 - y0);
        } else if (c & B) {
            ny = maxy;
            nx = x0 + muldiv_s64(x1 - x0, maxy - y0, y1 - y0);
        } else if (c & R) {
            nx = maxx;
            ny = y0 + muldiv_s64(y1 - y0, maxx - x0, x1 - x0);
        } else {
            nx = 0;
            ny = y0 + muldiv_s64(y1 - y0, -x0, x1 - x0);
        }
        if (c == c0) {
            x0 = nx;
            y0 = ny;
            c0 = OUTCODE(x0, y0);
        } else {
            x1 = nx;
            y1 = ny;
            c1 = OUTCODE(x1, y1);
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

int gui_canvas_open(const char *title) {
    extern void *kernel_alloc_pages_zero(u32 pages);
    extern u32 kernel_current_pid(void);
    u32 pid = kernel_current_pid();
    int slot = canvas_slot_for_owner(pid);
    if (slot < 0)
        slot = canvas_alloc_slot();
    if (slot < 0)
        return -1;
    canvas_active = &canvases[slot];
    if (!canvas_ensure_buf(canvas_active, canvas_w, canvas_h))
        return -1;
    gui_lock();
    int id = canvas_active->win_id;
    wins[id].x = UI_HI ? 180 + slot * 28 : ((scr_w >= 640) ? 120 + slot * 24 : 50 + slot * 8);
    wins[id].y = UI_HI ? 72 + slot * 26 : ((scr_w >= 640) ? 34 + slot * 22 : 30 + slot * 6);
    wins[id].w = canvas_w + 4;
    wins[id].h = canvas_h + TITLE_H + 2;
    wins[id].flags = 0;
    wins[id].min_w = 0;
    wins[id].min_h = 0;
    wins[id].maximized = 0;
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
    canvas_active->gen++;
    if (canvas_active->gen == 0 || canvas_active->gen == 0xFFFFu)
        canvas_active->gen = 1;
    /* Legacy default canvas deliberately has no handle: the WM keeps the old
     * "CONFIRM sends event / otherwise hide immediately" behaviour. */
    canvas_active->handle = 0u;
    canvas_active->closed = 0;
    canvas_active->close_pending = 0;
    canvas_active->modal_saved = 0;
    canvas_active->parent = 0;
    canvas_active->type = 1;
    canvas_open = 1;
    canvas_batch = 0;
    canvas_key_capture = 0;
    canvas_mouse_lock = 0;
    canvas_target = canvas_buf;
    canvas_qhead = canvas_qtail = 0;
    for (int k = 0; k < 8; k++)
        canvas_active->key_bits[k] = 0;
    canvas_active->unpublished.count = 0;
    focus_window(id);
    mark_window(id);
    mark_taskbar();
    if (list_open)
        mark_rect(LIST_X, list_y(), LIST_W + SHADOW_PX, list_height() + SHADOW_PX);
    gui_unlock();
    return 0;
}

/* v2.1 multi-window: create a canvas owned by the current process without
 * reusing the legacy "one canvas per owner" default slot.  The returned handle
 * is (generation << 16) | (slot + 1). */
u32 gui_win_open(const char *title, int w, int h, u32 flags, u32 parent) {
    u32 pid = kernel_current_pid();
    if (flags & GUI_CANVAS_DESKTOP)
        return 0; /* only the kernel desktop canvas may use this bit */
    /* A legacy owner has no handle, so parentless tool/modal/dialog windows are
     * allowed; the task's modal stack still blocks the legacy owner. */
    if (parent) {
        int ps = canvas_slot_for_handle(parent, pid);
        if (ps < 0)
            return 0;
        u32 walk = parent;
        for (int depth = 0; depth < 8 && walk; depth++) {
            int s = canvas_slot_for_handle(walk, pid);
            if (s < 0)
                return 0;
            walk = canvases[s].parent;
        }
        if (walk)
            return 0; /* parent chain too deep */
    }
    int slot = canvas_alloc_slot();
    if (slot < 0)
        return 0;
    struct canvas_state *cs = &canvases[slot];
    canvas_active = cs;
    int nw = (w > 0) ? w : cs->w;
    int nh = (h > 0) ? h : cs->h;
    if (nw < 160) nw = 160;
    if (nh < 110) nh = 110;
    if (nw > CANVAS_MAX_W) nw = CANVAS_MAX_W;
    if (nh > CANVAS_MAX_H) nh = CANVAS_MAX_H;
    if (nw + 4 > scr_w) nw = scr_w - 4;
    if (nh + TITLE_H + 2 > TASKBAR_Y - UI_TOP_Y)
        nh = TASKBAR_Y - UI_TOP_Y - TITLE_H - 2;
    if (nw < 160 || nh < 110) {
        cs->owner_pid = 0;
        return 0;
    }
    cs->w = nw;
    cs->h = nh;
    if (!canvas_ensure_buf(cs, nw, nh)) {
        cs->owner_pid = 0;
        return 0;
    }
    int id = cs->win_id;
    int bx = UI_HI ? (180 + slot * 28) : ((scr_w >= 640) ? (120 + slot * 24) : (50 + slot * 8));
    int by = UI_HI ? (72 + slot * 26) : ((scr_w >= 640) ? (34 + slot * 22) : (30 + slot * 6));
    if (bx + nw + 4 > scr_w) bx = scr_w - nw - 4;
    if (by + nh + TITLE_H + 2 > TASKBAR_Y) by = TASKBAR_Y - nh - TITLE_H - 2;
    if (bx < 0) bx = 0;
    if (by < UI_TOP_Y) by = UI_TOP_Y;
    gui_lock();
    wins[id].x = bx;
    wins[id].y = by;
    wins[id].w = nw + 4;
    wins[id].h = nh + TITLE_H + 2;
    /* Legacy ABI flags plus v2.1 tool/modal/popup/dialog/no-taskbar/no-focus
     * bits; the latter are consumed by taskbar filtering, modal stacking,
     * focus redirect and parent-close handling. */
    wins[id].flags = flags & (GUI_CANVAS_FIXED_SIZE | GUI_CANVAS_CLOSE_CONFIRM |
                              GUI_CANVAS_DESKTOP | GUI_CANVAS_FULLSCREEN |
                              GUI_WIN_RESIZABLE | GUI_WIN_TOOL | GUI_WIN_MODAL |
                              GUI_WIN_POPUP | GUI_WIN_NO_TASKBAR | GUI_WIN_DIALOG |
                              GUI_WIN_NO_FOCUS);
    wins[id].min_w = 0;
    wins[id].min_h = 0;
    wins[id].maximized = 0;
    int i = 0;
    if (title) {
        while (i < 31 && title[i]) {
            cs->title[i] = title[i];
            i++;
        }
    }
    cs->title[i] = 0;
    wins[id].title = cs->title;
    cs->owner_pid = pid;
    cs->gen++;
    if (cs->gen == 0 || cs->gen == 0xFFFFu)
        cs->gen = 1;
    cs->handle = ((u32)cs->gen << 16) | (u32)(slot + 1);
    cs->parent = parent;
    cs->type = (flags & GUI_WIN_TOOL) ? 2u :
               ((flags & (GUI_WIN_MODAL | GUI_WIN_DIALOG)) ? 3u :
                ((flags & GUI_WIN_POPUP) ? 4u : 1u));
    cs->closed = 0;
    cs->close_pending = 0;
    cs->modal_saved = 0;
    cs->open = 1;
    cs->batch = 0;
    cs->key_capture = 0;
    cs->mouse_lock = 0;
    cs->target = cs->buf;
    cs->qhead = cs->qtail = 0;
    for (int k = 0; k < 8; k++)
        cs->key_bits[k] = 0;
    cs->unpublished.count = 0;
    if (!(flags & GUI_WIN_NO_FOCUS)) {
        focus_window(id);
    } else {
        wins[id].visible = 1;
        wins[id].minimized = 0;
        mark_window(id);
    }
    mark_taskbar();
    if (list_open)
        mark_rect(LIST_X, list_y(), LIST_W + SHADOW_PX, list_height() + SHADOW_PX);
    gui_unlock();
    return cs->handle;
}

int gui_win_close_owner(u32 handle, u32 owner_pid) {
    int slot = canvas_slot_for_handle(handle, owner_pid);
    if (slot < 0)
        return -1;
    struct canvas_state *cs = &canvases[slot];
    gui_lock();
    if (cs->close_pending) {
        gui_unlock();
        return 0;
    }
    cs->close_pending = 1;
    canvas_active = cs;
    canvas_push_event(cs, GUI_EV_CLOSE, 0, 0, 0, 0);
    /* v2 app-owned lifetime: CLOSE is a request, not a terminal `closed=1`.
     * ui_ctx_event() turns type==CLOSE into close_requested, letting the app
     * run its confirm/hide/destroy flow. Legacy canvas_close still sets
     * closed=1 separately. */
    gui_unlock();
    return 0;
}

int gui_win_close(u32 handle) {
    return gui_win_close_owner(handle, kernel_current_pid());
}

int gui_win_hide(u32 handle) {
    int slot = canvas_slot_for_handle(handle, kernel_current_pid());
    if (slot < 0)
        return -1;
    gui_lock();
    struct canvas_state *cs = &canvases[slot];
    if (wins[cs->win_id].flags & GUI_WIN_MODAL) {
        cs->modal_saved = 1;
        wins[cs->win_id].flags &= ~GUI_WIN_MODAL;
    }
    cs->close_pending = 0;
    hide_window(cs->win_id);
    gui_unlock();
    return 0;
}

int gui_win_show(u32 handle) {
    int slot = canvas_slot_for_handle(handle, kernel_current_pid());
    if (slot < 0)
        return -1;
    gui_lock();
    struct canvas_state *cs = &canvases[slot];
    cs->close_pending = 0;
    int restored_modal = 0;
    if (cs->modal_saved) {
        cs->modal_saved = 0;
        wins[cs->win_id].flags |= GUI_WIN_MODAL;
        restored_modal = 1;
    }
    focus_window(cs->win_id);
    gui_unlock();
    return restored_modal ? 2 : 0;
}

int gui_win_destroy(u32 handle) {
    int slot = canvas_slot_for_handle(handle, kernel_current_pid());
    if (slot < 0)
        return -1;
    canvas_close_slot(slot, 1);
    return 0;
}

int gui_win_focus(u32 handle) {
    int slot = canvas_slot_for_handle(handle, kernel_current_pid());
    if (slot < 0)
        return -1;
    gui_lock();
    focus_window(canvases[slot].win_id);
    gui_unlock();
    return 0;
}

int gui_win_get_info(u32 handle, struct gui_win_info *out) {
    if (!out)
        return -1;
    int slot = canvas_slot_for_handle(handle, kernel_current_pid());
    if (slot < 0)
        return -1;
    gui_lock();
    struct canvas_state *cs = &canvases[slot];
    if (!cs->open) {
        gui_unlock();
        return -1;
    }
    struct window *w = &wins[cs->win_id];
    out->w = (u32)cs->w;
    out->h = (u32)cs->h;
    out->flags = w->flags;
    out->visible = w->visible ? 1u : 0u;
    int i = 0;
    while (i < 31 && cs->title[i]) {
        out->title[i] = cs->title[i];
        i++;
    }
    out->title[i] = 0;
    gui_unlock();
    return 0;
}

int gui_canvas_config(const struct gui_canvas_cfg *cfg) {
    if (!cfg)
        return -1;
    int slot = canvas_current_slot();
    if (slot < 0 || !canvases[slot].open)
        return -1;
    if (!canvas_active_matches(slot))
        gui_contract_fail(1);
    int id = canvas_active->win_id;
    struct window *w = &wins[id];
    struct canvas_state *cs = canvas_active;
    int was_active = cs->fs_active;
    mark_window(id);
    /* A Ring-3 app could otherwise pass GUI_CANVAS_DESKTOP and paint over the
     * desktop layer; only the canvas that legitimately owns it may set it. */
    u32 new_flags = cfg->flags;
    if (new_flags & GUI_CANVAS_FULLSCREEN)
        new_flags &= ~GUI_CANVAS_DESKTOP;
    if (new_flags & GUI_CANVAS_DESKTOP) {
        for (int ci = 0; ci < canvas_live; ci++) {
            if (ci != slot && canvases[ci].open &&
                (wins[canvases[ci].win_id].flags & GUI_CANVAS_DESKTOP)) {
                new_flags &= ~GUI_CANVAS_DESKTOP;
                break;
            }
        }
    }
    if (new_flags & GUI_CANVAS_FULLSCREEN) {
        int nw = (cfg->w > 0) ? (int)cfg->w : canvas_w;
        int nh = (cfg->h > 0) ? (int)cfg->h : canvas_h;
        if (nw < 1) nw = 1;
        if (nh < 1) nh = 1;
        if (nw > CANVAS_MAX_W) nw = CANVAS_MAX_W;
        if (nh > CANVAS_MAX_H) nh = CANVAS_MAX_H;
        if (!canvas_ensure_buf(cs, nw, nh))
            return -1;
        gui_lock();
        w->flags = new_flags;
        w->min_w = (int)cfg->min_w;
        w->min_h = (int)cfg->min_h;
        cs->w = nw;
        cs->h = nh;
        if (focus_win == id)
            canvas_set_fullscreen_window(id, 1);
        canvas_push_event(cs, GUI_EV_RESIZE, 0, 0, 0, 0);
        cs->queue[(u8)((cs->qhead + 31) & 31)].width = (u32)cs->w;
        cs->queue[(u8)((cs->qhead + 31) & 31)].height = (u32)cs->h;
        gui_unlock();
        if (focus_win == id)
            gui_mark_dirty();
        else
            mark_window(id);
        return 0;
    }
    if (was_active) {
        gui_lock();
        canvas_set_fullscreen_window(id, 0);
        gui_unlock();
        gui_mark_dirty();
    }
    if (new_flags & GUI_CANVAS_DESKTOP) {
        int dw = scr_w;
        int dh = TASKBAR_Y - UI_TOP_Y;
        if (dw > CANVAS_MAX_W) dw = CANVAS_MAX_W;
        if (dh > CANVAS_MAX_H) dh = CANVAS_MAX_H;
        if (dw < 160) dw = 160;
        if (dh < 110) dh = 110;
        if (!canvas_ensure_buf(cs, dw, dh)) {
            if (was_active) {
                gui_lock();
                canvas_set_fullscreen_window(id, 1);
                gui_unlock();
            }
            return -1;
        }
        gui_lock();
        w->flags = new_flags | GUI_CANVAS_FIXED_SIZE;
        w->min_w = (int)cfg->min_w;
        w->min_h = (int)cfg->min_h;
        cs->w = dw;
        cs->h = dh;
        w->x = 0;
        w->y = UI_TOP_Y;
        w->w = dw;
        w->h = dh;
        w->maximized = 0;
        send_to_back(id);
        if (focus_win == id)
            focus_fallback();
        canvas_push_event(cs, GUI_EV_RESIZE, 0, 0, 0, 0);
        cs->queue[(u8)((cs->qhead + 31) & 31)].width = (u32)cs->w;
        cs->queue[(u8)((cs->qhead + 31) & 31)].height = (u32)cs->h;
        gui_unlock();
        mark_window(id);
        mark_taskbar();
        return 0;
    }
    int nw = (cfg->w > 0) ? (int)cfg->w : cs->w;
    int nh = (cfg->h > 0) ? (int)cfg->h : cs->h;
    if (nw < 160) nw = 160;
    if (nh < 110) nh = 110;
    if (nw > CANVAS_MAX_W) nw = CANVAS_MAX_W;
    if (nh > CANVAS_MAX_H) nh = CANVAS_MAX_H;
    if (nw + 4 > scr_w) nw = scr_w - 4;
    if (nh + TITLE_H + 2 > TASKBAR_Y - UI_TOP_Y) nh = TASKBAR_Y - UI_TOP_Y - TITLE_H - 2;
    int resized = (nw != cs->w || nh != cs->h);
    if (resized && !canvas_ensure_buf(cs, nw, nh)) {
        if (was_active) {
            gui_lock();
            canvas_set_fullscreen_window(id, 1);
            gui_unlock();
        }
        return -1;
    }
    gui_lock();
    w->flags = new_flags;
    w->min_w = (int)cfg->min_w;
    w->min_h = (int)cfg->min_h;
    if (resized) {
        cs->w = nw;
        cs->h = nh;
        w->w = cs->w + 4;
        w->h = cs->h + TITLE_H + 2;
        if (w->x + w->w > scr_w) w->x = scr_w - w->w;
        if (w->y + w->h > TASKBAR_Y) w->y = TASKBAR_Y - w->h;
        if (w->x < 0) w->x = 0;
        if (w->y < UI_TOP_Y) w->y = UI_TOP_Y;
        canvas_push_event(cs, GUI_EV_RESIZE, 0, 0, 0, 0);
        cs->queue[(u8)((cs->qhead + 31) & 31)].width = (u32)cs->w;
        cs->queue[(u8)((cs->qhead + 31) & 31)].height = (u32)cs->h;
    }
    gui_unlock();
    mark_window(id);
    return 0;
}

int gui_canvas_set_title(const char *title) {
    int slot = canvas_current_slot_only();
    if (slot < 0 || !canvases[slot].open || !title)
        return -1;
    gui_lock();
    struct canvas_state *cs = &canvases[slot];
    int i = 0;
    while (i < 31 && title[i]) {
        cs->title[i] = title[i];
        i++;
    }
    cs->title[i] = 0;
    wins[cs->win_id].title = cs->title;
    mark_window(cs->win_id);
    mark_taskbar();
    gui_unlock();
    return 0;
}

int gui_clip_set(const char *buf, u32 len) {
    if (!buf)
        return -1;
    if (len >= sizeof(clipboard))
        len = (u32)sizeof(clipboard) - 1u;
    for (u32 i = 0; i < len; i++)
        clipboard[i] = buf[i];
    clipboard[len] = 0;
    clipboard_len = (int)len;
    return (int)len;
}

int gui_clip_get(char *buf, u32 max) {
    if (!buf || max == 0)
        return clipboard_len;
    u32 n = (u32)clipboard_len;
    if (n >= max)
        n = max - 1u;
    for (u32 i = 0; i < n; i++)
        buf[i] = clipboard[i];
    buf[n] = 0;
    return (int)n;
}

static void canvas_close_slot(int slot, int notify) {
    if (slot < 0 || slot >= canvas_live || !canvases[slot].open)
        return;
    struct canvas_state *prev_active = canvas_active;
    gui_lock();
    struct canvas_state *cs = &canvases[slot];
    canvas_active = cs;
    cs->open = 0;
    cs->closed = 1;
    cs->close_pending = 0;
    cs->modal_saved = 0;
    cs->deferred_close = 0;
    u32 self = cs->handle;
    u32 owner = cs->owner_pid;
    if (self) {
        for (int i = 0; i < canvas_live; i++) {
            if (i != slot && canvases[i].open &&
                canvases[i].owner_pid == owner &&
                canvases[i].parent == self)
                canvas_close_slot(i, 0);
        }
        canvas_active = cs;
    }
    cs->key_capture = 0;
    if (cs->mouse_lock) {
        cs->mouse_lock = 0;
        gui_mark_cursor_dirty();
    }
    if (notify) {
        canvas_push_event(cs, GUI_EV_CLOSE, 0, 0, 0, 0);
        cs->queue[(u8)((cs->qhead + 31) & 31)].closed = 1;
    }
    hide_window(cs->win_id);
    cs->qhead = cs->qtail = 0;
    for (int k = 0; k < 8; k++)
        cs->key_bits[k] = 0;
    cs->unpublished.count = 0;
    cs->owner_pid = 0;
    gui_unlock();
    if (prev_active && prev_active->open)
        canvas_active = prev_active;
    else if (canvas_active && !canvas_active->open)
        canvas_active = 0;
}

void gui_canvas_release_owner(u32 pid) {
    /* IRQ-safe part: only mark ownership gone.  The hide/focus/wake/console
     * work is finished by gui_reap_canvases() in task 0. */
    gui_lock();
    for (int i = 0; i < canvas_live; i++) {
        if (!canvases[i].open || canvases[i].owner_pid != pid)
            continue;
        canvases[i].deferred_close = 1;
        canvases[i].owner_pid = 0;
    }
    gui_unlock();
}

void gui_canvas_close(void) {
    int slot = canvas_slot_for_owner(kernel_current_pid());
    if (slot < 0)
        return;
    canvas_close_slot(slot, 1);
}

void gui_canvas_batch(int on) {
    int slot = canvas_current_slot();
    if (slot < 0)
        return;
    if (!canvas_active_matches(slot))
        gui_contract_fail(1);
    struct canvas_state *cs = canvas_active;
    if (on && canvas_buf && canvas_back) {
        if (vbe_bpp == 32) {
            for (int y = 0; y < canvas_h; y++)
                for (int x = 0; x < canvas_w; x++)
                    ((u32 *)canvas_back)[y * canvas_active->buf_w + x] = ((u32 *)canvas_buf)[y * canvas_active->buf_w + x];
        } else {
            for (int y = 0; y < canvas_h; y++)
                for (int x = 0; x < canvas_w; x++)
                    canvas_back[y * canvas_active->buf_w + x] = canvas_buf[y * canvas_active->buf_w + x];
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
    int slot = canvas_current_slot();
    if (slot < 0)
        return;
    if (!canvas_active_matches(slot))
        gui_contract_fail(1);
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
                    u32 *src = (u32 *)canvas_back + y * canvas_active->buf_w + r.x0;
                    u32 *dst = (u32 *)canvas_buf + y * canvas_active->buf_w + r.x0;
                    for (int x = 0; x < span; x++)
                        if (src[x] != dst[x]) { same = 0; break; }
                    if (same) continue;
                    for (int x = 0; x < span; x++) dst[x] = src[x];
                } else {
                    u8 *src = canvas_back + y * canvas_active->buf_w + r.x0;
                    u8 *dst = canvas_buf + y * canvas_active->buf_w + r.x0;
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
    int slot = canvas_current_slot();
    if (slot < 0)
        return -1;
    if (!canvas_active_matches(slot))
        gui_contract_fail(1);
    if (!cmd || !canvas_buf)
        return -1;
    struct canvas_state *cs = canvas_active;
    if (cmd->op == 0) {
        if (vbe_bpp == 32) {
            u32 c32 = canvas_col32(cmd->color);
            for (int yy = 0; yy < canvas_h; yy++)
                for (int xx = 0; xx < canvas_w; xx++)
                    ((u32 *)canvas_target)[yy * canvas_active->buf_w + xx] = c32;
        } else {
            u8 c8 = canvas_col8(cmd->color);
            for (int yy = 0; yy < canvas_h; yy++)
                for (int xx = 0; xx < canvas_w; xx++)
                    canvas_target[yy * canvas_active->buf_w + xx] = c8;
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
            const u8 *glyph = gui_font8_glyph((u8)cmd->text[i]);
            for (int r = 0; r < 8; r++)
                for (int c = 0; c < 8; c++)
                    if (glyph[r] & (0x80u >> c))
                        canvas_pixel(px + c, py + r, cmd->color);
            px += 8;
        }
        canvas_damage_rect(cs, (int)cmd->x, (int)cmd->y,
                           (int)cmd->len * 8, 8);
    } else if (cmd->op == 5) {
        if ((int)cmd->w > 0 && (int)cmd->h > 0) {
            canvas_rect((int)cmd->x, (int)cmd->y, (int)cmd->w, 1, cmd->color);
            canvas_rect((int)cmd->x, (int)cmd->y + (int)cmd->h - 1, (int)cmd->w, 1, cmd->color);
            canvas_rect((int)cmd->x, (int)cmd->y, 1, (int)cmd->h, cmd->color);
            canvas_rect((int)cmd->x + (int)cmd->w - 1, (int)cmd->y, 1, (int)cmd->h, cmd->color);
        }
    } else if (cmd->op == 6) {
        /* Same bound the batched form applies: an unbounded radius spins the
         * kernel with interrupts off for as long as the caller asks. */
        int rr = (int)cmd->w;
        if (rr < 0 || rr > 2048)
            return -1;
        canvas_circle((int)cmd->x, (int)cmd->y, rr,
                      cmd->color, (int)cmd->h);
    } else if (cmd->op == 9) {
        if (!cmd->text || cmd->len > 10240u || (cmd->len % 20u) != 0u)
            return -1;
        const u8 *p = (const u8 *)cmd->text;
        u32 budget = 2000000u;
        for (u32 i = 0; i < cmd->len; i += 20) {
            int cx = (int)(p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24));
            int cy = (int)(p[4] | (p[5] << 8) | (p[6] << 16) | (p[7] << 24));
            int rr = (int)(p[8] | (p[9] << 8) | (p[10] << 16) | (p[11] << 24));
            u32 col = (u32)p[12] | ((u32)p[13] << 8) | ((u32)p[14] << 16) | ((u32)p[15] << 24);
            int fill = (int)(p[16] | (p[17] << 8) | (p[18] << 16) | (p[19] << 24));
            if (rr >= 0 && rr <= 2048) {
                int eff = rr > canvas_w + canvas_h ? canvas_w + canvas_h : rr;
                u32 cost = fill ? (u32)((eff * 2 + 1) * (eff * 2 + 1)) : (u32)(eff * 8 + 1);
                if (cost > budget)
                    break;
                budget -= cost;
                canvas_circle(cx, cy, rr, col, fill);
            }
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
        /* Clamp first: -INT_MIN and canvas_w - INT_MIN are signed overflows,
         * and a hostile origin hits both. */
        if (bx < -(int)CANVAS_MAX_W) bx = -(int)CANVAS_MAX_W;
        if (by < -(int)CANVAS_MAX_H) by = -(int)CANVAS_MAX_H;
        if (bx > canvas_w) bx = canvas_w;
        if (by > canvas_h) by = canvas_h;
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
        if (bx < -(int)CANVAS_MAX_W) bx = -(int)CANVAS_MAX_W;
        if (by < -(int)CANVAS_MAX_H) by = -(int)CANVAS_MAX_H;
        if (bx > canvas_w) bx = canvas_w;
        if (by > canvas_h) by = canvas_h;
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
    int slot = canvas_current_slot_only();
    if (slot < 0)
        return 0;
    gui_lock();
    struct canvas_state *cs = &canvases[slot];
    if (!out || !cs->open || cs->qhead == cs->qtail) {
        gui_unlock();
        return 0;
    }
    *out = cs->queue[cs->qtail];
    cs->qtail = (u8)((cs->qtail + 1) & 31);
    gui_unlock();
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
    if (!UI_HI && i >= 0 && i < 6)
        mark_rect(6, 32 + i * 34, 92, 30);
}

static int is_taskbar_hit(int hit) {
    return hit == HIT_START || hit == HIT_TB_SYS || hit == HIT_TB_WIN ||
           hit == HIT_TB_CLOCK || hit == HIT_TB_VOL ||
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
        if (UI_HI) {
            struct audio_info ai;
            sb16_get_info(&ai);
            int mx = ai.present ? (scr_w - 156) : (scr_w - 126);
            mark_rect(mx, TASKBAR_Y + 16, 44, 6);
        } else {
            mark_rect(scr_w - bw - 4, 4, bw, 7);
        }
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

    int shape = (canvas_fullscreen_slot() >= 0) ? 0
                                                : cursor_shape_at(pointer_x, pointer_y);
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
    prev_vol_open = vol_open;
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
        prev_list_open != list_open || prev_vol_open != vol_open ||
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
    } else if (menu_open && (input_changed || menu_sel != prev_menu_sel)) {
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

    {
        struct audio_info ai;
        sb16_get_info(&ai);
        if (ai.present && (ai.volume != prev_vol_val || ai.muted != prev_vol_muted))
            mark_taskbar();
        if (prev_vol_open != vol_open) {
            mark_vol_area();
        } else if (vol_open && (input_changed || ai.volume != prev_vol_val || ai.muted != prev_vol_muted)) {
            mark_vol_area();
        }
        prev_vol_val = ai.volume;
        prev_vol_muted = ai.muted;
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
    prev_menu_sel = menu_sel;
    prev_list_open = list_open;
    prev_vol_open = vol_open;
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
}

static void gui_compose_rect(struct rect r) {
    compose_active = 1;
    compose_x0 = r.x0;
    compose_y0 = r.y0;
    compose_x1 = r.x1;
    compose_y1 = r.y1;
    clip_full();

    if (canvas_fullscreen_slot() >= 0) {
        draw_fullscreen_canvas_rect(r);
        if (!gui_canvas_mouse_locked())
            cursor_draw_art();
        compose_active = 0;
        return;
    }

    int covered = 0;
    if (win_live > 0) {
        int top = zorder[win_live - 1];
        struct window *tw = &wins[top];
        covered = tw->visible &&
                  r.x0 >= tw->x + 1 && r.y0 >= tw->y + 1 &&
                  r.x1 <= tw->x + tw->w - 1 &&
                  r.y1 <= tw->y + tw->h - 1;
    }
    int has_desktop_canvas = 0;
    if (win_live > 0) {
        int bot = zorder[0];
        struct window *bw = &wins[bot];
        if (bw->visible && (bw->flags & GUI_CANVAS_DESKTOP) &&
            bw->x <= 0 && bw->y <= UI_TOP_Y &&
            bw->x + bw->w >= scr_w && bw->y + bw->h >= TASKBAR_Y)
            has_desktop_canvas = 1;
    }
    if (!covered && !has_desktop_canvas)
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
        else if (canvas_slot_for_window(id) >= 0)
            draw_canvas(id);
    }
    clip_set(r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0);
    draw_snap_preview();
    draw_menu();
    draw_list();
    draw_vol_popup();
    draw_context();
    if (!gui_canvas_mouse_locked())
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
    if (vol_open) {
        int vx = vol_x(), vy = vol_y(), vw = vol_w();
        if (UI_HI) {
            if (inside(x, y, vx + 10, vy + 30, vw - 20, 22))
                return HIT_VOL_SLIDER;
            if (inside(x, y, vx + 12, vy + 56, 68, 20))
                return HIT_VOL_MUTE;
            if (inside(x, y, vx + vw - 80, vy + 56, 68, 20))
                return HIT_VOL_SETTINGS;
            if (inside(x, y, scr_w - 106, TASKBAR_Y, 28, TASKBAR_H))
                return HIT_TB_VOL;
        } else {
            if (inside(x, y, vx + 8, vy + 16, vw - 16, 12))
                return HIT_VOL_SLIDER;
            if (inside(x, y, vx + 10, vy + 32, 52, 14))
                return HIT_VOL_MUTE;
            if (inside(x, y, vx + vw - 62, vy + 32, 52, 14))
                return HIT_VOL_SETTINGS;
            if (inside(x, y, scr_w - 76, TASKBAR_Y, 18, 14))
                return HIT_TB_VOL;
        }
        return HIT_NONE;
    }
    if (list_open) {
        int ly = list_y(), lh = list_height();
        int list_max = UI_HI ? ((lh - LIST_HDR_H - 28) / LIST_ITEM_H)
                             : ((lh - 28) / 16);
        int row = 0;
        for (int i = 0; i < win_live && row < list_max; i++) {
            if (!list_show(i)) continue;
            int iy = ly + (UI_HI ? LIST_HDR_H + 6 + row * LIST_ITEM_H : 14 + row * 16);
            row++;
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
            { struct audio_info ai; sb16_get_info(&ai); if (ai.present && inside(x, y, scr_w - 106, TASKBAR_Y, 28, TASKBAR_H)) return HIT_TB_VOL; }
            if (inside(x, y, scr_w - 76, TASKBAR_Y, 76, TASKBAR_H)) return HIT_TB_CLOCK;
            int id = taskbar_dynamic_hit(x, y);
            return id >= 0 ? (HIT_TB_WINDOW_BASE + id) : HIT_NONE;
        }
        if (inside(x, y, 2, TASKBAR_Y, 44, 14)) return HIT_START;
        if (inside(x, y, 48, TASKBAR_Y, 50, 14)) return HIT_TB_SYS;
        if (inside(x, y, 100, TASKBAR_Y, 56, 14)) return HIT_TB_WIN;
        { struct audio_info ai; sb16_get_info(&ai); if (ai.present && inside(x, y, scr_w - 76, TASKBAR_Y, 18, 14)) return HIT_TB_VOL; }
        if (inside(x, y, scr_w - 56, TASKBAR_Y, 52, 14)) return HIT_TB_CLOCK;
        int id = taskbar_dynamic_hit(x, y);
        return id >= 0 ? (HIT_TB_WINDOW_BASE + id) : HIT_NONE;
    }

    for (int i = win_live - 1; i >= 0; i--) {
        int id = zorder[i];
        struct window *w = &wins[id];
        if (!w->visible || !inside(x, y, w->x, w->y, w->w, w->h))
            continue;
        if (w->flags & GUI_CANVAS_DESKTOP)
            return HIT_BODY_BASE + id;
        if (UI_HI) {
            int cap_x0 = w->x + w->w - 1 - CAP_BTN_W * 3;
            if (inside(x, y, cap_x0, w->y + 1, CAP_BTN_W, CAP_BTN_H))
                return HIT_MIN_BASE + id;
            if (!(w->flags & GUI_CANVAS_FIXED_SIZE) &&
                inside(x, y, cap_x0 + CAP_BTN_W, w->y + 1, CAP_BTN_W, CAP_BTN_H))
                return HIT_MAX_BASE + id;
            if (inside(x, y, cap_x0 + CAP_BTN_W * 2, w->y + 1, CAP_BTN_W, CAP_BTN_H))
                return HIT_CLOSE_BASE + id;

        } else {
            if (inside(x, y, w->x + w->w - 42, w->y + 2, 12, 12))
                return HIT_MIN_BASE + id;
            if (!(w->flags & GUI_CANVAS_FIXED_SIZE) &&
                inside(x, y, w->x + w->w - 28, w->y + 2, 12, 12))
                return HIT_MAX_BASE + id;
            if (inside(x, y, w->x + w->w - 14, w->y + 2, 12, 12))
                return HIT_CLOSE_BASE + id;

        }
        if (!w->maximized && !(w->flags & GUI_CANVAS_FIXED_SIZE)) {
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
    if (!UI_HI) {
        for (int i = 0; i < 6; i++) {
            if (inside(x, y, 6, 32 + i * 34, 92, 30))
                return HIT_ICON_BASE + i;
        }
    }
    return HIT_NONE;
}

void gui_toggle_maximize(int id) {
    struct window *w = &wins[id];
    if (w->flags & GUI_CANVAS_FIXED_SIZE)
        return;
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
        int cslot = canvas_slot_for_window(id);
        struct canvas_state *csp = &canvases[cslot];
        csp->w = w->w - 4;
        csp->h = w->h - TITLE_H - 2;
        if (csp->w < 160) csp->w = 160;
        if (csp->h < 110) csp->h = 110;
        if (csp->w > CANVAS_MAX_W) csp->w = CANVAS_MAX_W;
        if (csp->h > CANVAS_MAX_H) csp->h = CANVAS_MAX_H;
        if (!canvas_ensure_buf(csp, csp->w, csp->h)) {
            csp->w = csp->buf_w;
            csp->h = csp->buf_h;
        }
        w->w = csp->w + 4;
        w->h = csp->h + TITLE_H + 2;
        canvas_push_event(csp, GUI_EV_RESIZE, 0, 0, 0, 0);
        csp->queue[(u8)((csp->qhead + 31) & 31)].width = (u32)csp->w;
        csp->queue[(u8)((csp->qhead + 31) & 31)].height = (u32)csp->h;
    }
    focus_window(id);
}

static void start_drag(int id, int x, int y) {
    snap_mode = 0;
    if (wins[id].maximized) {
        int old_w = wins[id].w;
        gui_toggle_maximize(id);
        if (old_w > 0) {
            wins[id].x = x - (x * wins[id].w) / old_w;
            if (wins[id].x < 0) wins[id].x = 0;
            if (wins[id].x + wins[id].w > scr_w)
                wins[id].x = scr_w - wins[id].w;
            wins[id].y = UI_TOP_Y;
        }
        int ci = console_index_for_window(id);
        if (ci >= 0)
            sync_console_layout(ci);
    }
    drag_win = id;
    drag_dx = x - wins[id].x;
    drag_dy = y - wins[id].y;
}

static void drag_move(int x, int y) {
    if (drag_win < 0 || drag_win >= win_live || !wins[drag_win].visible)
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
    if (resize_win < 0 || resize_win >= win_live || !wins[resize_win].visible)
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
    int minh = UI_HI ? 180 : ((rci >= 0) ? 96 :
               (canvas_slot_for_window(resize_win) >= 0 ? 110 : 90));
    if (w->min_w > 0 && w->min_w + 4 > minw) minw = w->min_w + 4;
    if (w->min_h > 0 && w->min_h + TITLE_H + 2 > minh) minh = w->min_h + TITLE_H + 2;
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
        int cs = canvas_slot_for_window(resize_win);
        if (!canvases[cs].open)
            return;
        struct canvas_state *csp = &canvases[cs];
        csp->w = w->w - 4;
        csp->h = w->h - TITLE_H - 2;
        if (csp->w < 160) csp->w = 160;
        if (csp->w > CANVAS_MAX_W) csp->w = CANVAS_MAX_W;
        if (csp->h < 110) csp->h = 110;
        if (csp->h > CANVAS_MAX_H) csp->h = CANVAS_MAX_H;
        if (!canvas_ensure_buf(csp, csp->w, csp->h)) {
            csp->w = csp->buf_w;
            csp->h = csp->buf_h;
        }
        w->w = csp->w + 4;
        w->h = csp->h + TITLE_H + 2;
        canvas_push_event(csp, GUI_EV_RESIZE, 0, 0, 0, 0);
        csp->queue[(u8)((csp->qhead + 31) & 31)].width = (u32)csp->w;
        csp->queue[(u8)((csp->qhead + 31) & 31)].height = (u32)csp->h;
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
    int max_scroll = c->n > c->rows ? c->n - c->rows : 0;
    if (c->scroll > max_scroll)
        c->scroll = max_scroll;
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
    int ci = console_index_for_window(id);
    if (ci >= 0)
        sync_console_layout(ci);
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
        menu_sel = -1;
        list_open = 0;
        vol_open = 0;
        return;
    }
    if (hit >= HIT_TB_WINDOW_BASE && hit < HIT_TB_WINDOW_BASE + win_live) {
        taskbar_window(hit - HIT_TB_WINDOW_BASE);
        return;
    }
    if (hit == HIT_TB_SYS) { gui_shell_exec("settings system"); return; }
    if (hit == HIT_TB_CLOCK) { vol_open = 0; gui_shell_exec("clock"); return; }
    if (hit == HIT_TB_VOL) { vol_open = !vol_open; vol_drag = 0; menu_open = 0; list_open = 0; return; }
    if (hit == HIT_TB_WIN) {
        list_open = !list_open;
        list_sel = list_show(focus_win) ? focus_win : list_first();
        menu_open = 0;
        vol_open = 0;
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
            /* v2.1 app-owned lifetime: WM only requests close; the app calls
             * win_destroy() when it is ready (background programs can keep a
             * hidden surface alive).  Legacy canvas keeps the old hide-now
             * behaviour so existing apps do not change. */
            if (canvases[cslot].handle != 0u) {
                gui_win_close_owner(canvases[cslot].handle,
                                    canvases[cslot].owner_pid);
                focus_window(id);
                return;
            }
            if (wins[id].flags & GUI_CANVAS_CLOSE_CONFIRM) {
                canvas_push_event(&canvases[cslot], GUI_EV_CLOSE, 0, 0, 0, 0);
                focus_window(id);
                return;
            }
            canvas_key_capture = 0;
            canvas_push_event(&canvases[cslot], GUI_EV_CLOSE, 0, 0, 0, 0);
            canvases[cslot].queue[(u8)((canvases[cslot].qhead + 31) & 31)].closed = 1;
        }
        hide_window(id);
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
                gui_shell_exec("files");
            } else if (icon == 3) {
                gui_shell_exec("notepad NOTES.TXT");
            } else if (icon == 4) {
                gui_shell_exec("paint");
            } else {
                gui_shell_exec("settings system");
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
        else if (idx == 1) gui_shell_exec("files");
        else if (idx == 2) gui_shell_exec("notepad NOTES.TXT");
        else if (idx == 3) gui_shell_exec("paint");
        else if (idx == 4) gui_shell_exec("py");
        else if (idx == 5) gui_shell_exec("top -g");
        else if (idx == 6) gui_shell_exec("calc");
        else if (idx == 7) gui_shell_exec("clock");
        else if (idx == 8) gui_shell_exec("snake");
        else if (idx == 9) gui_shell_exec("settings");
        else if (idx == 10) gui_shell_exec("settings about");
        else if (idx == 11) {
            extern void machine_reboot(void);
            machine_reboot();
        } else {
            extern void machine_shutdown(void);
            machine_shutdown();
        }
    }
}

void gui_mouse_wheel(int dz) {
    int lock_slot = canvas_mouse_lock_slot();
    if (lock_slot >= 0) {
        canvas_push_event(&canvases[lock_slot], GUI_EV_WHEEL, 0, dz, 0, 0);
        return;
    }
    int fs_slot = canvas_fullscreen_slot();
    if (fs_slot >= 0) {
        canvas_push_event(&canvases[fs_slot], GUI_EV_WHEEL, 0, dz, 0, 0);
        return;
    }
    int wheel_win = hit_window_id(hit_test(pointer_x, pointer_y));
    if (wheel_win >= 0 && window_blocked_by_modal(wheel_win)) {
        focus_window(wheel_win);
        return;
    }
    if (list_open) {
        list_sel = list_step(list_sel, -dz);
        mark_list_area(list_y(), list_height());
        return;
    }
    for (int i = win_live - 1; i >= 0; i--) {
        int id = zorder[i];
        struct window *w = &wins[id];
        if (!w->visible || !inside(pointer_x, pointer_y, w->x, w->y, w->w, w->h))
            continue;
        int cslot = canvas_slot_for_window(id);
        if (cslot >= 0 && canvases[cslot].open) {
            canvas_push_event(&canvases[cslot], GUI_EV_WHEEL, 0, dz, 0, 0);
            return;
        }
        struct console *cw = console_for_window(id);
        if (cw) {
            term_scroll_by(cw, dz * 3);
            return;
        }
        break;
    }
    int cslot = canvas_slot_for_window(focus_win);
    if (cslot >= 0 && canvases[cslot].open) {
        canvas_push_event(&canvases[cslot], GUI_EV_WHEEL, 0, dz, 0, 0);
        return;
    }
    struct console *fcw = console_for_window(focus_win);
    if (fcw) {
        term_scroll_by(fcw, dz * 3);
    }
}

void gui_mouse_event_ex(int x, int y, int dx, int dy, int buttons) {
    perf_mouse_events++;
    int lock_slot = canvas_mouse_lock_slot();
    if (lock_slot >= 0) {
        /* Relative mode: keep the desktop pointer frozen, feed the focused
         * canvas unclamped deltas and route every button there. */
        struct canvas_state *cs = &canvases[lock_slot];
        int down = (buttons & ~last_buttons) & 7;
        int up = (last_buttons & ~buttons) & 7;
        if (dx || dy)
            canvas_push_event(cs, GUI_EV_MOUSE_MOVE, dx, dy,
                              (u32)buttons | GUI_MOUSE_RELATIVE, 0);
        if (down)
            canvas_push_event(cs, GUI_EV_MOUSE_DOWN, 0, 0, (u32)buttons, 0);
        if (up)
            canvas_push_event(cs, GUI_EV_MOUSE_UP, 0, 0, (u32)buttons, 0);
        last_buttons = buttons;
        return;
    }
    int fs_slot = canvas_fullscreen_slot();
    if (fs_slot >= 0) {
        /* Fullscreen desktop coordinates are inverse-mapped to the logical
         * buffer; clicks in the letterbox are clamped to the edge. */
        struct canvas_state *cs = &canvases[fs_slot];
        int ox, oy, scale;
        if (canvas_fullscreen_geom(cs, &ox, &oy, &scale)) {
            int moved = (x != pointer_x || y != pointer_y);
            pointer_x = x;
            pointer_y = y;
            int lx = (x - ox) / scale;
            int ly = (y - oy) / scale;
            if (lx < 0) lx = 0;
            if (ly < 0) ly = 0;
            if (lx >= cs->w) lx = cs->w - 1;
            if (ly >= cs->h) ly = cs->h - 1;
            int down = (buttons & ~last_buttons) & 7;
            int up = (last_buttons & ~buttons) & 7;
            if (moved)
                canvas_push_event(cs, GUI_EV_MOUSE_MOVE, lx, ly, (u32)buttons, 0);
            if (down)
                canvas_push_event(cs, GUI_EV_MOUSE_DOWN, lx, ly, (u32)buttons, 0);
            if (up)
                canvas_push_event(cs, GUI_EV_MOUSE_UP, lx, ly, (u32)buttons, 0);
            last_buttons = buttons;
            return;
        }
    }
    pointer_x = x;
    pointer_y = y;
    int press = (buttons & 1) && !(last_buttons & 1);
    int release = !(buttons & 1) && (last_buttons & 1);
    int rpress = (buttons & 2) && !(last_buttons & 2);
    int rrelease = !(buttons & 2) && (last_buttons & 2);
    static int canvas_rdrag_slot = -1;
    if (canvas_rdrag_slot >= 0 &&
        (!canvases[canvas_rdrag_slot].open ||
         canvases[canvas_rdrag_slot].win_id < 0 ||
         canvases[canvas_rdrag_slot].win_id >= win_live ||
         !wins[canvases[canvas_rdrag_slot].win_id].visible))
        canvas_rdrag_slot = -1;
    int hit = hit_test(x, y);

    /* App-modal: a click on the owner (title/body/close/taskbar button) only
     * refocuses the modal; it must not start a drag or activate the owner. */
    int hit_win = hit_window_id(hit);
    if (hit_win >= 0 && window_blocked_by_modal(hit_win)) {
        focus_window(hit_win);
        last_buttons = buttons;
        return;
    }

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
        if (hit >= HIT_BODY_BASE && hit < HIT_BODY_BASE + win_live) {
            int wid = hit - HIT_BODY_BASE;
            int cslot = canvas_slot_for_window(wid);
            if (cslot >= 0 && canvases[cslot].open) {
                focus_window(wid);
                int cx = x - canvas_content_x(&wins[wid]);
                int cy = y - canvas_content_y(&wins[wid]);
                canvas_rdrag_slot = cslot;
                canvas_push_event(&canvases[cslot], GUI_EV_MOUSE_DOWN, cx, cy, (u32)buttons, 0);
                last_buttons = buttons;
                return;
            }
        }
        open_context(x, y);
        last_buttons = buttons;
        return;
    }

    if (rrelease && canvas_rdrag_slot >= 0) {
        int cid = canvases[canvas_rdrag_slot].win_id;
        int cx = x - canvas_content_x(&wins[cid]);
        int cy = y - canvas_content_y(&wins[cid]);
        canvas_push_event(&canvases[canvas_rdrag_slot], GUI_EV_MOUSE_UP, cx, cy, (u32)buttons, 0);
        canvas_rdrag_slot = -1;
        last_buttons = buttons;
        return;
    }

    if (vol_open) {
        if (press) {
            if (hit == HIT_VOL_SLIDER) {
                vol_drag = 1;
                pressed_hit = hit;
                vol_apply_from_x(x);
            } else if (hit == HIT_VOL_MUTE || hit == HIT_VOL_SETTINGS || hit == HIT_TB_VOL) {
                pressed_hit = hit;
            } else {
                int vx = vol_x(), vy = vol_y(), vw = vol_w(), vh = vol_h();
                if (!inside(x, y, vx, vy, vw, vh)) {
                    vol_open = 0;
                    vol_drag = 0;
                }
                pressed_hit = HIT_NONE;
            }
        } else if (vol_drag && (buttons & 1)) {
            vol_apply_from_x(x);
        }
        if (release) {
            vol_drag = 0;
            if (pressed_hit == HIT_VOL_MUTE && hit == HIT_VOL_MUTE) {
                (void)sb16_ctl(4u, 2u);
            } else if (pressed_hit == HIT_VOL_SETTINGS && hit == HIT_VOL_SETTINGS) {
                vol_open = 0;
                gui_shell_exec("settings sound");
            } else if (pressed_hit == HIT_TB_VOL && hit == HIT_TB_VOL) {
                vol_open = 0;
            }
            pressed_hit = HIT_NONE;
        }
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
            if (hit >= HIT_MENU_BASE && hit < HIT_MENU_BASE + MENU_ITEMS) {
                menu_sel = hit - HIT_MENU_BASE;
                pressed_hit = hit;
            } else {
                menu_open = 0;
                menu_sel = -1;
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

    {
        static int canvas_drag_slot = -1;
        int mpress = (buttons & 4) && !(last_buttons & 4);
        if (mpress && hit >= HIT_TB_WINDOW_BASE && hit < HIT_TB_WINDOW_BASE + win_live) {
            int wid = hit - HIT_TB_WINDOW_BASE;
            int cslot = canvas_slot_for_window(wid);
            if (cslot >= 0 && canvases[cslot].open) {
                if (canvases[cslot].handle != 0u) {
                    gui_win_close_owner(canvases[cslot].handle,
                                        canvases[cslot].owner_pid);
                    focus_window(wid);
                } else if (wins[wid].flags & GUI_CANVAS_CLOSE_CONFIRM) {
                    canvas_push_event(&canvases[cslot], GUI_EV_CLOSE, 0, 0, 0, 0);
                    focus_window(wid);
                } else {
                    canvas_key_capture = 0;
                    canvas_push_event(&canvases[cslot], GUI_EV_CLOSE, 0, 0, 0, 0);
                    canvases[cslot].queue[(u8)((canvases[cslot].qhead + 31) & 31)].closed = 1;
                    hide_window(wid);
                }
                last_buttons = buttons;
                return;
            }
        }
        if (canvas_drag_slot >= 0 &&
            (canvas_drag_slot >= canvas_live || !canvases[canvas_drag_slot].open ||
             canvases[canvas_drag_slot].win_id < 0 ||
             !wins[canvases[canvas_drag_slot].win_id].visible))
            canvas_drag_slot = -1;

        int target_slot = -1;
        if (canvas_drag_slot >= 0) {
            target_slot = canvas_drag_slot;
        } else if (hit >= HIT_BODY_BASE && hit < HIT_BODY_BASE + win_live) {
            int cslot = canvas_slot_for_window(hit - HIT_BODY_BASE);
            if (cslot >= 0 && canvases[cslot].open)
                target_slot = cslot;
        }
        if (target_slot >= 0) {
            int cid = canvases[target_slot].win_id;
            struct canvas_state *cs = &canvases[target_slot];
            int evx = x - canvas_content_x(&wins[cid]);
            int evy = y - canvas_content_y(&wins[cid]);
            if (press) {
                canvas_drag_slot = target_slot;
                canvas_push_event(cs, GUI_EV_MOUSE_DOWN, evx, evy, (u32)buttons, 0);
            } else if (release) {
                canvas_drag_slot = -1;
                canvas_push_event(cs, GUI_EV_MOUSE_UP, evx, evy, (u32)buttons, 0);
            } else {
                canvas_push_event(cs, GUI_EV_MOUSE_MOVE, evx, evy, (u32)buttons, 0);
            }
        } else if (release) {
            canvas_drag_slot = -1;
        }
    }

    if ((buttons & 4) && !(last_buttons & 4) &&
        hit >= HIT_BODY_BASE && hit < HIT_BODY_BASE + win_live) {
        int id = hit - HIT_BODY_BASE;
        int mci = console_index_for_window(id);
        if (mci >= 0) {
            focus_window(id);
            term_paste(mci);
            last_buttons = buttons;
            return;
        }
    }

    if (press) {
        pressed_hit = hit;
        if (sel_active && hit != HIT_BODY_BASE + sel_id && hit != HIT_SCROLL_BASE + sel_id)
            sel_clear();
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
            static int last_title_x;
            static int last_title_y;
            int id = hit - HIT_TITLE_BASE;
            int dx = x - last_title_x; if (dx < 0) dx = -dx;
            int dy = y - last_title_y; if (dy < 0) dy = -dy;
            if (last_title_id == id && (u32)(ticks - last_title_tick) < 35 &&
                dx <= 6 && dy <= 6) {
                last_title_id = -1;
                gui_toggle_maximize(id);
            } else {
                last_title_id = id;
                last_title_tick = ticks;
                last_title_x = x;
                last_title_y = y;
                focus_window(id);
                start_drag(id, x, y);
            }
        } else if (hit >= HIT_BODY_BASE && hit < HIT_BODY_BASE + win_live) {
            int id = hit - HIT_BODY_BASE;
            focus_window(id);
            int ctx_ci = console_index_for_window(id);
            if (ctx_ci >= 0) {
                struct console *c = &consoles[ctx_ci];
                int start = first_console_row(c);
                int rr = (y - (c->y + TEXT_DY)) / UI_ROW_H;
                int cc = (x - (c->x + TERM_PAD_X)) / 8;
                if (rr < 0) rr = 0;
                if (rr >= c->rows) rr = c->rows - 1;
                if (cc < 0) cc = 0;
                if (cc >= c->cols) cc = c->cols - 1;
                int lrow = start + rr;
                if (lrow >= c->n) lrow = c->n > 0 ? c->n - 1 : 0;
                if (sel_active)
                    sel_clear();
                if (sel_last_win == id && (u32)(ticks - sel_last_tick) < 35 &&
                    sel_last_r == lrow && sel_last_c == cc) {
                    int pr = term_phys(c, lrow);
                    char target_ch = c->term[pr][cc];
                    int is_ws = (target_ch == 0 || target_ch == ' ');
                    int wc0 = cc, wc1 = cc;
                    while (wc0 > 0) {
                        char ch = c->term[pr][wc0 - 1];
                        int ws = (ch == 0 || ch == ' ');
                        if (ws != is_ws)
                            break;
                        wc0--;
                    }
                    while (wc1 + 1 < c->cols) {
                        char ch = c->term[pr][wc1 + 1];
                        int ws = (ch == 0 || ch == ' ');
                        if (ws != is_ws)
                            break;
                        wc1++;
                    }
                    sel_id = id;
                    sel_active = 1;
                    sel_dragging = 0;
                    sel_r0 = sel_r1 = lrow;
                    sel_c0 = wc0;
                    sel_c1 = wc1;
                    sel_last_win = -1;
                    term_copy_selection(c);
                    mark_console_rect(c);
                } else {
                    sel_last_win = id;
                    sel_last_tick = ticks;
                    sel_last_r = lrow;
                    sel_last_c = cc;
                    sel_id = id;
                    sel_active = 0;
                    sel_dragging = 1;
                    sel_r0 = sel_r1 = lrow;
                    sel_c0 = sel_c1 = cc;
                }
            }
        } else if (hit == HIT_NONE) {
            focus_win = -1;
        }
    }

    if ((buttons & 1) && sel_dragging && sel_id >= 0) {
        struct console *c = console_for_window(sel_id);
        if (c) {
            int old_r = sel_r1, old_c = sel_c1;
            int old_scroll = c->scroll;
            if (y < c->y + TEXT_DY)
                term_scroll_by(c, 1);
            else if (y >= c->y + TEXT_DY + c->rows * UI_ROW_H)
                term_scroll_by(c, -1);
            int start = first_console_row(c);
            int rr = (y - (c->y + TEXT_DY)) / UI_ROW_H;
            int cc = (x - (c->x + TERM_PAD_X)) / 8;
            if (y < c->y + TEXT_DY) rr = 0;
            if (rr < 0) rr = 0;
            if (rr >= c->rows) rr = c->rows - 1;
            if (cc < 0) cc = 0;
            if (cc >= c->cols) cc = c->cols - 1;
            int lrow = start + rr;
            if (lrow >= c->n) lrow = c->n > 0 ? c->n - 1 : 0;
            sel_r1 = lrow;
            sel_c1 = cc;
            if (sel_r1 != sel_r0 || sel_c1 != sel_c0)
                sel_active = 1;
            if (old_r != sel_r1 || old_c != sel_c1 || old_scroll != c->scroll)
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
        if (sel_dragging) {
            sel_dragging = 0;
            if (sel_id >= 0 && sel_active) {
                struct console *c = console_for_window(sel_id);
                if (c) {
                    term_copy_selection(c);
                    mark_console_rect(c);
                }
            } else {
                sel_id = -1;
                sel_active = 0;
            }
        }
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

void gui_mouse_event(int x, int y, int buttons) {
    gui_mouse_event_ex(x, y, 0, 0, buttons);
}

/* -----------------------------------------------------------------------------
 * Keyboard
 * ----------------------------------------------------------------------------- */
void gui_key_ex2(u8 key, u8 mods, int down) {
    if (!down) {
        int slot = canvas_slot_for_window(focus_win);
        if (slot >= 0) {
            struct canvas_state *cs = &canvases[slot];
            /* Only release keys this canvas actually received.  This keeps
             * KEY_UP consistent even if capture flags changed mid-press. */
            if (canvas_key_down(cs, key)) {
                canvas_key_clear(cs, key);
                canvas_push_event(cs, GUI_EV_KEY_UP, 0, 0, (u32)mods, (u32)key);
            }
        }
        return;
    }
    /* Esc always releases a mouse grab, even if a menu was opened while the
     * game owned the input focus.  The key itself is still delivered below. */
    if (key == 27) {
        int lock_slot = canvas_mouse_lock_slot();
        if (lock_slot >= 0)
            canvas_mouse_clear(&canvases[lock_slot], 1);
    }
    if (ctx_open) {
        if (key == 27)
            ctx_open = 0;
        return;
    }
    if (vol_open) {
        if (key == 27) { vol_open = 0; vol_drag = 0; }
        return;
    }
    if (list_open) {
        if (key == 27) {
            list_open = 0;
        } else if (key == '\t' || key == GUI_KEY_DOWN) {
            list_sel = list_step(list_sel, 1);
        } else if (key == GUI_KEY_UP) {
            list_sel = list_step(list_sel, -1);
        } else if (key == '\n' || key == '\r') {
            int id = list_sel;
            list_open = 0;
            focus_window(id);
        }
        return;
    }
    if (menu_open) {
        if (key == 27) {
            menu_open = 0;
            menu_sel = -1;
        } else if (key == GUI_KEY_DOWN) {
            menu_sel = (menu_sel < 0) ? 0 : ((menu_sel + 1) % MENU_ITEMS);
        } else if (key == GUI_KEY_UP) {
            menu_sel = (menu_sel <= 0) ? (MENU_ITEMS - 1) : (menu_sel - 1);
        } else if (key == '\n' || key == '\r') {
            if (menu_sel >= 0 && menu_sel < MENU_ITEMS) {
                int act = HIT_MENU_BASE + menu_sel;
                menu_sel = -1;
                activate_hit(act);
            }
        }
        return;
    }
    if (canvas_slot_for_window(focus_win) >= 0) {
        int ci = canvas_slot_for_window(focus_win);
        if (ci >= 0) {
            struct canvas_state *cs = &canvases[ci];
            if (cs->key_capture) {
                canvas_key_set(cs, key);
                canvas_push_event(cs, GUI_EV_KEY, 0, 0, (u32)mods, (u32)key);
            }
        }
        return;
    }
    if (key == 27) {
        if (sel_active) {
            sel_clear();
            return;
        }
        if (console_index_for_window(focus_win) < 0)
            focus_window(WIN_C0);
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

void gui_key_ex(u8 key, u8 mods) {
    gui_key_ex2(key, mods, 1);
}

void gui_key(char ch) {
    gui_key_ex((u8)ch, 0u);
}

static void gui_cycle_window(int dir) {
    int start = focus_win;
    for (int k = 1; k <= win_live; k++) {
        int id = start + dir * k;
        while (id < 0) id += win_live;
        id %= win_live;
        if (!wins[id].visible || wins[id].minimized || (wins[id].flags & GUI_CANVAS_DESKTOP))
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
        menu_open = 0;
        list_open = 0;
        gui_shell_exec("settings about");
    } else if (key == 2) {
        menu_open = 0;
        list_open = 0;
        gui_shell_exec("settings system");
    } else if (key == 3) {
        focus_window(WIN_C0);
        menu_open = 0;
        list_open = 0;
    } else if (key == 4) {
        list_open = !list_open;
        list_sel = list_show(focus_win) ? focus_win : list_first();
        menu_open = 0;
        vol_open = 0;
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
    } else if (key == 15) {
        struct console *c = console_for_window(focus_win);
        if (c)
            term_scroll_by(c, c->rows > 1 ? c->rows - 1 : 1);
    } else if (key == 16) {
        struct console *c = console_for_window(focus_win);
        if (c)
            term_scroll_by(c, -(c->rows > 1 ? c->rows - 1 : 1));
    } else if (key == 17) {
        struct console *c = console_for_window(focus_win);
        if (c) {
            if (sel_active && sel_id == c->win_id)
                term_copy_selection(c);
            else
                term_copy_line(c);
        }
    } else if (key == 18) {
        int cid = console_index_for_window(focus_win);
        if (cid >= 0)
            term_paste(cid);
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



























