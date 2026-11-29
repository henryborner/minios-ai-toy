/* MiniOS SDK v1 template - interactive GUI Canvas application ("Bounce Demo").
 *
 * Demonstrates the whole SDK GUI surface:
 *   - `minios_canvas_open()` / `minios_canvas_size()` / `minios_canvas_close()`
 *   - `minios_canvas_batch()` + `minios_canvas_present()` double buffering
 *   - the 256-colour helpers `minios_rgb()` and `minios_gray()`
 *   - `minios_canvas_blit()` with a pre-shaded, transparent-edge sprite
 *   - `minios_canvas_event()` mouse/keyboard/window-close handling
 *   - `minios_beep()` and `minios_canvas_capture()`
 *
 * Controls: click = move/nudge the ball + ripple, SPACE = pause, b = beep,
 *           q / ESC / window close = exit.
 * `--selftest` draws five frames, verifies the canvas and writes
 * `[demo-mex] PASS` to COM1.
 *
 * 100% original MIT code.
 */
#include <stdio.h>
#include <string.h>
#include <minios.h>

#define SPRITE 16
#define MAX_RIPPLES 4

static unsigned char ball[SPRITE * SPRITE];
static const unsigned char bayer4[16] = {
    0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5
};

struct ripple {
    int x;
    int y;
    int r;
    int active;
};

static struct ripple ripples[MAX_RIPPLES];
static int ripple_next;

/* Build a 16x16 shaded ball.  Four 4x4 sub-samples per pixel drive a Bayer
 * dither on the rim, which reads as anti-aliasing in the 256-colour palette.
 * Palette index 0 stays transparent for `minios_canvas_blit`. */
static void build_ball(void)
{
    int x;
    int y;

    for (y = 0; y < SPRITE; y++) {
        for (x = 0; x < SPRITE; x++) {
            int cov = 0;
            int sum_dx = 0;
            int sum_dy = 0;
            int j;
            int i;

            for (j = 0; j < 4; j++) {
                for (i = 0; i < 4; i++) {
                    int u = (x * 8 + i * 2 + 2) - 64;
                    int v = (y * 8 + j * 2 + 2) - 64;
                    if (u * u + v * v <= 60 * 60) {
                        cov++;
                        sum_dx += u;
                        sum_dy += v;
                    }
                }
            }
            if (cov == 0) {
                ball[y * SPRITE + x] = 0;
                continue;
            }
            if (cov < 16 && cov * 4 <= bayer4[(y & 3) * 4 + (x & 3)]) {
                ball[y * SPRITE + x] = 0;
                continue;
            }
            {
                int dx = sum_dx / cov;
                int dy = sum_dy / cov;
                int shade = 228 - (dx * dx + dy * dy) / 28;
                int light = (-(dx + dy) * 26) / 64;
                int r;
                int g;
                int b;

                shade += light;
                if (shade < 56)
                    shade = 56;
                if (shade > 252)
                    shade = 252;
                r = shade;
                g = (shade * 3) / 4;
                b = shade / 3;
                ball[y * SPRITE + x] = minios_rgb((unsigned char)r,
                                                  (unsigned char)g,
                                                  (unsigned char)b);
            }
        }
    }
}

static int inside(int argc, char **argv, const char *flag)
{
    int i;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], flag) == 0)
            return 1;
    }
    return 0;
}

static void serial_write(const char *text)
{
    minios_serial_write(text, (unsigned int)strlen(text));
}

static void spawn_ripple(int x, int y)
{
    struct ripple *r = &ripples[ripple_next];

    ripple_next = (ripple_next + 1) % MAX_RIPPLES;
    r->x = x;
    r->y = y;
    r->r = 3;
    r->active = 1;
}

