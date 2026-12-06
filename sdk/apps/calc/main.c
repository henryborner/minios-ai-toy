/* MiniOS 2.0 Calculator (sdk/apps/calc/main.c)
 *
 * Compact (<= 10 KB UMPZ) theme-aware Standard + Programmer (DEC/HEX/BIN)
 * calculator built directly on <ui_card.h>:
 *   - Standard Mode: 32-bit integer +, -, *, /, %, +/-, C, CE, BS, =
 *   - Programmer Mode: live HEX / DEC / BIN readout, HEX/DEC input toggle,
 *     A-F hex keypad, bitwise AND / OR / XOR / NOT / << / >>
 *   - Full mouse & keyboard support, adapts to all 4 MiniOS themes
 *
 * 100% original MIT code. Integer-only, MiniCC --slim -O1 --gui safe.
 */
#include <stdint.h>
#include <string.h>
#include <minios.h>
#include <ui_kit.h>

#define MENU_H   22
#define TAB_H    24
#define STATUS_H 20

#define OP_NONE  0
#define OP_ADD   1
#define OP_SUB   2
#define OP_MUL   3
#define OP_DIV   4
#define OP_MOD   5
#define OP_AND   6
#define OP_OR    7
#define OP_XOR   8
#define OP_SHL   9
#define OP_SHR   10

static int g_w = 340;
static int g_h = 362;
static UiCtx g_ui;
static int g_mx = -1;
static int g_my = -1;
static int g_mode = 0;   /* 0 = Standard, 1 = Programmer */
static int g_hex = 0;    /* 0 = DEC input, 1 = HEX input (in Programmer mode) */
static int32_t g_acc = 0;
static int32_t g_cur = 0;
static int g_op = OP_NONE;
static int g_new_num = 1;
static int g_err = 0;
static char g_status[48] = "Standard (DEC)";

static const char *const k_tabs[2] = { "Standard", "Programmer" };

static const char *const k_ops[11] = {
    "", "+", "-", "*", "/", "%", "&", "|", "^", "<<", ">>"
};
static void sync_status(void) {
    const char *m = g_mode ? (g_hex ? "Programmer (HEX)" : "Programmer (DEC)") : "Standard (DEC)";
    strcpy(g_status, m);
}

static void fmt_dec(char *out, int32_t v) {
    char tmp[16];
    int n = 0, p = 0;
    uint32_t u;
    if (v < 0) {
        out[p++] = '-';
        u = (uint32_t)(-(v + 1)) + 1u;
    } else {
        u = (uint32_t)v;
    }
    if (u == 0) { out[p++] = '0'; out[p] = '\0'; return; }
    while (u > 0 && n < 14) {
        tmp[n++] = (char)('0' + (u % 10u));
        u /= 10u;
    }
    while (n > 0) out[p++] = tmp[--n];
    out[p] = '\0';
}

static void fmt_hex(char *out, uint32_t v) {
    const char *hd = "0123456789ABCDEF";
    char tmp[10];
    int n = 0, p = 0;
    out[p++] = '0'; out[p++] = 'x';
    if (v == 0) { out[p++] = '0'; out[p] = '\0'; return; }
    while (v > 0 && n < 8) {
        tmp[n++] = hd[v & 0xFu];
        v >>= 4;
    }
    while (n > 0) out[p++] = tmp[--n];
    out[p] = '\0';
}

static void fmt_bin16(char *out, uint32_t v) {
    int p = 0;
    for (int i = 15; i >= 0; i--) {
        out[p++] = ((v >> i) & 1u) ? '1' : '0';
        if (i > 0 && (i & 3) == 0)
            out[p++] = ' ';
    }
    out[p] = '\0';
}

static void calc_clear(void) {
    g_acc = 0;
    g_cur = 0;
    g_op = OP_NONE;
    g_new_num = 1;
    g_err = 0;
}

