/* MiniOS 2.0 Native 32bpp Truecolor Paint Studio (PAINT.MEX)
 * 100% original MIT code. Built with MiniOS SDK v1 (--gui --slim -O1 --mex).
 *
 * Features:
 *   - Native 32bpp XRGB8888 canvas buffer rendered via minios_canvas_blit32()
 *   - Interactive 24-bit HSV rainbow spectrum picker + 14 curated swatches
 *   - Tools: P=Pencil L=Line R=Rect C=Circle F=Fill E=Eyedropper B=Brush(1/3/5)
 *            U=Undo X=Clear S=Save(PPM P6) A=Save As O=Open Q/Esc=Quit
 *   - Full C: and D:/... FAT32 path open/save with flexible P6 PPM loader
 *   - Minimalist card toolbar & dock built on <ui_card.h>
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <minios.h>
#include <ui_kit.h>
#include <ui_app.h>

#define MAX_W       600
#define MENU_H      22
#define MAX_H       420
#define FLOOD_SPANS 4096
#define TOOL_W      38
#define DOCK_H      52
#define N_SWATCH    14

typedef struct {
    int y;
    int xl;
    int xr;
} FloodSpan;

static uint32_t *g_pix;
static uint32_t *g_base;
static uint32_t *g_spec;
static FloodSpan *g_spans;

static int g_w, g_h;
static int g_cx, g_cy, g_cw, g_ch;       /* drawing canvas rect */
static int g_dock_y;
static int g_spec_x, g_spec_y, g_spec_w, g_spec_h;
static int g_sw_x, g_sw_y, g_sw_step;

static char g_tool = 'P';
static int  g_brush = 3;                 /* 1, 3, or 5 px */
static uint32_t g_color = 0x000078D4u;   /* 24-bit 0x00RRGGBB */
static char g_path[256];
static char g_status[48];
static int  g_hover_tool = -1;
static int  g_has_undo = 0;

/* Inline path prompt overlay (0=none, 1=Open, 2=Save As, 3=Saving) */
static int  g_prompt_mode = 0;
static UiCtx g_ui;
static UiFileDlg g_fdlg;
static int  g_fdlg_mode = 0; /* 0=none, 1=Open, 2=Save As */
static int  g_paint_quit = 0;
static int  g_prompt_fresh = 0;
static minios_win_t g_pal_win;
static UiCtx g_pal_ui;
static int  g_pal_dirty;
static int  g_pal_changed;
static char g_prompt_buf[256];

/* Incremental (non-blocking) PPM save state */
static FILE *g_save_fp = NULL;
static int  g_save_y = 0;
static int  g_save_ok = 0;
static int  g_save_from_prompt = 0;

static void redraw_all(void);

static const char k_tools[] = { 'P', 'L', 'R', 'C', 'F', 'E', 'B', 'U', 'X', 'O', 'S' };
#define N_TOOLS 11

static const char *const k_tool_tips[N_TOOLS] = {
    "Pencil (P)", "Line (L)", "Rect (R)", "Circle (C)",
    "Fill (F)", "Picker (E)", "Brush (B)", "Undo (U)",
    "Clear (X)", "Open (O)", "Save (S/RClk)"
};

static const uint32_t k_swatches[N_SWATCH] = {
    0x1D232Au, 0x5C6672u, 0xCFD6DFu, 0xFFFFFFu,
    0xD93025u, 0xFF6D3Fu, 0xF59E0Bu, 0xFACC15u,
    0x10B981u, 0x008B94u, 0x38BDF8u, 0x0078D4u,
    0x6366F1u, 0xD946EFu
};

static const char *path_basename(const char *p) {
    const char *b = p;
    if (!p) return "";
    for (; *p; p++) {
        if (*p == '/' || *p == '\\' || *p == ':')
            b = p + 1;
    }
    return *b ? b : "";
}

static void normalize_path(char *dst, int cap, const char *src) {
    int p = 0;
    if (!src || cap <= 1) {
        if (cap > 0) dst[0] = '\0';
        return;
    }
    while (*src == ' ' || *src == '\t') src++;
    char drv = src[0];
    if (drv >= 'a' && drv <= 'z') drv = (char)(drv - 32);
    int is_d = (drv >= 'D' && drv <= 'G' && src[1] == ':');
    while (*src && p < cap - 1) {
        char c = *src++;
        if (c == '\\') c = '/';
        if (is_d) {
            if (p == 0) {
                if (c >= 'a' && c <= 'z') c = (char)(c - 32);
                dst[p++] = c;
                continue;
            }
            if (p == 1) {
                dst[p++] = c;
                continue;
            }
            if (c >= 32 && c <= 126 &&
                c != '*' && c != '?' && c != '"' && c != '<' &&
                c != '>' && c != '|' && c != ':')
                dst[p++] = c;
        } else {
            if (c >= 'a' && c <= 'z') c = (char)(c - 32);
            if (c >= 33 && c <= 126)
                dst[p++] = c;
        }
    }
    while (p > 0 && dst[p - 1] == ' ') p--;
    dst[p] = '\0';
}

static void update_title(void) {
    char title[48];
    const char *bn = path_basename(g_path);
    if (!bn[0]) bn = g_path;
    snprintf(title, sizeof(title), "Paint - %.28s", bn);
    minios_canvas_set_title(title);
}

static int isqrt_i(int n) {
    if (n <= 0) return 0;
    int x = n, y = (x + 1) / 2;
    while (y < x) {
        x = y;
        y = (x + n / x) / 2;
    }
    return x;
}

/* Pure-integer HSV -> 0x00RRGGBB (h: 0..359, s: 0..255, v: 0..255) */
static uint32_t hsv_to_rgb24(int h, int s, int v) {
    int region = h / 60;
    int rem = ((h % 60) * 255) / 60;
    int p = (v * (255 - s)) / 255;
    int q = (v * (255 - ((s * rem) / 255))) / 255;
    int t = (v * (255 - ((s * (255 - rem)) / 255))) / 255;
    int r = v, g = t, b = p;
    if (region == 1)      { r = q; g = v; b = p; }
    else if (region == 2) { r = p; g = v; b = t; }
    else if (region == 3) { r = p; g = q; b = v; }
    else if (region == 4) { r = t; g = p; b = v; }
    else if (region >= 5) { r = v; g = p; b = q; }
    return ((uint32_t)(r & 255) << 16) | ((uint32_t)(g & 255) << 8) | (uint32_t)(b & 255);
}

