/* MiniOS 2.0 Native Games Suite: Snake & Conway's Game of Life (GAMES.MEX)
 * 100% original MIT code. Built with MiniOS SDK v1 (--gui --slim -O1 --mex).
 *
 * Replaces c/pylib/games.py with smooth 60fps native C Canvas games:
 *   games [snake] : Snake with persistent SNAKE.HS high score & PC speaker beep
 *   games life    : Conway's Game of Life (Space step, a auto-run, r random, click toggle)
 *   games --selftest : headless smoke check
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <minios.h>

static uint32_t g_seed = 1;

static int rnd(int n) {
    if (n <= 1) return 0;
    g_seed = (g_seed * 1103515245u + 12345u) & 0x7FFFFFFFu;
    return (int)(g_seed % (uint32_t)n);
}

/* ------------------------------------------------------------------------- */
/* Snake                                                                     */
/* ------------------------------------------------------------------------- */

#define SNAKE_CELL 8
#define SNAKE_MAX  1024

static int16_t g_sx[SNAKE_MAX];
static int16_t g_sy[SNAKE_MAX];

static int load_hs(void) {
    FILE *fp = fopen("SNAKE.HS", "rb");
    if (!fp) return 0;
    char buf[32];
    int v = 0;
    if (fgets(buf, sizeof(buf), fp))
        v = atoi(buf);
    fclose(fp);
    return v;
}

static void save_hs(int v) {
    FILE *fp = fopen("SNAKE.HS", "wb");
    if (!fp) return;
    char buf[32];
    int n = snprintf(buf, sizeof(buf), "%d\n", v);
    if (n > 0) {
        size_t wn = (n < (int)sizeof(buf)) ? (size_t)n : (sizeof(buf) - 1);
        (void)fwrite(buf, 1, wn, fp);
    }
    fclose(fp);
}

static int snake_has(int len, int x, int y) {
    for (int i = 0; i < len; i++)
        if (g_sx[i] == x && g_sy[i] == y)
            return 1;
    return 0;
}

