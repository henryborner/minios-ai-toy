/* MiniOS 2.0 Native System & Process Monitor (TOP.MEX)
 * 100% original MIT code. Built with MiniOS SDK v1 (--slim -O1 --mex).
 *
 * Replaces c/pylib/top.py with an instant-launch native Ring-3 monitor:
 *   top       : one-shot snapshot (pipe-friendly!)
 *   top -w    : live refreshing console view (q / Ctrl-C to exit)
 *   top -g    : MiniOS Minimalist Card Canvas GUI monitor (q / Esc / close)
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <minios.h>
#include <ui_card.h>

#define TAB_BAR_H   26
#define TAB_W       92
#define FOOTER_H    22
#define MAX_TASKS   16

static const char *state_str(uint32_t st) {
    if (st == 2) return "RUN";
    if (st == 4) return "BLK";
    if (st == 5) return "STP";
    if (st == 1) return "RDY";
    return "?";
}

static uint32_t state_color(uint32_t st) {
    if (st == 2) return UI_COL_OK;
    if (st == 5) return UI_COL_WARN;
    if (st == 4) return ui_accent();
    return ui_sec();
}

static void print_snapshot(void) {
    struct minios_sysinfo si;
    struct minios_taskinfo ti[MAX_TASKS];
    int sw = 0, sh = 0;
    minios_screen_size(&sw, &sh);
    if (minios_sysinfo(&si) != 0) {
        printf("top: sysinfo failed\n");
        return;
    }
    int n = minios_task_list(ti, MAX_TASKS);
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

struct top_gui_state {
    int cw, ch;
    int sw, sh;
    int tab;         /* 0 = Overview, 1 = Tasks */
    int sel;         /* selected task index */
    int scroll;      /* first visible task row */
    int mx, my;      /* last mouse coords */
    int hover_id;    /* cached hover target for instant highlight */
    int self_pid;
    char status[64];
};

static void tasks_action_layout(int cx, int cw, int *ref_x, int *ref_w,
                                int *end_x, int *end_w) {
    int gap = 6;
    if (cw >= 176) {
        *end_w = 88;
        *ref_w = 76;
    } else {
        int half = (cw - gap) / 2;
        if (half < 40) half = 40;
        *end_w = half;
        *ref_w = half;
    }
    *end_x = cx + cw - *end_w;
    *ref_x = *end_x - *ref_w - gap;
    if (*ref_x < cx)
        *ref_x = cx;
}

static int compute_hover_id(const struct top_gui_state *st, int n) {
    if (st->my >= 0 && st->my < TAB_BAR_H) {
        for (int i = 0; i < 2; i++) {
            if (ui_hit(st->mx, st->my, 10 + i * TAB_W, 0, TAB_W - 6, TAB_BAR_H))
                return 10 + i;
        }
        return 0;
    }
    if (st->tab != 1)
        return 0;
    int pad = 10, cx = pad, cy = TAB_BAR_H + pad;
    int cw = st->cw - pad * 2, btn_h = 24;
    int th = st->ch - cy - FOOTER_H - pad - btn_h - 8;
    if (cw < 100 || th < 40)
        return 0;
    int y0 = cy + 24, row_h = 18;
    int max_rows = (th - 26) / row_h;
    if (max_rows > 0 && ui_hit(st->mx, st->my, cx + 2, y0, cw - 4, max_rows * row_h)) {
        int idx = st->scroll + (st->my - y0) / row_h;
        if (idx >= 0 && idx < n)
            return 100 + idx;
    }
    int ay = cy + th + 8, ref_x, ref_w, end_x, end_w;
    tasks_action_layout(cx, cw, &ref_x, &ref_w, &end_x, &end_w);
    if (ui_hit(st->mx, st->my, ref_x, ay, ref_w, btn_h))
        return 20;
    if (ui_hit(st->mx, st->my, end_x, ay, end_w, btn_h))
        return 21;
    return 0;
}