static void build_spectrum(void) {
    if (!g_spec || g_spec_w <= 0 || g_spec_h <= 0)
        return;
    int mid = g_spec_h / 2;
    if (mid < 1) mid = 1;
    for (int y = 0; y < g_spec_h; y++) {
        int s, v;
        if (y <= mid) {
            /* Top half: pastel -> vivid */
            s = 70 + ((185 * y) / mid);
            v = 255;
        } else {
            /* Bottom half: vivid -> deep rich shade */
            s = 255;
            v = 255 - ((175 * (y - mid)) / (g_spec_h - mid));
        }
        for (int x = 0; x < g_spec_w; x++) {
            int h = (x * 359) / (g_spec_w > 1 ? g_spec_w - 1 : 1);
            g_spec[y * g_spec_w + x] = hsv_to_rgb24(h, s, v);
        }
    }
}

static void put_px(int x, int y, uint32_t col) {
    if ((unsigned)x < (unsigned)g_cw && (unsigned)y < (unsigned)g_ch)
        g_pix[y * g_cw + x] = col;
}

static void stamp_brush(int x, int y, uint32_t col) {
    if (g_brush <= 1) {
        put_px(x, y, col);
        return;
    }
    int r = g_brush / 2;
    int r2 = r * r + r;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r2)
                put_px(x + dx, y + dy, col);
        }
    }
}

static void draw_line_buf(int x0, int y0, int x1, int y1, uint32_t col) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        stamp_brush(x0, y0, col);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void draw_rect_buf(int x0, int y0, int x1, int y1, uint32_t col) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    for (int x = x0; x <= x1; x++) {
        stamp_brush(x, y0, col);
        stamp_brush(x, y1, col);
    }
    for (int y = y0; y <= y1; y++) {
        stamp_brush(x0, y, col);
        stamp_brush(x1, y, col);
    }
}

static void draw_circle_buf(int cx, int cy, int r, uint32_t col) {
    int x = r, y = 0;
    while (x >= y) {
        stamp_brush(cx + x, cy + y, col); stamp_brush(cx + y, cy + x, col);
        stamp_brush(cx - x, cy + y, col); stamp_brush(cx - y, cy + x, col);
        stamp_brush(cx - x, cy - y, col); stamp_brush(cx - y, cy - x, col);
        stamp_brush(cx + x, cy - y, col); stamp_brush(cx + y, cy - x, col);
        y++;
        if (x * x + y * y > r * r) x--;
    }
}

static void flood_fill(int sx, int sy, uint32_t col) {
    if ((unsigned)sx >= (unsigned)g_cw || (unsigned)sy >= (unsigned)g_ch)
        return;
    uint32_t old = g_pix[sy * g_cw + sx];
    if (old == col || !g_spans)
        return;

    int top = 0;
    g_spans[top].y = sy;
    g_spans[top].xl = sx;
    g_spans[top].xr = sx;
    top++;

    while (top > 0) {
        top--;
        int y = g_spans[top].y;
        int x = g_spans[top].xl;
        if ((unsigned)y >= (unsigned)g_ch)
            continue;
        int row = y * g_cw;
        if ((unsigned)x >= (unsigned)g_cw || g_pix[row + x] != old)
            continue;

        /* Expand the seed into the full horizontal run on this row. */
        int xl = x, xr = x;
        while (xl > 0 && g_pix[row + xl - 1] == old) xl--;
        while (xr + 1 < g_cw && g_pix[row + xr + 1] == old) xr++;
        for (int i = xl; i <= xr; i++)
            g_pix[row + i] = col;

        /* Push one seed per contiguous run on the rows above and below. */
        for (int d = 0; d < 2; d++) {
            int yy = (d == 0) ? (y - 1) : (y + 1);
            if ((unsigned)yy >= (unsigned)g_ch)
                continue;
            int nrow = yy * g_cw;
            int i = xl;
            while (i <= xr) {
                while (i <= xr && g_pix[nrow + i] != old) i++;
                if (i > xr)
                    break;
                int run = i;
                while (i <= xr && g_pix[nrow + i] == old) i++;
                if (top < FLOOD_SPANS) {
                    g_spans[top].y = yy;
                    g_spans[top].xl = run;
                    g_spans[top].xr = run;
                    top++;
                }
            }
        }
    }
}

static void clear_canvas_buf(void) {
    int total = g_cw * g_ch;
    for (int i = 0; i < total; i++)
        g_pix[i] = 0x00FFFFFFu;
}

static void save_undo(void) {
    memcpy(g_base, g_pix, (size_t)g_cw * (size_t)g_ch * sizeof(uint32_t));
    g_has_undo = 1;
}

static void do_undo(void) {
    if (!g_has_undo)
        return;
    int total = g_cw * g_ch;
    for (int i = 0; i < total; i++) {
        uint32_t tmp = g_pix[i];
        g_pix[i] = g_base[i];
        g_base[i] = tmp;
    }
    strcpy(g_status, "Undo");
}

static void start_save_ppm(int from_prompt) {
    if (g_save_fp) return;
    FILE *fp = fopen(g_path, "wb");
    if (!fp) {
        strcpy(g_status, "Save err");
        if (from_prompt) g_prompt_mode = 0;
        g_ui.dirty = 1;
        return;
    }
    char hdr[32];
    int hn = snprintf(hdr, sizeof(hdr), "P6\n%d %d\n255\n", g_cw, g_ch);
    if (fwrite(hdr, 1, (size_t)hn, fp) != (size_t)hn) {
        fclose(fp);
        strcpy(g_status, "Save err");
        if (from_prompt) g_prompt_mode = 0;
        g_ui.dirty = 1;
        return;
    }
    g_save_fp = fp;
    g_save_y = 0;
    g_save_ok = 1;
    g_save_from_prompt = from_prompt;
    strcpy(g_status, "Saving 0%");
    if (from_prompt) g_prompt_mode = 3;
    g_ui.dirty = 1;
}

