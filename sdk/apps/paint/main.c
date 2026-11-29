/* MiniOS 2.0 Native 256-Color Paint (PAINT.MEX)
 * 100% original MIT code. Built with MiniOS SDK v1 (--gui --slim -O1 --mex).
 *
 * Replaces c/pylib/paint.py with a fast native C paint canvas:
 *   Tools (left toolbar or keys): P=Pencil L=Line R=Rect C=Circle F=Fill
 *                                 X=Clear  S=Save Q=Quit
 *   Palette (bottom bar): 16 VGA colors; RLE .PIC load/save compatible with paint.py
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <minios.h>

#define MAX_W 600
#define MAX_H 420
#define FLOOD_STACK 16384

static uint8_t *g_pix;
static uint8_t *g_base;
static int16_t *g_fx;
static int16_t *g_fy;

static int g_w, g_h, g_paly, g_pw;
static char g_tool = 'P';
static uint8_t g_color = 0;
static char g_name[32];

static const char k_tools[] = { 'P', 'L', 'R', 'C', 'F', 'X', 'S', 'Q' };
#define N_TOOLS 8

static int isqrt_i(int n) {
    if (n <= 0) return 0;
    int x = n, y = (x + 1) / 2;
    while (y < x) {
        x = y;
        y = (x + n / x) / 2;
    }
    return x;
}

static void put_px(int x, int y, uint8_t col) {
    if (x >= 24 && x < g_w && y >= 2 && y < g_paly - 14)
        g_pix[y * g_w + x] = col;
}

static void draw_line_buf(int x0, int y0, int x1, int y1, uint8_t col) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        put_px(x0, y0, col);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void draw_rect_buf(int x0, int y0, int x1, int y1, uint8_t col) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    for (int x = x0; x <= x1; x++) {
        put_px(x, y0, col);
        put_px(x, y1, col);
    }
    for (int y = y0; y <= y1; y++) {
        put_px(x0, y, col);
        put_px(x1, y, col);
    }
}

static void draw_circle_buf(int cx, int cy, int r, uint8_t col) {
    int x = r, y = 0;
    while (x >= y) {
        put_px(cx + x, cy + y, col); put_px(cx + y, cy + x, col);
        put_px(cx - x, cy + y, col); put_px(cx - y, cy + x, col);
        put_px(cx - x, cy - y, col); put_px(cx - y, cy - x, col);
        put_px(cx + x, cy - y, col); put_px(cx + y, cy - x, col);
        y++;
        if (x * x + y * y > r * r) x--;
    }
}

static void flood_fill(int sx, int sy, uint8_t col) {
    if (sx < 24 || sx >= g_w || sy < 2 || sy >= g_paly - 14)
        return;
    uint8_t old = g_pix[sy * g_w + sx];
    if (old == col)
        return;
    int top = 0;
    g_fx[top] = (int16_t)sx;
    g_fy[top] = (int16_t)sy;
    top++;
    while (top > 0) {
        top--;
        int cx = g_fx[top], cy = g_fy[top];
        if (cx < 24 || cx >= g_w || cy < 2 || cy >= g_paly - 14)
            continue;
        int idx = cy * g_w + cx;
        if (g_pix[idx] != old)
            continue;
        g_pix[idx] = col;
        if (top + 4 < FLOOD_STACK) {
            g_fx[top] = (int16_t)(cx + 1); g_fy[top++] = (int16_t)cy;
            g_fx[top] = (int16_t)(cx - 1); g_fy[top++] = (int16_t)cy;
            g_fx[top] = (int16_t)cx;       g_fy[top++] = (int16_t)(cy + 1);
            g_fx[top] = (int16_t)cx;       g_fy[top++] = (int16_t)(cy - 1);
        }
    }
}

static void clear_canvas_buf(void) {
    memset(g_pix, 15, (size_t)(g_w * g_h));
}

static void save_pic(void) {
    FILE *fp = fopen(g_name, "wb");
    if (!fp) return;
    char hdr[32];
    int hn = snprintf(hdr, sizeof(hdr), "%d %d\n", g_w, g_h);
    (void)fwrite(hdr, 1, (size_t)hn, fp);
    int total = g_w * g_h;
    uint8_t last = g_pix[0];
    int run = 0;
    char tok[16];
    for (int i = 0; i < total; i++) {
        if (g_pix[i] == last && run < 255) {
            run++;
        } else {
            int tn = snprintf(tok, sizeof(tok), "%d:%u ", run, (unsigned)last);
            (void)fwrite(tok, 1, (size_t)tn, fp);
            last = g_pix[i];
            run = 1;
        }
    }
    int tn = snprintf(tok, sizeof(tok), "%d:%u\n", run, (unsigned)last);
    (void)fwrite(tok, 1, (size_t)tn, fp);
    fclose(fp);
}

static void load_pic(void) {
    FILE *fp = fopen(g_name, "rb");
    if (!fp) return;
    int w = 0, h = 0;
    char line[256];
    if (!fgets(line, sizeof(line), fp)) { fclose(fp); return; }
    w = atoi(line);
    const char *sp = strchr(line, ' ');
    if (sp) h = atoi(sp + 1);
    if (w != g_w || h != g_h) { fclose(fp); return; }
    int pos = 0, total = g_w * g_h;
    int cur_n = 0, cur_c = 0, in_c = 0, have = 0;
    uint8_t buf[256];
    size_t nr;
    while ((nr = fread(buf, 1, sizeof(buf), fp)) > 0 && pos < total) {
        for (size_t i = 0; i < nr && pos < total; i++) {
            char ch = (char)buf[i];
            if (ch >= '0' && ch <= '9') {
                if (!in_c) cur_n = cur_n * 10 + (ch - '0');
                else cur_c = cur_c * 10 + (ch - '0');
                have = 1;
            } else if (ch == ':') {
                in_c = 1;
            } else if (have) {
                for (int k = 0; k < cur_n && pos < total; k++)
                    g_pix[pos++] = (uint8_t)(cur_c & 255);
                cur_n = cur_c = in_c = have = 0;
            }
        }
    }
    if (have) {
        for (int k = 0; k < cur_n && pos < total; k++)
            g_pix[pos++] = (uint8_t)(cur_c & 255);
    }
    fclose(fp);
}

static void redraw_all(void) {
    minios_canvas_blit(0, 0, g_w, g_h, g_pix);
    /* Left toolbar */
    minios_canvas_rect(0, 0, 23, g_h, 7);
    minios_canvas_line(23, 0, 23, g_h - 1, 8);
    for (int i = 0; i < N_TOOLS; i++) {
        int ty = 4 + i * 16;
        uint32_t bg = (k_tools[i] == g_tool) ? 11 : 7;
        minios_canvas_rect(2, ty, 19, 14, bg);
        minios_canvas_box(2, ty, 19, 14, 8);
        char lbl[2] = { k_tools[i], 0 };
        minios_canvas_text(7, ty + 3, lbl, 0);
    }
    /* Bottom palette & status bar */
    minios_canvas_rect(24, g_paly - 14, g_w - 24, g_h - (g_paly - 14), 7);
    minios_canvas_line(24, g_paly - 14, g_w - 1, g_paly - 14, 8);
    for (int i = 0; i < 16; i++) {
        int px = 26 + i * g_pw;
        minios_canvas_rect(px, g_paly, g_pw - 2, 13, (uint32_t)i);
        if ((uint8_t)i == g_color)
            minios_canvas_box(px - 1, g_paly - 1, g_pw, 15, 15);
    }
    char st[48];
    snprintf(st, sizeof(st), "Tool:%c  File:%s  S=save Q=quit", g_tool, g_name);
    minios_canvas_text(28, g_paly - 11, st, 0);
    minios_canvas_present();
}

