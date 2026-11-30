/* MiniOS 2.0 Minimalist Win10 Card UI Header (sdk/include/ui_card.h)
 * 100% original MIT code. Header-only, integer-only, MiniCC --slim -O1 safe.
 *
 * Reuses the exact 8bpp palette indices programmed by c/gui.c set_palette()
 * (indices 0..15 Fluent ANSI + indices 232..255 win10_ui_palette) and
 * minios_canvas_* primitives (8x8 bitmap font).
 */
#ifndef MINIOS_SDK_UI_CARD_H
#define MINIOS_SDK_UI_CARD_H

#include <stdint.h>
#include <string.h>
#include <minios.h>

/* ---- Exact Win10 Minimalist Card palette indices from c/gui.c ---- */
#define UI_COL_BG          237u /* #F3F5F8 soft window background */
#define UI_COL_SURF        15u  /* #FFFFFF pure white card surface */
#define UI_COL_HOV         239u /* #E8EDF3 hover / progress track */
#define UI_COL_BDR         240u /* #CFD6DF card outer border */
#define UI_COL_DIV         241u /* #E3E8EE subtle inner divider */
#define UI_COL_PRI         242u /* #1D232A primary text */
#define UI_COL_SEC         243u /* #5C6672 secondary text */
#define UI_COL_DARK_WIN    248u /* #1C2028 dark window surface */
#define UI_COL_DARK_CARD   249u /* #252A34 dark card surface */
#define UI_COL_DARK_BDR    250u /* #373E4C dark border */
#define UI_COL_ACCENT      251u /* #0078D4 Win10 Fluent Blue */
#define UI_COL_ACCENT_SOFT 252u /* #DCEBFB soft selection tint */
#define UI_COL_ACCENT_HOV  253u /* #1B8AE0 accent hover */

/* Semantic status tones from base_palette (0..15) */
#define UI_COL_OK          2u   /* Fluent Forest Green */
#define UI_COL_TEAL        3u   /* Modern Teal */
#define UI_COL_ERR         4u   /* Fluent Red */
#define UI_COL_WARN        6u   /* Warm Amber */
#define UI_COL_WHITE       15u  /* Pure White */

/* Canvas text uses fixed 8x8 bitmap glyphs */
#define UI_CHAR_W          8
#define UI_CHAR_H          8

static inline int ui_hit(int mx, int my, int x, int y, int w, int h) {
    return mx >= x && mx < x + w && my >= y && my < y + h;
}

static inline void ui_text_clip(int x, int y, const char *s, int max_px,
                                uint32_t color) {
    if (!s || max_px < UI_CHAR_W)
        return;
    int max_chars = max_px / UI_CHAR_W;
    if (max_chars > 95)
        max_chars = 95;
    int len = (int)strlen(s);
    if (len <= max_chars) {
        minios_canvas_text(x, y, s, color);
        return;
    }
    char buf[96];
    if (max_chars >= 3) {
        memcpy(buf, s, (size_t)(max_chars - 2));
        buf[max_chars - 2] = '.';
        buf[max_chars - 1] = '.';
        buf[max_chars] = '\0';
    } else {
        memcpy(buf, s, (size_t)max_chars);
        buf[max_chars] = '\0';
    }
    minios_canvas_text(x, y, buf, color);
}

static inline void ui_card(int x, int y, int w, int h,
                           uint32_t fill, uint32_t border) {
    if (w <= 0 || h <= 0)
        return;
    minios_canvas_rect(x, y, w, h, fill);
    minios_canvas_box(x, y, w, h, border);
}

static inline void ui_card_header(int x, int y, int w,
                                  const char *title, uint32_t accent) {
    ui_text_clip(x + 10, y + 8, title, w - 20, accent);
    minios_canvas_rect(x + 10, y + 21, w - 20, 1, UI_COL_DIV);
}

static inline void ui_progress_bar(int x, int y, int w, int h,
                                   uint32_t num, uint32_t den, uint32_t fg) {
    if (w < 4 || h < 4)
        return;
    minios_canvas_rect(x, y, w, h, UI_COL_HOV);
    minios_canvas_box(x, y, w, h, UI_COL_BDR);
    if (den == 0)
        return;
    if (num > den)
        num = den;
    while (den > 0x00FFFFFFu) {
        num >>= 1;
        den >>= 1;
    }
    int inner_w = w - 2;
    int fill_w = (int)((num * (uint32_t)inner_w) / den);
    if (num > 0 && fill_w < 2)
        fill_w = 2;
    if (fill_w > inner_w)
        fill_w = inner_w;
    if (fill_w > 0)
        minios_canvas_rect(x + 1, y + 1, fill_w, h - 2, fg);
}

static inline void ui_button(int x, int y, int w, int h,
                             const char *label, int primary, int hovered) {
    uint32_t bg, bdr, fg;
    if (primary) {
        bg = hovered ? UI_COL_ACCENT_HOV : UI_COL_ACCENT;
        bdr = bg;
        fg = UI_COL_WHITE;
    } else {
        bg = hovered ? UI_COL_HOV : UI_COL_SURF;
        bdr = hovered ? UI_COL_ACCENT : UI_COL_BDR;
        fg = UI_COL_PRI;
    }
    ui_card(x, y, w, h, bg, bdr);
    int len = (int)strlen(label);
    int tx = x + (w - len * UI_CHAR_W) / 2;
    int ty = y + (h - UI_CHAR_H) / 2;
    if (tx < x + 4)
        tx = x + 4;
    ui_text_clip(tx, ty, label, w - 8, fg);
}

static inline void ui_tab_bar(int x, int y, int w, int h,
                              const char *const *labels, int count,
                              int active, int hover_idx, int tab_w) {
    minios_canvas_rect(x, y, w, h, UI_COL_SURF);
    minios_canvas_rect(x, y + h - 1, w, 1, UI_COL_DIV);
    for (int i = 0; i < count; i++) {
        int tx = x + 10 + i * tab_w;
        int is_act = (i == active);
        int is_hov = (i == hover_idx && !is_act);
        if (is_hov)
            minios_canvas_rect(tx, y + 2, tab_w - 6, h - 4, UI_COL_HOV);
        int len = (int)strlen(labels[i]);
        int lx = tx + ((tab_w - 6) - len * UI_CHAR_W) / 2;
        int ly = y + (h - UI_CHAR_H) / 2;
        if (lx < tx + 4)
            lx = tx + 4;
        ui_text_clip(lx, ly, labels[i], tab_w - 10,
                     is_act ? UI_COL_ACCENT : UI_COL_SEC);
        if (is_act)
            minios_canvas_rect(tx + 4, y + h - 3, tab_w - 14, 2, UI_COL_ACCENT);
    }
}

static inline void ui_badge(int x, int y, const char *label,
                            uint32_t bg, uint32_t fg) {
    int len = (int)strlen(label);
    int bw = len * UI_CHAR_W + 8;
    minios_canvas_rect(x, y, bw, 12, bg);
    minios_canvas_text(x + 4, y + 2, label, fg);
}

#endif /* MINIOS_SDK_UI_CARD_H */