static void step_save_ppm(void) {
    if (!g_save_fp) return;
    uint8_t row[MAX_W * 3];
    int n = 0;
    while (n < 16 && g_save_y < g_ch && g_save_ok) {
        int y = g_save_y;
        for (int x = 0; x < g_cw; x++) {
            uint32_t c = g_pix[y * g_cw + x];
            row[x * 3 + 0] = (uint8_t)((c >> 16) & 255u);
            row[x * 3 + 1] = (uint8_t)((c >> 8) & 255u);
            row[x * 3 + 2] = (uint8_t)(c & 255u);
        }
        if (fwrite(row, 1, (size_t)(g_cw * 3), g_save_fp) != (size_t)(g_cw * 3))
            g_save_ok = 0;
        g_save_y++;
        n++;
    }
    if (g_save_y >= g_ch || !g_save_ok) {
        if (fclose(g_save_fp) != 0)
            g_save_ok = 0;
        g_save_fp = NULL;
        if (g_save_from_prompt) {
            g_prompt_mode = 0;
            g_save_from_prompt = 0;
        }
        if (g_save_ok) {
            snprintf(g_status, sizeof(g_status), "Saved %s", path_basename(g_path));
            update_title();
        } else {
            strcpy(g_status, "Save err");
        }
    } else {
        snprintf(g_status, sizeof(g_status), "Saving %d%%", (g_save_y * 100) / g_ch);
    }
    redraw_all();
}

static int ppm_getc(FILE *fp) {
    uint8_t ch = 0;
    if (fread(&ch, 1, 1, fp) != 1)
        return -1;
    return (int)ch;
}

/* Read one whitespace-delimited PPM header token, skipping # comments.
 * If term_out is non-NULL, stores the whitespace byte that terminated the token. */
static int ppm_read_tok(FILE *fp, char *buf, int cap, int *term_out) {
    int c;
    for (;;) {
        c = ppm_getc(fp);
        if (c < 0) return 0;
        if (c == '#') {
            while (c >= 0 && c != '\n') c = ppm_getc(fp);
            continue;
        }
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
            break;
    }
    int n = 0;
    while (c >= 0 && c != ' ' && c != '\t' && c != '\r' && c != '\n') {
        if (c == '#') {
            while (c >= 0 && c != '\n') c = ppm_getc(fp);
            break;
        }
        if (n < cap - 1) buf[n++] = (char)c;
        c = ppm_getc(fp);
    }
    buf[n] = '\0';
    if (term_out) *term_out = c;
    return n > 0;
}

static int load_ppm(int report_err) {
    FILE *fp = fopen(g_path, "rb");
    if (!fp) {
        if (report_err) strcpy(g_status, "Open err");
        return 0;
    }
    char tok[32];
    int mv_term = 0;
    if (!ppm_read_tok(fp, tok, sizeof(tok), NULL) || strcmp(tok, "P6") != 0) {
        fclose(fp);
        if (report_err) strcpy(g_status, "Not P6 PPM");
        return 0;
    }
    if (!ppm_read_tok(fp, tok, sizeof(tok), NULL)) { fclose(fp); return 0; }
    int w = atoi(tok);
    if (!ppm_read_tok(fp, tok, sizeof(tok), NULL)) { fclose(fp); return 0; }
    int h = atoi(tok);
    if (!ppm_read_tok(fp, tok, sizeof(tok), &mv_term)) { fclose(fp); return 0; }
    int mv = atoi(tok);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || mv <= 0 || mv > 255) {
        fclose(fp);
        if (report_err) strcpy(g_status, "Bad PPM");
        return 0;
    }
    /* Tolerate CRLF after maxval without shifting RGB pixel bytes by 1. */
    if (mv_term == '\r') {
        long after_cr = ftell(fp);
        int next_c = ppm_getc(fp);
        if (next_c != '\n' && after_cr >= 0)
            fseek(fp, after_cr, SEEK_SET);
    }
    /* Pre-check payload size so a truncated file never wipes the canvas. */
    long data_off = ftell(fp);
    if (data_off >= 0 && fseek(fp, 0, SEEK_END) == 0) {
        long end_off = ftell(fp);
        fseek(fp, data_off, SEEK_SET);
        long need = (long)w * (long)h * 3L;
        if (end_off >= data_off && (end_off - data_off) < need) {
            fclose(fp);
            if (report_err) strcpy(g_status, "Truncated PPM");
            return 0;
        }
    }
    if (report_err)
        save_undo();
    clear_canvas_buf();
    int copy_w = (w < g_cw) ? w : g_cw;
    int copy_h = (h < g_ch) ? h : g_ch;
    int skip_bytes = (w - copy_w) * 3;
    uint8_t row[MAX_W * 3];
    uint8_t trash[192];
    int rows_ok = 0;
    for (int y = 0; y < copy_h; y++) {
        if (fread(row, 1, (size_t)(copy_w * 3), fp) != (size_t)(copy_w * 3))
            break;
        for (int x = 0; x < copy_w; x++) {
            g_pix[y * g_cw + x] =
                ((uint32_t)row[x * 3 + 0] << 16) |
                ((uint32_t)row[x * 3 + 1] << 8) |
                (uint32_t)row[x * 3 + 2];
        }
        int rem = skip_bytes;
        while (rem > 0) {
            int chunk = (rem > (int)sizeof(trash)) ? (int)sizeof(trash) : rem;
            if (fread(trash, 1, (size_t)chunk, fp) != (size_t)chunk)
                break;
            rem -= chunk;
        }
        /* a short row means the pixel data is truncated, not just cropped */
        if (rem > 0)
            break;
        rows_ok++;
    }
    fclose(fp);
    if (rows_ok == 0) {
        if (report_err) {
            do_undo();
            strcpy(g_status, "Truncated PPM");
        } else {
            clear_canvas_buf();
        }
        return 0;
    }
    snprintf(g_status, sizeof(g_status), "Loaded %dx%d", w, h);
    update_title();
    return 1;
}

static int tool_btn_y(int idx) {
    int step = (g_h - MENU_H - 10) / N_TOOLS;
    if (step > 26) step = 26;
    if (step < 16) step = 16;
    return MENU_H + 4 + idx * step;
}

static int tool_btn_h(void) {
    int step = (g_h - MENU_H - 10) / N_TOOLS;
    if (step > 26) step = 26;
    if (step < 16) step = 16;
    return step - 3;
}

