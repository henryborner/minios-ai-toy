/* ThreadLab - shared-address-space Mandelbrot renderer.
 *
 * A small demo for MiniOS user threads: four workers walk a shared work
 * counter, write rows into one shared pixel buffer and the main thread
 * paints the result in a Canvas window.  All threads share the same page
 * directory and statics; each has its own stack.
 *
 *   arrows : pan       +/- : zoom in/out       r : reset       q/Esc : quit
 *
 * Built as THREADS.MEX with --gui --slim -O1.  100% original MIT code.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <minios.h>

#define TL_W 320
#define TL_H 200
#define TL_WORKERS 4
#define TL_STACK 8192
#define TL_MAX_ITER 48

static uint32_t g_pix[TL_W * TL_H];
static unsigned char g_stacks[TL_WORKERS][TL_STACK] __attribute__((aligned(16)));
static _Atomic int g_next_row;
static float g_center_x, g_center_y, g_span_x;
static uint32_t g_palette[TL_MAX_ITER + 1];

static int tl_worker(void *arg)
{
    (void)arg;
    for (;;) {
        int y = atomic_fetch_add(&g_next_row, 1);
        if (y >= TL_H)
            break;
        float im = g_center_y - ((float)y - (float)(TL_H / 2)) * g_span_x / (float)TL_W;
        for (int x = 0; x < TL_W; x++) {
            float re = g_center_x + ((float)x - (float)(TL_W / 2)) * g_span_x / (float)TL_W;
            float zr = 0.0f, zi = 0.0f;
            int it = 0;
            while (it < TL_MAX_ITER) {
                float zr2 = zr * zr;
                float zi2 = zi * zi;
                if (zr2 + zi2 > 4.0f)
                    break;
                float ni = 2.0f * zr * zi + im;
                zr = zr2 - zi2 + re;
                zi = ni;
                it++;
            }
            g_pix[y * TL_W + x] = g_palette[it];
        }
    }
    return 0;
}

static void tl_build_palette(void)
{
    g_palette[TL_MAX_ITER] = 0x00000000u;
    for (int i = 0; i < TL_MAX_ITER; i++) {
        /* Smooth-ish 6-6-6 RGB ramp with a few dark bands. */
        int v = i * 3;
        int r = (v * 5 + 40) & 255;
        int g = (v * 7 + 20) & 255;
        int b = (v * 11 + 60) & 255;
        g_palette[i] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }
}

/* Render one frame with freshly created workers; returns ticks taken. */
static uint32_t tl_render(void)
{
    int tids[TL_WORKERS];
    int made = 0;
    uint32_t start = minios_ticks_ms();
    atomic_store(&g_next_row, 0);
    for (int i = 0; i < TL_WORKERS; i++) {
        int tid = minios_thread_create(tl_worker, 0,
                                       (void *)(g_stacks[i] + TL_STACK));
        if (tid > 0)
            tids[made++] = tid;
    }
    if (made == 0) {
        for (int i = 0; i < TL_WORKERS; i++)
            (void)tl_worker(0);
    } else {
        for (int i = 0; i < made; i++) {
            int st = 0;
            (void)minios_thread_join(tids[i], &st);
        }
    }
    return minios_ticks_ms() - start;
}

static void tl_main(void)
{
    if (minios_canvas_open("ThreadLab") != 0)
        return;
    minios_canvas_config(TL_W, TL_H, TL_W, TL_H, MINIOS_CANVAS_FIXED_SIZE);
    int cw = TL_W, ch = TL_H;
    minios_canvas_size(&cw, &ch);
    minios_canvas_batch(1);
    minios_canvas_capture(1);
    tl_build_palette();

    g_center_x = -0.65f;
    g_center_y = 0.0f;
    g_span_x = 3.0f;
    int need_render = 1;
    uint32_t last_ms = 0;
    int quit = 0;
    char hud[96];

    while (!quit) {
        if (need_render) {
            last_ms = tl_render();
            need_render = 0;
        }
        minios_canvas_clear(0);
        minios_canvas_blit32(0, 0, TL_W, TL_H, g_pix);
        int zoom_pct = (int)(300.0f / g_span_x);
        snprintf(hud, sizeof(hud), "ThreadLab x%d  zoom=%d%%  render=%ums",
                 TL_WORKERS, zoom_pct, (unsigned)last_ms);
        minios_canvas_rect(0, 0, TL_W, 12, 0);
        minios_canvas_text(4, 2, hud, 15);
        minios_canvas_rect(0, TL_H - 12, TL_W, 12, 0);
        minios_canvas_text(4, TL_H - 10,
                           "Arrows pan  +/- zoom  R reset  Q quit", 7);
        minios_canvas_present();

        struct minios_canvas_event ev;
        while (minios_canvas_event(&ev)) {
            if (ev.type == MINIOS_EV_CLOSE || ev.closed) {
                quit = 1;
                break;
            }
            if (ev.type != MINIOS_EV_KEY)
                continue;
            uint32_t k = ev.key;
            if (k == 'q' || k == 'Q' || k == 27 || k == 3) {
                quit = 1;
                break;
            }
            if (k == 'r' || k == 'R') {
                g_center_x = -0.65f;
                g_center_y = 0.0f;
                g_span_x = 3.0f;
                need_render = 1;
            } else if (k == '+' || k == '=') {
                g_span_x *= 0.75f;
                if (g_span_x < 0.001f) g_span_x = 0.001f;
                need_render = 1;
            } else if (k == '-' || k == '_') {
                g_span_x *= 1.3333333f;
                if (g_span_x > 4.0f) g_span_x = 4.0f;
                need_render = 1;
            } else if (k == MINIOS_KEY_LEFT || k == 'a' || k == 'A') {
                g_center_x -= g_span_x * 0.1f;
                need_render = 1;
            } else if (k == MINIOS_KEY_RIGHT || k == 'd' || k == 'D') {
                g_center_x += g_span_x * 0.1f;
                need_render = 1;
            } else if (k == MINIOS_KEY_UP || k == 'w' || k == 'W') {
                g_center_y += g_span_x * 0.1f;
                need_render = 1;
            } else if (k == MINIOS_KEY_DOWN || k == 's' || k == 'S') {
                g_center_y -= g_span_x * 0.1f;
                need_render = 1;
            }
        }
        if (!quit && minios_poll_ctrl_c())
            quit = 1;
        if (!quit && !need_render)
            minios_canvas_wait(30);
    }
    minios_canvas_capture(0);
    minios_canvas_batch(0);
    minios_canvas_close();
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "--selftest") == 0) {
        /* Pure compute path, no window: exercise the worker threads. */
        tl_build_palette();
        g_center_x = -0.65f;
        g_center_y = 0.0f;
        g_span_x = 3.0f;
        uint32_t ms = tl_render();
        char msg[64];
        snprintf(msg, sizeof(msg), "[threadlab] selftest %u ms\n", (unsigned)ms);
        minios_serial_write(msg, (uint32_t)strlen(msg));
        return 0;
    }
    tl_main();
    return 0;
}