static int run_snake(int selftest) {
    if (minios_canvas_open("Snake") != 0)
        return 1;
    int cw = 200, ch = 160;
    minios_canvas_size(&cw, &ch);
    int cols = cw / SNAKE_CELL;
    int rows = (ch - 14) / SNAKE_CELL;
    if (cols < 8) cols = 8;
    if (rows < 6) rows = 6;

    minios_canvas_batch(1);
    minios_canvas_capture(1);

    int slen = 3;
    int cx = cols / 2, cy = rows / 2;
    g_sx[0] = (int16_t)cx;     g_sy[0] = (int16_t)cy;
    g_sx[1] = (int16_t)(cx-1); g_sy[1] = (int16_t)cy;
    g_sx[2] = (int16_t)(cx-2); g_sy[2] = (int16_t)cy;
    int dir = MINIOS_KEY_RIGHT;
    int fx = rnd(cols), fy = rnd(rows);
    int score = 0;
    int hs = load_hs();
    int alive = 1;
    uint32_t last_ms = minios_ticks_ms();
    int frames = 0;

    for (;;) {
        struct minios_canvas_event ev;
        int quit = 0;
        while (minios_canvas_event(&ev)) {
            if (ev.type == MINIOS_EV_CLOSE || ev.closed) { quit = 1; break; }
            if (ev.type == MINIOS_EV_RESIZE) {
                minios_canvas_size(&cw, &ch);
                cols = cw / SNAKE_CELL;
                rows = (ch - 14) / SNAKE_CELL;
                if (cols < 8) cols = 8;
                if (rows < 6) rows = 6;
                cx = cols / 2;
                cy = rows / 2;
                if (fx < 0) fx = 0;
                if (fx > cols - 1) fx = cols - 1;
                if (fy < 0) fy = 0;
                if (fy > rows - 1) fy = rows - 1;
                continue;
            }
            if (ev.type == MINIOS_EV_KEY) {
                uint32_t k = ev.key;
                if (k == 'q' || k == 'Q' || k == 27 || k == 3) { quit = 1; break; }
                if (k == 'r' || k == 'R') {
                    slen = 3;
                    g_sx[0] = (int16_t)cx;     g_sy[0] = (int16_t)cy;
                    g_sx[1] = (int16_t)(cx-1); g_sy[1] = (int16_t)cy;
                    g_sx[2] = (int16_t)(cx-2); g_sy[2] = (int16_t)cy;
                    dir = MINIOS_KEY_RIGHT;
                    fx = rnd(cols); fy = rnd(rows);
                    score = 0;
                    alive = 1;
                } else if ((k == MINIOS_KEY_UP || k == 'w' || k == 'W') && dir != MINIOS_KEY_DOWN)
                    dir = MINIOS_KEY_UP;
                else if ((k == MINIOS_KEY_DOWN || k == 's' || k == 'S') && dir != MINIOS_KEY_UP)
                    dir = MINIOS_KEY_DOWN;
                else if ((k == MINIOS_KEY_LEFT || k == 'a' || k == 'A') && dir != MINIOS_KEY_RIGHT)
                    dir = MINIOS_KEY_LEFT;
                else if ((k == MINIOS_KEY_RIGHT || k == 'd' || k == 'D') && dir != MINIOS_KEY_LEFT)
                    dir = MINIOS_KEY_RIGHT;
            }
        }
        if (quit || minios_poll_ctrl_c())
            break;

        uint32_t now = minios_ticks_ms();
        if (alive && (now - last_ms >= 130u || selftest)) {
            last_ms = now;
            int hx = g_sx[0], hy = g_sy[0];
            if (dir == MINIOS_KEY_UP) hy--;
            else if (dir == MINIOS_KEY_DOWN) hy++;
            else if (dir == MINIOS_KEY_LEFT) hx--;
            else hx++;

            if (hx < 0 || hx >= cols || hy < 0 || hy >= rows || snake_has(slen, hx, hy)) {
                alive = 0;
            } else {
                int ate = (hx == fx && hy == fy);
                if (ate && slen < SNAKE_MAX)
                    slen++;
                for (int i = slen - 1; i > 0; i--) {
                    g_sx[i] = g_sx[i - 1];
                    g_sy[i] = g_sy[i - 1];
                }
                g_sx[0] = (int16_t)hx;
                g_sy[0] = (int16_t)hy;
                if (ate) {
                    score++;
                    minios_beep(880, 25);
                    if (score > hs) { hs = score; save_hs(hs); }
                    for (int t = 0; t < 64; t++) {
                        fx = rnd(cols); fy = rnd(rows);
                        if (!snake_has(slen, fx, fy)) break;
                    }
                }
            }
        }

        minios_canvas_clear(16);
        char hdr[80];
        snprintf(hdr, sizeof(hdr), "SNAKE score=%d hi=%d  WASD/arrows r=reset q=quit", score, hs);
        minios_canvas_text(4, 2, hdr, 15);
        minios_canvas_rect(fx * SNAKE_CELL + 2, 14 + fy * SNAKE_CELL + 2,
                           SNAKE_CELL - 4, SNAKE_CELL - 4, 4);
        for (int i = 0; i < slen; i++) {
            minios_canvas_rect(g_sx[i] * SNAKE_CELL + 1, 14 + g_sy[i] * SNAKE_CELL + 1,
                               SNAKE_CELL - 2, SNAKE_CELL - 2, i == 0 ? 15 : 10);
        }
        if (!alive) {
            minios_canvas_text(cw / 2 - 36, ch / 2 - 8, "GAME OVER", 4);
            minios_canvas_text(cw / 2 - 68, ch / 2 + 4, "r restart / q quit", 15);
        }
        minios_canvas_present();
        frames++;
        if (selftest && frames >= 3)
            break;
        minios_canvas_wait(20);
    }

    minios_canvas_capture(0);
    minios_canvas_batch(0);
    minios_canvas_close();
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Conway's Game of Life                                                     */
/* ------------------------------------------------------------------------- */

#define LIFE_MAX_W 128
#define LIFE_MAX_H 96

static uint8_t g_grid[LIFE_MAX_H][LIFE_MAX_W];
static uint8_t g_next[LIFE_MAX_H][LIFE_MAX_W];

static void life_randomize(int w, int h) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            g_grid[y][x] = (uint8_t)(rnd(100) < 25 ? 1 : 0);
}