static void calc_apply(void) {
    if (g_op == OP_NONE) {
        g_acc = g_cur;
        return;
    }
    int32_t a = g_acc, b = g_cur, r = 0;
    if (g_op == OP_ADD) r = a + b;
    else if (g_op == OP_SUB) r = a - b;
    else if (g_op == OP_MUL) r = a * b;
    else if (g_op == OP_DIV) {
        if (b == 0) { g_err = 1; strcpy(g_status, "Error: Divide by zero"); return; }
        if (a == (-2147483647 - 1) && b == -1) { g_err = 1; strcpy(g_status, "Error: Overflow"); return; }
        r = a / b;
    } else if (g_op == OP_MOD) {
        if (b == 0) { g_err = 1; strcpy(g_status, "Error: Mod by zero"); return; }
        r = (a == (-2147483647 - 1) && b == -1) ? 0 : (a % b);
    } else if (g_op == OP_AND) r = (int32_t)((uint32_t)a & (uint32_t)b);
    else if (g_op == OP_OR)  r = (int32_t)((uint32_t)a | (uint32_t)b);
    else if (g_op == OP_XOR) r = (int32_t)((uint32_t)a ^ (uint32_t)b);
    else if (g_op == OP_SHL) r = (int32_t)((uint32_t)a << ((uint32_t)b & 31u));
    else if (g_op == OP_SHR) r = (int32_t)((uint32_t)a >> ((uint32_t)b & 31u));
    g_acc = r;
    g_cur = r;
}

static void calc_digit(int d) {
    int base = (g_mode == 1 && g_hex) ? 16 : 10;
    if (d < 0 || d >= base) return;
    if (g_err) calc_clear();
    if (g_new_num) {
        g_cur = d;
        g_new_num = 0;
    } else if (base == 16) {
        g_cur = (int32_t)(((uint32_t)g_cur << 4) | (uint32_t)d);
    } else {
        if (g_cur >= 0) {
            if (g_cur < 214748364 || (g_cur == 214748364 && d <= 7))
                g_cur = g_cur * 10 + d;
        } else {
            if (g_cur > -214748364 || (g_cur == -214748364 && d <= 8))
                g_cur = (g_cur == -214748364 && d == 8) ? (-2147483647 - 1) : (g_cur * 10 - d);
        }
    }
}

static void calc_backspace(void) {
    if (g_err) { calc_clear(); return; }
    if (g_new_num) return;
    if (g_mode == 1 && g_hex)
        g_cur = (int32_t)((uint32_t)g_cur >> 4);
    else
        g_cur /= 10;
}

static void calc_op(int op) {
    if (g_err) calc_clear();
    if (!g_new_num) {
        calc_apply();
        if (g_err) return;
    } else if (g_op == OP_NONE) {
        g_acc = g_cur;
    }
    g_op = op;
    g_new_num = 1;
}

static void calc_equals(void) {
    if (g_err) { calc_clear(); return; }
    calc_apply();
    if (!g_err) {
        g_op = OP_NONE;
        g_new_num = 1;
    }
}