static void draw_scene(int w, int h, int bx, int by, int paused, int frame)
{
    char line[64];
    int i;

    minios_canvas_clear(minios_rgb(10, 14, 28));
    /* Subtle 32-pixel grid. */
    for (i = 32; i < w; i += 32)
        minios_canvas_line(i, 0, i, h, minios_rgb(20, 30, 58));
    for (i = 32; i < h; i += 32)
        minios_canvas_line(0, i, w, i, minios_rgb(20, 30, 58));

    minios_canvas_rect(0, 0, w, 17, minios_rgb(24, 38, 72));
    minios_canvas_text(5, 4, "Bounce Demo - click, SPACE, b, q",
                       minios_rgb(226, 234, 255));
    snprintf(line, sizeof(line), "frame %d%s", frame,
             paused ? "  [PAUSED]" : "");
    minios_canvas_text(5, 20, line, minios_rgb(150, 200, 255));

    for (i = 0; i < MAX_RIPPLES; i++) {
        if (!ripples[i].active)
            continue;
        minios_canvas_circle(ripples[i].x, ripples[i].y, ripples[i].r,
                             minios_gray(150), 0);
        ripples[i].r += 3;
        if (ripples[i].r > 70)
            ripples[i].active = 0;
    }

    minios_canvas_blit((bx >> 4) - SPRITE / 2, (by >> 4) - SPRITE / 2,
                       SPRITE, SPRITE, ball);
}

static int selftest(void)
{
    int w = 0;
    int h = 0;
    int frame;
    int ok = 1;

    build_ball();
    if (minios_canvas_open("Bounce Demo") != 0)
        ok = 0;
    minios_canvas_size(&w, &h);
    if (w <= 0 || h <= 0)
        ok = 0;
    if (w > 40 && h > 40) {
        minios_canvas_batch(1);
        for (frame = 0; frame < 5; frame++) {
            int bx = (12 + frame * 20) << 4;
            int by = (h / 2) << 4;
            draw_scene(w, h, bx, by, 0, frame);
            minios_canvas_present();
            minios_sleep_ms(40);
        }
        (void)minios_canvas_capture(1);
        (void)minios_canvas_capture(0);
    } else {
        ok = 0;
    }
    if (minios_canvas_close() != 0)
        ok = 0;

    serial_write(ok ? "[demo-mex] PASS\n" : "[demo-mex] FAIL\n");
    return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
    int w = 48;
    int h = 48;
    int bx;
    int by;
    int vx = 14;
    int vy = 10;
    int paused = 0;
    int done = 0;
    int frame = 0;
    unsigned int last;
    int i;

    if (inside(argc, argv, "--selftest"))
        return selftest();

    build_ball();
    for (i = 0; i < MAX_RIPPLES; i++)
        ripples[i].active = 0;
    if (minios_canvas_open("Bounce Demo") != 0)
        return 1;
    minios_canvas_size(&w, &h);
    if (w < 40)
        w = 40;
    if (h < 40)
        h = 40;
    minios_canvas_batch(1);
    bx = (w / 3) << 4;
    by = (h / 2) << 4;
    last = minios_ticks_ms();

    while (!done) {
        struct minios_canvas_event ev;

        while (minios_canvas_event(&ev)) {
            if (ev.type == MINIOS_EV_CLOSE) {
                done = 1;
                break;
            }
            if (ev.type == MINIOS_EV_KEY) {
                unsigned int key = ev.key;
                if (key == 'q' || key == 'Q' || key == 27)
                    done = 1;
                else if (key == ' ')
                    paused = !paused;
                else if (key == 'b' || key == 'B')
                    minios_beep(880, 60);
            } else if (ev.type == MINIOS_EV_MOUSE_DOWN) {
                int mx = ev.x;
                int my = ev.y;
                if (mx < 8)
                    mx = 8;
                if (my < 20)
                    my = 20;
                if (mx > w - 8)
                    mx = w - 8;
                if (my > h - 8)
                    my = h - 8;
                bx = mx << 4;
                by = my << 4;
                if ((vx > 0) != ((bx - (w << 3)) > 0))
                    vx = -vx;
                if ((vy > 0) != ((by - (h << 3)) > 0))
                    vy = -vy;
                spawn_ripple(mx, my);
            }
        }
        if (done)
            break;

        if (!paused) {
            bx += vx;
            by += vy;
            if (bx < (16 << 4)) {
                bx = 16 << 4;
                vx = -vx;
            }
            if (bx > ((w - 16) << 4)) {
                bx = (w - 16) << 4;
                vx = -vx;
            }
            if (by < (20 << 4)) {
                by = 20 << 4;
                vy = -vy;
            }
            if (by > ((h - 8) << 4)) {
                by = (h - 8) << 4;
                vy = -vy;
            }
        }
        draw_scene(w, h, bx, by, paused, frame);
        minios_canvas_present();
        frame++;

        while ((int)(minios_ticks_ms() - last) < 33)
            minios_yield();
        last = minios_ticks_ms();
    }

    minios_canvas_close();
    return 0;
}