static void fmt_uptime(uint32_t sec, char *out, size_t n) {
    uint32_t h = sec / 3600u;
    uint32_t m = (sec % 3600u) / 60u;
    uint32_t s = sec % 60u;
    if (h > 0)
        snprintf(out, n, "%uh %02um %02us", (unsigned)h, (unsigned)m, (unsigned)s);
    else if (m > 0)
        snprintf(out, n, "%um %02us", (unsigned)m, (unsigned)s);
    else
        snprintf(out, n, "%us", (unsigned)s);
}

static void draw_overview_tab(const struct top_gui_state *st,
                              const struct minios_sysinfo *si,
                              const struct minios_taskinfo *ti, int n) {
    int pad = 10;
    int cx = pad;
    int cy = TAB_BAR_H + pad;
    int cw = st->cw - pad * 2;
    int avail_h = st->ch - cy - FOOTER_H - pad;
    if (cw < 120 || avail_h < 80)
        return;

    uint32_t used = (si->total_frames >= si->free_frames)
                        ? (si->total_frames - si->free_frames) : 0;
    uint32_t ram_pct = si->total_frames ? (used * 100u / si->total_frames) : 0;
    uint32_t heap_pct = (si->heap_used * 100u) / 65536u;
    if (heap_pct > 100u) heap_pct = 100u;

    /* Card 1: Physical Memory & Kernel Heap */
    int c1_h = (avail_h >= 210) ? 116 : (avail_h / 2);
    ui_card(cx, cy, cw, c1_h, ui_surf(), ui_bdr());
    ui_card_header(cx, cy, cw, "Memory & Runtime", ui_accent());

    char buf[96], upbuf[24];
    fmt_uptime(si->uptime_s, upbuf, sizeof(upbuf));
    snprintf(buf, sizeof(buf), "Up %s  |  %dx%d  |  Tasks %u",
             upbuf, st->sw, st->sh, (unsigned)si->tasks);
    ui_text_clip(cx + 10, cy + 28, buf, cw - 20, ui_sec());

    snprintf(buf, sizeof(buf), "RAM  %u / %u KB (%u%%)",
             (unsigned)(used * 4u), (unsigned)(si->total_frames * 4u),
             (unsigned)ram_pct);
    ui_text_clip(cx + 10, cy + 44, buf, cw - 20, ui_pri());
    ui_progress_bar(cx + 10, cy + 56, cw - 20, 12, used, si->total_frames,
                    ram_pct >= 85u ? UI_COL_ERR : ui_accent());

    if (c1_h >= 104) {
        snprintf(buf, sizeof(buf), "Kernel Heap  %u / 65536 B (%u%%)",
                 (unsigned)si->heap_used, (unsigned)heap_pct);
        ui_text_clip(cx + 10, cy + 76, buf, cw - 20, ui_pri());
        ui_progress_bar(cx + 10, cy + 88, cw - 20, 12, si->heap_used, 65536u,
                        UI_COL_TEAL);
    }

    /* Card 2: Active Process Snapshot */
    int c2_y = cy + c1_h + 10;
    int c2_h = (cy + avail_h) - c2_y;
    if (c2_h < 56)
        return;
    ui_card(cx, c2_y, cw, c2_h, ui_surf(), ui_bdr());
    ui_card_header(cx, c2_y, cw, "Active Processes", ui_accent());

    int row_y = c2_y + 28;
    int max_y = c2_y + c2_h - 12;
    for (int i = 0; i < n && row_y <= max_y; i++) {
        snprintf(buf, sizeof(buf), "#%-2u  %-15s  %3u pgs",
                 (unsigned)ti[i].pid, ti[i].name, (unsigned)ti[i].pages);
        ui_text_clip(cx + 10, row_y + 2, buf, cw - 68, ui_pri());
        ui_badge(cx + cw - 46, row_y, state_str(ti[i].state),
                 ui_hov(), state_color(ti[i].state));
        row_y += 16;
    }
}