static void calc_action(const char *lbl) {
    if (!lbl || !lbl[0]) return;
    if (lbl[1] == '\0') {
        char c = lbl[0];
        if (c >= '0' && c <= '9') { calc_digit(c - '0'); return; }
        if (c >= 'A' && c <= 'F') { calc_digit(10 + (c - 'A')); return; }
        if (c == '+') { calc_op(OP_ADD); return; }
        if (c == '-') { calc_op(OP_SUB); return; }
        if (c == '*') { calc_op(OP_MUL); return; }
        if (c == '/') { calc_op(OP_DIV); return; }
        if (c == '%') { calc_op(OP_MOD); return; }
        if (c == '=') { calc_equals(); return; }
        
    }
    if (strcmp(lbl, "CLR") == 0) { calc_clear(); sync_status(); }
    else if (strcmp(lbl, "CE") == 0) { g_cur = 0; g_new_num = 1; g_err = 0; }
    else if (strcmp(lbl, "BS") == 0) { calc_backspace(); }
    else if (strcmp(lbl, "+/-") == 0) {
        if (g_cur == (-2147483647 - 1)) { g_err = 1; strcpy(g_status, "Error: Overflow"); }
        else g_cur = -g_cur;
    }
    else if (strcmp(lbl, "AND") == 0) { calc_op(OP_AND); }
    else if (strcmp(lbl, "OR") == 0)  { calc_op(OP_OR); }
    else if (strcmp(lbl, "XOR") == 0) { calc_op(OP_XOR); }
    else if (strcmp(lbl, "NOT") == 0) { g_cur = (int32_t)(~(uint32_t)g_cur); g_new_num = 0; }
    else if (strcmp(lbl, "<<") == 0)  { calc_op(OP_SHL); }
    else if (strcmp(lbl, ">>") == 0)  { calc_op(OP_SHR); }
    else if (strcmp(lbl, "HEX") == 0 || strcmp(lbl, "DEC") == 0) {
        g_hex = !g_hex;
        sync_status();
    }
}

static const char *const k_std_grid[20] = {
    "CLR", "CE", "BS", "/",
    "7",   "8",  "9",  "*",
    "4",   "5",  "6",  "-",
    "1",   "2",  "3",  "+",
    "+/-", "0",  "%",  "="
};

static const char *const k_prg_grid[30] = {
    "A",  "B",  "C",   "BS",  "AND",
    "D",  "E",  "F",   "NOT", "OR",
    "7",  "8",  "9",   "/",   "XOR",
    "4",  "5",  "6",   "*",   "<<",
    "1",  "2",  "3",   "-",   ">>",
    "HEX","0",  "CLR", "+",   "="
};

