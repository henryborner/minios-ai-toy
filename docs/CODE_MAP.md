# MiniOS 2.0 Code Map (Auto-generated)

Use this index to locate exact line ranges before reading any file.
Refresh with `python tools/codemap.py map`.

## `c/ahci.h` (20 lines)
- `L5:struct ahci_info`

## `c/ata.h` (22 lines)
- `L5:struct ata_info`

## `c/blk.h` (19 lines)
- `L5:struct blk_info`

## `c/fat32.h` (55 lines)
- `L14:struct fat32_file` | `L28:struct fat32_statfs`

## `c/fdc.h` (13 lines)
- (no top-level definitions parsed)

## `c/frame_alloc_search.h` (33 lines)
- (no top-level definitions parsed)

## `c/gui.h` (119 lines)
- `L42:struct gui_canvas_cmd` | `L62:struct gui_canvas_cfg` | `L66:struct gui_canvas_event` | `L105:struct kernel_rtc`

## `c/gui_damage.h` (55 lines)
- `L5:struct rect` | `L7:struct damage` | `L12:min_i()` | `L13:max_i()` | `L25:rect_area()`
- `L29:rect_equal()` | `L33:damage_add()`

## `c/gui_font.h` (203 lines)
- (no top-level definitions parsed)

## `c/memmap_normalize.h` (75 lines)
- (no top-level definitions parsed)

## `c/module_api.h` (29 lines)
- `L10:struct minios_api` | `L21:struct minios_module_header`

## `c/nvme.h` (20 lines)
- `L5:struct nvme_info`

## `c/pci.h` (53 lines)
- `L5:struct pci_dev`

## `c/umpz.h` (50 lines)
- (no top-level definitions parsed)

## `c/xhci.h` (22 lines)
- `L10:struct xhci_msc_info`

## `c/ahci.c` (419 lines)
- `L73:ahci_memzero()` | `L79:ahci_memcpy()` | `L86:ahci_stop_port()` | `L98:ahci_start_port()` | `L186:ahci_parse_identify()`
- `L214:ahci_looks_like_hybrid_iso()` | `L224:ahci_probe_port()` | `L276:ahci_init()` | `L388:ahci_present()` | `L392:ahci_get_info()`
- `L397:ahci_read_sector()` | `L406:ahci_write_sector()` | `L413:ahci_flush()`

## `c/ata.c` (289 lines)
- `L28:ata_inb()` | `L34:ata_outb()` | `L38:ata_inw()` | `L44:ata_outw()` | `L48:ata_io_delay()`
- `L55:ata_wait_not_bsy()` | `L66:ata_wait_ready()` | `L81:ata_probe_one()` | `L171:ata_init()` | `L195:ata_present()`
- `L199:ata_get_info()` | `L205:ata_setup_lba28()` | `L243:ata_read_sector()` | `L258:ata_write_sector()` | `L272:ata_flush()`

## `c/blk.c` (133 lines)
- `L18:blk_copy_str()` | `L27:blk_init()` | `L48:blk_present()` | `L60:blk_get_info()` | `L99:blk_read_sector()`
- `L111:blk_write_sector()` | `L123:blk_flush()`

## `c/fat32.c` (1763 lines)
- `L49:rd16()` | `L53:rd32()` | `L57:wr16()` | `L62:wr32()` | `L69:zero_bytes()`
- `L75:copy_bytes()` | `L82:eq_bytes()` | `L92:sec_pick_slot()` | `L114:sec_flush_slot()` | `L123:sec_flush_all()`
- `L131:sec_read()` | `L153:sec_prep_zero()` | `L169:sec_commit()` | `L180:sec_write_zero()` | `L187:fat_valid_clus()`
- `L191:clus_to_lba()` | `L195:fat_get()` | `L205:fat_set()` | `L222:fat_alloc()` | `L245:fat_free_chain()`
- `L265:dos_datetime()` | `L281:lfn_checksum()` | `L288:valid_83_char()` | `L299:up_ascii()` | `L305:str_len_u32()`
- `L312:copy_str_cap()` | `L323:valid_lfn_name()` | `L354:lfn_name_eq()` | `L366:str_eq_exact()` | `L378:name_is_pure_83()`
- `L424:dir_short83_exists()` | `L451:make_unique_short83()` | `L522:name_from_83()` | `L540:extract_label11()` | `L549:try_mount_vbr()`
- `L646:fat32_mount()` | `L694:fat32_mounted()` | `L698:fat32_flush()` | `L716:fat32_statfs()` | `L729:struct dir_loc`
- `L740:de_first_clus()` | `L744:de_set_clus()` | `L749:de_set_mtime()` | `L1032:dir_is_empty()` | `L1060:strip_hd_prefix()`
- `L1070:next_comp()` | `L1169:resolve_path()` | `L1234:sync_dirent()` | `L1247:file_clus_at()` | `L1281:fat32_stat()`
- `L1292:fat32_open()` | `L1354:fat32_read()` | `L1386:fat32_write()` | `L1435:fat32_seek()` | `L1454:fat32_close()`
- `L1467:fat32_unlink()` | `L1488:fat32_mkdir()` | `L1557:fat32_rmdir()` | `L1580:fat32_rename()`

## `c/fdc.c` (376 lines)
- `L31:inb()` | `L37:outb()` | `L41:fdc_on_irq()` | `L47:fdc_set_hold()` | `L53:fdc_release_hold()`
- `L58:fdc_invalidate()` | `L64:fdc_inject_fault()` | `L68:fdc_reset_controller()` | `L79:delay_ms()` | `L87:wait_irq()`
- `L101:wait_msr()` | `L109:fdc_write()` | `L116:fdc_read_byte()` | `L122:fdc_sense()` | `L132:dma_prepare()`
- `L146:fdc_recalibrate()` | `L159:fdc_seek()` | `L175:fdc_init()` | `L203:fdc_read_track()` | `L245:fdc_read_sector()`
- `L264:fdc_read_sector_locked()` | `L321:fdc_write_sector()` | `L330:fdc_write_sector_locked()`