static void life_step(int w, int h) {
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int n = 0;
            for (int dy = -1; dy <= 1; dy++) {
                int ny = (y + dy + h) % h;
                for (int dx = -1; dx <= 1; dx++) {
                    if (dx == 0 && dy == 0) continue;
                    int nx = (x + dx + w) % w;
                    n += g_grid[ny][nx];
                }
            }
            g_next[y][x] = (uint8_t)((g_grid[y][x] && (n == 2 || n == 3)) ||
                                     (!g_grid[y][x] && n == 3));
        }
    }
    for (int y = 0; y < h; y++)
        memcpy(g_grid[y], g_next[y], (size_t)w);
}

static int run_life(int selftest) {
    if (minios_canvas_open("Life") != 0)
        return 1;
    int cw = 200, ch = 160;
    minios_canvas_size(&cw, &ch);
    int w = (cw - 8) / 4;
    int h = (ch - 18) / 4;
    if (w < 12) w = 12; if (w > LIFE_MAX_W) w = LIFE_MAX_W;
    if (h < 8)  h = 8;  if (h > LIFE_MAX_H) h = LIFE_MAX_H;

    minios_canvas_batch(1);
    minios_canvas_capture(1);
    life_randomize(w, h);
    int auto_run = 1;
    int frames = 0;

    for (;;) {
        struct minios_canvas_event ev;
        int quit = 0;
        while (minios_canvas_event(&ev)) {
            if (ev.type == MINIOS_EV_CLOSE || ev.closed) { quit = 1; break; }
            if (ev.type == MINIOS_EV_RESIZE) {
                minios_canvas_size(&cw, &ch);
                w = (cw - 8) / 4;
                h = (ch - 20) / 4;
                if (w < 12) w = 12; if (w > LIFE_MAX_W) w = LIFE_MAX_W;
                if (h < 8)  h = 8;  if (h > LIFE_MAX_H) h = LIFE_MAX_H;
                continue;
            }
            if (ev.type == MINIOS_EV_MOUSE_DOWN &&
                ev.x >= 4 && ev.x < 4 + w * 4 &&
                ev.y >= 16 && ev.y < 16 + h * 4) {
                int gx = (ev.x - 4) / 4;
                int gy = (ev.y - 16) / 4;
                g_grid[gy][gx] ^= 1;
            } else if (ev.type == MINIOS_EV_KEY) {
                uint32_t k = ev.key;
                if (k == 'q' || k == 'Q' || k == 27 || k == 3) { quit = 1; break; }
                else if (k == ' ') { auto_run = 0; life_step(w, h); }
                else if (k == 'a' || k == 'A') { auto_run = !auto_run; }
                else if (k == 'r' || k == 'R') { life_randomize(w, h); }
            }
        }
        if (quit || minios_poll_ctrl_c())
            break;
        if (auto_run)
            life_step(w, h);

        minios_canvas_clear(16);
        minios_canvas_text(4, 2, "LIFE  a=auto  space=step  r=random  click  q=quit", 15);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                if (g_grid[y][x])
                    minios_canvas_rect(4 + x * 4, 16 + y * 4, 3, 3, 10);
        minios_canvas_present();
        frames++;
        if (selftest && frames >= 3)
            break;
        minios_canvas_wait(60);
    }

    minios_canvas_capture(0);
    minios_canvas_batch(0);
    minios_canvas_close();
    return 0;
}

int main(int argc, char **argv) {
    struct minios_sysinfo si;
    if (minios_sysinfo(&si) == 0)
        g_seed = si.ticks | 1u;

    int is_life = 0, selftest = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "life") == 0) is_life = 1;
        else if (strcmp(argv[i], "--selftest") == 0) selftest = 1;
    }

    if (selftest) {
        int r1 = run_snake(1);
        int r2 = run_life(1);
        printf("[games-mex] %s\n", (r1 == 0 && r2 == 0) ? "PASS" : "FAIL");
        fflush(stdout);
        return (r1 == 0 && r2 == 0) ? 0 : 1;
    }
    return is_life ? run_life(0) : run_snake(0);
}