static void draw_tasks_tab(const struct top_gui_state *st,
                           const struct minios_taskinfo *ti, int n) {
    int pad = 10;
    int cx = pad;
    int cy = TAB_BAR_H + pad;
    int cw = st->cw - pad * 2;
    int btn_h = 24;
    int th = st->ch - cy - FOOTER_H - pad - btn_h - 8;
    if (cw < 120 || th < 60)
        return;

    /* Main Tasks Table Card */
    ui_card(cx, cy, cw, th, ui_surf(), ui_bdr());
    minios_canvas_rect(cx + 1, cy + 1, cw - 2, 20, ui_bg());
    minios_canvas_rect(cx + 1, cy + 21, cw - 2, 1, ui_div());

    int col_pid = cx + 10;
    int col_con = cx + 48;
    int col_st  = cx + 86;
    int col_pgs = cx + 134;
    int col_nam = cx + 188;
    minios_canvas_text(col_pid, cy + 6, "PID", ui_sec());
    minios_canvas_text(col_con, cy + 6, "CON", ui_sec());
    minios_canvas_text(col_st,  cy + 6, "ST",  ui_sec());
    minios_canvas_text(col_pgs, cy + 6, "PGS", ui_sec());
    ui_text_clip(col_nam, cy + 6, "PROCESS", cw - (col_nam - cx) - 8, ui_sec());

    int row_h = 18;
    int y0 = cy + 24;
    int max_rows = (th - 26) / row_h;
    if (max_rows < 1) max_rows = 1;
    int first = st->scroll;
    if (first < 0) first = 0;
    if (first > n - max_rows) first = n - max_rows;
    if (first < 0) first = 0;
    char buf[32];
    for (int r = 0; r < max_rows && (first + r) < n; r++) {
        int i = first + r;
        int ry = y0 + r * row_h;
        int is_sel = (i == st->sel);
        int is_hov = ui_hit(st->mx, st->my, cx + 2, ry, cw - 4, row_h);
        if (is_sel)
            minios_canvas_rect(cx + 2, ry, cw - 4, row_h - 1, ui_sel_bg());
        else if (is_hov)
            minios_canvas_rect(cx + 2, ry, cw - 4, row_h - 1, ui_hov());

        snprintf(buf, sizeof(buf), "%u", (unsigned)ti[i].pid);
        minios_canvas_text(col_pid, ry + 5, buf, ui_pri());
        snprintf(buf, sizeof(buf), "%u", (unsigned)ti[i].console);
        minios_canvas_text(col_con, ry + 5, buf, ui_sec());
        minios_canvas_text(col_st, ry + 5, state_str(ti[i].state),
                           state_color(ti[i].state));
        snprintf(buf, sizeof(buf), "%u", (unsigned)ti[i].pages);
        minios_canvas_text(col_pgs, ry + 5, buf, ui_sec());
        ui_text_clip(col_nam, ry + 5, ti[i].name, cw - (col_nam - cx) - 8,
                     ui_pri());
    }

    /* Action Bar below table */
    int ay = cy + th + 8;
    int ref_x, ref_w, end_x, end_w;
    tasks_action_layout(cx, cw, &ref_x, &ref_w, &end_x, &end_w);

    int info_w = ref_x - cx - 8;
    if (info_w >= 48) {
        char info[64];
        if (st->sel >= 0 && st->sel < n) {
            snprintf(info, sizeof(info), "Sel: PID %u (%s)",
                     (unsigned)ti[st->sel].pid, ti[st->sel].name);
        } else {
            snprintf(info, sizeof(info), "Click a task row");
        }
        ui_text_clip(cx + 2, ay + 8, info, info_w, ui_sec());
    }

    ui_button(ref_x, ay, ref_w, btn_h, (ref_w >= 64) ? "Refresh" : "Ref", 0,
              ui_hit(st->mx, st->my, ref_x, ay, ref_w, btn_h));
    ui_button(end_x, ay, end_w, btn_h, (end_w >= 72) ? "End Task" : "End", 1,
              ui_hit(st->mx, st->my, end_x, ay, end_w, btn_h));
}