## `c/gui.c` (5642 lines)
- `L109:struct console` | `L130:struct window` | `L144:struct canvas_state` | `L164:list_show()` | `L168:list_count()`
- `L175:list_first()` | `L181:list_step()` | `L197:list_height()` | `L206:list_y()` | `L230:gui_font8_glyph()`
- `L306:perf_tsc()` | `L312:perf_reset()` | `L351:outb()` | `L406:set_palette()` | `L447:damage_lock()`
- `L453:damage_unlock()` | `L457:mark_bounds()` | `L463:mark_rect()` | `L475:mark_window()` | `L479:mark_taskbar()`
- `L483:first_console_row()` | `L487:mark_console_rect()` | `L493:mark_cells()` | `L504:mark_clock_rect()` | `L511:clip_full()`
- `L525:clip_set()` | `L546:fill_rect()` | `L579:fill_rect32()` | `L599:blend_rect32()` | `L628:draw_char()`
- `L676:text()` | `L685:text_clip()` | `L695:is_pressed()` | `L699:stroke_rect()` | `L708:draw_card()`
- `L713:draw_shadow()` | `L735:draw_minios_logo()` | `L750:raise_box_col()` | `L759:sunken_box()` | `L768:classic_bevel()`
- `L791:copy_span()` | `L811:blit_rect()` | `L843:two_digits()` | `L848:update_clock()` | `L877:make_uptime()`
- `L893:send_to_back()` | `L906:bring_front()` | `L924:focus_window()` | `L938:gui_focused_console()` | `L943:gui_runtime_keyboard_wanted()`
- `L954:canvas_slot_for_window()` | `L961:canvas_slot_for_owner()` | `L968:__attribute__()` | `L975:canvas_alloc_slot()` | `L997:canvas_current_slot()`
- `L1005:gui_canvas_keyboard()` | `L1012:gui_canvas_is_open()` | `L1019:gui_canvas_capture()` | `L1024:focus_fallback()` | `L1035:hide_window()`
- `L1042:minimize_window()` | `L1052:win_tables_grow()` | `L1082:win_add()` | `L1096:canvas_tables_grow()` | `L1119:init_windows()`
- `L1209:term_phys()` | `L1220:sel_normalize()` | `L1243:sel_clear()` | `L1254:term_copy_selection()` | `L1290:term_copy_line()`
- `L1306:term_paste()` | `L1318:gui_console_on_input()` | `L1336:line_len()` | `L1344:term_clear()` | `L1367:term_newline()`
- `L1415:term_scroll_by()` | `L1444:scrollbar_hit()` | `L1454:scrollbar_set_from_y()` | `L1474:scrollbar_draw()` | `L1490:term_attr_put()`
- `L1497:term_sgr()` | `L1532:term_ansi_final()` | `L1601:term_putc_mode()` | `L1689:term_putc()` | `L1693:term_puts()`
- `L1703:gui_theme()` | `L1723:term_u32()` | `L1738:term_init()` | `L1748:streq()` | `L1756:starts_with()`
- `L1764:launch_python()` | `L1806:gui_request_py()` | `L1816:gui_run_pending_py()` | `L1829:py_stats()` | `L1848:term_attrs_grow()`
- `L1875:console_tables_grow()` | `L1899:console_index_for_window()` | `L1913:gui_new_console()` | `L1968:gui_console_new()` | `L1981:gui_shell_boot()`
- `L1996:gui_shell_poll()` | `L2032:gui_shell_exec()` | `L2069:gui_open_syswin()` | `L2136:gui_console_size()` | `L2161:gui_kdiag()`
- `L2466:taskbar_button()` | `L2505:draw_icons()` | `L2519:gui_selftest()` | `L2537:gui_desktop_theme()` | `L2544:gui_get_desktop_theme()`
- `L2548:draw_desktop()` | `L2586:taskbar_show()` | `L2592:taskbar_label()` | `L2631:title_icon_col()` | `L2681:taskbar_dynamic_hit()`
- `L2717:draw_taskbar()` | `L2831:window_frame()` | `L2934:draw_console()` | `L2988:canvas_content_x()` | `L2991:canvas_content_y()`
- `L2994:canvas_content_w()` | `L2997:canvas_content_h()` | `L3001:draw_canvas()` | `L3054:draw_menu()` | `L3152:draw_list()`
- `L3226:cursor_set()` | `L3241:cursor_draw_art()` | `L3285:ctx_label()` | `L3293:ctx_height()` | `L3297:open_context()`
- `L3322:activate_context()` | `L3351:draw_context()` | `L3398:canvas_col32()` | `L3401:canvas_col8()` | `L3409:canvas_buf_pages_for()`
- `L3414:canvas_ensure_buf()` | `L3491:canvas_mark_screen()` | `L3512:canvas_publish_now()` | `L3521:canvas_circle()` | `L3555:canvas_pixel()`
- `L3565:canvas_push_event()` | `L3581:gui_canvas_w()` | `L3586:gui_canvas_h()` | `L3591:canvas_rect()` | `L3608:canvas_line_clip()`
- `L3657:canvas_line()` | `L3681:gui_canvas_open()` | `L3726:gui_canvas_config()` | `L3792:gui_canvas_set_title()` | `L3808:gui_clip_set()`
- `L3820:gui_clip_get()` | `L3832:gui_canvas_release_owner()` | `L3855:gui_canvas_close()` | `L3879:gui_canvas_batch()` | `L3901:gui_canvas_present()`
- `L3952:gui_canvas_cmd()` | `L4076:gui_canvas_event()` | `L4088:gui_alloc_fb()` | `L4117:rect_nonempty()` | `L4121:window_zpos()`
- `L4128:mark_icon_area()` | `L4133:is_taskbar_hit()` | `L4139:mark_hover_hit()` | `L4156:mark_pressed_button()` | `L4162:resize_cursor_shape()`
- `L4170:cursor_shape_at()` | `L4181:mark_snap_edges()` | `L4199:mark_menu_area()` | `L4203:mark_list_area()` | `L4208:mark_context_area()`
- `L4214:observe_memory()` | `L4230:observe_clock()` | `L4246:observe_caret()` | `L4277:gui_observe()` | `L4480:gui_compose_rect()`
- `L4533:gui_redraw()` | `L4583:gui_dirty_pending()` | `L4587:gui_mark_dirty()` | `L4591:gui_mark_cursor_dirty()` | `L4595:gui_mark_focus_console_dirty()`
- `L4601:gui_mark_clock_dirty()` | `L4605:gui_flush()` | `L4612:inside()` | `L4616:hit_test()` | `L4735:gui_toggle_maximize()`
- `L4782:start_drag()` | `L4800:drag_move()` | `L4821:resize_move()` | `L4894:sync_console_layout()` | `L4916:__attribute__()`
- `L4942:draw_snap_preview()` | `L4958:taskbar_window()` | `L4965:activate_hit()` | `L5065:gui_mouse_wheel()` | `L5100:gui_mouse_event()`
- `L5418:gui_key()` | `L5472:gui_cycle_window()` | `L5487:gui_special()` | `L5546:gui_sys_write()` | `L5552:gui_prompt_console()`
- `L5558:gui_sys_print()` | `L5564:gui_sys_write_console()` | `L5572:gui_sys_print_console()` | `L5580:gui_init()`