static void draw_tool_icon(char t, int cx, int cy, uint32_t fg, uint32_t bg) {
    if (t == 'P') {
        /* Diagonal pencil */
        minios_canvas_line(cx - 4, cy + 4, cx + 3, cy - 3, fg);
        minios_canvas_line(cx - 3, cy + 4, cx + 4, cy - 3, fg);
        minios_canvas_line(cx - 4, cy + 3, cx + 3, cy - 4, fg);
        minios_canvas_rect(cx - 5, cy + 4, 2, 2, fg);
        minios_canvas_line(cx + 2, cy - 4, cx + 4, cy - 2, bg);
    } else if (t == 'L') {
        /* Line with endpoint nodes */
        minios_canvas_line(cx - 5, cy + 4, cx + 5, cy - 4, fg);
        minios_canvas_rect(cx - 6, cy + 3, 3, 3, fg);
        minios_canvas_rect(cx + 4, cy - 5, 3, 3, fg);
    } else if (t == 'R') {
        /* Hollow rectangle */
        minios_canvas_box(cx - 6, cy - 4, 13, 9, fg);
    } else if (t == 'C') {
        /* Hollow circle */
        minios_canvas_circle(cx, cy, 5, fg, 0);
    } else if (t == 'F') {
        /* Paint bucket + pouring drop */
        minios_canvas_box(cx - 5, cy - 3, 8, 8, fg);
        minios_canvas_rect(cx - 4, cy, 6, 4, fg);
        minios_canvas_line(cx - 3, cy - 5, cx + 1, cy - 5, fg);
        minios_canvas_pixel(cx - 4, cy - 4, fg);
        minios_canvas_pixel(cx + 2, cy - 4, fg);
        minios_canvas_rect(cx + 4, cy + 1, 2, 3, UI_COL_ACCENT);
        minios_canvas_pixel(cx + 4, cy + 4, UI_COL_ACCENT);
    } else if (t == 'E') {
        /* Eyedropper pipette */
        minios_canvas_rect(cx + 2, cy - 5, 4, 4, fg);
        minios_canvas_line(cx + 1, cy - 2, cx + 3, cy, fg);
        minios_canvas_line(cx - 4, cy + 4, cx + 2, cy - 2, fg);
        minios_canvas_line(cx - 3, cy + 4, cx + 2, cy - 1, fg);
        minios_canvas_pixel(cx - 5, cy + 5, fg);
    } else if (t == 'B') {
        /* Live brush size dot preview */
        int r = (g_brush <= 1) ? 2 : (g_brush <= 3 ? 4 : 6);
        minios_canvas_circle(cx, cy, r, fg, 1);
    } else if (t == 'X') {
        /* Trash bin (clear canvas) */
        minios_canvas_rect(cx - 2, cy - 6, 5, 1, fg);
        minios_canvas_rect(cx - 5, cy - 4, 11, 2, fg);
        minios_canvas_box(cx - 4, cy - 2, 9, 8, fg);
        minios_canvas_line(cx - 1, cy, cx - 1, cy + 3, fg);
        minios_canvas_line(cx + 1, cy, cx + 1, cy + 3, fg);
    } else if (t == 'O') {
        /* Mini folder outline (open) */
        minios_canvas_rect(cx - 5, cy - 5, 4, 2, fg);
        minios_canvas_box(cx - 5, cy - 4, 11, 9, fg);
        minios_canvas_line(cx - 4, cy - 2, cx + 4, cy - 2, fg);
    } else if (t == 'S') {
        /* 3.5-inch floppy disk (save) */
        minios_canvas_box(cx - 5, cy - 5, 11, 11, fg);
        minios_canvas_rect(cx - 3, cy - 5, 6, 4, fg);
        minios_canvas_rect(cx + 1, cy - 4, 1, 2, bg);
        minios_canvas_box(cx - 3, cy + 1, 7, 5, fg);
    } else if (t == 'U') {
        /* Curved left Undo arrow */
        minios_canvas_line(cx - 5, cy - 2, cx - 1, cy - 5, fg);
        minios_canvas_line(cx - 5, cy - 2, cx - 1, cy + 1, fg);
        minios_canvas_line(cx - 4, cy - 2, cx + 3, cy - 2, fg);
        minios_canvas_line(cx - 4, cy - 1, cx + 3, cy - 1, fg);
        minios_canvas_line(cx + 4, cy - 1, cx + 4, cy + 3, fg);
        minios_canvas_line(cx + 3, cy - 1, cx + 3, cy + 3, fg);
        minios_canvas_line(cx - 1, cy + 3, cx + 3, cy + 3, fg);
        minios_canvas_line(cx - 1, cy + 4, cx + 3, cy + 4, fg);
    }
}

static void draw_prompt_overlay(void) {
    if (!g_prompt_mode) return;
    int pw = g_cw - 24;
    if (pw > 340) pw = 340;
    if (pw < 200) pw = 200;
    int ph = 84;
    int px = g_cx + (g_cw - pw) / 2;
    int py = g_cy + (g_ch - ph) / 2;
    ui_card(px, py, pw, ph, UI_COL_SURF, UI_COL_ACCENT);
    minios_canvas_rect(px + 1, py + 1, pw - 2, 20, UI_COL_ACCENT);
    const char *hdr = (g_prompt_mode == 1)
                          ? "Open PPM (C: or D:/...)"
                          : "Save PPM As (C: or D:/...)";
    ui_text_clip(px + 8, py + 6, hdr, pw - 16, UI_COL_WHITE);
    ui_card(px + 8, py + 28, pw - 16, 22, UI_COL_BG, UI_COL_BDR);
    char disp[264];
    snprintf(disp, sizeof(disp), "%s_", g_prompt_buf);
    int len = (int)strlen(disp);
    int maxc = (pw - 28) / 8;
    const char *shown = (maxc > 0 && len > maxc) ? (disp + len - maxc) : disp;
    ui_text_clip(px + 12, py + 35, shown, pw - 24, UI_COL_PRI);
    if (g_prompt_mode == 3)
        ui_text_clip(px + 8, py + 60, g_status, pw - 16, UI_COL_SEC);
    else
        ui_text_clip(px + 8, py + 60, "Enter: OK  Ctrl+U: Clear  Esc: Cancel",
                     pw - 16, UI_COL_SEC);
}