static void draw_and_hit(int clicked) {
    ui_ctx_begin_frame(&g_ui);

    /* 0. Top Menu Bar */
    static const char *const k_cmenus[3] = { "Edit", "View", "Help" };
    int menu_xs[3] = { 0, 0, 0 };
    int open_menu = ui_menubar(&g_ui, 500, 0, 0, g_w, MENU_H, k_cmenus, 3, menu_xs);
    int can_body = (g_ui.open_popup_id == 0);

    /* 1. Mode Tab Bar */
    int hov_tab = -1;
    if (can_body && ui_hit(g_mx, g_my, 0, MENU_H, g_w, TAB_H)) {
        int rel = g_mx - 10;
        if (rel >= 0) {
            int idx = rel / 108;
            if (idx >= 0 && idx < 2) {
                hov_tab = idx;
                if (clicked && g_mode != idx) {
                    g_mode = idx;
                    if (g_mode == 0) g_hex = 0;
                    sync_status();
                }
            }
        }
    }
    ui_tab_bar(0, MENU_H, g_w, TAB_H, k_tabs, 2, g_mode, hov_tab, 108);

    /* 2. Display Well */
    int pad = 10;
    int dy = MENU_H + TAB_H + 8;
    int dh = g_mode ? 78 : 54;
    int dw = g_w - pad * 2;
    ui_well(pad, dy, dw, dh);

    /* Expression hint line */
    char expr[40];
    expr[0] = '\0';
    if (g_op != OP_NONE) {
        if (g_mode && g_hex) fmt_hex(expr, (uint32_t)g_acc);
        else fmt_dec(expr, g_acc);
        strcat(expr, " ");
        strcat(expr, k_ops[g_op]);
    }
    if (expr[0]) {
        int ew = (int)strlen(expr) * UI_CHAR_W;
        minios_canvas_text(pad + dw - ew - 10, dy + 6, expr, ui_sec());
    }

    /* Main readout */
    char main_s[32];
    if (g_err) {
        strcpy(main_s, "Error");
    } else if (g_mode && g_hex) {
        fmt_hex(main_s, (uint32_t)g_cur);
    } else {
        fmt_dec(main_s, g_cur);
    }
    int mw = (int)strlen(main_s) * UI_CHAR_W;
    minios_canvas_text(pad + dw - mw - 10, dy + 24, main_s, ui_pri());

    if (g_mode == 1) {
        char hx[16], dc[16], bn[24], line[48];
        fmt_hex(hx, (uint32_t)g_cur);
        fmt_dec(dc, g_cur);
        fmt_bin16(bn, (uint32_t)g_cur);
        strcpy(line, "HEX "); strcat(line, hx);
        strcat(line, "   DEC "); strcat(line, dc);
        ui_text_clip(pad + 8, dy + 44, line, dw - 16, ui_accent());
        strcpy(line, "BIN "); strcat(line, bn);
        ui_text_clip(pad + 8, dy + 60, line, dw - 16, ui_sec());
    }

    /* 3. Keypad Grid */
    int gy = dy + dh + 8;
    int gh = g_h - gy - STATUS_H - 8;
    int rows = g_mode ? 6 : 5;
    int cols = g_mode ? 5 : 4;
    int gap = 5;
    int bw = (dw - gap * (cols - 1)) / cols;
    int bh = (gh - gap * (rows - 1)) / rows;
    if (bw < 24) bw = 24;
    if (bh < 20) bh = 20;

    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            const char *lbl = g_mode ? k_prg_grid[r * 5 + c] : k_std_grid[r * 4 + c];
            if (g_mode == 1 && r == 5 && c == 0)
                lbl = g_hex ? "DEC" : "HEX";
            int bx = pad + c * (bw + gap);
            int by = gy + r * (bh + gap);
            int hov = ui_hit(g_mx, g_my, bx, by, bw, bh);
            int prim = (lbl[0] == '=' && lbl[1] == '\0') ||
                       (g_mode == 1 && r == 5 && c == 0 && g_hex);
            int is_hex_letter = (g_mode == 1 && lbl[1] == '\0' && lbl[0] >= 'A' && lbl[0] <= 'F' && !g_hex);
            if (is_hex_letter) {
                ui_card(bx, by, bw, bh, ui_bg(), ui_div());
                ui_text_clip(bx + (bw - UI_CHAR_W) / 2, by + (bh - UI_CHAR_H) / 2, lbl, bw - 4, ui_sec());
            } else {
                ui_button(bx, by, bw, bh, lbl, prim, hov);
                if (clicked && can_body && hov)
                    calc_action(lbl);
            }
        }
    }

    /* 4. Status Bar */
    ui_statusbar(0, g_h - STATUS_H, g_w, STATUS_H, g_status);

    if (open_menu == 0) {
        static const char *const eitems[3] = { "Clear\tDel", "Clear Entry", "Backspace" };
        int mi = ui_menu_popup(&g_ui, 500, menu_xs[0], MENU_H, 148, eitems, 3);
        if (mi == 0) calc_clear();
        else if (mi == 1) { g_cur = 0; g_new_num = 1; }
        else if (mi == 2) calc_backspace();
    } else if (open_menu == 1) {
        const char *vitems[4] = {
            g_mode == 0 ? "[x] Standard\tM" : "[ ] Standard\tM",
            g_mode == 1 ? "[x] Programmer\tM" : "[ ] Programmer\tM",
            "---",
            !g_mode ? "! [ ] Hex Input\tH" : (g_hex ? "[x] Hex Input\tH" : "[ ] Hex Input\tH")
        };
        int mi = ui_menu_popup(&g_ui, 501, menu_xs[1], MENU_H, 168, vitems, 4);
        if (mi == 0) { g_mode = 0; g_hex = 0; sync_status(); }
        else if (mi == 1) { g_mode = 1; sync_status(); }
        else if (mi == 3 && g_mode) { g_hex = !g_hex; sync_status(); }
    } else if (open_menu == 2) {
        static const char *const hitems[2] = {
            "! 0-9 A-F  + - * / %", "! & | ^ ~  Enter = ="
        };
        (void)ui_menu_popup(&g_ui, 502, menu_xs[2], MENU_H, 188, hitems, 2);
    }
    ui_ctx_end_frame(&g_ui);
}