## `c/kernel.c` (8331 lines)
- `L28:memcpy()` | `L34:memmove()` | `L45:memset()` | `L70:is_hd_path()` | `L73:strip_c_drive()`
- `L81:path_basename()` | `L91:copy_cstr()` | `L131:kernel_kbd_resize()` | `L199:inb()` | `L205:outb()`
- `L209:io_wait()` | `L213:wrmsr()` | `L217:rdmsr()` | `L221:cpu_has_mtrr()` | `L229:mtrr_wc_4m()`
- `L260:serial_init()` | `L271:serial_putc()` | `L278:serial_puts()` | `L283:serial_getc()` | `L293:interrupts_on()`
- `L297:machine_halt()` | `L302:outw()` | `L306:machine_reboot()` | `L311:machine_shutdown()` | `L320:rtc_cmos_read()`
- `L325:rtc_bcd_to_bin()` | `L329:kernel_rtc_read()` | `L405:kmalloc()` | `L417:kbc_wait_input()` | `L428:kbc_wait_output()`
- `L439:kbc_cmd()` | `L444:kbc_data()` | `L449:kbc_read()` | `L455:kbc_flush()` | `L463:mouse_send()`
- `L468:mouse_init()` | `L545:kbd_layout_name()` | `L552:kernel_keymap_set()` | `L573:kernel_keymap_name()` | `L577:kbd_base_char()`
- `L623:kbd_shift_char()` | `L646:key_debug_byte()` | `L654:kernel_key_debug_toggle()` | `L660:keyboard_led_sync()` | `L669:kernel_keyboard_led_poll()`
- `L681:kernel_kbd_inject()` | `L696:kbd_push()` | `L728:shift_char()` | `L744:keyboard_scancode()` | `L971:mouse_byte()`
- `L1012:irq1_handler()` | `L1023:irq6_handler()` | `L1032:irq12_handler()` | `L1045:kernel_inject_scancode()` | `L1051:kernel_inject_mouse()`
- `L1072:struct idt_entry` | `L1080:struct idt_ptr` | `L1105:idt_set_flags()` | `L1113:idt_set()` | `L1117:idt_set_task_gate()`
- `L1129:gui_poll_runtime()` | `L1172:irq0_handler()` | `L1181:pic_remap()` | `L1195:pit_init()` | `L1202:interrupts_setup()`
- `L1226:struct gdt_entry` | `L1235:struct gdt_ptr_t` | `L1240:struct tss_entry` | `L1270:struct vbe_boot_info` | `L1280:struct vbe2_boot_info`
- `L1292:gdt_set()` | `L1301:gdt_install()` | `L1390:init_shared_pae_pds()` | `L1408:enable_pae()` | `L1415:paging_install()`
- `L1459:struct pack_header` | `L1465:struct pack_entry` | `L1479:upper_char()` | `L1485:pack_init()` | `L1504:pack_name_eq()`
- `L1518:pack_find()` | `L1528:list_programs()` | `L1553:struct fs_header` | `L1559:struct fs_entry` | `L1576:struct mram_boot_info`
- `L1590:mram_no_floppy()` | `L1594:minifs_read_sector()` | `L1611:fs_name_eq()` | `L1625:fs_load_dir()` | `L1646:list_disk_files()`
- `L1682:struct module_header` | `L1701:struct mex1_header` | `L1720:struct minios_spawn_req` | `L1730:struct minios_api` | `L1741:fs_load_file_to_locked()`
- `L1770:fs_load_file_to_raw()` | `L1790:fs_load_file_to()` | `L1799:module_puts()` | `L1803:module_write()` | `L1807:module_putc()`
- `L1814:module_ticks_ms()` | `L1820:run_module()` | `L1904:struct task` | `L1964:module_getchar()` | `L2034:struct shared_ro_slot`
- `L2044:wake_fdc_tasks()` | `L2054:kernel_fdc_wake()` | `L2064:kernel_fdc_trace()` | `L2068:kernel_fdc_owner()` | `L2072:kernel_fdc_contends()`
- `L2076:wake_fdc_lock_waiter()` | `L2086:kernel_fdc_lock()` | `L2130:kernel_fdc_unlock()` | `L2148:kernel_fdc_release_owner()` | `L2161:wake_ata_lock_waiter()`
- `L2171:kernel_ata_lock()` | `L2199:kernel_ata_unlock()` | `L2212:kernel_ata_release_owner()` | `L2222:kernel_fdc_wait()` | `L2246:wake_kbd_tasks()`
- `L2258:fpu_task_default()` | `L2268:kernel_current_pid()` | `L2274:kernel_task_console()` | `L2280:current_console_id()` | `L2288:scheduler_active_now()`
- `L2292:kernel_runtime_busy()` | `L2298:kernel_console_has_live()` | `L2302:console_has_live_task()` | `L2312:struct fd_entry` | `L2330:struct kpipe`
- `L2339:struct ramfile` | `L2369:set_cr3()` | `L2373:frame_invlpg()` | `L2377:direct_ptr()` | `L2384:kmap_page()`
- `L2408:kunmap_page()` | `L2420:frame_init()` | `L2529:kernel_mem_fail_after()` | `L2531:frame_alloc_from64()` | `L2568:frame_alloc_pages()`
- `L2577:frame_alloc_any_pages()` | `L2586:frame_alloc_low_pages()` | `L2591:frame_free_pages64()` | `L2611:frame_free_pages()` | `L2615:frame_zero64()`
- `L2632:frame_zero()` | `L2636:kernel_free_frames()` | `L2640:kernel_total_frames()` | `L2646:kernel_mmio_map()` | `L2665:kernel_dma_alloc_low()`
- `L2679:kernel_ticks()` | `L2685:kernel_mem_selftest()` | `L2808:kernel_alloc_pages_zero()` | `L2816:kernel_free_pages_ptr()` | `L2828:kernel_alloc_low_pages_zero()`
- `L2836:task_system_init()` | `L2878:task_free_heap()` | `L2890:__attribute__()` | `L2934:task_tables_grow()` | `L2955:task_tables_init()`
- `L2961:task_alloc_slot()` | `L2974:user_pte_ptr()` | `L2986:user_pte_get()` | `L2991:user_write_u8()` | `L3003:user_write_u32()`
- `L3015:user_ensure_table()` | `L3030:user_map_page()` | `L3043:user_unmap_page()` | `L3056:user_maybe_free_table()` | `L3076:free_user_range()`
- `L3085:user_free_tables()` | `L3100:task_fill_pd()` | `L3118:vbe_init()` | `L3201:task_init_kernel_context()` | `L3212:task_set_name()`
- `L3221:task_guard_pte()` | `L3235:task_alloc_runtime()` | `L3249:task_create()` | `L3566:task_create_big()` | `L3579:start_tasks()`
- `L3584:sched_init_task0()` | `L3604:next_ready()` | `L3628:sched_switch()` | `L3646:module_wait_key()` | `L3660:sched_block_current()`
- `L3676:kernel_task0_fdc_blocks()` | `L3680:sched_yield()` | `L3695:__attribute__()` | `L3708:task_free_frames()` | `L3767:task_reap_done()`
- `L3780:find_pid()` | `L3788:wake_parent()` | `L3814:irq_save_flags()` | `L3820:irq_restore_flags()` | `L3824:task0_wanted()`
- `L3834:sched_timer_tick()` | `L3894:task_yield()` | `L3900:task_exit()` | `L3929:bsod_putc()` | `L3967:bsod_puts()`
- `L3972:bsod_hex()` | `L3981:crash_disk_dump()` | `L4016:bsod_show()` | `L4082:bsod_entry()` | `L4086:exception_handler()`
- `L4100:ps_str()` | `L4106:ps_u32w()` | `L4125:ps_strw()` | `L4136:task_ps()` | `L4190:kernel_task_cpu()`
- `L4195:task_signal_pid()` | `L4239:console_fg_slot()` | `L4261:kernel_console_has_fg_child()` | `L4271:kernel_console_has_shell()` | `L4281:console_kill_fg_child()`
- `L4293:task_signal_console()` | `L4312:task_kill_pid()` | `L4350:kernel_kill_console_task()` | `L4357:task_stop_pid()` | `L4380:task_bg_pid()`
- `L4486:image_is_ump1()` | `L4490:ump1_header_ok()` | `L4496:image_is_mex1()` | `L4501:mex1_header_ok()` | `L4589:name_is_py()`
- `L4597:task_spawn_user()` | `L4681:task_spawn_args()` | `L4708:task_wait_block()` | `L4747:adopt_children()` | `L4755:task_sleep_block()`
- `L4766:run_pack_program()` | `L4791:run_task_demo()` | `L4867:struct warm_module` | `L4881:warm_name_eq()` | `L4895:warm_find()`
- `L4903:warm_store()` | `L4929:warm_copy()` | `L4936:warm_cache_eligible()` | `L4945:stage_module_for_spawn()` | `L4986:kernel_spawn_shell()`
- `L5023:kernel_spawn_desktop()` | `L5129:run_two_python()` | `L5171:run_three_python()` | `L5216:run_four_python()` | `L5258:run_n_python()`
- `L5307:run_user_module()` | `L5311:run_user_module_args()` | `L5315:exec_file_args()` | `L5354:exec_disk()` | `L5358:name16_eq()`
- `L5372:wake_pipe_tasks()` | `L5384:pipe_free()` | `L5397:pipe_close_write()` | `L5407:pipe_close_read()` | `L5417:pipe_reset()`
- `L5427:kernel_pipe_alloc()` | `L5434:pipe_write()` | `L5456:pipe_read()` | `L5478:pipe_wait_ready()` | `L5486:pipe_release_task()`
- `L5501:pipe_block_op()` | `L5530:kernel_pipe_abort()` | `L5538:kernel_pipe_bind_console()` | `L5559:ramfiles_grow()` | `L5576:ramfile_ensure_pages()`
- `L5597:ramfile_find()` | `L5605:ramfile_free_from()` | `L5622:ramfile_rw()` | `L5705:vfs_file_exists()` | `L5736:ramfile_create()`
- `L5764:ramfile_delete()` | `L5782:make_demo_script()` | `L5807:prepare_long_script()` | `L5829:run_demo_n()` | `L5842:make_cpu_script()`
- `L5861:prepare_cpu_scripts()` | `L5865:make_pipe_script()` | `L5883:prepare_pipe_scripts()` | `L5906:prepare_gc_script()` | `L5915:prepare_regress_scripts()`
- `L5974:prepare_lockhold_script()` | `L5982:prepare_locktest_script()` | `L5990:prepare_fdctest_script()` | `L5998:prepare_disk_script()` | `L6008:prepare_proc_scripts()`
- `L6036:prepare_full_scripts()` | `L6060:run_four_demo()` | `L6064:serial_upload_file()` | `L6108:serial_u32_buf()` | `L6120:serial_hex_buf()`
- `L6130:serial_upload_binary()` | `L6198:serial_download_file()` | `L6220:serial_info()` | `L6224:serial_u32()` | `L6232:serial_selftest_result()`
- `L6236:serial_metrics()` | `L6256:struct savefs_entry` | `L6263:struct savefs_header` | `L6273:crc32_bytes()` | `L6282:crc32_finish()`
- `L6287:savefs_sync()` | `L6345:savefs_restore()` | `L6417:save3_read_header()` | `L6426:save3_check()` | `L6447:save3_load()`
- `L6478:savefs_sync()` | `L6556:savefs_restore()` | `L6617:sync_savefs()` | `L6628:kernel_pipe_reset()` | `L6632:kernel_pipe_ls()`
- `L6667:list_ram_files()` | `L6690:fd_open()` | `L6762:fd_read()` | `L6833:fd_alloc_slot()` | `L6843:fd_open_ex()`
- `L6930:fd_write()` | `L6972:struct user_sysinfo` | `L6982:struct user_canvas_event` | `L6991:struct user_stat` | `L6996:struct user_dirent`
- `L7002:struct user_taskinfo` | `L7010:struct user_diskinfo` | `L7021:sys_stat()` | `L7068:sys_readdir()` | `L7115:kernel_unlink_gui()`
- `L7119:kernel_readdir_gui()` | `L7134:pc_beep()` | `L7150:brk_invlpg()` | `L7154:task_brk()` | `L7201:fd_unlink()`
- `L7224:fd_rename()` | `L7263:fd_seek()` | `L7297:fd_close()` | `L7316:user_page_present()` | `L7330:user_page_writable()`
- `L7344:user_ptr_ok()` | `L7356:user_ptr_writable()` | `L7368:user_str_ok()` | `L7381:syscall_handler()` | `L8125:disk_test()`
- `L8137:enter_ring3_demo()` | `L8150:cpu_vendor()` | `L8171:kernel_protections_on()` | `L8182:df_tss_init()` | `L8201:kmain()`

