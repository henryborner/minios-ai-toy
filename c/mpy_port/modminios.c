#include <stdint.h>
#include <string.h>

#include "py/runtime.h"
#include "py/objtuple.h"
#include "py/objstr.h"
#include "syscall.h"

static void canvas_cmd(struct minios_canvas_cmd *cmd) {
    (void)sys_canvas_draw(cmd);
}

static mp_obj_t minios_open(size_t n_args, const mp_obj_t *args) {
    const char *title = n_args >= 1 ? mp_obj_str_get_str(args[0]) : "Canvas";
    return mp_obj_new_int(sys_canvas_ctl(1, title));
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(minios_open_obj, 0, 1, minios_open);

static mp_obj_t minios_close(void) {
    return mp_obj_new_int(sys_canvas_ctl(0, NULL));
}
static MP_DEFINE_CONST_FUN_OBJ_0(minios_close_obj, minios_close);

static mp_obj_t minios_clear(mp_obj_t color_in) {
    struct minios_canvas_cmd cmd = {0};
    cmd.op = 0;
    cmd.color = mp_obj_get_int(color_in);
    canvas_cmd(&cmd);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(minios_clear_obj, minios_clear);

static mp_obj_t minios_rgb32(mp_obj_t r_in, mp_obj_t g_in, mp_obj_t b_in) {
    uint32_t r = (uint32_t)mp_obj_get_int(r_in) & 0xFFu;
    uint32_t g = (uint32_t)mp_obj_get_int(g_in) & 0xFFu;
    uint32_t b = (uint32_t)mp_obj_get_int(b_in) & 0xFFu;
    return mp_obj_new_int_from_uint(0x01000000u | (r << 16) | (g << 8) | b);
}
static MP_DEFINE_CONST_FUN_OBJ_3(minios_rgb32_obj, minios_rgb32);

static mp_obj_t minios_pixel(mp_obj_t x_in, mp_obj_t y_in, mp_obj_t c_in) {
    struct minios_canvas_cmd cmd = {0};
    cmd.op = 1;
    cmd.x = mp_obj_get_int(x_in);
    cmd.y = mp_obj_get_int(y_in);
    cmd.color = mp_obj_get_int(c_in);
    canvas_cmd(&cmd);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_3(minios_pixel_obj, minios_pixel);

static mp_obj_t minios_rect(size_t n_args, const mp_obj_t *args) {
    (void)n_args;
    mp_obj_t x_in = args[0], y_in = args[1], w_in = args[2];
    mp_obj_t h_in = args[3], c_in = args[4];
    struct minios_canvas_cmd cmd = {0};
    cmd.op = 2;
    cmd.x = mp_obj_get_int(x_in);
    cmd.y = mp_obj_get_int(y_in);
    cmd.w = mp_obj_get_int(w_in);
    cmd.h = mp_obj_get_int(h_in);
    cmd.color = mp_obj_get_int(c_in);
    canvas_cmd(&cmd);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(minios_rect_obj, 5, 5, minios_rect);

static mp_obj_t minios_line(size_t n_args, const mp_obj_t *args) {
    (void)n_args;
    mp_obj_t x0 = args[0], y0 = args[1], x1 = args[2];
    mp_obj_t y1 = args[3], c_in = args[4];
    struct minios_canvas_cmd cmd = {0};
    cmd.op = 3;
    cmd.x = mp_obj_get_int(x0);
    cmd.y = mp_obj_get_int(y0);
    cmd.w = mp_obj_get_int(x1);
    cmd.h = mp_obj_get_int(y1);
    cmd.color = mp_obj_get_int(c_in);
    canvas_cmd(&cmd);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(minios_line_obj, 5, 5, minios_line);

static mp_obj_t canvas_m_box(size_t n_args, const mp_obj_t *args) {
    (void)n_args;
    struct minios_canvas_cmd cmd = {0};
    cmd.op = 5;
    cmd.x = mp_obj_get_int(args[1]);
    cmd.y = mp_obj_get_int(args[2]);
    cmd.w = mp_obj_get_int(args[3]);
    cmd.h = mp_obj_get_int(args[4]);
    cmd.color = mp_obj_get_int(args[5]);
    canvas_cmd(&cmd);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(canvas_m_box_obj, 6, 6, canvas_m_box);

static mp_obj_t canvas_m_circle(size_t n_args, const mp_obj_t *args) {
    struct minios_canvas_cmd cmd = {0};
    cmd.op = 6;
    cmd.x = mp_obj_get_int(args[1]);
    cmd.y = mp_obj_get_int(args[2]);
    cmd.w = mp_obj_get_int(args[3]);
    cmd.color = n_args > 4 ? mp_obj_get_int(args[4]) : 0;
    cmd.h = n_args > 5 ? mp_obj_get_int(args[5]) : 0;
    canvas_cmd(&cmd);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(canvas_m_circle_obj, 5, 6, canvas_m_circle);

static mp_obj_t canvas_m_blit(size_t n_args, const mp_obj_t *args) {
    (void)n_args;
    struct minios_canvas_cmd cmd = {0};
    mp_buffer_info_t bufinfo;
    mp_get_buffer_raise(args[5], &bufinfo, MP_BUFFER_READ);
    size_t len = bufinfo.len;
    const byte *buf = (const byte *)bufinfo.buf;
    cmd.op = 7;
    cmd.x = mp_obj_get_int(args[1]);
    cmd.y = mp_obj_get_int(args[2]);
    cmd.w = mp_obj_get_int(args[3]);
    cmd.h = mp_obj_get_int(args[4]);
    cmd.text = (const char *)buf;
    cmd.len = (uint32_t)len;
    canvas_cmd(&cmd);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(canvas_m_blit_obj, 6, 6, canvas_m_blit);

static mp_obj_t canvas_m_blit32(size_t n_args, const mp_obj_t *args) {
    (void)n_args;
    struct minios_canvas_cmd cmd = {0};
    mp_buffer_info_t bufinfo;
    mp_get_buffer_raise(args[5], &bufinfo, MP_BUFFER_READ);
    size_t len = bufinfo.len;
    const byte *buf = (const byte *)bufinfo.buf;
    cmd.op = 10;
    cmd.x = mp_obj_get_int(args[1]);
    cmd.y = mp_obj_get_int(args[2]);
    cmd.w = mp_obj_get_int(args[3]);
    cmd.h = mp_obj_get_int(args[4]);
    cmd.text = (const char *)buf;
    cmd.len = (uint32_t)len;
    canvas_cmd(&cmd);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(canvas_m_blit32_obj, 6, 6, canvas_m_blit32);

static mp_obj_t canvas_m_batch(mp_obj_t self, mp_obj_t on) {
    (void)self;
    return mp_obj_new_int(sys_canvas_ctl(6, (const char *)(uintptr_t)mp_obj_get_int(on)));
}
static MP_DEFINE_CONST_FUN_OBJ_2(canvas_m_batch_obj, canvas_m_batch);

static mp_obj_t canvas_m_present(mp_obj_t self) {
    (void)self;
    return mp_obj_new_int(sys_canvas_ctl(7, NULL));
}
static MP_DEFINE_CONST_FUN_OBJ_1(canvas_m_present_obj, canvas_m_present);

static mp_obj_t canvas_m_circles(mp_obj_t self, mp_obj_t blob) {
    (void)self;
    struct minios_canvas_cmd cmd = {0};
    size_t len = 0;
    const byte *buf = (const byte *)mp_obj_str_get_data(blob, &len);
    cmd.op = 9;
    cmd.text = (const char *)buf;
    cmd.len = (uint32_t)len;
    canvas_cmd(&cmd);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(canvas_m_circles_obj, canvas_m_circles);

static mp_obj_t canvas_m_capture(mp_obj_t self, mp_obj_t on) {
    (void)self;
    return mp_obj_new_int(sys_canvas_ctl(8, (const char *)(uintptr_t)mp_obj_get_int(on)));
}
static MP_DEFINE_CONST_FUN_OBJ_2(canvas_m_capture_obj, canvas_m_capture);

static mp_obj_t minios_text(size_t n_args, const mp_obj_t *args) {
    (void)n_args;
    mp_obj_t x_in = args[0], y_in = args[1];
    mp_obj_t text_in = args[2], c_in = args[3];
    struct minios_canvas_cmd cmd = {0};
    const char *s = mp_obj_str_get_str(text_in);
    cmd.op = 4;
    cmd.x = mp_obj_get_int(x_in);
    cmd.y = mp_obj_get_int(y_in);
    cmd.color = mp_obj_get_int(c_in);
    cmd.text = s;
    cmd.len = (uint32_t)strlen(s);
    canvas_cmd(&cmd);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(minios_text_obj, 4, 4, minios_text);

static mp_obj_t minios_event(void) {
    struct minios_canvas_event ev;
    if (!sys_canvas_event(&ev))
        return mp_const_none;
    mp_obj_t items[8] = {
        mp_obj_new_int_from_uint(ev.type),
        mp_obj_new_int(ev.x),
        mp_obj_new_int(ev.y),
        mp_obj_new_int_from_uint(ev.buttons),
        mp_obj_new_int_from_uint(ev.key),
        mp_obj_new_int_from_uint(ev.closed),
        mp_obj_new_int_from_uint(ev.width),
        mp_obj_new_int_from_uint(ev.height),
    };
    return mp_obj_new_tuple(8, items);
}
static MP_DEFINE_CONST_FUN_OBJ_0(minios_event_obj, minios_event);

static mp_obj_t minios_sysinfo(void) {
    struct minios_sysinfo si;
    if (sys_sysinfo(&si) != 0)
        mp_raise_OSError(5);
    mp_obj_t items[7] = {
        mp_obj_new_int_from_uint(si.ticks),
        mp_obj_new_int_from_uint(si.uptime_s),
        mp_obj_new_int_from_uint(si.free_frames),
        mp_obj_new_int_from_uint(si.total_frames),
        mp_obj_new_int_from_uint(si.heap_used),
        mp_obj_new_int_from_uint(si.tasks),
        mp_obj_new_int_from_uint(si.last_module_ticks),
    };
    return mp_obj_new_tuple(7, items);
}
static MP_DEFINE_CONST_FUN_OBJ_0(minios_sysinfo_obj, minios_sysinfo);

static mp_obj_t minios_diskinfo(size_t n_args, const mp_obj_t *args) {
    int vol = n_args >= 1 ? mp_obj_get_int(args[0]) : 0;
    if (vol < 0)
        return mp_const_none;
    struct minios_diskinfo di;
    memset(&di, 0, sizeof(di));
    if (sys_disk_info_vol((uint32_t)vol, &di) != 0)
        return mp_const_none;
    mp_obj_t items[8] = {
        mp_obj_new_int_from_uint(di.present),
        mp_obj_new_int_from_uint(di.mounted),
        mp_obj_new_int_from_uint(di.total_sectors),
        mp_obj_new_int_from_uint(di.total_kb),
        mp_obj_new_int_from_uint(di.free_kb),
        mp_obj_new_int_from_uint(di.cluster_bytes),
        mp_obj_new_str(di.model, strnlen(di.model, sizeof(di.model))),
        mp_obj_new_str(di.label, strnlen(di.label, sizeof(di.label))),
    };
    return mp_obj_new_tuple(8, items);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(minios_diskinfo_obj, 0, 1, minios_diskinfo);

static mp_obj_t minios_getchar_nb(void) {
    return mp_obj_new_int(sys_getchar_nb());
}
static MP_DEFINE_CONST_FUN_OBJ_0(minios_getchar_nb_obj, minios_getchar_nb);

static mp_obj_t minios_tasks(void) {
    struct minios_taskinfo ti[16];
    int n = sys_task_info(ti, 16);
    mp_obj_t list = mp_obj_new_list(0, NULL);
    for (int i = 0; i < n; i++) {
        mp_obj_t row[5] = {
            mp_obj_new_int_from_uint(ti[i].pid),
            mp_obj_new_int_from_uint(ti[i].console),
            mp_obj_new_int_from_uint(ti[i].state),
            mp_obj_new_int_from_uint(ti[i].pages),
            mp_obj_new_str(ti[i].name, strnlen(ti[i].name, 16)),
        };
        mp_obj_list_append(list, mp_obj_new_tuple(5, row));
    }
    return list;
}
static MP_DEFINE_CONST_FUN_OBJ_0(minios_tasks_obj, minios_tasks);

static mp_obj_t minios_run_file(mp_obj_t name_in) {
    const char *name = mp_obj_str_get_str(name_in);
    return mp_obj_new_int(sys_run_py(name));
}
static MP_DEFINE_CONST_FUN_OBJ_1(minios_run_file_obj, minios_run_file);

static mp_obj_t minios_write(mp_obj_t text_in) {
    const char *text = mp_obj_str_get_str(text_in);
    sys_write_bytes(text, strlen(text));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(minios_write_obj, minios_write);

static mp_obj_t minios_serial_write(mp_obj_t data) {
    size_t len = 0;
    const byte *buf = (const byte *)mp_obj_str_get_data(data, &len);
    return mp_obj_new_int(sys_serial_write(buf, (uint32_t)len));
}
static MP_DEFINE_CONST_FUN_OBJ_1(minios_serial_write_obj, minios_serial_write);

static mp_obj_t minios_serial_read(mp_obj_t max_in) {
    int max = mp_obj_get_int(max_in);
    if (max < 0) max = 0;
    if (max > 4096) max = 4096;
    byte *buf = m_new(byte, max ? max : 1);
    int n = sys_serial_read(buf, (uint32_t)max);
    if (n < 0) n = 0;
    mp_obj_t r = mp_obj_new_bytes(buf, (size_t)n);
    m_del(byte, buf, max ? max : 1);
    return r;
}
static MP_DEFINE_CONST_FUN_OBJ_1(minios_serial_read_obj, minios_serial_read);

static mp_obj_t minios_pipe_reset(mp_obj_t id_in) {
    return mp_obj_new_int(sys_pipe(0, mp_obj_get_int(id_in), NULL, 0));
}
static MP_DEFINE_CONST_FUN_OBJ_1(minios_pipe_reset_obj, minios_pipe_reset);

static mp_obj_t minios_pipe_write(mp_obj_t id_in, mp_obj_t data) {
    size_t len;
    const byte *buf = (const byte *)mp_obj_str_get_data(data, &len);
    return mp_obj_new_int(sys_pipe(1, mp_obj_get_int(id_in), (void *)buf, (uint32_t)len));
}
static MP_DEFINE_CONST_FUN_OBJ_2(minios_pipe_write_obj, minios_pipe_write);

static mp_obj_t minios_pipe_read(mp_obj_t id_in, mp_obj_t max_in) {
    int max = mp_obj_get_int(max_in);
    if (max < 0) max = 0;
    if (max > 4096) max = 4096;
    byte *buf = m_new(byte, max ? max : 1);
    int n = sys_pipe(2, mp_obj_get_int(id_in), buf, (uint32_t)max);
    if (n < 0) n = 0;
    mp_obj_t r = mp_obj_new_bytes(buf, (size_t)n);
    m_del(byte, buf, max ? max : 1);
    return r;
}
static MP_DEFINE_CONST_FUN_OBJ_2(minios_pipe_read_obj, minios_pipe_read);

static mp_obj_t minios_pipe_close(mp_obj_t id_in) {
    return mp_obj_new_int(sys_pipe(3, mp_obj_get_int(id_in), NULL, 0));
}
static MP_DEFINE_CONST_FUN_OBJ_1(minios_pipe_close_obj, minios_pipe_close);

static mp_obj_t minios_pipe_close_read(mp_obj_t id_in) {
    return mp_obj_new_int(sys_pipe(4, mp_obj_get_int(id_in), NULL, 0));
}
static MP_DEFINE_CONST_FUN_OBJ_1(minios_pipe_close_read_obj, minios_pipe_close_read);

static mp_obj_t minios_pipe_dup_read(mp_obj_t id_in) {
    return mp_obj_new_int(sys_pipe(7, mp_obj_get_int(id_in), NULL, 0));
}
static MP_DEFINE_CONST_FUN_OBJ_1(minios_pipe_dup_read_obj, minios_pipe_dup_read);

static mp_obj_t minios_pipe_dup_write(mp_obj_t id_in) {
    return mp_obj_new_int(sys_pipe(8, mp_obj_get_int(id_in), NULL, 0));
}
static MP_DEFINE_CONST_FUN_OBJ_1(minios_pipe_dup_write_obj, minios_pipe_dup_write);

static mp_obj_t minios_fdc_test(mp_obj_t ms_in) {
    return mp_obj_new_int(sys_fdc_test((uint32_t)mp_obj_get_int(ms_in)));
}
static MP_DEFINE_CONST_FUN_OBJ_1(minios_fdc_test_obj, minios_fdc_test);

static mp_obj_t minios_fdc_lock_test(mp_obj_t ms_in) {
    return mp_obj_new_int(sys_fdc_lock_test((uint32_t)mp_obj_get_int(ms_in)));
}
static MP_DEFINE_CONST_FUN_OBJ_1(minios_fdc_lock_test_obj, minios_fdc_lock_test);

static mp_obj_t minios_read_file(mp_obj_t name_in) {
    const char *name = mp_obj_str_get_str(name_in);
    uint8_t buf[4096];
    int n = sys_read_file(name, buf, sizeof(buf));
    if (n < 0)
        n = 0;
    return mp_obj_new_bytes(buf, (size_t)n);
}
static MP_DEFINE_CONST_FUN_OBJ_1(minios_read_file_obj, minios_read_file);

static mp_obj_t minios_spawn(mp_obj_t name_in) {
    const char *name = mp_obj_str_get_str(name_in);
    return mp_obj_new_int(sys_spawn(name));
}
static MP_DEFINE_CONST_FUN_OBJ_1(minios_spawn_obj, minios_spawn);

static mp_obj_t minios_exit_status(mp_obj_t code_in) {
    sys_exit_status((uint32_t)mp_obj_get_int(code_in));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(minios_exit_status_obj, minios_exit_status);

static mp_obj_t minios_signal_ignore(mp_obj_t sig_in) {
    return mp_obj_new_int(minios_syscall2(SYS_SIGNAL, 0,
                                          (uint32_t)mp_obj_get_int(sig_in)));
}
static MP_DEFINE_CONST_FUN_OBJ_1(minios_signal_ignore_obj,
                                 minios_signal_ignore);

static mp_obj_t minios_signal_pending(void) {
    return mp_obj_new_int((int)minios_syscall1(SYS_SIGNAL, 1));
}
static MP_DEFINE_CONST_FUN_OBJ_0(minios_signal_pending_obj,
                                 minios_signal_pending);

static mp_obj_t minios_wait(mp_obj_t pid_in, mp_obj_t nohang_in) {
    return mp_obj_new_int(sys_wait(mp_obj_get_int(pid_in),
                                   mp_obj_get_int(nohang_in)));
}
static MP_DEFINE_CONST_FUN_OBJ_2(minios_wait_obj, minios_wait);

static mp_obj_t minios_getchar(void) {
    return mp_obj_new_int(sys_getchar());
}
static MP_DEFINE_CONST_FUN_OBJ_0(minios_getchar_obj, minios_getchar);

static mp_obj_t minios_beep(mp_obj_t freq_in, mp_obj_t ms_in) {
    (void)minios_syscall3(SYS_HW_IO, 0,
                          (uint32_t)mp_obj_get_int(freq_in),
                          (uint32_t)mp_obj_get_int(ms_in));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(minios_beep_obj, minios_beep);

static mp_obj_t minios_video(void) {
    uint32_t csz = (uint32_t)sys_canvas_ctl(2, NULL);
    uint32_t ssz = (uint32_t)sys_canvas_ctl(3, NULL);
    uint32_t phys = (uint32_t)sys_canvas_ctl(4, NULL);
    mp_obj_t items[6] = {
        mp_obj_new_int_from_uint(ssz >> 16),
        mp_obj_new_int_from_uint(ssz & 0xFFFFu),
        mp_obj_new_int_from_uint(csz >> 16),
        mp_obj_new_int_from_uint(csz & 0xFFFFu),
        mp_obj_new_int_from_uint(phys >= 0x00100000u ? 1u : 0u),
        mp_obj_new_int_from_uint(phys),
    };
    return mp_obj_new_tuple(6, items);
}
static MP_DEFINE_CONST_FUN_OBJ_0(minios_video_obj, minios_video);

static mp_obj_t minios_mpy_ticks(void) {
    uint32_t cw = (uint32_t)sys_canvas_ctl(5, NULL);
    mp_obj_t items[2] = {
        mp_obj_new_int_from_uint(cw >> 16),
        mp_obj_new_int_from_uint(cw & 0xFFFFu),
    };
    return mp_obj_new_tuple(2, items);
}
static MP_DEFINE_CONST_FUN_OBJ_0(minios_mpy_ticks_obj, minios_mpy_ticks);

typedef struct _minios_canvas_obj_t {
    mp_obj_base_t base;
} minios_canvas_obj_t;

static mp_obj_t canvas_m_clear(mp_obj_t self, mp_obj_t color) {
    (void)self;
    return minios_clear(color);
}
static MP_DEFINE_CONST_FUN_OBJ_2(canvas_m_clear_obj, canvas_m_clear);

static mp_obj_t canvas_m_pixel(size_t n_args, const mp_obj_t *args) {
    (void)n_args;
    return minios_pixel(args[1], args[2], args[3]);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(canvas_m_pixel_obj, 4, 4, canvas_m_pixel);

static mp_obj_t canvas_m_rect(size_t n_args, const mp_obj_t *args) {
    return minios_rect(n_args - 1, args + 1);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(canvas_m_rect_obj, 6, 6, canvas_m_rect);

static mp_obj_t canvas_m_line(size_t n_args, const mp_obj_t *args) {
    return minios_line(n_args - 1, args + 1);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(canvas_m_line_obj, 6, 6, canvas_m_line);

static mp_obj_t canvas_m_text(size_t n_args, const mp_obj_t *args) {
    return minios_text(n_args - 1, args + 1);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(canvas_m_text_obj, 5, 5, canvas_m_text);

static mp_obj_t canvas_m_event(mp_obj_t self) {
    (void)self;
    return minios_event();
}
static MP_DEFINE_CONST_FUN_OBJ_1(canvas_m_event_obj, canvas_m_event);

static mp_obj_t canvas_m_close(mp_obj_t self) {
    (void)self;
    return minios_close();
}
static MP_DEFINE_CONST_FUN_OBJ_1(canvas_m_close_obj, canvas_m_close);

static mp_obj_t canvas_m_beep(mp_obj_t self, mp_obj_t freq, mp_obj_t ms) {
    (void)self;
    return minios_beep(freq, ms);
}
static MP_DEFINE_CONST_FUN_OBJ_3(canvas_m_beep_obj, canvas_m_beep);

static mp_obj_t canvas_m_size(mp_obj_t self) {
    (void)self;
    uint32_t csz = (uint32_t)sys_canvas_ctl(2, NULL);
    mp_obj_t items[2] = {
        mp_obj_new_int_from_uint(csz >> 16),
        mp_obj_new_int_from_uint(csz & 0xFFFFu),
    };
    return mp_obj_new_tuple(2, items);
}
static MP_DEFINE_CONST_FUN_OBJ_1(canvas_m_size_obj, canvas_m_size);

static const mp_rom_map_elem_t canvas_locals_table[] = {
    { MP_ROM_QSTR(MP_QSTR_clear), MP_ROM_PTR(&canvas_m_clear_obj) },
    { MP_ROM_QSTR(MP_QSTR_pixel), MP_ROM_PTR(&canvas_m_pixel_obj) },
    { MP_ROM_QSTR(MP_QSTR_rect), MP_ROM_PTR(&canvas_m_rect_obj) },
    { MP_ROM_QSTR(MP_QSTR_line), MP_ROM_PTR(&canvas_m_line_obj) },
    { MP_ROM_QSTR(MP_QSTR_text), MP_ROM_PTR(&canvas_m_text_obj) },
    { MP_ROM_QSTR(MP_QSTR_box), MP_ROM_PTR(&canvas_m_box_obj) },
    { MP_ROM_QSTR(MP_QSTR_circle), MP_ROM_PTR(&canvas_m_circle_obj) },
    { MP_ROM_QSTR(MP_QSTR_blit), MP_ROM_PTR(&canvas_m_blit_obj) },
    { MP_ROM_QSTR(MP_QSTR_blit32), MP_ROM_PTR(&canvas_m_blit32_obj) },
    { MP_ROM_QSTR(MP_QSTR_batch), MP_ROM_PTR(&canvas_m_batch_obj) },
    { MP_ROM_QSTR(MP_QSTR_present), MP_ROM_PTR(&canvas_m_present_obj) },
    { MP_ROM_QSTR(MP_QSTR_capture), MP_ROM_PTR(&canvas_m_capture_obj) },
    { MP_ROM_QSTR(MP_QSTR_circles), MP_ROM_PTR(&canvas_m_circles_obj) },
    { MP_ROM_QSTR(MP_QSTR_event), MP_ROM_PTR(&canvas_m_event_obj) },
    { MP_ROM_QSTR(MP_QSTR_close), MP_ROM_PTR(&canvas_m_close_obj) },
    { MP_ROM_QSTR(MP_QSTR_beep), MP_ROM_PTR(&canvas_m_beep_obj) },
    { MP_ROM_QSTR(MP_QSTR_size), MP_ROM_PTR(&canvas_m_size_obj) },
};
static MP_DEFINE_CONST_DICT(canvas_locals, canvas_locals_table);

static mp_obj_t minios_canvas_make_new(const mp_obj_type_t *type, size_t n_args,
                                       size_t n_kw, const mp_obj_t *args) {
    (void)n_kw;
    const char *title = n_args ? mp_obj_str_get_str(args[0]) : "Canvas";
    (void)sys_canvas_ctl(1, title);
    minios_canvas_obj_t *o = mp_obj_malloc(minios_canvas_obj_t, type);
    return MP_OBJ_FROM_PTR(o);
}

MP_DEFINE_CONST_OBJ_TYPE(
    minios_canvas_type,
    MP_QSTR_Canvas,
    MP_TYPE_FLAG_NONE,
    make_new, minios_canvas_make_new,
    locals_dict, &canvas_locals
);

static const mp_rom_map_elem_t minios_module_globals_table[] = {
    { MP_ROM_QSTR(MP_QSTR___name__), MP_ROM_QSTR(MP_QSTR_minios) },
    { MP_ROM_QSTR(MP_QSTR_Canvas), MP_ROM_PTR(&minios_canvas_type) },
    { MP_ROM_QSTR(MP_QSTR_open), MP_ROM_PTR(&minios_open_obj) },
    { MP_ROM_QSTR(MP_QSTR_close), MP_ROM_PTR(&minios_close_obj) },
    { MP_ROM_QSTR(MP_QSTR_clear), MP_ROM_PTR(&minios_clear_obj) },
    { MP_ROM_QSTR(MP_QSTR_rgb32), MP_ROM_PTR(&minios_rgb32_obj) },
    { MP_ROM_QSTR(MP_QSTR_pixel), MP_ROM_PTR(&minios_pixel_obj) },
    { MP_ROM_QSTR(MP_QSTR_rect), MP_ROM_PTR(&minios_rect_obj) },
    { MP_ROM_QSTR(MP_QSTR_line), MP_ROM_PTR(&minios_line_obj) },
    { MP_ROM_QSTR(MP_QSTR_text), MP_ROM_PTR(&minios_text_obj) },
    { MP_ROM_QSTR(MP_QSTR_event), MP_ROM_PTR(&minios_event_obj) },
    { MP_ROM_QSTR(MP_QSTR_sysinfo), MP_ROM_PTR(&minios_sysinfo_obj) },
    { MP_ROM_QSTR(MP_QSTR_diskinfo), MP_ROM_PTR(&minios_diskinfo_obj) },
    { MP_ROM_QSTR(MP_QSTR_video), MP_ROM_PTR(&minios_video_obj) },
    { MP_ROM_QSTR(MP_QSTR_read_file), MP_ROM_PTR(&minios_read_file_obj) },
    { MP_ROM_QSTR(MP_QSTR_fdc_test), MP_ROM_PTR(&minios_fdc_test_obj) },
    { MP_ROM_QSTR(MP_QSTR_fdc_lock_test), MP_ROM_PTR(&minios_fdc_lock_test_obj) },
    { MP_ROM_QSTR(MP_QSTR_spawn), MP_ROM_PTR(&minios_spawn_obj) },
    { MP_ROM_QSTR(MP_QSTR_exit_status), MP_ROM_PTR(&minios_exit_status_obj) },
    { MP_ROM_QSTR(MP_QSTR_signal_ignore), MP_ROM_PTR(&minios_signal_ignore_obj) },
    { MP_ROM_QSTR(MP_QSTR_signal_pending), MP_ROM_PTR(&minios_signal_pending_obj) },
    { MP_ROM_QSTR(MP_QSTR_wait), MP_ROM_PTR(&minios_wait_obj) },
    { MP_ROM_QSTR(MP_QSTR_getchar), MP_ROM_PTR(&minios_getchar_obj) },
    { MP_ROM_QSTR(MP_QSTR_write), MP_ROM_PTR(&minios_write_obj) },
    { MP_ROM_QSTR(MP_QSTR_serial_write), MP_ROM_PTR(&minios_serial_write_obj) },
    { MP_ROM_QSTR(MP_QSTR_serial_read), MP_ROM_PTR(&minios_serial_read_obj) },
    { MP_ROM_QSTR(MP_QSTR_pipe_reset), MP_ROM_PTR(&minios_pipe_reset_obj) },
    { MP_ROM_QSTR(MP_QSTR_pipe_write), MP_ROM_PTR(&minios_pipe_write_obj) },
    { MP_ROM_QSTR(MP_QSTR_pipe_read), MP_ROM_PTR(&minios_pipe_read_obj) },
    { MP_ROM_QSTR(MP_QSTR_pipe_close), MP_ROM_PTR(&minios_pipe_close_obj) },
    { MP_ROM_QSTR(MP_QSTR_pipe_close_read), MP_ROM_PTR(&minios_pipe_close_read_obj) },
    { MP_ROM_QSTR(MP_QSTR_pipe_dup_read), MP_ROM_PTR(&minios_pipe_dup_read_obj) },
    { MP_ROM_QSTR(MP_QSTR_pipe_dup_write), MP_ROM_PTR(&minios_pipe_dup_write_obj) },
    { MP_ROM_QSTR(MP_QSTR_run_file), MP_ROM_PTR(&minios_run_file_obj) },
    { MP_ROM_QSTR(MP_QSTR_getchar_nb), MP_ROM_PTR(&minios_getchar_nb_obj) },
    { MP_ROM_QSTR(MP_QSTR_tasks), MP_ROM_PTR(&minios_tasks_obj) },
    { MP_ROM_QSTR(MP_QSTR_mpy_ticks), MP_ROM_PTR(&minios_mpy_ticks_obj) },
    { MP_ROM_QSTR(MP_QSTR_beep), MP_ROM_PTR(&minios_beep_obj) },
};
static MP_DEFINE_CONST_DICT(minios_module_globals, minios_module_globals_table);

const mp_obj_module_t mp_module_minios = {
    .base = { &mp_type_module },
    .globals = (mp_obj_dict_t *)&minios_module_globals,
};

MP_REGISTER_MODULE(MP_QSTR_minios, mp_module_minios);