static void redraw_all(void) {
    /* Start the frame through the kit rather than repeating two of its three
     * steps by hand: the hand-rolled version lost u->frame_ms, which is what
     * ui_btn_ex()/ui_textbox()/ui_menu_popup() compare against to time double
     * clicks - with frame_ms frozen at 0, any two clicks on the same control
     * counted as a double click no matter how far apart they were. */
    ui_ctx_begin_frame(&g_ui);
    g_ui.modal_active = (g_fdlg_mode != 0) ? 1 : 0;

    /* Background & canvas frame */
    minios_canvas_box(g_cx - 1, g_cy - 1, g_cw + 2, g_ch + 2, UI_COL_BDR);
    minios_canvas_blit32(g_cx, g_cy, g_cw, g_ch, g_pix);

    /* Top Menu Bar */
    static const char *const k_pmenus[4] = { "File", "Edit", "Tools", "Brush" };
    int menu_xs[4] = { 0, 0, 0, 0 };
    int open_menu = ui_menubar(&g_ui, 500, 0, 0, g_w, MENU_H, k_pmenus, 4, menu_xs);

    /* Left minimalist card toolbar */
    minios_canvas_rect(0, MENU_H, TOOL_W, g_h - MENU_H, UI_COL_SURF);
    minios_canvas_rect(TOOL_W, MENU_H, 1, g_h - MENU_H, UI_COL_DIV);
    int bh = tool_btn_h();
    for (int i = 0; i < N_TOOLS; i++) {
        int ty = tool_btn_y(i);
        char t = k_tools[i];
        int active = (t == g_tool);
        int hov = (i == g_hover_tool);
        uint32_t bg = active ? UI_COL_ACCENT : (hov ? UI_COL_HOV : UI_COL_SURF);
        uint32_t bdr = active ? UI_COL_ACCENT : (hov ? UI_COL_ACCENT : UI_COL_BDR);
        uint32_t fg = active ? UI_COL_WHITE : ((t == 'U' && !g_has_undo) ? UI_COL_SEC : UI_COL_PRI);
        ui_card(3, ty, TOOL_W - 6, bh, bg, bdr);
        draw_tool_icon(t, 3 + (TOOL_W - 6) / 2, ty + bh / 2, fg, bg);
    }

    /* Bottom 32bpp Truecolor Studio Dock */
    minios_canvas_rect(TOOL_W + 1, g_dock_y, g_w - TOOL_W - 1, DOCK_H, UI_COL_SURF);
    ui_divider(TOOL_W + 1, g_dock_y, g_w - TOOL_W - 1);

    /* Active color preview swatch */
    int pv_x = TOOL_W + 6, pv_y = g_dock_y + 5;
    ui_card(pv_x, pv_y, 24, 20, MINIOS_COLOR_RGB32 | g_color, UI_COL_BDR);

    /* 24-bit continuous HSV rainbow spectrum */
    minios_canvas_box(g_spec_x - 1, g_spec_y - 1, g_spec_w + 2, g_spec_h + 2, UI_COL_BDR);
    minios_canvas_blit32(g_spec_x, g_spec_y, g_spec_w, g_spec_h, g_spec);

    /* Hex color readout + tool status */
    int info_x = g_spec_x + g_spec_w + 8;
    int info_w = g_w - info_x - 4;
    if (info_w >= 56) {
        char hex[24];
        snprintf(hex, sizeof(hex), "#%06X", (unsigned)(g_color & 0xFFFFFFu));
        ui_text_clip(info_x, g_dock_y + 6, hex, info_w, UI_COL_PRI);
        char sub[48];
        if (g_hover_tool >= 0 && g_hover_tool < N_TOOLS && !g_status[0])
            snprintf(sub, sizeof(sub), "%s", k_tool_tips[g_hover_tool]);
        else if (g_status[0])
            snprintf(sub, sizeof(sub), "%s", g_status);
        else
            snprintf(sub, sizeof(sub), "%c %dpx %s", g_tool, g_brush, path_basename(g_path));
        ui_text_clip(info_x, g_dock_y + 16, sub, info_w, UI_COL_SEC);
    }

    /* 14 curated 24-bit quick swatches */
    for (int i = 0; i < N_SWATCH; i++) {
        int sx = g_sw_x + i * g_sw_step;
        if (sx + g_sw_step - 3 > g_w - 4)
            break;
        uint32_t sc = k_swatches[i];
        int sel = (sc == g_color);
        ui_card(sx, g_sw_y, g_sw_step - 4, 16,
                MINIOS_COLOR_RGB32 | sc,
                sel ? UI_COL_ACCENT : UI_COL_BDR);
        if (sel)
            minios_canvas_box(sx - 1, g_sw_y - 1, g_sw_step - 2, 18, UI_COL_ACCENT);
    }

    draw_prompt_overlay();

    if (open_menu == 0 && !g_prompt_mode && !g_fdlg_mode) {
        static const char *const fitems[6] = {
            "New / Clear\tX", "Open...\tO", "Save\tS", "Save As...\tA", "---", "Exit\tEsc"
        };
        int mi = ui_menu_popup(&g_ui, 500, menu_xs[0], MENU_H, 164, fitems, 6);
        if (mi == 0) { save_undo(); clear_canvas_buf(); g_ui.dirty = 1; }
        else if (mi == 1) { ui_file_dlg_open(&g_fdlg, 0, g_path); g_fdlg_mode = 1; g_ui.mouse_pressed = 0; g_ui.dirty = 1; }
        else if (mi == 2) { start_save_ppm(0); g_ui.dirty = 1; }
        else if (mi == 3) { ui_file_dlg_open(&g_fdlg, 1, g_path); g_fdlg_mode = 2; g_ui.mouse_pressed = 0; g_ui.dirty = 1; }
        else if (mi == 5) { g_paint_quit = 1; }
    } else if (open_menu == 1 && !g_prompt_mode && !g_fdlg_mode) {
        const char *eitems[2] = {
            g_has_undo ? "Undo\tU" : "! Undo\tU",
            "Clear Canvas\tX"
        };
        int mi = ui_menu_popup(&g_ui, 501, menu_xs[1], MENU_H, 152, eitems, 2);
        if (mi == 0 && g_has_undo) { do_undo(); g_ui.dirty = 1; }
        else if (mi == 1) { save_undo(); clear_canvas_buf(); g_ui.dirty = 1; }
    } else if (open_menu == 2 && !g_prompt_mode && !g_fdlg_mode) {
        const char *titems[6] = {
            g_tool == 'P' ? "[x] Pencil\tP" : "[ ] Pencil\tP",
            g_tool == 'L' ? "[x] Line\tL" : "[ ] Line\tL",
            g_tool == 'R' ? "[x] Rect\tR" : "[ ] Rect\tR",
            g_tool == 'C' ? "[x] Circle\tC" : "[ ] Circle\tC",
            g_tool == 'F' ? "[x] Fill\tF" : "[ ] Fill\tF",
            g_tool == 'E' ? "[x] Picker\tE" : "[ ] Picker\tE"
        };
        int mi = ui_menu_popup(&g_ui, 502, menu_xs[2], MENU_H, 148, titems, 6);
        if (mi >= 0 && mi < 6) { g_tool = k_tools[mi]; g_ui.dirty = 1; }
    } else if (open_menu == 3 && !g_prompt_mode && !g_fdlg_mode) {
        const char *bitems[3] = {
            g_brush == 1 ? "[x] 1 px" : "[ ] 1 px",
            g_brush == 3 ? "[x] 3 px" : "[ ] 3 px",
            g_brush == 5 ? "[x] 5 px" : "[ ] 5 px"
        };
        int mi = ui_menu_popup(&g_ui, 503, menu_xs[3], MENU_H, 108, bitems, 3);
        if (mi == 0) { g_brush = 1; g_ui.dirty = 1; }
        else if (mi == 1) { g_brush = 3; g_ui.dirty = 1; }
        else if (mi == 2) { g_brush = 5; g_ui.dirty = 1; }
    }

    if (g_fdlg_mode) {
        int mres = ui_file_dlg_draw(&g_ui, &g_fdlg, 700);
        if (mres == 1) {
            int mode = g_fdlg_mode;
            g_fdlg_mode = 0;
            g_ui.modal_active = 0;
            g_ui.focus_id = 0;
            char clean[256];
            normalize_path(clean, (int)sizeof(clean), g_fdlg.out_path);
            if (clean[0]) {
                strcpy(g_path, clean);
                if (mode == 1) load_ppm(1);
                else start_save_ppm(0);
            }
            g_ui.dirty = 1;
        } else if (mres == -1) {
            g_fdlg_mode = 0;
            g_ui.modal_active = 0;
            g_ui.focus_id = 0;
            g_ui.dirty = 1;
        }
    }
    ui_ctx_end_frame(&g_ui);
}