## `c/nvme.c` (456 lines)
- `L71:struct nvme_queue` | `L93:nvme_memzero()` | `L99:nvme_memcpy()` | `L106:nvme_rd32()` | `L110:nvme_wr32()`
- `L114:nvme_ring_sq_db()` | `L120:nvme_ring_cq_db()` | `L126:nvme_wait_rdy()` | `L207:nvme_parse_model()` | `L219:nvme_rw_block()`
- `L225:nvme_probe_controller()` | `L391:nvme_init()` | `L408:nvme_present()` | `L412:nvme_get_info()` | `L417:nvme_read_sector()`
- `L435:nvme_write_sector()` | `L451:nvme_flush()`

## `c/paint_c.c` (105 lines)
- `L11:ctl()` | `L29:line()` | `L33:present()` | `L37:text_len()` | `L44:banner()`
- `L49:_start()`

## `c/pci.c` (134 lines)
- `L14:pci_outl()` | `L18:pci_inl()` | `L24:pci_addr()` | `L32:pci_read32()` | `L37:pci_read16()`
- `L42:pci_read8()` | `L47:pci_write32()` | `L52:pci_write16()` | `L104:pci_find_class()` | `L108:pci_read_bar()`
- `L128:pci_enable_bus_master_mmio()`

## `c/umpz.c` (450 lines)
- `L33:struct umpz_bits`

## `c/xhci.c` (1329 lines)
- `L92:struct xhci_ring` | `L100:struct xhci_hid_ep` | `L140:struct xhci_msc_dev` | `L204:xhci_memzero()` | `L210:xhci_memcpy()`
- `L217:xhci_rd8()` | `L221:xhci_rd32()` | `L225:xhci_wr32()` | `L229:xhci_wr64()` | `L234:xhci_delay_ticks()`
- `L240:xhci_ring_init()` | `L250:xhci_ring_push()` | `L277:xhci_ring_db()` | `L283:xhci_pop_event()` | `L308:xhci_wait_cmd()`
- `L332:xhci_cmd()` | `L339:xhci_wait_xfer()` | `L404:xhci_be32()` | `L409:xhci_msc_bot()` | `L473:xhci_msc_probe_scsi()`
- `L544:xhci_msc_present()` | `L548:xhci_msc_get_info()` | `L557:xhci_msc_read_sector()` | `L575:xhci_msc_write_sector()` | `L591:xhci_msc_flush()`
- `L601:xhci_arm_hid()` | `L608:xhci_emit_sc1()` | `L619:xhci_handle_kbd_report()` | `L680:xhci_handle_mouse_report()` | `L695:xhci_dispatch_hid_event()`
- `L718:xhci_calc_interval()` | `L737:xhci_bios_handoff()` | `L764:struct parsed_hid` | `L772:xhci_enumerate_port()` | `L1139:xhci_probe_controller()`
- `L1292:xhci_init()` | `L1307:xhci_active()` | `L1314:xhci_poll()`

## `sdk/include/assert.h` (21 lines)
- (no top-level definitions parsed)

## `sdk/include/complex.h` (111 lines)
- (no top-level definitions parsed)

## `sdk/include/ctype.h` (22 lines)
- (no top-level definitions parsed)

## `sdk/include/errno.h` (45 lines)
- (no top-level definitions parsed)

## `sdk/include/fcntl.h` (20 lines)
- (no top-level definitions parsed)

## `sdk/include/fenv.h` (66 lines)
- (no top-level definitions parsed)

## `sdk/include/float.h` (77 lines)
- (no top-level definitions parsed)

## `sdk/include/inttypes.h` (252 lines)
- (no top-level definitions parsed)

## `sdk/include/iso646.h` (24 lines)
- (no top-level definitions parsed)

## `sdk/include/limits.h` (54 lines)
- (no top-level definitions parsed)

## `sdk/include/locale.h` (55 lines)
- `L25:struct lconv`

## `sdk/include/math.h` (216 lines)
- `L210:lrintl()` | `L212:lroundl()`

## `sdk/include/minios.h` (258 lines)
- `L73:struct minios_stat` | `L81:struct minios_diskinfo` | `L101:struct minios_dirent` | `L110:struct minios_sysinfo` | `L118:struct minios_rtc`
- `L132:struct minios_taskinfo` | `L143:struct minios_canvas_event` | `L157:struct minios_spawn_req` | `L169:minios_rgb()` | `L175:minios_gray()`
- `L180:minios_rgb32()`

## `sdk/include/setjmp.h` (21 lines)
- (no top-level definitions parsed)

## `sdk/include/signal.h` (27 lines)
- (no top-level definitions parsed)

## `sdk/include/stdalign.h` (18 lines)
- (no top-level definitions parsed)

## `sdk/include/stdarg.h` (32 lines)
- (no top-level definitions parsed)

## `sdk/include/stdatomic.h` (141 lines)
- `L13:enum memory_order`

