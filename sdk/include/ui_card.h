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

/* ---- Truecolor 32bpp Win10 Minimalist Card palette (8bpp auto-quantized) ---- */
#define UI_COL_RGB(r, g, b) minios_rgb32((r), (g), (b))
#define UI_COL_BG          (MINIOS_COLOR_RGB32 | 0xF3F5F8u) /* soft window background */
#define UI_COL_SURF        (MINIOS_COLOR_RGB32 | 0xFFFFFFu) /* pure white card surface */
#define UI_COL_HOV         (MINIOS_COLOR_RGB32 | 0xE8EDF3u) /* hover / progress track */
#define UI_COL_BDR         (MINIOS_COLOR_RGB32 | 0xCFD6DFu) /* card outer border */
#define UI_COL_DIV         (MINIOS_COLOR_RGB32 | 0xE3E8EEu) /* subtle inner divider */
#define UI_COL_PRI         (MINIOS_COLOR_RGB32 | 0x1D232Au) /* primary text */
#define UI_COL_SEC         (MINIOS_COLOR_RGB32 | 0x5C6672u) /* secondary text */
#define UI_COL_DARK_WIN    (MINIOS_COLOR_RGB32 | 0x1C2028u) /* dark window surface */
#define UI_COL_DARK_CARD   (MINIOS_COLOR_RGB32 | 0x252A34u) /* dark card surface */
#define UI_COL_DARK_BDR    (MINIOS_COLOR_RGB32 | 0x373E4Cu) /* dark border */
#define UI_COL_ACCENT      (MINIOS_COLOR_RGB32 | 0x0078D4u) /* Win10 Fluent Blue */
#define UI_COL_ACCENT_SOFT (MINIOS_COLOR_RGB32 | 0xDCEBFBu) /* soft selection tint */
#define UI_COL_ACCENT_HOV  (MINIOS_COLOR_RGB32 | 0x1B8AE0u) /* accent hover */

/* Semantic status tones */
#define UI_COL_OK          (MINIOS_COLOR_RGB32 | 0x107C10u) /* Fluent Forest Green */
#define UI_COL_TEAL        (MINIOS_COLOR_RGB32 | 0x008B94u) /* Modern Teal */
#define UI_COL_ERR         (MINIOS_COLOR_RGB32 | 0xC42B1Cu) /* Fluent Red */
#define UI_COL_WARN        (MINIOS_COLOR_RGB32 | 0x9D5D00u) /* Warm Amber */
#define UI_COL_WHITE       (MINIOS_COLOR_RGB32 | 0xFFFFFFu) /* Pure White */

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

static inline void ui_divider(int x, int y, int w) {
    if (w > 0)
        minios_canvas_rect(x, y, w, 1, UI_COL_DIV);
}

static inline void ui_button_ex(int x, int y, int w, int h,
                                const char *label, uint32_t bg,
                                uint32_t bdr, uint32_t fg) {
    ui_card(x, y, w, h, bg, bdr);
    if (!label)
        return;
    int len = (int)strlen(label);
    int tx = x + (w - len * UI_CHAR_W) / 2;
    int ty = y + (h - UI_CHAR_H) / 2;
    if (tx < x + 4)
        tx = x + 4;
    ui_text_clip(tx, ty, label, w - 8, fg);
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
    ui_button_ex(x, y, w, h, label, bg, bdr, fg);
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