static void render_gui(struct top_gui_state *st,
                       const struct minios_sysinfo *si,
                       const struct minios_taskinfo *ti, int n) {
    ui_theme_sync();
    static const char *const k_tabs[2] = { "Overview", "Tasks" };
    int hover_tab = -1;
    if (st->my >= 0 && st->my < TAB_BAR_H) {
        for (int i = 0; i < 2; i++) {
            if (ui_hit(st->mx, st->my, 10 + i * TAB_W, 0, TAB_W - 6, TAB_BAR_H))
                hover_tab = i;
        }
    }

    minios_canvas_clear(ui_bg());
    ui_tab_bar(0, 0, st->cw, TAB_BAR_H, k_tabs, 2, st->tab, hover_tab, TAB_W);

    if (st->tab == 0)
        draw_overview_tab(st, si, ti, n);
    else
        draw_tasks_tab(st, ti, n);

    /* Subtle status footer */
    int fy = st->ch - FOOTER_H;
    minios_canvas_rect(0, fy, st->cw, FOOTER_H, ui_surf());
    minios_canvas_rect(0, fy, st->cw, 1, ui_div());
    const char *msg = st->status[0] ? st->status
                                    : "Tab:View  Up/Dn:Select  q/Esc:Quit";
    ui_text_clip(10, fy + 7, msg, st->cw - 20, ui_sec());
    minios_canvas_present();
}