int main(void) {
    if (minios_canvas_open("Calculator") < 0)
        return 1;
    minios_canvas_config(340, 382, 340, 382, MINIOS_CANVAS_FIXED_SIZE);
    minios_canvas_size(&g_w, &g_h);
    ui_ctx_init(&g_ui);
    g_ui.w = g_w; g_ui.h = g_h;
    minios_canvas_batch(1);
    minios_canvas_capture(1);
    draw_and_hit(0);

    int running = 1;
    int last_theme = minios_get_theme();
    struct minios_canvas_event ev;

    while (running) {
        int dirty = 0, clicked = 0;
        while (minios_canvas_event(&ev) > 0) {
            ui_ctx_event(&g_ui, &ev);
            if (ev.closed || ev.type == MINIOS_EV_CLOSE) {
                running = 0;
                break;
            }
            if (ev.type == MINIOS_EV_RESIZE) {
                if (ev.width > 0 && ev.height > 0) {
                    g_w = (int)ev.width;
                    g_h = (int)ev.height;
                }
                dirty = 1;
            } else if (ev.type == MINIOS_EV_MOUSE_MOVE) {
                g_mx = (int)ev.x; g_my = (int)ev.y; dirty = 1;
            } else if (ev.type == MINIOS_EV_MOUSE_DOWN) {
                g_mx = (int)ev.x; g_my = (int)ev.y; clicked = 1; dirty = 1;
            } else if (ev.type == MINIOS_EV_KEY) {
                int k = (int)ev.key;
                dirty = 1;
                if (k == MINIOS_KEY_ESC) { if (g_ui.open_popup_id) g_ui.open_popup_id = 0; else running = 0; }
                else if (k >= '0' && k <= '9') calc_digit(k - '0');
                else if (k >= 'a' && k <= 'f') { if (g_mode && g_hex) calc_digit(10 + k - 'a'); else if (k == 'c') calc_clear(); }
                else if (k >= 'A' && k <= 'F') { if (g_mode && g_hex) calc_digit(10 + k - 'A'); else if (k == 'C') calc_clear(); }
                else if (k == '+') calc_op(OP_ADD);
                else if (k == '-') calc_op(OP_SUB);
                else if (k == '*') calc_op(OP_MUL);
                else if (k == '/') calc_op(OP_DIV);
                else if (k == '%') calc_op(OP_MOD);
                else if (k == '&') calc_op(OP_AND);
                else if (k == '|') calc_op(OP_OR);
                else if (k == '^') calc_op(OP_XOR);
                else if (k == '~') { g_cur = (int32_t)(~(uint32_t)g_cur); g_new_num = 0; }
                else if (k == '\r' || k == '\n' || k == '=') calc_equals();
                else if (k == '\b' || k == 127) calc_backspace();
                else if (k == MINIOS_KEY_DEL) calc_clear();
                else if (k == 'm' || k == 'M') {
                    g_mode = !g_mode;
                    if (!g_mode) g_hex = 0;
                    sync_status();
                } else if ((k == 'h' || k == 'H') && g_mode) {
                    g_hex = !g_hex;
                    sync_status();
                }
            }
        }
        int tnow = minios_get_theme();
        if (tnow != last_theme) { last_theme = tnow; dirty = 1; }
        if (running && dirty) {
            if (clicked) {
                draw_and_hit(1);
                draw_and_hit(0);
            } else {
                draw_and_hit(0);
            }
        } else {
            minios_sleep_ms(16);
        }
    }

    minios_canvas_capture(0);
    minios_canvas_batch(0);
    minios_canvas_close();
    return 0;
}