## `sdk/include/stdbit.h` (382 lines)
- `L144:stdc_leading_zeros_uc()` | `L145:stdc_leading_zeros_us()` | `L146:stdc_leading_zeros_ui()` | `L147:stdc_leading_zeros_ul()` | `L148:stdc_leading_zeros_ull()`
- `L154:stdc_leading_ones_uc()` | `L155:stdc_leading_ones_us()` | `L156:stdc_leading_ones_ui()` | `L157:stdc_leading_ones_ul()` | `L158:stdc_leading_ones_ull()`
- `L164:stdc_trailing_zeros_uc()` | `L165:stdc_trailing_zeros_us()` | `L166:stdc_trailing_zeros_ui()` | `L167:stdc_trailing_zeros_ul()` | `L168:stdc_trailing_zeros_ull()`
- `L174:stdc_trailing_ones_uc()` | `L175:stdc_trailing_ones_us()` | `L176:stdc_trailing_ones_ui()` | `L177:stdc_trailing_ones_ul()` | `L178:stdc_trailing_ones_ull()`
- `L184:stdc_first_leading_zero_uc()` | `L185:stdc_first_leading_zero_us()` | `L186:stdc_first_leading_zero_ui()` | `L187:stdc_first_leading_zero_ul()` | `L188:stdc_first_leading_zero_ull()`
- `L194:stdc_first_leading_one_uc()` | `L195:stdc_first_leading_one_us()` | `L196:stdc_first_leading_one_ui()` | `L197:stdc_first_leading_one_ul()` | `L198:stdc_first_leading_one_ull()`
- `L204:stdc_first_trailing_zero_uc()` | `L205:stdc_first_trailing_zero_us()` | `L206:stdc_first_trailing_zero_ui()` | `L207:stdc_first_trailing_zero_ul()` | `L208:stdc_first_trailing_zero_ull()`
- `L214:stdc_first_trailing_one_uc()` | `L215:stdc_first_trailing_one_us()` | `L216:stdc_first_trailing_one_ui()` | `L217:stdc_first_trailing_one_ul()` | `L218:stdc_first_trailing_one_ull()`
- `L224:stdc_count_zeros_uc()` | `L225:stdc_count_zeros_us()` | `L226:stdc_count_zeros_ui()` | `L227:stdc_count_zeros_ul()` | `L228:stdc_count_zeros_ull()`
- `L234:stdc_count_ones_uc()` | `L235:stdc_count_ones_us()` | `L236:stdc_count_ones_ui()` | `L237:stdc_count_ones_ul()` | `L238:stdc_count_ones_ull()`
- `L244:stdc_has_single_bit_uc()` | `L245:stdc_has_single_bit_us()` | `L246:stdc_has_single_bit_ui()` | `L247:stdc_has_single_bit_ul()` | `L248:stdc_has_single_bit_ull()`
- `L254:stdc_bit_width_uc()` | `L255:stdc_bit_width_us()` | `L256:stdc_bit_width_ui()` | `L257:stdc_bit_width_ul()` | `L258:stdc_bit_width_ull()`
- `L264:stdc_bit_floor_uc()` | `L265:stdc_bit_floor_us()` | `L266:stdc_bit_floor_ui()` | `L267:stdc_bit_floor_ul()` | `L274:stdc_bit_ceil_uc()`
- `L275:stdc_bit_ceil_us()` | `L276:stdc_bit_ceil_ui()` | `L277:stdc_bit_ceil_ul()`

## `sdk/include/stdbool.h` (17 lines)
- (no top-level definitions parsed)

## `sdk/include/stdckdint.h` (23 lines)
- (no top-level definitions parsed)

## `sdk/include/stddef.h` (41 lines)
- (no top-level definitions parsed)

## `sdk/include/stdint.h` (157 lines)
- (no top-level definitions parsed)

## `sdk/include/stdio.h` (99 lines)
- (no top-level definitions parsed)

## `sdk/include/stdlib.h` (118 lines)
- (no top-level definitions parsed)

## `sdk/include/stdnoreturn.h` (11 lines)
- (no top-level definitions parsed)

## `sdk/include/string.h` (75 lines)
- (no top-level definitions parsed)

## `sdk/include/tgmath.h` (125 lines)
- (no top-level definitions parsed)

## `sdk/include/time.h` (64 lines)
- `L28:struct timespec` | `L33:struct tm`

## `sdk/include/uchar.h` (40 lines)
- (no top-level definitions parsed)

## `sdk/include/ui_card.h` (370 lines)
- `L52:ui_theme_sync()` | `L59:ui_is_dark()` | `L60:ui_is_classic()` | `L63:ui_bg()` | `L68:ui_surf()`
- `L73:ui_surf_well()` | `L77:ui_bdr()` | `L82:ui_div()` | `L87:ui_hov()` | `L92:ui_pri()`
- `L97:ui_sec()` | `L102:ui_accent()` | `L107:ui_sel_bg()` | `L112:ui_sel_fg()` | `L117:ui_hit()`
- `L147:ui_bevel()` | `L165:ui_begin_frame()` | `L170:ui_divider()` | `L190:ui_panel()` | `L209:ui_panel_header()`
- `L214:ui_well()` | `L324:ui_statusbar()`

## `sdk/include/ui_kit.h` (1403 lines)
- `L19:ui_bevel_thin()` | `L32:ui_arrow()` | `L57:ui_checkmark()` | `L68:ui_groupbox()` | `L93:ui_toolbar()`
- `L106:ui_label()` | `L110:ui_label_sec()` | `L149:struct UiCtx` | `L175:ui_ctx_init()` | `L183:ui_ctx_event()`
- `L230:ui_ctx_begin_frame()` | `L238:ui_ctx_end_frame()` | `L250:ui_ctx_can_interact()` | `L960:ui_fmt_i32()`

## `sdk/include/unistd.h` (22 lines)
- (no top-level definitions parsed)

## `sdk/include/wchar.h` (64 lines)
- (no top-level definitions parsed)

## `sdk/include/wctype.h` (48 lines)
- (no top-level definitions parsed)

## `sdk/apps/bench/main.c` (66 lines)
- `L16:main()`

## `sdk/apps/calc/main.c` (409 lines)
- `L50:sync_status()` | `L55:fmt_dec()` | `L74:fmt_hex()` | `L88:fmt_bin16()` | `L98:calc_clear()`
- `L106:calc_apply()` | `L130:calc_digit()` | `L150:calc_backspace()` | `L159:calc_op()` | `L171:calc_equals()`
- `L180:calc_action()` | `L227:draw_and_hit()` | `L332:main()`

## `sdk/apps/clock/main.c` (806 lines)
- `L77:is_leap_year()` | `L81:days_in_month()` | `L90:calc_wday()` | `L97:day_of_year()` | `L104:clock_dir()`
- `L123:draw_big_clock_str()` | `L147:cal_clamp_day()` | `L153:cal_shift_month()` | `L168:cal_jump_today()` | `L175:sw_elapsed_ms()`
- `L181:timer_tick()` | `L197:draw_clock_tab()` | `L337:draw_calendar_tab()` | `L437:draw_timer_tab()` | `L601:draw_and_hit()`
- `L640:run_selftest()` | `L675:main()`

## `sdk/apps/edit/main.c` (396 lines)
- `L32:ci_ext()` | `L43:load_file()` | `L91:save_file()` | `L106:render()` | `L175:insert_char()`
- `L185:handle_enter()` | `L198:handle_backspace()` | `L220:handle_delete()` | `L238:run_current_file()` | `L275:main()`

## `sdk/apps/files/main.c` (2673 lines)
- `L43:struct file_item` | `L133:ends_ci()` | `L146:ci_eq_str()` | `L157:normalize_name_ex()` | `L191:normalize_name()`
- `L195:is_text_file()` | `L202:is_rw_kind()` | `L206:make_full_path()` | `L223:file_matches_cat()` | `L233:file_type_label()`
- `L245:fmt_u32()` | `L257:fmt_size()` | `L275:ppm_getc()` | `L280:ppm_skip_ws()` | `L295:ppm_read_int()`
- `L310:load_ppm_thumb()` | `L378:load_hex_preview()` | `L424:load_preview()` | `L491:ci_lower_ch()` | `L496:ci_contains()`
- `L511:cmp_name_ci()` | `L524:cmp_file_idx()` | `L546:rebuild_filter()` | `L586:update_win_title()` | `L601:reload_files()`
- `L655:spawn_bg()` | `L671:go_drive()` | `L682:go_up()` | `L698:open_selected()` | `L737:create_new_file()`
- `L756:create_new_dir()` | `L777:rename_selected()` | `L803:delete_selected_confirmed()` | `L822:trigger_rename()` | `L835:trigger_delete()`
- `L847:copy_str_bounded()` | `L854:copy_file_stream()` | `L874:make_copy_dest_name()` | `L925:trigger_copy()` | `L944:paste_clipboard()`
- `L1033:copy_selected_to_desktop()` | `L1081:struct desk_item` | `L1087:struct desk_slot` | `L1136:desk_item_key()` | `L1152:desk_find_slot()`
- `L1160:desk_set_slot()` | `L1176:desk_load_layout()` | `L1237:desk_save_layout()` | `L1265:desk_prune_slots()` | `L1285:desk_assign_slots()`
- `L1348:desk_sync_slots_from_grid()` | `L1358:desk_scan_dir()` | `L1397:desk_tile_rect()` | `L1402:desk_hit_tile()` | `L1413:desk_cell_from_xy()`
- `L1424:desk_draw_wallpaper()` | `L1444:desk_draw_glyph()` | `L1500:desk_launch_tile()` | `L1530:run_desktop()` | `L2000:main()`