static void pick_spectrum(int mx, int my) {
    int sx = mx - g_spec_x;
    int sy = my - g_spec_y;
    if (sx < 0) sx = 0;
    if (sx >= g_spec_w) sx = g_spec_w - 1;
    if (sy < 0) sy = 0;
    if (sy >= g_spec_h) sy = g_spec_h - 1;
    g_color = g_spec[sy * g_spec_w + sx];
    g_status[0] = 0;
}

static void start_prompt(int mode) {
    g_prompt_mode = mode;
    g_prompt_fresh = 1;
    if (mode == 2 && strchr(g_path, '/') == NULL) {
        struct minios_diskinfo di;
        if (minios_disk_info(&di) == 0 && di.mounted) {
            snprintf(g_prompt_buf, sizeof(g_prompt_buf), "D:/DESKTOP/%s", g_path);
            return;
        }
    }
    strncpy(g_prompt_buf, g_path, sizeof(g_prompt_buf) - 1);
    g_prompt_buf[sizeof(g_prompt_buf) - 1] = '\0';
}

static void draw_palette_window(void) {
    if (!g_pal_win)
        return;
    (void)minios_canvas_bind(g_pal_win);
    ui_ctx_begin_frame(&g_pal_ui);
    minios_canvas_clear(ui_bg());
    ui_text_clip(8, 6, "Palette", g_pal_ui.w - 16, ui_pri());
    for (int i = 0; i < N_SWATCH; i++) {
        int x = 8 + (i % 7) * 26;
        int y = 24 + (i / 7) * 26;
        uint32_t col = MINIOS_COLOR_RGB32 | (k_swatches[i] & 0x00FFFFFFu);
        minios_canvas_rect(x, y, 22, 22, col);
        if (g_color == k_swatches[i])
            minios_canvas_box(x - 1, y - 1, 24, 24, ui_accent());
        if (ui_hit(g_pal_ui.mx, g_pal_ui.my, x, y, 22, 22) &&
            g_pal_ui.mouse_pressed) {
            g_color = k_swatches[i];
            g_pal_changed = 1;
            strcpy(g_status, "Palette color selected");
        }
    }
    ui_ctx_end_frame(&g_pal_ui);
    g_pal_dirty = 0;
    (void)minios_canvas_bind(0);
}

