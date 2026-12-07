/* MiniOS 2.0 Clock, Calendar & Timer (sdk/apps/clock/main.c)
 *
 * 100% original MIT code. Integer-only, MiniCC --slim -O1 --gui safe.
 * Features:
 *   - --selftest CLI check validating real CMOS RTC + calendar math
 *   - Tab 0 (Clock): analog dial (60-step integer LUT) + block digital time,
 *     date, weekday, and live uptime
 *   - Tab 1 (Calendar): interactive monthly grid with prev/next/Today/wheel/keys
 *   - Tab 2 (Timer): Stopwatch (laps) and Countdown (presets + beep)
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <minios.h>
#include <ui_card.h>

#define TAB_H    24
#define STATUS_H 20

static int g_w = 380;
static int g_h = 360;
static int g_mx = -1;
static int g_my = -1;
static int g_tab = 0;

static const char *const k_tabs[3] = { "Clock", "Calendar", "Timer" };
static const char *const k_wdays_short[7] = {
    "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
};
static const char *const k_wdays_cal[7] = {
    "Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"
};
static const char *const k_months[12] = {
    "January", "February", "March", "April", "May", "June",
    "July", "August", "September", "October", "November", "December"
};

/* First-quadrant sin(2*pi*i/60) * 100 for i = 0..15. */
static const int8_t k_qsin[16] = {
    0, 10, 21, 31, 41, 50, 59, 67, 74, 81, 87, 91, 95, 98, 99, 100
};

/* 4x6 pixel glyphs for digits '0'..'9' and ':' (index 10). */
static const uint8_t k_dig[11][6] = {
    { 0x6, 0x9, 0x9, 0x9, 0x9, 0x6 }, /* 0 */
    { 0x2, 0x6, 0x2, 0x2, 0x2, 0x7 }, /* 1 */
    { 0x6, 0x9, 0x1, 0x6, 0x8, 0xF }, /* 2 */
    { 0xE, 0x1, 0x6, 0x1, 0x1, 0xE }, /* 3 */
    { 0x9, 0x9, 0xF, 0x1, 0x1, 0x1 }, /* 4 */
    { 0xF, 0x8, 0xE, 0x1, 0x1, 0xE }, /* 5 */
    { 0x6, 0x8, 0xE, 0x9, 0x9, 0x6 }, /* 6 */
    { 0xF, 0x1, 0x2, 0x4, 0x4, 0x4 }, /* 7 */
    { 0x6, 0x9, 0x6, 0x9, 0x9, 0x6 }, /* 8 */
    { 0x6, 0x9, 0x9, 0x7, 0x1, 0x6 }, /* 9 */
    { 0x0, 0x4, 0x0, 0x0, 0x4, 0x0 }, /* : */
};

/* Calendar state */
static int g_cal_year = 2026;
static int g_cal_mon = 1;
static int g_sel_day = 1;

/* Timer state */
static int g_timer_mode = 0; /* 0 = Stopwatch, 1 = Countdown */
static int g_sw_running = 0;
static uint32_t g_sw_start_ms = 0;
static uint32_t g_sw_acc_ms = 0;
static uint32_t g_sw_laps[5];
static int g_sw_lap_count = 0;

static uint32_t g_cd_total_ms = 60000u;
static uint32_t g_cd_rem_ms = 60000u;
static int g_cd_running = 0;
static int g_cd_done = 0;
static uint32_t g_cd_last_ms = 0;