## `sdk/apps/games/main.c` (291 lines)
- `L18:rnd()` | `L34:load_hs()` | `L45:save_hs()` | `L54:snake_has()` | `L61:run_snake()`
- `L187:life_randomize()` | `L193:life_step()` | `L213:run_life()` | `L272:main()`

## `sdk/apps/notepad/main.c` (1667 lines)
- `L129:syn_kw()` | `L230:ends_ci()` | `L243:detect_lang()` | `L249:is_d_path()` | `L253:normalize_name()`
- `L296:file_kind_tag()` | `L303:is_runnable()` | `L307:reset_buffer()` | `L322:load_file()` | `L393:save_file()`
- `L418:save_and_sync()` | `L434:run_current_file()` | `L495:max_line_length()` | `L504:clamp_cursor()` | `L513:ensure_cursor_visible()`
- `L530:ed_insert_char()` | `L540:ed_enter()` | `L577:ed_backspace()` | `L599:ed_delete()` | `L617:ed_delete_line()`
- `L632:ed_dup_line()` | `L643:is_word_ch()` | `L648:ed_has_sel()` | `L652:ed_sel_bounds()` | `L660:ed_clear_sel()`
- `L664:ed_select_all()` | `L672:ed_delete_sel()` | `L704:ed_copy_sel_or_line()` | `L731:ed_copy_line()` | `L735:ed_cut_line()`
- `L748:ed_paste()` | `L767:request_action()` | `L799:ci_lower_ch()` | `L805:fmt_int()` | `L823:ci_find_in_line()`
- `L843:ed_find_next()` | `L882:ed_replace_all()` | `L934:ed_goto_line()` | `L947:handle_editor_key()` | `L1099:main()`

## `sdk/apps/paint/main.c` (927 lines)
- `L70:path_basename()` | `L80:normalize_path()` | `L115:update_title()` | `L123:isqrt_i()` | `L134:hsv_to_rgb24()`
- `L149:build_spectrum()` | `L172:put_px()` | `L177:stamp_brush()` | `L192:draw_line_buf()` | `L205:draw_rect_buf()`
- `L218:draw_circle_buf()` | `L230:flood_fill()` | `L258:clear_canvas_buf()` | `L264:save_undo()` | `L269:do_undo()`
- `L281:start_save_ppm()` | `L308:step_save_ppm()` | `L345:ppm_getc()` | `L353:ppm_read_tok()` | `L378:load_ppm()`
- `L440:tool_btn_y()` | `L447:tool_btn_h()` | `L454:draw_tool_icon()` | `L519:draw_prompt_overlay()` | `L547:redraw_all()`
- `L614:pick_spectrum()` | `L625:start_prompt()` | `L639:main()`

## `sdk/apps/settings/main.c` (494 lines)
- `L42:draw_m_logo()` | `L50:fmt_u32()` | `L62:fmt_kb()` | `L73:fmt_mem_kb()` | `L84:fmt_uptime()`
- `L97:draw_sidebar()` | `L120:draw_appearance()` | `L184:draw_system()` | `L235:draw_keyboard()` | `L257:draw_storage()`
- `L333:render()` | `L352:handle_click()` | `L440:main()`

## `sdk/apps/shell/main.c` (2444 lines)
- `L30:struct bg_job` | `L36:struct stage` | `L48:enum sink_kind` | `L55:struct out_sink` | `L65:enum src_kind`
- `L72:struct in_src` | `L104:ci_eq()` | `L114:ci_prefix()` | `L124:ci_has_ext()` | `L132:upper_name()`
- `L141:copy_lfn_comp()` | `L150:shell_path_base()` | `L161:shell_format_prompt()` | `L174:shell_resolve_path()` | `L285:shell_fopen()`
- `L291:shell_is_dir_path()` | `L307:shell_join_dir_base()` | `L323:trim_inplace()` | `L337:sink_write()` | `L365:sink_puts()`
- `L370:sink_printf()` | `L383:sink_flush()` | `L390:src_read()` | `L412:src_readline()` | `L434:jobs_add()`
- `L448:jobs_reap()` | `L466:jobs_remove_pid()` | `L491:hist_push()` | `L506:hist_get_back()` | `L513:get_console_cols()`
- `L551:tab_complete()` | `L682:read_interactive_line()` | `L858:is_builtin_cmd()` | `L875:ci_strstr()` | `L898:builtin_cat_src()`
- `L921:builtin_head_src()` | `L932:builtin_wc_src()` | `L1612:struct resolved_exec` | `L1620:resolve_external()` | `L1809:expand_vars()`
- `L1838:parse_stage()` | `L1921:run_single_external()` | `L2008:run_pipeline()` | `L2342:run_line_sink()` | `L2374:run_line()`
- `L2378:run_script()` | `L2404:main()`

## `sdk/apps/top/main.c` (511 lines)
- `L22:state_str()` | `L30:state_color()` | `L37:print_snapshot()` | `L74:run_watch()` | `L91:struct top_gui_state`
- `L121:compute_hover_id()` | `L152:fmt_uptime()` | `L338:run_gui()` | `L504:main()`

## `sdk/apps/uikit/main.c` (356 lines)
- `L53:main()`

## `sdk/apps/xxd/main.c` (105 lines)
- `L17:dump_row()` | `L33:main()`

## `c/mpy_port/syscall.h` (284 lines)
- `L51:struct minios_taskinfo` | `L64:struct minios_stat` | `L69:struct minios_dirent` | `L75:struct minios_sysinfo` | `L80:struct minios_canvas_cmd`
- `L88:struct minios_canvas_event` | `L97:minios_syscall0()` | `L103:minios_syscall1()` | `L109:minios_syscall2()` | `L115:minios_syscall3()`
- `L126:sys_write_bytes()` | `L130:sys_getchar()` | `L134:sys_ticks_ms()` | `L138:sys_read_file()` | `L143:sys_spawn()`
- `L147:sys_fdc_test()` | `L151:sys_fdc_lock_test()` | `L155:sys_wait()` | `L160:sys_sleep_ms()` | `L164:sys_yield()`
- `L169:sys_exit_status()` | `L176:sys_open_ex()` | `L180:sys_read()` | `L184:sys_write()` | `L188:sys_seek()`
- `L192:sys_close()` | `L196:sys_unlink()` | `L200:sys_brk()` | `L204:sys_stat_file()` | `L208:sys_readdir_idx()`
- `L212:sys_sync_fs()` | `L216:sys_sysinfo()` | `L220:sys_canvas_ctl()` | `L224:sys_canvas_draw()` | `L228:sys_canvas_event()`
- `L232:sys_beep()` | `L236:sys_serial_write()` | `L240:sys_serial_read()` | `L244:sys_poll_ctrl_c()` | `L248:sys_run_py()`
- `L252:sys_getchar_nb()` | `L256:sys_task_info()` | `L260:sys_pipe()` | `L265:sys_rename()` | `L270:sys_mkdir()`
- `L274:sys_rmdir()` | `L278:sys_readdir_path()`

## `c/mpy_port/vfs_minios.c` (440 lines)
- `L17:normalize_name()` | `L70:struct _minios_file_obj_t` | `L79:file_check_open()` | `L85:minios_file_read()` | `L109:minios_file_write()`
- `L123:minios_file_ioctl()` | `L148:minios_file_close_method()` | `L158:minios_file_exit()` | `L209:mp_builtin_open()` | `L246:mp_import_stat()`
- `L264:struct _minios_reader_t` | `L268:minios_reader_readbyte()` | `L278:minios_reader_close()` | `L287:mp_lexer_new_from_file()` | `L307:os_listdir()`
- `L336:os_stat_fn()` | `L361:os_unlink_fn()` | `L371:os_mkdir_fn()` | `L381:os_rmdir_fn()` | `L391:os_rename_fn()`
- `L402:os_sync_fn()` | `L409:os_uname_fn()`