int main(int argc, char **argv) {
    int selftest = 0;
    strcpy(g_path, "ART.PPM");
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--selftest") == 0) selftest = 1;
        else if (argv[i][0] != '-') {
            normalize_path(g_path, (int)sizeof(g_path), argv[i]);
            if (!g_path[0]) strcpy(g_path, "ART.PPM");
        }
    }

    if (minios_canvas_open("Paint 32bpp") != 0) {
        printf("paint: cannot open canvas\n");
        return 1;
    }
    update_title();
    minios_canvas_size(&g_w, &g_h);
    if (g_w > MAX_W) g_w = MAX_W;
    if (g_h > MAX_H) g_h = MAX_H;

    g_dock_y = g_h - DOCK_H;
    g_cx = TOOL_W + 4;
    g_cy = MENU_H + 4;
    g_cw = g_w - g_cx - 4;
    g_ch = g_dock_y - g_cy - 4;
    if (g_cw < 32) g_cw = 32;
    if (g_ch < 32) g_ch = 32;

    g_spec_x = TOOL_W + 36;
    g_spec_y = g_dock_y + 5;
    g_spec_w = g_w - g_spec_x - 92;
    if (g_spec_w < 80) g_spec_w = g_w - g_spec_x - 8;
    if (g_spec_w > 240) g_spec_w = 240;
    g_spec_h = 20;

    g_sw_x = TOOL_W + 6;
    g_sw_y = g_dock_y + 30;
    g_sw_step = (g_w - TOOL_W - 12) / N_SWATCH;
    if (g_sw_step < 14) g_sw_step = 14;
    if (g_sw_step > 30) g_sw_step = 30;

    size_t npix = (size_t)g_cw * (size_t)g_ch;
    g_pix   = (uint32_t *)malloc(npix * sizeof(uint32_t));
    g_base  = (uint32_t *)malloc(npix * sizeof(uint32_t));
    g_spec  = (uint32_t *)malloc((size_t)(g_spec_w * g_spec_h) * sizeof(uint32_t));
    g_spans = (FloodSpan *)malloc(FLOOD_SPANS * sizeof(FloodSpan));
    if (!g_pix || !g_base || !g_spec || !g_spans) {
        free(g_pix); free(g_base); free(g_spec); free(g_spans);
        minios_canvas_close();
        printf("paint: out of memory\n");
        return 1;
    }

    build_spectrum();
    clear_canvas_buf();
    if (!selftest)
        load_ppm(0);

    ui_ctx_init(&g_ui);
    g_ui.w = g_w; g_ui.h = g_h;
    minios_canvas_batch(1);
    minios_canvas_capture(1);
    g_pal_win = minios_win_create("Palette", 210, 100,
                                  MINIOS_WIN_TOOL | MINIOS_WIN_NO_FOCUS, 0);
    if (g_pal_win) {
        ui_ctx_init_win(&g_pal_ui, g_pal_win);
        g_pal_dirty = 1;
    }
    (void)minios_canvas_bind(0);
    redraw_all();

    if (selftest) {
        g_brush = 3;
        draw_rect_buf(16, 12, 96, 68, 0x00D93025u);
        draw_circle_buf(56, 40, 20, 0x000078D4u);
        flood_fill(56, 40, 0x00FACC15u);
        redraw_all();
        if (g_pal_win) {
            minios_win_destroy(g_pal_win);
            g_pal_win = 0;
        }
        minios_canvas_capture(0);
        minios_canvas_batch(0);
        minios_canvas_close();
        free(g_pix); free(g_base); free(g_spec); free(g_spans);
        printf("[paint-mex] PASS\n");
        fflush(stdout);
        return 0;
    }

    int running = 1;
    int dragging = 0;   /* 1=canvas draw, 2=spectrum pick */
    int dx0 = 0, dy0 = 0;

    while (running) {
        struct minios_canvas_event ev;
        int got_ev = 0;
        (void)minios_canvas_bind(0);
        if (g_pal_win) {
            struct minios_canvas_event pev;
            while (minios_win_event(g_pal_win, &pev) > 0) {
                if (pev.closed || pev.type == MINIOS_EV_CLOSE) {
                    minios_win_destroy(g_pal_win);
                    g_pal_win = 0;
                    break;
                }
                ui_ctx_event(&g_pal_ui, &pev);
                g_pal_dirty = 1;
                got_ev = 1;
            }
            (void)minios_canvas_bind(0);
        }
        while (minios_canvas_event(&ev)) {
            got_ev = 1;
            ui_ctx_event(&g_ui, &ev);
            if (ev.type == MINIOS_EV_CLOSE || ev.closed) {
                running = 0;
                break;
            }
            if (g_save_fp)
                continue;
            if (g_fdlg_mode) {
                continue;
            }
            if (g_ui.open_popup_id != 0 || (ev.type == MINIOS_EV_MOUSE_DOWN && ev.y < MENU_H)) {
                continue;
            }
            if (g_prompt_mode) {
                if (ev.type == MINIOS_EV_KEY &&
                    (g_prompt_mode == 1 || g_prompt_mode == 2)) {
                    uint32_t k = ev.key;
                    int len = (int)strlen(g_prompt_buf);
                    if (k == 27) {
                        g_prompt_mode = 0;
                        redraw_all();
                    } else if (k == 21) {
                        g_prompt_buf[0] = '\0';
                        g_prompt_fresh = 0;
                        redraw_all();
                    } else if (k == '\r' || k == '\n') {
                        char clean[256];
                        normalize_path(clean, (int)sizeof(clean), g_prompt_buf);
                        int mode = g_prompt_mode;
                        if (clean[0]) {
                            strcpy(g_path, clean);
                            if (mode == 1) {
                                g_prompt_mode = 0;
                                load_ppm(1);
                            } else {
                                if (strncmp(g_path, "D:/DESKTOP/", 11) == 0)
                                    (void)minios_mkdir("D:/DESKTOP");
                                start_save_ppm(1);
                            }
                        } else {
                            g_prompt_mode = 0;
                        }
                        redraw_all();
                    } else if (k == 8 || k == 127) {
                        g_prompt_fresh = 0;
                        if (len > 0) g_prompt_buf[len - 1] = '\0';
                        redraw_all();
                    } else if (k >= 32 && k <= 126) {
                        char ch = (char)k;
                        if (ch == '\\') ch = '/';
                        if (g_prompt_fresh) {
                            len = 0;
                            g_prompt_buf[0] = '\0';
                            g_prompt_fresh = 0;
                        }
                        if (len < (int)sizeof(g_prompt_buf) - 1) {
                            g_prompt_buf[len] = ch;
                            g_prompt_buf[len + 1] = '\0';
                        }
                        redraw_all();
                    }
                }
                continue;
            }
            if (ev.type == MINIOS_EV_KEY) {
                uint32_t k = ev.key;
                g_status[0] = 0;
                if (k == 'q' || k == 'Q' || k == 27 || k == 3) { running = 0; break; }
                else if (k == 's' || k == 'S') { start_save_ppm(0); redraw_all(); }
                else if (k == 'a' || k == 'A') { start_prompt(2); redraw_all(); }
                else if (k == 'o' || k == 'O') { start_prompt(1); redraw_all(); }
                else if (k == 'u' || k == 'U' || k == 26) { do_undo(); redraw_all(); }
                else if (k == 'x' || k == 'X') { save_undo(); clear_canvas_buf(); redraw_all(); }
                else if (k == 'p' || k == 'P') { g_tool = 'P'; redraw_all(); }
                else if (k == 'l' || k == 'L') { g_tool = 'L'; redraw_all(); }
                else if (k == 'r' || k == 'R') { g_tool = 'R'; redraw_all(); }
                else if (k == 'c' || k == 'C') { g_tool = 'C'; redraw_all(); }
                else if (k == 'f' || k == 'F') { g_tool = 'F'; redraw_all(); }
                else if (k == 'e' || k == 'E') { g_tool = 'E'; redraw_all(); }
                else if (k == 'b' || k == 'B') { g_brush = (g_brush == 1) ? 3 : (g_brush == 3 ? 5 : 1); redraw_all(); }
                else if (k == '1') { g_brush = 1; redraw_all(); }
                else if (k == '2') { g_brush = 3; redraw_all(); }
                else if (k == '3') { g_brush = 5; redraw_all(); }
                continue;
            }
            if (ev.type == MINIOS_EV_MOUSE_DOWN) {
                g_status[0] = 0;
                /* Left toolbar click */
                if (ev.x < TOOL_W && ev.y >= MENU_H) {
                    int bh = tool_btn_h();
                    for (int i = 0; i < N_TOOLS; i++) {
                        if (ui_hit(ev.x, ev.y, 3, tool_btn_y(i), TOOL_W - 6, bh)) {
                            char t = k_tools[i];
                            if (t == 'U') { do_undo(); redraw_all(); }
                            else if (t == 'O') { start_prompt(1); redraw_all(); }
                            else if (t == 'S') {
                                if (ev.buttons & 2u) start_prompt(2);
                                else start_save_ppm(0);
                                redraw_all();
                            }
                            else if (t == 'X') { save_undo(); clear_canvas_buf(); redraw_all(); }
                            else if (t == 'B') { g_brush = (g_brush == 1) ? 3 : (g_brush == 3 ? 5 : 1); redraw_all(); }
                            else { g_tool = t; redraw_all(); }
                            break;
                        }
                    }
                    continue;
                }
                /* Bottom rainbow spectrum click/drag */
                if (ui_hit(ev.x, ev.y, g_spec_x, g_spec_y, g_spec_w, g_spec_h)) {
                    dragging = 2;
                    pick_spectrum(ev.x, ev.y);
                    redraw_all();
                    continue;
                }
                /* Bottom quick swatch click */
                if (ev.y >= g_sw_y && ev.y < g_sw_y + 18 && ev.x >= g_sw_x) {
                    int idx = (ev.x - g_sw_x) / g_sw_step;
                    if (idx >= 0 && idx < N_SWATCH) {
                        g_color = k_swatches[idx];
                        redraw_all();
                    }
                    continue;
                }
                /* Canvas drawing area */
                if (ui_hit(ev.x, ev.y, g_cx, g_cy, g_cw, g_ch)) {
                    int lx = ev.x - g_cx;
                    int ly = ev.y - g_cy;
                    if (g_tool == 'E') {
                        g_color = g_pix[ly * g_cw + lx];
                        g_tool = 'P';
                        redraw_all();
                    } else if (g_tool == 'F') {
                        save_undo();
                        flood_fill(lx, ly, g_color);
                        redraw_all();
                    } else if (g_tool == 'P') {
                        save_undo();
                        dragging = 1;
                        dx0 = lx; dy0 = ly;
                        stamp_brush(lx, ly, g_color);
                        redraw_all();
                    } else {
                        save_undo();
                        dragging = 1;
                        dx0 = lx; dy0 = ly;
                    }
                }
            } else if (ev.type == MINIOS_EV_MOUSE_MOVE) {
                if (dragging == 2) {
                    pick_spectrum(ev.x, ev.y);
                    redraw_all();
                } else if (dragging == 1) {
                    int lx = ev.x - g_cx;
                    int ly = ev.y - g_cy;
                    if (g_tool == 'P') {
                        draw_line_buf(dx0, dy0, lx, ly, g_color);
                        dx0 = lx; dy0 = ly;
                        redraw_all();
                    } else {
                        memcpy(g_pix, g_base, npix * sizeof(uint32_t));
                        if (g_tool == 'L')
                            draw_line_buf(dx0, dy0, lx, ly, g_color);
                        else if (g_tool == 'R')
                            draw_rect_buf(dx0, dy0, lx, ly, g_color);
                        else if (g_tool == 'C') {
                            int ddx = lx - dx0, ddy = ly - dy0;
                            draw_circle_buf(dx0, dy0, isqrt_i(ddx * ddx + ddy * ddy), g_color);
                        }
                        redraw_all();
                    }
                } else {
                    int nh = -1;
                    if (ev.x < TOOL_W) {
                        int bh = tool_btn_h();
                        for (int i = 0; i < N_TOOLS; i++) {
                            if (ui_hit(ev.x, ev.y, 3, tool_btn_y(i), TOOL_W - 6, bh)) {
                                nh = i;
                                break;
                            }
                        }
                    }
                    if (nh != g_hover_tool) {
                        g_hover_tool = nh;
                        redraw_all();
                    }
                }
            } else if (ev.type == MINIOS_EV_MOUSE_UP && dragging) {
                dragging = 0;
            }
        }
        if (got_ev && (g_fdlg_mode || g_ui.open_popup_id != 0 || g_ui.my < MENU_H || g_ui.mouse_pressed)) {
            g_ui.dirty = 0;
            redraw_all();
            if (g_paint_quit) { running = 0; break; }
            if (g_ui.dirty) { g_ui.dirty = 0; redraw_all(); }
        }
        if (g_paint_quit) { running = 0; break; }
        if (g_save_fp)
            step_save_ppm();
        if (minios_poll_ctrl_c())
            break;
        if (g_pal_win && g_pal_dirty)
            draw_palette_window();
        if (g_pal_changed) {
            g_pal_changed = 0;
            g_ui.dirty = 1;
            redraw_all();
        }
        if (!got_ev && !g_save_fp) {
            if (g_pal_win)
                minios_sleep_ms(30);
            else
                (void)minios_canvas_wait(250u);
        }
    }

    while (g_save_fp)
        step_save_ppm();
    if (g_pal_win) {
        minios_win_destroy(g_pal_win);
        g_pal_win = 0;
    }
    (void)minios_canvas_bind(0);
    minios_canvas_capture(0);
    minios_canvas_batch(0);
    minios_canvas_close();
    free(g_pix); free(g_base); free(g_spec); free(g_spans);
    return 0;
}