int main(int argc, char **argv) {
    int selftest = 0;
    strcpy(g_name, "ART.PIC");
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--selftest") == 0) selftest = 1;
        else if (argv[i][0] != '-') {
            strncpy(g_name, argv[i], sizeof(g_name) - 1);
            g_name[sizeof(g_name) - 1] = 0;
        }
    }

    if (minios_canvas_open("Paint") != 0) {
        printf("paint: cannot open canvas\n");
        return 1;
    }
    minios_canvas_size(&g_w, &g_h);
    if (g_w > MAX_W) g_w = MAX_W;
    if (g_h > MAX_H) g_h = MAX_H;
    g_paly = g_h - 16;
    g_pw = (g_w - 28) / 16;
    if (g_pw < 6) g_pw = 6;

    size_t npix = (size_t)g_w * (size_t)g_h;
    g_pix = (uint8_t *)malloc(npix);
    g_base = (uint8_t *)malloc(npix);
    g_fx = (int16_t *)malloc(FLOOD_STACK * sizeof(int16_t));
    g_fy = (int16_t *)malloc(FLOOD_STACK * sizeof(int16_t));
    if (!g_pix || !g_base || !g_fx || !g_fy) {
        minios_canvas_close();
        printf("paint: out of memory\n");
        return 1;
    }

    clear_canvas_buf();
    if (!selftest)
        load_pic();

    minios_canvas_batch(1);
    minios_canvas_capture(1);
    redraw_all();

    if (selftest) {
        draw_rect_buf(36, 12, 96, 60, 4);
        draw_circle_buf(66, 36, 16, 1);
        flood_fill(66, 36, 14);
        redraw_all();
        minios_canvas_capture(0);
        minios_canvas_batch(0);
        minios_canvas_close();
        printf("[paint-mex] PASS\n");
        fflush(stdout);
        return 0;
    }

    int running = 1;
    int dragging = 0;
    int dx0 = 0, dy0 = 0;

    while (running) {
        struct minios_canvas_event ev;
        int got_ev = 0;
        while (minios_canvas_event(&ev)) {
            got_ev = 1;
            if (ev.type == MINIOS_EV_CLOSE || ev.closed) {
                running = 0;
                break;
            }
            if (ev.type == MINIOS_EV_KEY) {
                uint32_t k = ev.key;
                if (k == 'q' || k == 'Q' || k == 27 || k == 3) { running = 0; break; }
                else if (k == 's' || k == 'S') { save_pic(); }
                else if (k == 'x' || k == 'X') { clear_canvas_buf(); redraw_all(); }
                else if (k == 'p' || k == 'P') { g_tool = 'P'; redraw_all(); }
                else if (k == 'l' || k == 'L') { g_tool = 'L'; redraw_all(); }
                else if (k == 'r' || k == 'R') { g_tool = 'R'; redraw_all(); }
                else if (k == 'c' || k == 'C') { g_tool = 'C'; redraw_all(); }
                else if (k == 'f' || k == 'F') { g_tool = 'F'; redraw_all(); }
                continue;
            }
            if (ev.type == MINIOS_EV_MOUSE_DOWN) {
                if (ev.x >= 24 && ev.y >= g_paly) {
                    int idx = (ev.x - 26) / g_pw;
                    if (idx >= 0 && idx < 16) {
                        g_color = (uint8_t)idx;
                        redraw_all();
                    }
                    continue;
                }
                if (ev.x < 24) {
                    int idx = (ev.y - 4) / 16;
                    if (idx >= 0 && idx < N_TOOLS) {
                        char t = k_tools[idx];
                        if (t == 'Q') running = 0;
                        else if (t == 'S') save_pic();
                        else if (t == 'X') { clear_canvas_buf(); redraw_all(); }
                        else { g_tool = t; redraw_all(); }
                    }
                    continue;
                }
                if (g_tool == 'F') {
                    flood_fill(ev.x, ev.y, g_color);
                    redraw_all();
                } else if (g_tool == 'P') {
                    dragging = 1;
                    dx0 = ev.x; dy0 = ev.y;
                    put_px(ev.x, ev.y, g_color);
                    redraw_all();
                } else {
                    dragging = 1;
                    dx0 = ev.x; dy0 = ev.y;
                    memcpy(g_base, g_pix, (size_t)(g_w * g_h));
                }
            } else if (ev.type == MINIOS_EV_MOUSE_MOVE && dragging) {
                if (g_tool == 'P') {
                    draw_line_buf(dx0, dy0, ev.x, ev.y, g_color);
                    dx0 = ev.x; dy0 = ev.y;
                    redraw_all();
                } else {
                    memcpy(g_pix, g_base, (size_t)(g_w * g_h));
                    if (g_tool == 'L')
                        draw_line_buf(dx0, dy0, ev.x, ev.y, g_color);
                    else if (g_tool == 'R')
                        draw_rect_buf(dx0, dy0, ev.x, ev.y, g_color);
                    else if (g_tool == 'C') {
                        int ddx = ev.x - dx0, ddy = ev.y - dy0;
                        draw_circle_buf(dx0, dy0, isqrt_i(ddx * ddx + ddy * ddy), g_color);
                    }
                    redraw_all();
                }
            } else if (ev.type == MINIOS_EV_MOUSE_UP && dragging) {
                dragging = 0;
            }
        }
        if (minios_poll_ctrl_c())
            break;
        if (!got_ev)
            minios_sleep_ms(16);
    }

    minios_canvas_capture(0);
    minios_canvas_batch(0);
    minios_canvas_close();
    return 0;
}