## `c/minicc/rt/include/assert.h` (21 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/complex.h` (111 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/ctype.h` (22 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/errno.h` (45 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/fcntl.h` (20 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/fenv.h` (66 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/float.h` (77 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/inttypes.h` (252 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/iso646.h` (24 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/limits.h` (54 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/locale.h` (55 lines)
- `L25:struct lconv`

## `c/minicc/rt/include/math.h` (216 lines)
- `L210:lrintl()` | `L212:lroundl()`

## `c/minicc/rt/include/minios.h` (258 lines)
- `L73:struct minios_stat` | `L81:struct minios_diskinfo` | `L101:struct minios_dirent` | `L110:struct minios_sysinfo` | `L118:struct minios_rtc`
- `L132:struct minios_taskinfo` | `L143:struct minios_canvas_event` | `L157:struct minios_spawn_req` | `L169:minios_rgb()` | `L175:minios_gray()`
- `L180:minios_rgb32()`

## `c/minicc/rt/include/setjmp.h` (21 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/signal.h` (27 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/stdalign.h` (18 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/stdarg.h` (32 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/stdatomic.h` (141 lines)
- `L13:enum memory_order`

## `c/minicc/rt/include/stdbit.h` (382 lines)
- `L144:stdc_leading_zeros_uc()` | `L145:stdc_leading_zeros_us()` | `L146:stdc_leading_zeros_ui()` | `L147:stdc_leading_zeros_ul()` | `L148:stdc_leading_zeros_ull()`
- `L154:stdc_leading_ones_uc()` | `L155:stdc_leading_ones_us()` | `L156:stdc_leading_ones_ui()` | `L157:stdc_leading_ones_ul()` | `L158:stdc_leading_ones_ull()`
- `L164:stdc_trailing_zeros_uc()` | `L165:stdc_trailing_zeros_us()` | `L166:stdc_trailing_zeros_ui()` | `L167:stdc_trailing_zeros_ul()` | `L168:stdc_trailing_zeros_ull()`
- `L174:stdc_trailing_ones_uc()` | `L175:stdc_trailing_ones_us()` | `L176:stdc_trailing_ones_ui()` | `L177:stdc_trailing_ones_ul()` | `L178:stdc_trailing_ones_ull()`
- `L184:stdc_first_leading_zero_uc()` | `L185:stdc_first_leading_zero_us()` | `L186:stdc_first_leading_zero_ui()` | `L187:stdc_first_leading_zero_ul()` | `L188:stdc_first_leading_zero_ull()`
- `L194:stdc_first_leading_one_uc()` | `L195:stdc_first_leading_one_us()` | `L196:stdc_first_leading_one_ui()` | `L197:stdc_first_leading_one_ul()` | `L198:stdc_first_leading_one_ull()`
- `L204:stdc_first_trailing_zero_uc()` | `L205:stdc_first_trailing_zero_us()` | `L206:stdc_first_trailing_zero_ui()` | `L207:stdc_first_trailing_zero_ul()` | `L208:stdc_first_trailing_zero_ull()`
- `L214:stdc_first_trailing_one_uc()` | `L215:stdc_first_trailing_one_us()` | `L216:stdc_first_trailing_one_ui()` | `L217:stdc_first_trailing_one_ul()` | `L218:stdc_first_trailing_one_ull()`
- `L224:stdc_count_zeros_uc()` | `L225:stdc_count_zeros_us()` | `L226:stdc_count_zeros_ui()` | `L227:stdc_count_zeros_ul()` | `L228:stdc_count_zeros_ull()`
- `L234:stdc_count_ones_uc()` | `L235:stdc_count_ones_us()` | `L236:stdc_count_ones_ui()` | `L237:stdc_count_ones_ul()` | `L238:stdc_count_ones_ull()`
- `L244:stdc_has_single_bit_uc()` | `L245:stdc_has_single_bit_us()` | `L246:stdc_has_single_bit_ui()` | `L247:stdc_has_single_bit_ul()` | `L248:stdc_has_single_bit_ull()`
- `L254:stdc_bit_width_uc()` | `L255:stdc_bit_width_us()` | `L256:stdc_bit_width_ui()` | `L257:stdc_bit_width_ul()` | `L258:stdc_bit_width_ull()`
- `L264:stdc_bit_floor_uc()` | `L265:stdc_bit_floor_us()` | `L266:stdc_bit_floor_ui()` | `L267:stdc_bit_floor_ul()` | `L274:stdc_bit_ceil_uc()`
- `L275:stdc_bit_ceil_us()` | `L276:stdc_bit_ceil_ui()` | `L277:stdc_bit_ceil_ul()`

## `c/minicc/rt/include/stdbool.h` (17 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/stdckdint.h` (23 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/stddef.h` (41 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/stdint.h` (157 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/stdio.h` (99 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/stdlib.h` (118 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/stdnoreturn.h` (11 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/string.h` (75 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/tgmath.h` (125 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/time.h` (64 lines)
- `L28:struct timespec` | `L33:struct tm`

## `c/minicc/rt/include/uchar.h` (40 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/ui_card.h` (370 lines)
- `L52:ui_theme_sync()` | `L59:ui_is_dark()` | `L60:ui_is_classic()` | `L63:ui_bg()` | `L68:ui_surf()`
- `L73:ui_surf_well()` | `L77:ui_bdr()` | `L82:ui_div()` | `L87:ui_hov()` | `L92:ui_pri()`
- `L97:ui_sec()` | `L102:ui_accent()` | `L107:ui_sel_bg()` | `L112:ui_sel_fg()` | `L117:ui_hit()`
- `L147:ui_bevel()` | `L165:ui_begin_frame()` | `L170:ui_divider()` | `L190:ui_panel()` | `L209:ui_panel_header()`
- `L214:ui_well()` | `L324:ui_statusbar()`

## `c/minicc/rt/include/ui_kit.h` (1403 lines)
- `L19:ui_bevel_thin()` | `L32:ui_arrow()` | `L57:ui_checkmark()` | `L68:ui_groupbox()` | `L93:ui_toolbar()`
- `L106:ui_label()` | `L110:ui_label_sec()` | `L149:struct UiCtx` | `L175:ui_ctx_init()` | `L183:ui_ctx_event()`
- `L230:ui_ctx_begin_frame()` | `L238:ui_ctx_end_frame()` | `L250:ui_ctx_can_interact()` | `L960:ui_fmt_i32()`

## `c/minicc/rt/include/unistd.h` (22 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/wchar.h` (64 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/wctype.h` (48 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/rt_syscall.h` (392 lines)
- `L71:struct minios_taskinfo` | `L82:struct minios_stat` | `L90:struct minios_diskinfo` | `L110:struct minios_dirent` | `L119:struct minios_sysinfo`
- `L127:struct minios_rtc` | `L141:struct minios_spawn_req` | `L152:struct minios_canvas_cmd` | `L162:struct minios_canvas_event` | `L172:minios_syscall0()`
- `L178:minios_syscall1()` | `L187:minios_syscall2()` | `L206:sys_write_bytes()` | `L210:sys_getchar()` | `L214:sys_ticks_ms()`
- `L218:sys_read_file()` | `L223:sys_spawn()` | `L236:sys_wait()` | `L241:sys_sleep_ms()` | `L245:sys_yield()`
- `L250:sys_exit_status()` | `L256:sys_open_ex()` | `L260:sys_read()` | `L265:sys_write()` | `L270:sys_seek()`
- `L275:sys_close()` | `L279:sys_unlink()` | `L283:sys_brk()` | `L287:sys_stat_file()` | `L292:sys_readdir_idx()`
- `L296:sys_sync_fs()` | `L300:sys_sysinfo()` | `L304:sys_canvas_ctl()` | `L308:sys_canvas_draw()` | `L312:sys_canvas_event()`
- `L316:sys_beep()` | `L320:sys_serial_write()` | `L324:sys_serial_read()` | `L328:sys_poll_ctrl_c()` | `L332:sys_run_py()`
- `L336:sys_getchar_nb()` | `L340:sys_task_info()` | `L344:sys_pipe()` | `L349:sys_signal()` | `L353:sys_proc_ctl()`
- `L357:sys_sys_ctl()` | `L361:sys_rtc_get()` | `L365:sys_spawn_ex()` | `L369:sys_rename()` | `L374:sys_mkdir()`
- `L378:sys_rmdir()` | `L388:sys_disk_info()`

