/* MiniOS 2.0 Native System & Process Monitor (TOP.MEX)
 * 100% original MIT code. Built with MiniOS SDK v1 (--slim -O1 --mex).
 *
 * Replaces c/pylib/top.py with an instant-launch native Ring-3 monitor:
 *   top       : one-shot snapshot (pipe-friendly!)
 *   top -w    : live refreshing console view (q / Ctrl-C to exit)
 *   top -g    : live Canvas GUI monitor window (q / close to exit)
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <minios.h>

static const char *state_str(uint32_t st) {
    if (st == 2) return "RUN";
    if (st == 4) return "BLK";
    if (st == 5) return "STP";
    if (st == 1) return "RDY";
    return "?";
}

static void print_snapshot(void) {
    struct minios_sysinfo si;
    struct minios_taskinfo ti[16];
    int sw = 0, sh = 0;
    minios_screen_size(&sw, &sh);
    if (minios_sysinfo(&si) != 0) {
        printf("top: sysinfo failed\n");
        return;
    }
    int n = minios_task_list(ti, 16);
    uint32_t used = (si.total_frames >= si.free_frames)
                        ? (si.total_frames - si.free_frames) : 0;
    uint32_t pct = si.total_frames ? (used * 100u / si.total_frames) : 0;

    printf("\x1b[36mMiniOS top\x1b[0m  %dx%d  up=%us  ticks=%u\n",
           sw, sh, (unsigned)si.uptime_s, (unsigned)si.ticks);
    printf("RAM: %u/%u KB (%u%%)  frames: %u/%u  heap: %u/65536  tasks: %u\n",
           (unsigned)(used * 4u), (unsigned)(si.total_frames * 4u),
           (unsigned)pct, (unsigned)used, (unsigned)si.total_frames,
           (unsigned)si.heap_used, (unsigned)si.tasks);

    int bar = si.total_frames ? (int)(used * 40u / si.total_frames) : 0;
    if (bar > 40) bar = 40;
    printf("[");
    for (int i = 0; i < 40; i++)
        putchar(i < bar ? '#' : '.');
    printf("]\n");

    printf("PID  CON  ST   PAGES  NAME\n");
    for (int i = 0; i < n; i++) {
        printf("%-4u %-4u %-4s %-6u %s\n",
               (unsigned)ti[i].pid, (unsigned)ti[i].console,
               state_str(ti[i].state), (unsigned)ti[i].pages, ti[i].name);
    }
    fflush(stdout);
}

static int run_watch(void) {
    for (;;) {
        printf("\x1b[2J\x1b[H");
        print_snapshot();
        printf("\x1b[90mPress q or Ctrl-C to exit\x1b[0m\n");
        fflush(stdout);
        for (int i = 0; i < 8; i++) {
            if (minios_poll_ctrl_c())
                return 0;
            int k = minios_getchar_nb();
            if (k == 3 || k == 'q' || k == 'Q' || k == 27)
                return 0;
            minios_sleep_ms(50);
        }
    }
}

static int run_gui(void) {
    if (minios_canvas_open("MiniOS Top") != 0) {
        printf("top: cannot open canvas\n");
        return 1;
    }
    minios_canvas_batch(1);
    minios_canvas_capture(1);
    uint8_t bg = minios_rgb(18, 22, 32);
    uint8_t bar_bg = minios_rgb(45, 52, 68);
    uint8_t bar_fg = minios_rgb(64, 200, 128);
    uint8_t hdr = minios_rgb(100, 210, 255);

    int running = 1;
    while (running) {
        struct minios_sysinfo si;
        struct minios_taskinfo ti[16];
        int cw = 200, ch = 160;
        minios_canvas_size(&cw, &ch);
        if (minios_sysinfo(&si) != 0)
            break;
        int n = minios_task_list(ti, 16);
        uint32_t used = (si.total_frames >= si.free_frames)
                            ? (si.total_frames - si.free_frames) : 0;
        int bw = cw - 16;
        if (bw < 20) bw = 20;
        int used_w = si.total_frames ? (int)(used * (uint32_t)bw / si.total_frames) : 0;
        if (used_w > bw) used_w = bw;

        char line[96];
        minios_canvas_clear(bg);
        snprintf(line, sizeof(line), "MiniOS Top  up %us  tasks %u",
                 (unsigned)si.uptime_s, (unsigned)si.tasks);
        minios_canvas_text(8, 6, line, hdr);

        snprintf(line, sizeof(line), "RAM %u/%u KB  heap %u/65536",
                 (unsigned)(used * 4u), (unsigned)(si.total_frames * 4u),
                 (unsigned)si.heap_used);
        minios_canvas_text(8, 20, line, MINIOS_COL_WHITE);

        minios_canvas_rect(8, 34, bw, 10, bar_bg);
        if (used_w > 0)
            minios_canvas_rect(8, 34, used_w, 10, bar_fg);

        minios_canvas_text(8, 52, "PID CON ST  PGS NAME", MINIOS_COL_YELLOW);
        int y = 64;
        for (int i = 0; i < n && y + 10 < ch - 12; i++) {
            snprintf(line, sizeof(line), "%-3u %-3u %-3s %-3u %s",
                     (unsigned)ti[i].pid, (unsigned)ti[i].console,
                     state_str(ti[i].state), (unsigned)ti[i].pages, ti[i].name);
            minios_canvas_text(8, y, line, MINIOS_COL_LIGHTGREEN);
            y += 11;
        }
        minios_canvas_text(8, ch - 12, "q / close to exit", MINIOS_COL_LIGHTGRAY);
        minios_canvas_present();

        for (int s = 0; s < 6; s++) {
            struct minios_canvas_event ev;
            while (minios_canvas_event(&ev)) {
                if (ev.type == MINIOS_EV_CLOSE || ev.closed) {
                    running = 0;
                    break;
                }
                if (ev.type == MINIOS_EV_KEY &&
                    (ev.key == 'q' || ev.key == 'Q' || ev.key == 27 || ev.key == 3)) {
                    running = 0;
                    break;
                }
            }
            if (!running || minios_poll_ctrl_c()) {
                running = 0;
                break;
            }
            minios_sleep_ms(50);
        }
    }

    minios_canvas_capture(0);
    minios_canvas_batch(0);
    minios_canvas_close();
    return 0;
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "-w") == 0)
        return run_watch();
    if (argc >= 2 && strcmp(argv[1], "-g") == 0)
        return run_gui();
    print_snapshot();
    return 0;
}