static int run_gui(void) {
    if (minios_canvas_open("MiniOS System Monitor") != 0) {
        printf("top: cannot open canvas\n");
        return 1;
    }
    minios_canvas_batch(1);
    minios_canvas_capture(1);

    struct top_gui_state st;
    memset(&st, 0, sizeof(st));
    st.mx = -1;
    st.my = -1;
    st.self_pid = minios_getpid();
    minios_screen_size(&st.sw, &st.sh);
    minios_canvas_size(&st.cw, &st.ch);

    int running = 1;
    int last_theme = minios_get_theme();
    while (running) {
        struct minios_sysinfo si;
        struct minios_taskinfo ti[MAX_TASKS];
        minios_canvas_size(&st.cw, &st.ch);
        if (minios_sysinfo(&si) != 0)
            break;
        int n = minios_task_list(ti, MAX_TASKS);
        if (st.sel >= n)
            st.sel = (n > 0) ? (n - 1) : 0;
        {
            int th = st.ch - (TAB_BAR_H + 10) - FOOTER_H - 10 - 24 - 8;
            int vis = (th - 26) / 18;
            if (vis < 1) vis = 1;
            if (st.sel < st.scroll) st.scroll = st.sel;
            if (st.sel >= st.scroll + vis) st.scroll = st.sel - vis + 1;
            if (st.scroll < 0) st.scroll = 0;
        }
        st.hover_id = compute_hover_id(&st, n);

        render_gui(&st, &si, ti, n);

        int need_redraw = 0;
        if (minios_get_theme() != last_theme) {
            last_theme = minios_get_theme();
            need_redraw = 1;
        }
        for (int s = 0; s < 8 && running && !need_redraw; s++) {
            struct minios_canvas_event ev;
            while (minios_canvas_event(&ev)) {
                if (ev.type == MINIOS_EV_CLOSE || ev.closed) {
                    running = 0;
                    break;
                }
                if (ev.type == MINIOS_EV_RESIZE) {
                    st.cw = (int)ev.width;
                    st.ch = (int)ev.height;
                    need_redraw = 1;
                    break;
                }
                if (ev.type == MINIOS_EV_MOUSE_MOVE) {
                    st.mx = ev.x;
                    st.my = ev.y;
                    int nh = compute_hover_id(&st, n);
                    if (nh != st.hover_id) {
                        st.hover_id = nh;
                        need_redraw = 1;
                    }
                    continue;
                }
                if (ev.type == MINIOS_EV_KEY) {
                    uint32_t k = ev.key;
                    if (k == 'q' || k == 'Q' || k == MINIOS_KEY_ESC || k == 3) {
                        running = 0;
                        break;
                    }
                    if (k == '\t') {
                        st.tab ^= 1;
                        st.status[0] = '\0';
                        need_redraw = 1;
                    } else if (k == '1') {
                        st.tab = 0;
                        st.status[0] = '\0';
                        need_redraw = 1;
                    } else if (k == '2') {
                        st.tab = 1;
                        st.status[0] = '\0';
                        need_redraw = 1;
                    } else if (k == MINIOS_KEY_UP && st.sel > 0) {
                        st.sel--;
                        need_redraw = 1;
                    } else if (k == MINIOS_KEY_DOWN && st.sel + 1 < n) {
                        st.sel++;
                        need_redraw = 1;
                    }
                    continue;
                }
                if (ev.type == MINIOS_EV_MOUSE_DOWN) {
                    st.mx = ev.x;
                    st.my = ev.y;
                    /* Tab clicks */
                    if (ev.y >= 0 && ev.y < TAB_BAR_H) {
                        for (int i = 0; i < 2; i++) {
                            if (ui_hit(ev.x, ev.y, 10 + i * TAB_W, 0,
                                       TAB_W - 6, TAB_BAR_H)) {
                                st.tab = i;
                                st.status[0] = '\0';
                                need_redraw = 1;
                            }
                        }
                        continue;
                    }
                    if (st.tab == 1) {
                        int pad = 10;
                        int cx = pad;
                        int cy = TAB_BAR_H + pad;
                        int cw = st.cw - pad * 2;
                        int btn_h = 24;
                        int th = st.ch - cy - FOOTER_H - pad - btn_h - 8;
                        int y0 = cy + 24;
                        int row_h = 18;
                        int max_rows = (th - 26) / row_h;
                        /* Row selection */
                        if (max_rows > 0 && ui_hit(ev.x, ev.y, cx + 2, y0, cw - 4,
                                   max_rows * row_h)) {
                            int idx = st.scroll + (ev.y - y0) / row_h;
                            if (idx >= 0 && idx < n) {
                                st.sel = idx;
                                st.status[0] = '\0';
                                need_redraw = 1;
                            }
                            continue;
                        }
                        /* Action buttons */
                        int ay = cy + th + 8;
                        int ref_x, ref_w, end_x, end_w;
                        tasks_action_layout(cx, cw, &ref_x, &ref_w, &end_x, &end_w);
                        if (ui_hit(ev.x, ev.y, ref_x, ay, ref_w, btn_h)) {
                            snprintf(st.status, sizeof(st.status), "Refreshed");
                            need_redraw = 1;
                        } else if (ui_hit(ev.x, ev.y, end_x, ay, end_w, btn_h)) {
                            if (st.sel >= 0 && st.sel < n) {
                                int pid = (int)ti[st.sel].pid;
                                if (pid == 0 || pid == st.self_pid) {
                                    snprintf(st.status, sizeof(st.status),
                                             "Protected PID %d", pid);
                                } else if (minios_kill(pid) > 0) {
                                    snprintf(st.status, sizeof(st.status),
                                             "Ended PID %d", pid);
                                } else {
                                    snprintf(st.status, sizeof(st.status),
                                             "Failed to end PID %d", pid);
                                }
                                need_redraw = 1;
                            }
                        }
                    }
                }
            }
            if (!running || minios_poll_ctrl_c()) {
                running = 0;
                break;
            }
            if (!need_redraw)
                minios_canvas_wait(50);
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