## `c/minicc/rt/rt_minios.c` (392 lines)
- `L11:minios_ticks_ms()` | `L15:minios_sleep_ms()` | `L19:minios_spawn()` | `L25:minios_spawn_args()` | `L35:minios_wait()`
- `L39:minios_serial_write()` | `L45:minios_serial_read()` | `L51:minios_beep()` | `L55:minios_sync()` | `L59:minios_getchar_nb()`
- `L63:rt_canvas_cmd()` | `L67:minios_canvas_open()` | `L73:minios_canvas_close()` | `L77:minios_canvas_clear()` | `L85:minios_canvas_pixel()`
- `L95:minios_canvas_rect()` | `L107:minios_canvas_line()` | `L119:minios_canvas_box()` | `L131:minios_canvas_circle()` | `L143:minios_canvas_text()`
- `L155:minios_canvas_batch()` | `L159:minios_canvas_present()` | `L163:minios_canvas_event()` | `L169:minios_canvas_size()` | `L177:minios_screen_size()`
- `L185:minios_canvas_blit()` | `L200:minios_canvas_blit32()` | `L215:minios_canvas_capture()` | `L219:minios_canvas_config()` | `L229:minios_canvas_set_title()`
- `L235:minios_clip_set()` | `L244:minios_clip_get()` | `L253:minios_yield()` | `L257:minios_abi_version()` | `L261:minios_getpid()`
- `L265:minios_get_console()` | `L269:minios_kill()` | `L273:minios_stop()` | `L277:minios_cont()` | `L281:minios_reboot()`
- `L285:minios_halt()` | `L289:minios_shutdown()` | `L293:minios_theme()` | `L297:minios_get_theme()` | `L301:minios_open_win()`
- `L305:minios_new_console()` | `L309:minios_console_size()` | `L320:minios_kdiag()` | `L326:minios_rtc_get()` | `L332:minios_spawn_ex()`
- `L338:minios_stat()` | `L344:minios_readdir()` | `L350:minios_mkdir()` | `L356:minios_rmdir()` | `L362:minios_readdir_path()`
- `L368:minios_disk_info()` | `L374:minios_sysinfo()` | `L380:minios_task_list()` | `L386:minios_pipe()` | `L390:minios_poll_ctrl_c()`

## `c/minicc/src/codegen_internal.h` (209 lines)
- `L16:struct CgLabelFix` | `L22:struct CgStr` | `L30:struct CgBreak` | `L36:struct CgLoop` | `L45:struct CgVlaBlock`
- `L52:struct CgFpConst` | `L61:struct CgFunc` | `L70:struct CgGen`

## `c/minicc/src/codegen_x86.h` (98 lines)
- `L33:struct CgFixup` | `L45:struct CgSymLoc` | `L53:struct CgOutput`

## `c/minicc/src/minicc.h` (927 lines)
- `L46:struct Buf` | `L64:enum TokKind` | `L138:enum StrEnc` | `L146:struct Token` | `L186:struct TokenVec`
- `L201:enum TypeKind` | `L236:struct Member` | `L257:struct Type` | `L322:enum SymKind` | `L334:struct StrLit`
- `L343:enum InitItemKind` | `L349:struct InitItem` | `L364:struct Sym` | `L441:enum NodeKind` | `L491:struct AsmOperand`
- `L513:enum CkdOp` | `L521:enum AtomicOp` | `L537:enum Op` | `L583:struct Node` | `L665:struct TopAsm`
- `L677:struct MacroParam` | `L682:struct Macro` | `L696:struct MacroBase` | `L706:struct ArenaBlock` | `L713:struct CcState`

## `c/minicc/src/asm_x86.c` (4392 lines)
- `L35:struct AOp` | `L51:struct AsmLabel` | `L60:struct AsmFix` | `L74:struct AsmEqu` | `L80:struct AsmTopSym`
- `L88:struct AsmCtx` | `L248:struct AsmExpr`

## `c/minicc/src/codegen_atomic.c` (802 lines)
- `L26:at_push_eax()` | `L27:at_pop_eax()` | `L28:at_pop_ecx()` | `L29:at_push_edx()` | `L30:at_pop_edx()`
- `L38:at_mov_ecx_eax()` | `L39:at_mov_edx_eax()` | `L40:at_mov_ecx_edx()` | `L41:at_mov_ebx_eax()` | `L42:at_mov_eax_ebx()`
- `L43:at_mov_edx_ecx()` | `L44:at_mov_edi_eax()` | `L45:at_mov_esi_eax()` | `L47:at_xor_eax_eax()` | `L48:at_xor_edx_edx()`
- `L49:at_xor_ebx_ebx()` | `L50:at_xor_ecx_ecx()` | `L75:at_push_ebx()` | `L76:at_push_esi()` | `L77:at_push_edi()`
- `L78:at_pop_ebx()` | `L79:at_pop_esi()` | `L80:at_pop_edi()`

## `c/minicc/src/codegen_bitint.c` (697 lines)
- (no top-level definitions parsed)

## `c/minicc/src/codegen_fp.c` (1761 lines)
- `L71:fp_fld_dword_esp()` | `L72:fp_fld_qword_esp()` | `L73:fp_fstp_dword_esp()` | `L74:fp_fstp_qword_esp()` | `L75:fp_fild_dword_esp()`
- `L76:fp_fild_qword_esp()` | `L77:fp_fistp_dword_esp()` | `L78:fp_fistp_qword_esp()` | `L79:fp_fnstcw_esp()` | `L80:fp_fldcw_esp()`
- `L81:fp_fadd_qword_esp()` | `L82:fp_fmul_qword_esp()` | `L83:fp_fsubr_qword_esp()` | `L84:fp_fdivr_qword_esp()` | `L202:fp_drop()`
- `L203:fp_fchs()` | `L204:fp_fldz()` | `L205:fp_fld1()` | `L206:fp_fucompp()` | `L207:fp_fnstsw_ax()`
- `L208:fp_sahf()` | `L932:cx_fld_ebp()` | `L933:cx_fstp_ebp()` | `L934:cx_fld_eax()` | `L935:cx_fstp_eax()`
- `L936:cx_fstp_ecx()`

## `c/minicc/src/codegen_i64.c` (802 lines)
- (no top-level definitions parsed)

## `c/minicc/src/codegen_x86.c` (4736 lines)
- `L27:struct CgName` | `L34:struct CgAddr` | `L42:struct CgCase` | `L265:emit_push_eax()` | `L266:emit_pop_eax()`
- `L267:emit_push_esi()` | `L268:emit_pop_esi()` | `L269:emit_push_edi()` | `L270:emit_pop_edi()` | `L271:emit_pop_ecx()`
- `L272:emit_pop_edx()` | `L298:emit_cdq()`

## `c/minicc/src/consteval.c` (1673 lines)
- `L24:struct CeRef`

## `c/minicc/src/emit_ump1.c` (1025 lines)
- `L375:struct CgElfSym` | `L384:struct CgElfSymTab`

## `c/minicc/src/lexer.c` (2135 lines)
- `L729:struct Lexer`

## `c/minicc/src/main.c` (498 lines)
- (no top-level definitions parsed)

## `c/minicc/src/parser.c` (8227 lines)
- `L21:struct Scope` | `L27:struct ParamDecl` | `L38:enum DeclKind` | `L46:struct Decl` | `L62:struct Parser`
- `L83:struct Attrs` | `L96:struct DeclSpec` | `L1725:struct MemberNameEnt` | `L2256:struct EnumRec` | `L4486:struct InitLevel`

## `c/minicc/src/preproc.c` (4191 lines)
- `L32:struct Cond` | `L460:struct IfEval` | `L492:struct IfVal` | `L1764:struct EmbedParams` | `L2651:struct MacroSave`
- `L3141:struct AsmMacro` | `L3542:struct AsmEval`