static int is_leap_year(int y) {
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

static int days_in_month(int y, int m) {
    static const uint8_t md[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m < 1 || m > 12)
        return 30;
    if (m == 2 && is_leap_year(y))
        return 29;
    return md[m - 1];
}

static int calc_wday(int y, int m, int d) {
    static const uint8_t t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3)
        y -= 1;
    int w = (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
    return (w < 0) ? (w + 7) : w;
}

static int day_of_year(int y, int m, int d) {
    int n = d;
    for (int i = 1; i < m; i++)
        n += days_in_month(y, i);
    return n;
}

static void clock_dir(int step, int *dx100, int *dy100) {
    int s = step % 60;
    if (s < 0)
        s += 60;
    if (s < 15) {
        *dx100 = k_qsin[s];
        *dy100 = -k_qsin[15 - s];
    } else if (s < 30) {
        *dx100 = k_qsin[30 - s];
        *dy100 = k_qsin[s - 15];
    } else if (s < 45) {
        *dx100 = -k_qsin[s - 30];
        *dy100 = k_qsin[45 - s];
    } else {
        *dx100 = -k_qsin[60 - s];
        *dy100 = -k_qsin[s - 45];
    }
}

static void draw_big_clock_str(int x, int y, const char *s, int scale, uint32_t col) {
    int cx = x;
    while (*s) {
        int idx = -1;
        if (*s >= '0' && *s <= '9')
            idx = *s - '0';
        else if (*s == ':')
            idx = 10;
        if (idx >= 0) {
            for (int r = 0; r < 6; r++) {
                uint8_t bits = k_dig[idx][r];
                for (int c = 0; c < 4; c++) {
                    if (bits & (1u << (3 - c)))
                        minios_canvas_rect(cx + c * scale, y + r * scale, scale, scale, col);
                }
            }
            cx += (idx == 10 ? 3 : 5) * scale;
        } else {
            cx += 3 * scale;
        }
        s++;
    }
}

static void cal_clamp_day(void) {
    int dim = days_in_month(g_cal_year, g_cal_mon);
    if (g_sel_day < 1) g_sel_day = 1;
    if (g_sel_day > dim) g_sel_day = dim;
}

static void cal_shift_month(int delta) {
    int total = (g_cal_year - 1970) * 12 + (g_cal_mon - 1) + delta;
    int max_total = (2099 - 1970) * 12 + 11;
    if (total < 0) total = 0;
    if (total > max_total) total = max_total;
    g_cal_year = 1970 + total / 12;
    g_cal_mon = 1 + total % 12;
    cal_clamp_day();
}

static void cal_jump_today(const struct minios_rtc *rtc) {
    g_cal_year = (int)rtc->year;
    g_cal_mon = (int)rtc->month;
    g_sel_day = (int)rtc->day;
    if (g_cal_year < 1970) g_cal_year = 1970;
    if (g_cal_year > 2099) g_cal_year = 2099;
    if (g_cal_mon < 1) g_cal_mon = 1;
    if (g_cal_mon > 12) g_cal_mon = 12;
    cal_clamp_day();
}

static uint32_t sw_elapsed_ms(void) {
    if (g_sw_running)
        return g_sw_acc_ms + (minios_ticks_ms() - g_sw_start_ms);
    return g_sw_acc_ms;
}

static void timer_tick(void) {
    if (g_cd_running) {
        uint32_t now = minios_ticks_ms();
        uint32_t dt = now - g_cd_last_ms;
        g_cd_last_ms = now;
        if (dt >= g_cd_rem_ms) {
            g_cd_rem_ms = 0;
            g_cd_running = 0;
            g_cd_done = 1;
            minios_beep(880, 120);
        } else {
            g_cd_rem_ms -= dt;
        }
    }
}

static void draw_clock_tab(const struct minios_rtc *rtc, int clicked) {
    (void)clicked;
    int compact = (g_w < 340 || g_h < 240);
    int pad = compact ? 6 : 12;
    int top_y = TAB_H + (compact ? 4 : 10);
    int foot_y = g_h - STATUS_H;

    struct minios_sysinfo si;
    uint32_t up = 0;
    if (minios_sysinfo(&si) == 0)
        up = si.uptime_s;

    if (compact) {
        int dial_w = 136;
        int panel_h = foot_y - top_y - 4;
        ui_panel(pad, top_y, dial_w, panel_h);
        int cx = pad + dial_w / 2;
        int cy = top_y + panel_h / 2;
        int rad = (panel_h < dial_w ? panel_h : dial_w) / 2 - 8;
        if (rad < 28) rad = 28;
        minios_canvas_circle(cx, cy, rad, ui_bdr(), 0);
        minios_canvas_circle(cx, cy, rad - 1, ui_surf_well(), 1);
        for (int h = 0; h < 12; h++) {
            int dx, dy;
            clock_dir(h * 5, &dx, &dy);
            int r0 = rad - ((h % 3 == 0) ? 7 : 4);
            minios_canvas_line(cx + dx * r0 / 100, cy + dy * r0 / 100,
                               cx + dx * (rad - 2) / 100, cy + dy * (rad - 2) / 100, ui_sec());
        }
        int hx, hy, mx, my, sx, sy;
        clock_dir((int)((rtc->hour % 12u) * 5u + rtc->minute / 12u), &hx, &hy);
        clock_dir((int)rtc->minute, &mx, &my);
        clock_dir((int)rtc->second, &sx, &sy);
        minios_canvas_line(cx, cy, cx + hx * (rad * 50 / 100) / 100, cy + hy * (rad * 50 / 100) / 100, ui_pri());
        minios_canvas_line(cx, cy, cx + mx * (rad * 74 / 100) / 100, cy + my * (rad * 74 / 100) / 100, ui_accent());
        minios_canvas_line(cx, cy, cx + sx * (rad * 84 / 100) / 100, cy + sy * (rad * 84 / 100) / 100, UI_COL_ERR);
        minios_canvas_circle(cx, cy, 3, ui_accent(), 1);

        int rx = pad + dial_w + 6;
        int rw = g_w - rx - pad;
        ui_panel(rx, top_y, rw, panel_h);
        char buf[32];
        snprintf(buf, sizeof(buf), "%02u:%02u:%02u",
                 (unsigned)rtc->hour, (unsigned)rtc->minute, (unsigned)rtc->second);
        draw_big_clock_str(rx + 10, top_y + 12, buf, 2, ui_pri());
        snprintf(buf, sizeof(buf), "%04u-%02u-%02u",
                 (unsigned)rtc->year, (unsigned)rtc->month, (unsigned)rtc->day);
        ui_text_clip(rx + 10, top_y + 38, buf, rw - 20, ui_accent());
        ui_text_clip(rx + 10, top_y + 54, k_wdays_short[rtc->wday % 7u], rw - 20, ui_sec());
        snprintf(buf, sizeof(buf), "Up %02u:%02u:%02u",
                 (unsigned)(up / 3600u), (unsigned)((up / 60u) % 60u), (unsigned)(up % 60u));
        ui_text_clip(rx + 10, top_y + 74, buf, rw - 20, ui_sec());
        return;
    }

    int left_w = 208;
    int top_h = 236;
    ui_panel(pad, top_y, left_w, top_h);
    int cx = pad + left_w / 2;
    int cy = top_y + top_h / 2;
    int rad = 84;
    minios_canvas_circle(cx, cy, rad, ui_bdr(), 0);
    minios_canvas_circle(cx, cy, rad - 1, ui_bdr(), 0);
    minios_canvas_circle(cx, cy, rad - 2, ui_surf_well(), 1);

    for (int i = 0; i < 60; i++) {
        int dx, dy;
        clock_dir(i, &dx, &dy);
        if (i % 5 == 0) {
            int len = (i % 15 == 0) ? 10 : 6;
            uint32_t tc = (i % 15 == 0) ? ui_pri() : ui_sec();
            minios_canvas_line(cx + dx * (rad - len) / 100, cy + dy * (rad - len) / 100,
                               cx + dx * (rad - 3) / 100, cy + dy * (rad - 3) / 100, tc);
        } else {
            minios_canvas_pixel(cx + dx * (rad - 4) / 100, cy + dy * (rad - 4) / 100, ui_bdr());
        }
    }
    minios_canvas_text(cx - 8, cy - rad + 15, "12", ui_sec());
    minios_canvas_text(cx + rad - 21, cy - 4, "3", ui_sec());
    minios_canvas_text(cx - 4, cy + rad - 22, "6", ui_sec());
    minios_canvas_text(cx - rad + 14, cy - 4, "9", ui_sec());

    int hx, hy, mx, my, sx, sy;
    clock_dir((int)((rtc->hour % 12u) * 5u + rtc->minute / 12u), &hx, &hy);
    clock_dir((int)rtc->minute, &mx, &my);
    clock_dir((int)rtc->second, &sx, &sy);
    int hlen = rad * 52 / 100;
    int mlen = rad * 75 / 100;
    int slen = rad * 83 / 100;
    minios_canvas_line(cx, cy, cx + hx * hlen / 100, cy + hy * hlen / 100, ui_pri());
    minios_canvas_line(cx + 1, cy, cx + 1 + hx * hlen / 100, cy + hy * hlen / 100, ui_pri());
    minios_canvas_line(cx, cy + 1, cx + hx * hlen / 100, cy + 1 + hy * hlen / 100, ui_pri());
    minios_canvas_line(cx, cy, cx + mx * mlen / 100, cy + my * mlen / 100, ui_accent());
    minios_canvas_line(cx + 1, cy, cx + 1 + mx * mlen / 100, cy + my * mlen / 100, ui_accent());
    minios_canvas_line(cx, cy, cx + sx * slen / 100, cy + sy * slen / 100, UI_COL_ERR);
    minios_canvas_circle(cx, cy, 4, ui_accent(), 1);
    minios_canvas_circle(cx, cy, 2, UI_COL_ERR, 1);

    int rx = pad + left_w + 10;
    int rw = g_w - rx - pad;
    ui_panel(rx, top_y, rw, top_h);
    ui_panel_header(rx, top_y, rw, "RTC INFO");
    char dstr[32];
    snprintf(dstr, sizeof(dstr), "%04u-%02u-%02u",
             (unsigned)rtc->year, (unsigned)rtc->month, (unsigned)rtc->day);
    ui_text_clip(rx + 12, top_y + 34, dstr, rw - 24, ui_pri());
    snprintf(dstr, sizeof(dstr), "%s  %s",
             k_wdays_short[rtc->wday % 7u], k_months[(rtc->month - 1u) % 12u]);
    ui_text_clip(rx + 12, top_y + 52, dstr, rw - 24, ui_accent());

    ui_divider(rx + 10, top_y + 74, rw - 20);
    ui_text_clip(rx + 12, top_y + 86, "Day of Year", rw - 24, ui_sec());
    int doy = day_of_year((int)rtc->year, (int)rtc->month, (int)rtc->day);
    int ytot = is_leap_year((int)rtc->year) ? 366 : 365;
    snprintf(dstr, sizeof(dstr), "%d / %d", doy, ytot);
    ui_text_clip(rx + 12, top_y + 102, dstr, rw - 24, ui_pri());

    ui_divider(rx + 10, top_y + 124, rw - 20);
    ui_text_clip(rx + 12, top_y + 136, "Uptime", rw - 24, ui_sec());
    snprintf(dstr, sizeof(dstr), "%02u:%02u:%02u",
             (unsigned)(up / 3600u), (unsigned)((up / 60u) % 60u), (unsigned)(up % 60u));
    ui_text_clip(rx + 12, top_y + 152, dstr, rw - 24, ui_pri());

    ui_divider(rx + 10, top_y + 174, rw - 20);
    ui_text_clip(rx + 12, top_y + 186, "Source", rw - 24, ui_sec());
    ui_text_clip(rx + 12, top_y + 202, "CMOS RTC (UTC)", rw - 24, ui_accent());

    int by = top_y + top_h + 10;
    int bh = foot_y - by - 8;
    int bw = g_w - pad * 2;
    ui_well(pad, by, bw, bh);
    char tstr[16];
    snprintf(tstr, sizeof(tstr), "%02u:%02u:%02u",
             (unsigned)rtc->hour, (unsigned)rtc->minute, (unsigned)rtc->second);
    /* 6 digits * 15px + 2 colons * 9px - 3px = 105px at scale 3 */
    int tx = pad + (bw - 105) / 2;
    int ty = by + (bh - 18) / 2;
    draw_big_clock_str(tx, ty, tstr, 3, ui_pri());
}

static void draw_calendar_tab(const struct minios_rtc *rtc, int clicked) {
    int compact = (g_w < 340 || g_h < 240);
    int pad = compact ? 6 : 12;
    int hy = TAB_H + (compact ? 4 : 10);
    int hh = compact ? 22 : 28;
    int foot_y = g_h - STATUS_H;

    int prev_w = compact ? 24 : 32;
    int next_w = compact ? 24 : 32;
    int tod_w = compact ? 48 : 64;
    int prev_x = pad;
    int tod_x = g_w - pad - tod_w;
    int next_x = tod_x - (compact ? 4 : 6) - next_w;

    int h_prev = ui_hit(g_mx, g_my, prev_x, hy, prev_w, hh);
    int h_next = ui_hit(g_mx, g_my, next_x, hy, next_w, hh);
    int h_tod = ui_hit(g_mx, g_my, tod_x, hy, tod_w, hh);
    ui_button(prev_x, hy, prev_w, hh, "<", 0, h_prev);
    ui_button(next_x, hy, next_w, hh, ">", 0, h_next);
    ui_button(tod_x, hy, tod_w, hh, "Today", 1, h_tod);
    if (clicked) {
        if (h_prev) cal_shift_month(-1);
        else if (h_next) cal_shift_month(1);
        else if (h_tod) cal_jump_today(rtc);
    }

    char hdr[32];
    snprintf(hdr, sizeof(hdr), "%s %d", k_months[(g_cal_mon - 1) % 12], g_cal_year);
    int title_x = prev_x + prev_w + 6;
    int title_w = next_x - title_x - 6;
    int tlen = (int)strlen(hdr) * UI_CHAR_W;
    int tx = title_x + (title_w - tlen) / 2;
    if (tx < title_x) tx = title_x;
    ui_text_clip(tx, hy + (hh - UI_CHAR_H) / 2, hdr, title_w, ui_pri());

    int gy = hy + hh + (compact ? 4 : 8);
    int fcard_h = compact ? 18 : 26;
    int grid_h = foot_y - gy - fcard_h - (compact ? 8 : 14);
    int gw = g_w - pad * 2;
    ui_well(pad, gy, gw, grid_h);

    int cw = (gw - 12) / 7;
    int hdr_row_h = compact ? 12 : 18;
    int ch = (grid_h - hdr_row_h - 8) / 6;
    int gx0 = pad + (gw - cw * 7) / 2;

    for (int c = 0; c < 7; c++) {
        int lx = gx0 + c * cw + (cw - 16) / 2;
        uint32_t col = (c == 0 || c == 6) ? UI_COL_ERR : ui_sec();
        minios_canvas_text(lx, gy + (compact ? 2 : 5), k_wdays_cal[c], col);
    }
    ui_divider(pad + 6, gy + hdr_row_h, gw - 12);

    int first_wd = calc_wday(g_cal_year, g_cal_mon, 1);
    int dim = days_in_month(g_cal_year, g_cal_mon);
    for (int r = 0; r < 6; r++) {
        for (int c = 0; c < 7; c++) {
            int d = r * 7 + c - first_wd + 1;
            if (d < 1 || d > dim)
                continue;
            int cx = gx0 + c * cw + 2;
            int cy = gy + hdr_row_h + 3 + r * ch;
            int cell_w = cw - 4;
            int cell_h = ch - 3;
            int is_today = (g_cal_year == (int)rtc->year &&
                            g_cal_mon == (int)rtc->month && d == (int)rtc->day);
            int is_sel = (d == g_sel_day);
            int hov = ui_hit(g_mx, g_my, cx, cy, cell_w, cell_h);
            if (clicked && hov) {
                g_sel_day = d;
                is_sel = 1;
            }
            if (is_today) {
                ui_card(cx, cy, cell_w, cell_h, ui_accent(), ui_accent());
            } else if (is_sel) {
                ui_card(cx, cy, cell_w, cell_h, ui_sel_bg(), ui_accent());
            } else if (hov) {
                minios_canvas_rect(cx, cy, cell_w, cell_h, ui_hov());
            }
            char db[8];
            snprintf(db, sizeof(db), "%d", d);
            int dw = (int)strlen(db) * UI_CHAR_W;
            uint32_t fg = is_today ? UI_COL_WHITE
                                   : (is_sel ? ui_sel_fg()
                                             : ((c == 0 || c == 6) ? UI_COL_ERR : ui_pri()));
            minios_canvas_text(cx + (cell_w - dw) / 2, cy + (cell_h - UI_CHAR_H) / 2, db, fg);
        }
    }

    int fy = gy + grid_h + (compact ? 4 : 8);
    ui_panel(pad, fy, gw, fcard_h);
    int swd = calc_wday(g_cal_year, g_cal_mon, g_sel_day);
    int sdoy = day_of_year(g_cal_year, g_cal_mon, g_sel_day);
    int sytot = is_leap_year(g_cal_year) ? 366 : 365;
    char foot[64];
    snprintf(foot, sizeof(foot), "%04d-%02d-%02d (%s)  Day %d/%d",
             g_cal_year, g_cal_mon, g_sel_day, k_wdays_short[swd], sdoy, sytot);
    ui_text_clip(pad + 10, fy + (fcard_h - UI_CHAR_H) / 2, foot, gw - 20, ui_pri());
}

static void draw_timer_tab(int clicked) {
    int compact = (g_w < 340 || g_h < 240);
    int pad = compact ? 6 : 12;
    int my = TAB_H + (compact ? 4 : 10);
    int mh = compact ? 22 : 26;
    int mw = (g_w - pad * 2 - 8) / 2;
    int foot_y = g_h - STATUS_H;

    int h_sw = ui_hit(g_mx, g_my, pad, my, mw, mh);
    int h_cd = ui_hit(g_mx, g_my, pad + mw + 8, my, mw, mh);
    ui_button(pad, my, mw, mh, "Stopwatch", g_timer_mode == 0, h_sw);
    ui_button(pad + mw + 8, my, mw, mh, "Countdown", g_timer_mode == 1, h_cd);
    if (clicked) {
        if (h_sw) g_timer_mode = 0;
        else if (h_cd) g_timer_mode = 1;
    }

    int wy = my + mh + (compact ? 6 : 12);
    int ww = g_w - pad * 2;
    int wh = compact ? 42 : 66;
    ui_well(pad, wy, ww, wh);

    if (g_timer_mode == 0) {
        uint32_t ms = sw_elapsed_ms();
        uint32_t sec = ms / 1000u;
        uint32_t cs = (ms % 1000u) / 10u;
        char tbuf[24];
        snprintf(tbuf, sizeof(tbuf), "%02u:%02u:%02u",
                 (unsigned)(sec / 60u), (unsigned)(sec % 60u), (unsigned)cs);
        if (compact) {
            draw_big_clock_str(pad + (ww - 70) / 2, wy + 12, tbuf, 2, ui_pri());
        } else {
            draw_big_clock_str(pad + (ww - 105) / 2, wy + 14, tbuf, 3, ui_pri());
            ui_text_clip(pad + 12, wy + wh - 16, "MM : SS : CS", ww - 24, ui_sec());
        }

        int by = wy + wh + (compact ? 6 : 12);
        int bh = compact ? 24 : 30;
        int bw = (ww - 12) / 3;
        int h_sp = ui_hit(g_mx, g_my, pad, by, bw, bh);
        int h_lp = ui_hit(g_mx, g_my, pad + bw + 6, by, bw, bh);
        int h_rs = ui_hit(g_mx, g_my, pad + (bw + 6) * 2, by, bw, bh);
        ui_button(pad, by, bw, bh, g_sw_running ? "Pause" : "Start", 1, h_sp);
        ui_button(pad + bw + 6, by, bw, bh, "Lap", 0, h_lp);
        ui_button(pad + (bw + 6) * 2, by, bw, bh, "Reset", 0, h_rs);
        if (clicked) {
            if (h_sp) {
                if (g_sw_running) {
                    g_sw_acc_ms += minios_ticks_ms() - g_sw_start_ms;
                    g_sw_running = 0;
                } else {
                    g_sw_start_ms = minios_ticks_ms();
                    g_sw_running = 1;
                }
            } else if (h_lp) {
                if (g_sw_lap_count < 5) {
                    g_sw_laps[g_sw_lap_count++] = ms;
                } else {
                    for (int i = 0; i < 4; i++)
                        g_sw_laps[i] = g_sw_laps[i + 1];
                    g_sw_laps[4] = ms;
                }
            } else if (h_rs) {
                g_sw_running = 0;
                g_sw_acc_ms = 0;
                g_sw_lap_count = 0;
            }
        }

        int ly = by + bh + (compact ? 6 : 12);
        int lh = foot_y - ly - (compact ? 4 : 8);
        if (lh >= 28) {
            ui_panel(pad, ly, ww, lh);
            ui_panel_header(pad, ly, ww, "LAPS");
            if (g_sw_lap_count == 0) {
                ui_text_clip(pad + 12, ly + 32, "Press Lap to record splits", ww - 24, ui_sec());
            } else {
                for (int i = 0; i < g_sw_lap_count; i++) {
                    int row_y = ly + 30 + i * 18;
                    if (row_y + 10 >= ly + lh)
                        break;
                    uint32_t lm = g_sw_laps[i];
                    char lbuf[40];
                    snprintf(lbuf, sizeof(lbuf), "Lap %d   %02u:%02u.%02u",
                             i + 1, (unsigned)(lm / 60000u),
                             (unsigned)((lm / 1000u) % 60u), (unsigned)((lm % 1000u) / 10u));
                    ui_text_clip(pad + 12, row_y, lbuf, ww - 24, ui_pri());
                }
            }
        }
        return;
    }

    /* Countdown mode */
    uint32_t rem_s = (g_cd_rem_ms + 999u) / 1000u;
    if (g_cd_rem_ms == 0) rem_s = 0;
    char cbuf[16];
    snprintf(cbuf, sizeof(cbuf), "%02u:%02u", (unsigned)(rem_s / 60u), (unsigned)(rem_s % 60u));
    uint32_t col = g_cd_done ? UI_COL_ERR : ui_pri();
    if (compact) {
        draw_big_clock_str(pad + (ww - 46) / 2, wy + 8, cbuf, 2, col);
    } else {
        draw_big_clock_str(pad + (ww - 69) / 2, wy + 12, cbuf, 3, col);
        if (g_cd_done)
            ui_text_clip(pad + 12, wy + wh - 16, "Time is up!", ww - 24, UI_COL_ERR);
        else
            ui_text_clip(pad + 12, wy + wh - 16, "MM : SS", ww - 24, ui_sec());
    }

    int pby = wy + wh + (compact ? 4 : 10);
    ui_progress_bar(pad, pby, ww, compact ? 10 : 14, g_cd_rem_ms, g_cd_total_ms,
                    g_cd_done ? UI_COL_ERR : ui_accent());

    int py = pby + (compact ? 14 : 22);
    int ph = compact ? 22 : 28;
    static const char *const k_pre[5] = { "1m", "3m", "5m", "+10s", "-10s" };
    static const int32_t k_pre_ms[5] = { 60000, 180000, 300000, 10000, -10000 };
    int pw = (ww - 16) / 5;
    for (int i = 0; i < 5; i++) {
        int px = pad + i * (pw + 4);
        int hov = ui_hit(g_mx, g_my, px, py, pw, ph);
        ui_button(px, py, pw, ph, k_pre[i], 0, hov);
        if (clicked && hov) {
            g_cd_running = 0;
            g_cd_done = 0;
            if (i < 3) {
                g_cd_total_ms = (uint32_t)k_pre_ms[i];
                g_cd_rem_ms = g_cd_total_ms;
            } else {
                int32_t nv = (int32_t)g_cd_total_ms + k_pre_ms[i];
                if (nv < 10000) nv = 10000;
                if (nv > 3600000) nv = 3600000;
                g_cd_total_ms = (uint32_t)nv;
                g_cd_rem_ms = g_cd_total_ms;
            }
        }
    }

    int cy = py + ph + (compact ? 6 : 12);
    int ch = compact ? 24 : 32;
    int cw = (ww - 8) / 2;
    int h_sp = ui_hit(g_mx, g_my, pad, cy, cw, ch);
    int h_rs = ui_hit(g_mx, g_my, pad + cw + 8, cy, cw, ch);
    ui_button(pad, cy, cw, ch, g_cd_running ? "Pause" : "Start", 1, h_sp);
    ui_button(pad + cw + 8, cy, cw, ch, "Reset", 0, h_rs);
    if (clicked) {
        if (h_sp) {
            if (g_cd_running) {
                g_cd_running = 0;
            } else {
                if (g_cd_rem_ms == 0)
                    g_cd_rem_ms = g_cd_total_ms;
                g_cd_done = 0;
                g_cd_last_ms = minios_ticks_ms();
                g_cd_running = 1;
            }
        } else if (h_rs) {
            g_cd_running = 0;
            g_cd_done = 0;
            g_cd_rem_ms = g_cd_total_ms;
        }
    }
}

static void draw_and_hit(int clicked, const struct minios_rtc *rtc) {
    ui_begin_frame();

    int tab_w = (g_w < 340) ? 92 : 108;
    int hov_tab = -1;
    if (ui_hit(g_mx, g_my, 0, 0, g_w, TAB_H)) {
        int rel = g_mx - 10;
        if (rel >= 0) {
            int idx = rel / tab_w;
            if (idx >= 0 && idx < 3) {
                hov_tab = idx;
                if (clicked)
                    g_tab = idx;
            }
        }
    }
    ui_tab_bar(0, 0, g_w, TAB_H, k_tabs, 3, g_tab, hov_tab, tab_w);

    if (g_tab == 0)
        draw_clock_tab(rtc, clicked);
    else if (g_tab == 1)
        draw_calendar_tab(rtc, clicked);
    else
        draw_timer_tab(clicked);

    char status[64];
    if (g_tab == 0)
        snprintf(status, sizeof(status), "RTC %04u-%02u-%02u %02u:%02u:%02u  1-3:Tabs Q:Quit",
                 (unsigned)rtc->year, (unsigned)rtc->month, (unsigned)rtc->day,
                 (unsigned)rtc->hour, (unsigned)rtc->minute, (unsigned)rtc->second);
    else if (g_tab == 1)
        snprintf(status, sizeof(status), "Wheel/Arrows:Nav  T:Today  1-3:Tabs  Q:Quit");
    else
        snprintf(status, sizeof(status), "%s  1-3:Tabs  Q:Quit",
                 g_timer_mode == 0 ? "Stopwatch (10ms tick)" : "Countdown Timer");
    ui_statusbar(0, g_h - STATUS_H, g_w, STATUS_H, status);
    minios_canvas_present();
}

static int run_selftest(void) {
    struct minios_rtc r;
    memset(&r, 0, sizeof(r));
    int ok = 1;
    if (minios_rtc_get(&r) != 0)
        ok = 0;
    if (r.year < 2020u || r.year > 2099u ||
        r.month < 1u || r.month > 12u ||
        r.day < 1u || r.day > (uint8_t)days_in_month((int)r.year, (int)r.month) ||
        r.hour >= 24u || r.minute >= 60u || r.second >= 60u || r.wday >= 7u)
        ok = 0;
    if (r.wday != (uint8_t)calc_wday((int)r.year, (int)r.month, (int)r.day))
        ok = 0;
    if (days_in_month(2024, 2) != 29 || days_in_month(2026, 2) != 28 ||
        days_in_month(1900, 2) != 28 || days_in_month(2000, 2) != 29)
        ok = 0;
    if (calc_wday(2024, 2, 29) != 4 || calc_wday(2026, 12, 1) != 2 ||
        calc_wday(2000, 1, 1) != 6)
        ok = 0;

    char msg[64];
    if (ok) {
        snprintf(msg, sizeof(msg), "[clock-mex] PASS %04u-%02u-%02u %02u:%02u:%02u\n",
                 (unsigned)r.year, (unsigned)r.month, (unsigned)r.day,
                 (unsigned)r.hour, (unsigned)r.minute, (unsigned)r.second);
    } else {
        snprintf(msg, sizeof(msg), "[clock-mex] FAIL %04u-%02u-%02u %02u:%02u:%02u\n",
                 (unsigned)r.year, (unsigned)r.month, (unsigned)r.day,
                 (unsigned)r.hour, (unsigned)r.minute, (unsigned)r.second);
    }
    printf("%s", msg);
    minios_serial_write(msg, (uint32_t)strlen(msg));
    return ok ? 0 : 1;
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "--selftest") == 0)
        return run_selftest();

    struct minios_rtc rtc;
    memset(&rtc, 0, sizeof(rtc));
    if (minios_rtc_get(&rtc) != 0) {
        rtc.year = 2026;
        rtc.month = 1;
        rtc.day = 1;
    }
    cal_jump_today(&rtc);

    if (minios_canvas_open("MiniOS Clock") < 0)
        return 1;
    minios_canvas_config(380, 360, 380, 360, MINIOS_CANVAS_FIXED_SIZE);
    minios_canvas_size(&g_w, &g_h);
    minios_canvas_batch(1);
    minios_canvas_capture(1);
    draw_and_hit(0, &rtc);

    int running = 1;
    int last_theme = minios_get_theme();
    uint8_t last_sec = rtc.second;
    uint32_t last_sw_draw = minios_ticks_ms();
    struct minios_canvas_event ev;

    while (running) {
        int dirty = 0, clicked = 0;
        while (minios_canvas_event(&ev) > 0) {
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
                g_mx = (int)ev.x;
                g_my = (int)ev.y;
                dirty = 1;
            } else if (ev.type == MINIOS_EV_MOUSE_DOWN) {
                g_mx = (int)ev.x;
                g_my = (int)ev.y;
                if (ev.buttons & 1u)
                    clicked = 1;
                dirty = 1;
            } else if (ev.type == MINIOS_EV_WHEEL) {
                if (g_tab == 1) {
                    cal_shift_month(ev.y > 0 ? -1 : 1);
                    dirty = 1;
                }
            } else if (ev.type == MINIOS_EV_KEY) {
                int k = (int)ev.key;
                dirty = 1;
                if (k == MINIOS_KEY_ESC || k == 'q' || k == 'Q') {
                    running = 0;
                } else if (k == '1') {
                    g_tab = 0;
                } else if (k == '2') {
                    g_tab = 1;
                } else if (k == '3') {
                    g_tab = 2;
                } else if (k == '\t') {
                    g_tab = (g_tab + 1) % 3;
                } else if (g_tab == 1) {
                    if (k == MINIOS_KEY_LEFT) cal_shift_month(-1);
                    else if (k == MINIOS_KEY_RIGHT) cal_shift_month(1);
                    else if (k == MINIOS_KEY_UP) { if (g_cal_year > 1970) g_cal_year--; cal_clamp_day(); }
                    else if (k == MINIOS_KEY_DOWN) { if (g_cal_year < 2099) g_cal_year++; cal_clamp_day(); }
                    else if (k == 't' || k == 'T') cal_jump_today(&rtc);
                } else if (g_tab == 2 && k == ' ') {
                    if (g_timer_mode == 0) {
                        if (g_sw_running) {
                            g_sw_acc_ms += minios_ticks_ms() - g_sw_start_ms;
                            g_sw_running = 0;
                        } else {
                            g_sw_start_ms = minios_ticks_ms();
                            g_sw_running = 1;
                        }
                    } else {
                        if (g_cd_running) {
                            g_cd_running = 0;
                        } else {
                            if (g_cd_rem_ms == 0) g_cd_rem_ms = g_cd_total_ms;
                            g_cd_done = 0;
                            g_cd_last_ms = minios_ticks_ms();
                            g_cd_running = 1;
                        }
                    }
                }
            }
        }

        timer_tick();
        if (minios_rtc_get(&rtc) == 0 && rtc.second != last_sec) {
            last_sec = rtc.second;
            dirty = 1;
        }
        int tnow = minios_get_theme();
        if (tnow != last_theme) {
            last_theme = tnow;
            dirty = 1;
        }
        if (g_tab == 2 && (g_sw_running || g_cd_running)) {
            uint32_t now = minios_ticks_ms();
            if (now - last_sw_draw >= 40u) {
                last_sw_draw = now;
                dirty = 1;
            }
        }

        if (running && dirty) {
            if (clicked) {
                draw_and_hit(1, &rtc);
                draw_and_hit(0, &rtc);
            } else {
                draw_and_hit(0, &rtc);
            }
        } else if (running) {
            minios_canvas_wait(30);
        }
    }

    minios_canvas_capture(0);
    minios_canvas_batch(0);
    minios_canvas_close();
    return 0;
}
