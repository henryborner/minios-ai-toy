# MiniOS 2.0 Code Map (Auto-generated)

Use this index to locate exact line ranges before reading any file.
Refresh with `python tools/codemap.py map`.

## `c/ahci.h` (22 lines)
- `L5:struct ahci_info`

## `c/ata.h` (24 lines)
- `L5:struct ata_info`

## `c/blk.h` (34 lines)
- `L7:struct blk_info`

## `c/e1000.h` (13 lines)
- (no top-level definitions parsed)

## `c/fat32.h` (62 lines)
- `L16:struct fat32_file` | `L30:struct fat32_statfs`

## `c/fdc.h` (13 lines)
- (no top-level definitions parsed)

## `c/frame_alloc_search.h` (33 lines)
- (no top-level definitions parsed)

## `c/gui.h` (129 lines)
- `L46:struct gui_canvas_cmd` | `L71:struct gui_canvas_cfg` | `L75:struct gui_canvas_event` | `L115:struct kernel_rtc`

## `c/gui_damage.h` (55 lines)
- `L5:struct rect` | `L7:struct damage` | `L12:min_i()` | `L13:max_i()` | `L25:rect_area()`
- `L29:rect_equal()` | `L33:damage_add()`

## `c/gui_font.h` (203 lines)
- (no top-level definitions parsed)

## `c/kmutex.h` (18 lines)
- `L7:struct kmutex`

## `c/memmap_normalize.h` (75 lines)
- (no top-level definitions parsed)

## `c/module_api.h` (29 lines)
- `L10:struct minios_api` | `L21:struct minios_module_header`

## `c/net.h` (28 lines)
- `L5:struct net_info`

## `c/nvme.h` (22 lines)
- `L5:struct nvme_info`

## `c/pci.h` (53 lines)
- `L5:struct pci_dev`

## `c/sb16.h` (30 lines)
- `L6:struct audio_info`

## `c/umpz.h` (50 lines)
- (no top-level definitions parsed)

## `c/vfs.h` (59 lines)
- `L18:struct vfs_ops` | `L34:struct vfs_mount` | `L40:vfs_resolve_mount_index()`

## `c/xhci.h` (24 lines)
- `L10:struct xhci_msc_info`

## `c/ahci.c` (501 lines)
- `L83:ahci_memzero()` | `L89:ahci_memcpy()` | `L96:ahci_stop_port()` | `L110:ahci_start_port()` | `L128:ahci_recover_port()`
- `L226:ahci_parse_identify()` | `L260:ahci_looks_like_hybrid_iso()` | `L270:ahci_probe_port()` | `L327:ahci_init()` | `L442:ahci_present()`
- `L446:ahci_get_info()` | `L451:ahci_read_sectors()` | `L469:ahci_write_sectors()` | `L487:ahci_read_sector()` | `L491:ahci_write_sector()`
- `L495:ahci_flush()`

## `c/ata.c` (407 lines)
- `L28:ata_inb()` | `L34:ata_outb()` | `L38:ata_inw()` | `L44:ata_outw()` | `L48:ata_io_delay()`
- `L59:ata_dbg_stuck()` | `L76:ata_wait_not_bsy()` | `L98:ata_wait_idle()` | `L115:ata_wait_ready()` | `L142:ata_probe_one()`
- `L232:ata_init()` | `L256:ata_present()` | `L260:ata_get_info()` | `L266:ata_setup_lba28()` | `L308:ata_read_sectors()`
- `L339:ata_write_sectors()` | `L369:ata_read_sector()` | `L373:ata_write_sector()` | `L377:ata_flush()`

## `c/blk.c` (213 lines)
- `L21:blk_kind_at()` | `L27:blk_copy_str()` | `L36:blk_init()` | `L50:blk_device_count()` | `L54:blk_select()`
- `L61:blk_current()` | `L65:blk_dev_present()` | `L78:blk_dev_get_info()` | `L118:blk_dev_read_sector()` | `L131:blk_dev_write_sector()`
- `L144:blk_dev_read_sectors()` | `L159:blk_dev_write_sectors()` | `L174:blk_dev_flush()` | `L187:blk_present()` | `L191:blk_get_info()`
- `L195:blk_read_sector()` | `L199:blk_write_sector()` | `L203:blk_read_sectors()` | `L207:blk_write_sectors()` | `L211:blk_flush()`

## `c/e1000.c` (480 lines)
- (no top-level definitions parsed)

## `c/fat32.c` (2110 lines)
- `L12:struct fat32_state` | `L56:fat32_last_errno()` | `L72:rd16()` | `L76:rd32()` | `L80:wr16()`
- `L85:wr32()` | `L92:zero_bytes()` | `L98:copy_bytes()` | `L105:eq_bytes()` | `L115:sec_pick_slot()`
- `L137:sec_flush_slot()` | `L146:sec_flush_all()` | `L154:sec_sync_range()` | `L170:sec_read()` | `L192:sec_prep_zero()`
- `L208:sec_commit()` | `L219:sec_write_zero()` | `L226:fat_valid_clus()` | `L230:clus_to_lba()` | `L234:fat_get()`
- `L247:fat_set()` | `L264:fat_alloc()` | `L292:fat_free_chain()` | `L316:dos_datetime()` | `L332:lfn_checksum()`
- `L339:valid_83_char()` | `L350:up_ascii()` | `L356:str_len_u32()` | `L363:copy_str_cap()` | `L374:valid_lfn_name()`
- `L405:lfn_name_eq()` | `L417:str_eq_exact()` | `L429:name_is_pure_83()` | `L475:dir_short83_exists()` | `L506:make_unique_short83()`
- `L577:name_from_83()` | `L595:extract_label11()` | `L604:try_mount_vbr()` | `L708:fat32_mount_at()` | `L760:fat32_mount()`
- `L767:fat32_vol_mounted()` | `L773:fat32_vol_blk_index()` | `L779:fat32_mounted()` | `L787:flush_cur_vol()` | `L827:fat32_flush()`
- `L846:fat32_clus_to_kb()` | `L856:fat32_statfs_vol()` | `L871:fat32_statfs()` | `L875:struct dir_loc` | `L886:de_first_clus()`
- `L890:de_set_clus()` | `L895:de_set_mtime()` | `L1193:dir_is_empty()` | `L1225:vol_from_path()` | `L1236:select_vol_for_path()`
- `L1252:strip_hd_prefix()` | `L1262:next_comp()` | `L1363:resolve_path()` | `L1428:sync_dirent()` | `L1441:file_clus_at()`
- `L1485:fat32_stat()` | `L1501:fat32_open()` | `L1575:fat32_read()` | `L1633:fat32_write()` | `L1719:fat32_seek()`
- `L1740:fat32_close()` | `L1758:fat32_unlink()` | `L1790:fat32_mkdir()` | `L1864:fat32_rmdir()` | `L1895:fat32_rename()`

## `c/fdc.c` (390 lines)
- `L31:inb()` | `L37:outb()` | `L41:fdc_on_irq()` | `L47:fdc_set_hold()` | `L53:fdc_release_hold()`
- `L58:fdc_invalidate()` | `L64:fdc_inject_fault()` | `L68:fdc_reset_controller()` | `L79:delay_ms()` | `L88:wait_irq()`
- `L101:wait_msr()` | `L114:fdc_write()` | `L121:fdc_read_byte()` | `L127:fdc_sense()` | `L137:dma_prepare()`
- `L151:fdc_recalibrate()` | `L167:fdc_seek()` | `L189:fdc_init()` | `L217:fdc_read_track()` | `L259:fdc_read_sector()`
- `L278:fdc_read_sector_locked()` | `L335:fdc_write_sector()` | `L344:fdc_write_sector_locked()`

## `c/gui.c` (6262 lines)
- `L114:struct console` | `L135:struct window` | `L149:struct canvas_state` | `L172:list_show()` | `L181:list_count()`
- `L188:list_first()` | `L194:list_step()` | `L210:list_height()` | `L219:list_y()` | `L244:gui_font8_glyph()`
- `L323:perf_tsc()` | `L329:perf_reset()` | `L370:outb()` | `L425:set_palette()` | `L466:damage_lock()`
- `L472:damage_unlock()` | `L476:mark_bounds()` | `L482:mark_rect()` | `L494:mark_window()` | `L498:mark_taskbar()`
- `L502:first_console_row()` | `L506:mark_console_rect()` | `L512:mark_cells()` | `L523:mark_clock_rect()` | `L530:clip_full()`
- `L544:clip_set()` | `L565:fill_rect()` | `L598:fill_rect32()` | `L618:blend_rect32()` | `L647:draw_char()`
- `L695:text()` | `L704:text_clip()` | `L714:is_pressed()` | `L718:stroke_rect()` | `L727:draw_card()`
- `L732:draw_shadow()` | `L754:draw_minios_logo()` | `L769:raise_box_col()` | `L778:sunken_box()` | `L787:classic_bevel()`
- `L810:copy_span()` | `L830:blit_rect()` | `L862:two_digits()` | `L867:update_clock()` | `L896:make_uptime()`
- `L912:send_to_back()` | `L925:bring_front()` | `L945:canvas_mouse_unlock_all()` | `L957:canvas_mouse_unlock_window()` | `L969:focus_window()`
- `L985:gui_focused_console()` | `L990:gui_runtime_keyboard_wanted()` | `L1002:canvas_slot_for_window()` | `L1009:canvas_slot_for_owner()` | `L1018:canvas_mouse_lock_slot()`
- `L1025:gui_canvas_mouse_locked()` | `L1029:__attribute__()` | `L1036:canvas_alloc_slot()` | `L1058:canvas_current_slot()` | `L1066:gui_canvas_keyboard()`
- `L1073:gui_canvas_is_open()` | `L1080:gui_canvas_capture()` | `L1101:focus_fallback()` | `L1113:hide_window()` | `L1125:minimize_window()`
- `L1140:gui_irq_save()` | `L1146:gui_irq_restore()` | `L1150:win_tables_grow()` | `L1185:win_add()` | `L1199:canvas_tables_grow()`
- `L1226:init_windows()` | `L1316:term_phys()` | `L1327:sel_normalize()` | `L1350:sel_clear()` | `L1361:term_copy_selection()`
- `L1397:term_copy_line()` | `L1413:term_paste()` | `L1425:gui_console_on_input()` | `L1443:line_len()` | `L1451:term_clear()`
- `L1474:term_newline()` | `L1522:term_scroll_by()` | `L1551:scrollbar_hit()` | `L1561:scrollbar_set_from_y()` | `L1581:scrollbar_draw()`
- `L1597:term_attr_put()` | `L1604:term_sgr()` | `L1639:term_ansi_final()` | `L1734:term_putc_mode()` | `L1823:term_putc()`
- `L1827:term_puts()` | `L1837:gui_theme()` | `L1857:term_u32()` | `L1872:term_init()` | `L1882:streq()`
- `L1890:starts_with()` | `L1898:launch_python()` | `L1940:gui_request_py()` | `L1950:gui_run_pending_py()` | `L1963:py_stats()`
- `L1982:term_attrs_grow()` | `L2013:console_tables_grow()` | `L2041:console_index_for_window()` | `L2055:gui_new_console()` | `L2112:gui_console_new()`
- `L2125:gui_shell_boot()` | `L2140:gui_shell_poll()` | `L2176:gui_shell_exec()` | `L2213:gui_open_syswin()` | `L2280:gui_console_size()`
- `L2305:gui_kdiag()` | `L2610:taskbar_button()` | `L2649:draw_icons()` | `L2663:gui_selftest()` | `L2681:gui_desktop_theme()`
- `L2688:gui_get_desktop_theme()` | `L2692:draw_desktop()` | `L2730:taskbar_show()` | `L2736:taskbar_label()` | `L2788:title_icon_col()`
- `L2838:taskbar_dynamic_hit()` | `L2876:vol_w()` | `L2877:vol_h()` | `L2878:vol_x()` | `L2879:vol_y()`
- `L2881:mark_vol_area()` | `L2886:draw_speaker_icon()` | `L2905:vol_apply_from_x()` | `L2917:draw_taskbar()` | `L3064:window_frame()`
- `L3167:draw_console()` | `L3221:canvas_content_x()` | `L3224:canvas_content_y()` | `L3227:canvas_content_w()` | `L3230:canvas_content_h()`
- `L3234:draw_canvas()` | `L3287:draw_menu()` | `L3388:draw_list()` | `L3460:draw_vol_popup()` | `L3537:cursor_set()`
- `L3552:cursor_draw_art()` | `L3596:ctx_label()` | `L3604:ctx_height()` | `L3608:open_context()` | `L3634:activate_context()`
- `L3663:draw_context()` | `L3710:canvas_col32()` | `L3713:canvas_col8()` | `L3721:canvas_buf_pages_for()` | `L3726:canvas_ensure_buf()`
- `L3803:canvas_mark_screen()` | `L3824:canvas_publish_now()` | `L3833:canvas_circle()` | `L3869:canvas_pixel()` | `L3881:canvas_push_event()`
- `L3899:gui_canvas_has_event()` | `L3905:gui_canvas_w()` | `L3911:gui_canvas_h()` | `L3917:canvas_rect()` | `L3986:canvas_line_clip()`
- `L4038:canvas_line()` | `L4062:gui_canvas_open()` | `L4108:gui_canvas_config()` | `L4186:gui_canvas_set_title()` | `L4202:gui_clip_set()`
- `L4214:gui_clip_get()` | `L4226:gui_canvas_release_owner()` | `L4253:gui_canvas_close()` | `L4281:gui_canvas_batch()` | `L4303:gui_canvas_present()`
- `L4354:gui_canvas_cmd()` | `L4503:gui_canvas_event()` | `L4515:gui_alloc_fb()` | `L4544:rect_nonempty()` | `L4548:window_zpos()`
- `L4555:mark_icon_area()` | `L4560:is_taskbar_hit()` | `L4566:mark_hover_hit()` | `L4583:mark_pressed_button()` | `L4589:resize_cursor_shape()`
- `L4597:cursor_shape_at()` | `L4608:mark_snap_edges()` | `L4626:mark_menu_area()` | `L4630:mark_list_area()` | `L4635:mark_context_area()`
- `L4641:observe_memory()` | `L4661:observe_clock()` | `L4677:observe_caret()` | `L4708:gui_observe()` | `L4928:gui_compose_rect()`
- `L4983:gui_redraw()` | `L5033:gui_dirty_pending()` | `L5037:gui_mark_dirty()` | `L5041:gui_mark_cursor_dirty()` | `L5045:gui_mark_focus_console_dirty()`
- `L5051:gui_mark_clock_dirty()` | `L5055:gui_flush()` | `L5062:inside()` | `L5066:hit_test()` | `L5210:gui_toggle_maximize()`
- `L5257:start_drag()` | `L5278:drag_move()` | `L5299:resize_move()` | `L5375:sync_console_layout()` | `L5400:__attribute__()`
- `L5428:draw_snap_preview()` | `L5444:taskbar_window()` | `L5451:activate_hit()` | `L5555:gui_mouse_wheel()` | `L5597:gui_mouse_event_ex()`
- `L5992:gui_mouse_event()` | `L5999:gui_key_ex2()` | `L6083:gui_key_ex()` | `L6087:gui_key()` | `L6091:gui_cycle_window()`
- `L6106:gui_special()` | `L6166:gui_sys_write()` | `L6172:gui_prompt_console()` | `L6178:gui_sys_print()` | `L6184:gui_sys_write_console()`
- `L6192:gui_sys_print_console()` | `L6200:gui_init()`

## `c/kernel.c` (9977 lines)
- `L33:memcpy()` | `L39:memmove()` | `L50:memset()` | `L75:hd_vol_index()` | `L85:is_hd_path()`
- `L88:strip_c_drive()` | `L96:path_basename()` | `L106:copy_cstr()` | `L147:kernel_kbd_resize()` | `L197:gui_special_push()`
- `L205:gui_special_pop()` | `L233:struct k_mouse_ev` | `L243:mouse_delta_add()` | `L250:mouse_q_push()` | `L282:mouse_wheel_pop()`
- `L290:mouse_q_pop()` | `L309:inb()` | `L315:outb()` | `L319:io_wait()` | `L323:wrmsr()`
- `L327:rdmsr()` | `L331:cpu_has_mtrr()` | `L337:cpu_max_phys_mask_hi()` | `L355:mtrr_wc_4m()` | `L396:serial_init()`
- `L412:klog_putc()` | `L419:serial_putc_raw()` | `L426:serial_putc()` | `L431:serial_puts()` | `L436:serial_getc()`
- `L446:interrupts_on()` | `L450:machine_halt()` | `L455:outw()` | `L459:machine_reboot()` | `L464:machine_shutdown()`
- `L473:rtc_cmos_read()` | `L478:rtc_bcd_to_bin()` | `L482:kernel_rtc_read()` | `L558:kmalloc()` | `L570:kbc_wait_input()`
- `L581:kbc_wait_output()` | `L592:kbc_cmd()` | `L597:kbc_data()` | `L602:kbc_read()` | `L608:kbc_flush()`
- `L616:mouse_send()` | `L621:mouse_init()` | `L698:kbd_layout_name()` | `L705:kernel_keymap_set()` | `L726:kernel_keymap_name()`
- `L730:kbd_base_char()` | `L776:kbd_shift_char()` | `L799:key_debug_byte()` | `L807:kernel_key_debug_toggle()` | `L813:keyboard_led_sync()`
- `L822:kernel_keyboard_led_poll()` | `L850:kernel_kbd_inject()` | `L881:kbd_push_entry()` | `L895:kbd_push()` | `L921:kbd_push_release()`
- `L928:kbd_has_press()` | `L965:shift_char()` | `L983:keyboard_scancode()` | `L1257:mouse_byte()` | `L1304:irq1_handler()`
- `L1316:irq5_handler()` | `L1321:irq6_handler()` | `L1330:irq12_handler()` | `L1344:kernel_inject_scancode()` | `L1350:kernel_inject_mouse()`
- `L1376:struct idt_entry` | `L1384:struct idt_ptr` | `L1410:idt_set_flags()` | `L1418:idt_set()` | `L1422:idt_set_task_gate()`
- `L1434:gui_poll_runtime()` | `L1477:irq0_handler()` | `L1486:pic_remap()` | `L1500:pit_init()` | `L1514:udiv64_32()`
- `L1526:rdtsc64()` | `L1532:cpu_has_tsc()` | `L1546:clock_init()` | `L1587:kernel_uptime_us()` | `L1613:kernel_udelay()`
- `L1619:interrupts_setup()` | `L1644:struct gdt_entry` | `L1653:struct gdt_ptr_t` | `L1658:struct tss_entry` | `L1688:struct vbe_boot_info`
- `L1698:struct vbe2_boot_info` | `L1710:gdt_set()` | `L1719:gdt_install()` | `L1808:init_shared_pae_pds()` | `L1826:enable_pae()`
- `L1834:paging_install()` | `L1878:struct pack_header` | `L1884:struct pack_entry` | `L1898:upper_char()` | `L1904:pack_init()`
- `L1923:pack_name_eq()` | `L1937:pack_find()` | `L1947:list_programs()` | `L1972:struct fs_header` | `L1978:struct fs_entry`
- `L1995:struct mram_boot_info` | `L2009:mram_no_floppy()` | `L2013:minifs_read_sector()` | `L2030:fs_name_eq()` | `L2044:fs_load_dir()`
- `L2065:list_disk_files()` | `L2101:struct module_header` | `L2120:struct mex1_header` | `L2139:struct minios_spawn_req` | `L2149:struct minios_api`
- `L2160:fs_load_file_to_locked()` | `L2189:fs_load_file_to_raw()` | `L2216:fs_load_file_to()` | `L2225:module_puts()` | `L2229:module_write()`
- `L2233:module_putc()` | `L2240:module_ticks_ms()` | `L2246:run_module()` | `L2333:struct task` | `L2412:task_set_errno()`
- `L2417:task_get_errno()` | `L2425:module_getchar()` | `L2498:struct shared_ro_slot` | `L2512:wake_fdc_tasks()` | `L2522:kernel_fdc_wake()`
- `L2542:kmutex_wake_waiter()` | `L2552:kmutex_lock()` | `L2596:kmutex_trylock()` | `L2611:kmutex_unlock()` | `L2631:kmutex_release_owner()`
- `L2643:kmutex_release_task_all()` | `L2648:kernel_fdc_trace()` | `L2649:kernel_fdc_owner()` | `L2650:kernel_fdc_contends()` | `L2651:kernel_fdc_lock()`
- `L2652:kernel_fdc_unlock()` | `L2653:kernel_fdc_release_owner()` | `L2655:kernel_ata_lock()` | `L2656:kernel_ata_unlock()` | `L2662:kernel_mod_lock()`
- `L2663:kernel_mod_unlock()` | `L2665:kernel_net_lock()` | `L2666:kernel_net_trylock()` | `L2667:kernel_net_unlock()` | `L2669:kernel_net_idle()`
- `L2685:kernel_fdc_wait()` | `L2709:wake_kbd_tasks()` | `L2721:fpu_task_default()` | `L2731:kernel_current_pid()` | `L2737:kernel_task_console()`
- `L2743:current_console_id()` | `L2751:scheduler_active_now()` | `L2755:kernel_runtime_busy()` | `L2761:kernel_console_has_live()` | `L2765:console_has_live_task()`
- `L2775:struct fd_entry` | `L2795:struct kpipe` | `L2805:struct ramfile` | `L2835:set_cr3()` | `L2839:frame_invlpg()`
- `L2843:direct_ptr()` | `L2850:kmap_page()` | `L2874:kunmap_page()` | `L2886:frame_init()` | `L2995:kernel_mem_fail_after()`
- `L2997:frame_alloc_from64()` | `L3043:frame_alloc_pages()` | `L3052:frame_alloc_any_pages()` | `L3061:frame_alloc_low_pages()` | `L3066:frame_free_pages64()`
- `L3092:frame_free_pages()` | `L3096:frame_zero64()` | `L3113:frame_zero()` | `L3117:kernel_free_frames()` | `L3121:kernel_total_frames()`
- `L3127:kernel_mmio_map()` | `L3147:kernel_dma_alloc_low()` | `L3161:kernel_ticks()` | `L3167:kernel_mem_selftest()` | `L3290:kernel_alloc_pages_zero()`
- `L3298:kernel_free_pages_ptr()` | `L3310:kernel_alloc_low_pages_zero()` | `L3318:task_system_init()` | `L3360:task_free_heap()` | `L3372:__attribute__()`
- `L3416:task_tables_grow()` | `L3437:task_tables_init()` | `L3443:task_alloc_slot()` | `L3457:user_pte_ptr()` | `L3469:user_pte_get()`
- `L3474:user_write_u8()` | `L3486:user_write_u32()` | `L3498:user_ensure_table()` | `L3513:user_map_page()` | `L3526:user_unmap_page()`
- `L3539:user_maybe_free_table()` | `L3559:free_user_range()` | `L3568:user_free_tables()` | `L3583:task_fill_pd()` | `L3601:vbe_init()`
- `L3684:task_init_kernel_context()` | `L3695:task_set_name()` | `L3704:task_guard_pte()` | `L3718:task_alloc_runtime()` | `L3732:task_create()`
- `L4075:task_create_big()` | `L4088:start_tasks()` | `L4093:sched_init_task0()` | `L4113:next_ready()` | `L4137:sched_switch()`
- `L4159:module_wait_key()` | `L4173:sched_block_current()` | `L4189:kernel_task0_fdc_blocks()` | `L4193:sched_yield()` | `L4219:__attribute__()`
- `L4232:task_free_frames()` | `L4305:task_reap_done()` | `L4320:find_pid()` | `L4328:wake_parent()` | `L4362:irq_save_flags()`
- `L4368:irq_restore_flags()` | `L4372:task0_wanted()` | `L4384:sched_timer_tick()` | `L4445:task_yield()` | `L4453:task_release_io_owners()`
- `L4461:task_exit()` | `L4497:bsod_putc()` | `L4535:bsod_puts()` | `L4540:bsod_hex()` | `L4549:crash_disk_dump()`
- `L4608:bsod_phys_ptr()` | `L4614:bsod_page_present()` | `L4631:bsod_show()` | `L4727:bsod_entry()` | `L4731:exception_handler()`
- `L4743:ps_str()` | `L4749:ps_u32w()` | `L4768:ps_strw()` | `L4779:task_ps()` | `L4833:kernel_task_cpu()`
- `L4838:task_signal_pid()` | `L4887:console_fg_slot()` | `L4909:kernel_console_has_fg_child()` | `L4919:kernel_console_has_shell()` | `L4929:console_has_killable_fg_child()`
- `L4934:console_kill_fg_child()` | `L4946:task_signal_console()` | `L4965:task_kill_pid()` | `L5014:kernel_kill_console_task()` | `L5021:task_stop_pid()`
- `L5047:task_bg_pid()` | `L5157:image_is_ump1()` | `L5161:ump1_header_ok()` | `L5167:image_is_mex1()` | `L5172:mex1_header_ok()`
- `L5260:name_is_py()` | `L5268:task_spawn_user()` | `L5358:task_spawn_args()` | `L5380:task_wait_block()` | `L5419:adopt_children()`
- `L5427:task_sleep_block()` | `L5438:kernel_wake_canvas_owner()` | `L5454:task_canvas_wait_block()` | `L5475:run_pack_program()` | `L5500:run_task_demo()`
- `L5576:struct warm_module` | `L5590:warm_name_eq()` | `L5604:warm_find()` | `L5612:warm_store()` | `L5638:warm_copy()`
- `L5645:warm_cache_eligible()` | `L5654:stage_module_for_spawn()` | `L5695:stage_and_create()` | `L5706:kernel_spawn_shell()` | `L5738:kernel_spawn_desktop()`
- `L5840:run_two_python()` | `L5882:run_three_python()` | `L5927:run_four_python()` | `L5969:run_n_python()` | `L6018:run_user_module()`
- `L6022:run_user_module_args()` | `L6026:exec_file_args()` | `L6065:exec_disk()` | `L6069:name16_eq()` | `L6083:wake_pipe_tasks()`
- `L6095:pipe_free()` | `L6109:pipe_close_write()` | `L6119:pipe_close_read()` | `L6129:pipe_reset()` | `L6145:pipe_may_use()`
- `L6162:kernel_pipe_alloc()` | `L6169:pipe_write()` | `L6191:pipe_read()` | `L6213:pipe_wait_ready()` | `L6221:pipe_release_task()`
- `L6286:pipe_block_op()` | `L6315:kernel_pipe_abort()` | `L6323:kernel_pipe_bind_console()` | `L6344:ramfiles_grow()` | `L6361:ramfile_ensure_pages()`
- `L6382:ramfile_find()` | `L6390:ramfile_free_from()` | `L6407:ramfile_rw()` | `L6490:vfs_file_exists()` | `L6521:ramfile_create()`
- `L6551:ramfile_delete()` | `L6569:make_demo_script()` | `L6594:prepare_long_script()` | `L6616:run_demo_n()` | `L6629:make_cpu_script()`
- `L6648:prepare_cpu_scripts()` | `L6652:make_pipe_script()` | `L6670:prepare_pipe_scripts()` | `L6693:prepare_gc_script()` | `L6702:prepare_regress_scripts()`
- `L6761:prepare_lockhold_script()` | `L6769:prepare_locktest_script()` | `L6777:prepare_fdctest_script()` | `L6785:prepare_disk_script()` | `L6795:prepare_proc_scripts()`
- `L6823:prepare_full_scripts()` | `L6847:run_four_demo()` | `L6851:serial_upload_file()` | `L6913:serial_u32_buf()` | `L6925:serial_hex_buf()`
- `L6935:serial_upload_binary()` | `L7012:serial_download_file()` | `L7034:serial_info()` | `L7038:serial_u32()` | `L7046:serial_selftest_result()`
- `L7050:serial_metrics()` | `L7070:struct savefs_entry` | `L7077:struct savefs_header` | `L7087:crc32_bytes()` | `L7096:crc32_finish()`
- `L7107:save3_read_header()` | `L7116:save3_check()` | `L7137:save3_load()` | `L7172:savefs_sync_locked()` | `L7248:savefs_sync()`
- `L7258:savefs_restore()` | `L7319:sync_savefs()` | `L7330:kernel_pipe_reset()` | `L7334:kernel_pipe_ls()` | `L7369:list_ram_files()`
- `L7397:fd_alloc_slot()` | `L7407:fd_open()` | `L7432:fd_open_ex()` | `L7457:fd_read()` | `L7471:fd_write()`
- `L7489:struct user_sysinfo` | `L7499:struct user_canvas_event` | `L7508:struct user_stat` | `L7513:struct user_dirent` | `L7519:struct user_taskinfo`
- `L7527:struct user_diskinfo` | `L7538:sys_readdir()` | `L7584:vfs_c_open_ro()` | `L7621:vfs_c_open_ex()` | `L7676:vfs_c_read()`
- `L7722:vfs_c_write()` | `L7748:vfs_c_seek()` | `L7768:vfs_c_close()` | `L7773:vfs_c_stat()` | `L7805:vfs_c_unlink()`
- `L7821:vfs_c_rename()` | `L7853:vfs_c_mkdir()` | `L7859:vfs_c_rmdir()` | `L7865:vfs_c_readdir()` | `L7890:vfs_fat32_open_common()`
- `L7917:vfs_fat32_open_ro()` | `L7922:vfs_fat32_open_ex()` | `L7927:vfs_fat32_read()` | `L7945:vfs_fat32_write()` | `L7963:vfs_fat32_seek()`
- `L7972:vfs_fat32_close()` | `L7993:vfs_fat32_stat()` | `L8018:vfs_fat32_unlink()` | `L8039:vfs_fat32_rename()` | `L8060:vfs_fat32_mkdir()`
- `L8081:vfs_fat32_rmdir()` | `L8102:vfs_fat32_readdir()` | `L8143:sys_stat()` | `L8157:kernel_unlink_gui()` | `L8161:kernel_readdir_gui()`
- `L8176:pc_beep()` | `L8192:brk_invlpg()` | `L8196:task_brk()` | `L8243:fd_unlink()` | `L8255:fd_rename()`
- `L8277:fd_seek()` | `L8287:fd_close()` | `L8300:user_page_present()` | `L8314:user_page_writable()` | `L8328:user_ptr_ok()`
- `L8340:user_ptr_writable()` | `L8352:user_str_ok()` | `L8365:copy_from_user()` | `L8377:copy_to_user()` | `L8389:copy_str_from_user()`
- `L8396:struct user_netinfo` | `L8409:struct user_udp_req` | `L8421:struct user_dns_req` | `L8430:struct user_tcp_req` | `L8445:sys_print()`
- `L8469:sys_exit_now()` | `L8479:sys_yield_now()` | `L8487:sys_write_console()` | `L8512:sys_getchar()` | `L8517:sys_ticks_ms()`
- `L8522:sys_load_file()` | `L8540:sys_spawn_user()` | `L8549:sys_wait()` | `L8556:sys_sleep()` | `L8561:sys_exit_code()`
- `L8568:sys_fd_open()` | `L8577:sys_fd_read()` | `L8588:sys_fd_close()` | `L8593:sys_fd_seek()` | `L8600:sys_fd_open_ex()`
- `L8610:sys_fd_write()` | `L8621:sys_fd_unlink()` | `L8630:sys_spawn_args()` | `L8642:sys_brk_call()` | `L8647:sys_stat_call()`
- `L8658:sys_readdir_call()` | `L8668:sys_sync_call()` | `L8685:sys_sysinfo_call()` | `L8703:sys_canvas()` | `L8759:sys_canvas_cmd()`
- `L8775:sys_canvas_event()` | `L8797:sys_hw_io()` | `L8870:sys_poll_ctrl_c()` | `L8899:sys_req_py()` | `L8910:sys_poll_key()`
- `L8938:sys_task_list()` | `L8969:sys_pipe_call()` | `L9056:sys_sig_call()` | `L9077:sys_fdc_wait_call()` | `L9088:sys_fdc_lock_wait_call()`
- `L9104:sys_proc_ctl()` | `L9127:sys_sys_ctl()` | `L9222:sys_spawn_ex()` | `L9297:sys_rename_call()` | `L9307:sys_mkdir_call()`
- `L9326:sys_rmdir_call()` | `L9345:sys_readdir_path()` | `L9374:fill_disk_info()` | `L9405:sys_disk_info()` | `L9413:sys_net()`
- `L9698:syscall_handler()` | `L9718:disk_test()` | `L9730:enter_ring3_demo()` | `L9743:cpu_vendor()` | `L9764:kernel_protections_on()`
- `L9775:df_tss_init()` | `L9794:kmain()`

## `c/net.c` (1106 lines)
- `L31:struct net_arp_entry` | `L47:struct net_tcp_conn`

## `c/nvme.c` (605 lines)
- `L71:struct nvme_queue` | `L93:nvme_memzero()` | `L99:nvme_memcpy()` | `L106:nvme_rd32()` | `L110:nvme_wr32()`
- `L114:nvme_ring_sq_db()` | `L120:nvme_ring_cq_db()` | `L126:nvme_wait_rdy()` | `L165:nvme_fault()` | `L278:nvme_parse_model()`
- `L290:nvme_rw_blocks()` | `L298:nvme_rw_block()` | `L302:nvme_probe_controller()` | `L483:nvme_init()` | `L501:nvme_present()`
- `L505:nvme_get_info()` | `L510:nvme_read_sectors()` | `L543:nvme_write_sectors()` | `L584:nvme_read_sector()` | `L588:nvme_write_sector()`
- `L592:nvme_flush()`

## `c/pci.c` (135 lines)
- `L14:pci_outl()` | `L18:pci_outw()` | `L22:pci_inl()` | `L28:pci_addr()` | `L36:pci_read32()`
- `L41:pci_read16()` | `L46:pci_read8()` | `L51:pci_write32()` | `L56:pci_write16()` | `L105:pci_find_class()`
- `L109:pci_read_bar()` | `L129:pci_enable_bus_master_mmio()`

## `c/sb16.c` (418 lines)
- `L41:outb_io()` | `L45:inb_io()` | `L51:irq_save()` | `L57:irq_restore()` | `L61:sb_write_dsp()`
- `L71:sb_read_dsp()` | `L81:sb_mixer_write()` | `L89:sb_mixer_read()` | `L94:sb_apply_volume()` | `L101:sb_fill_half()`
- `L122:sb_program_dma_and_start()` | `L207:sb_stop_dma()` | `L220:sb16_init()` | `L265:sb16_irq_handler()` | `L301:sb16_get_info()`
- `L319:sb16_config()` | `L337:sb16_write()` | `L360:sb16_ctl()` | `L401:sb16_set_owner()` | `L407:sb16_release_owner()`

## `c/umpz.c` (452 lines)
- `L33:struct umpz_bits`

## `c/xhci.c` (1468 lines)
- `L93:struct xhci_ring` | `L101:struct xhci_hid_ep` | `L147:struct xhci_msc_dev` | `L211:xhci_memzero()` | `L217:xhci_memcpy()`
- `L224:xhci_rd8()` | `L228:xhci_rd32()` | `L232:xhci_wr32()` | `L236:xhci_wr64()` | `L241:xhci_delay_ticks()`
- `L248:xhci_halt_reset()` | `L267:xhci_ring_init()` | `L277:xhci_ring_push()` | `L304:xhci_ring_db()` | `L310:xhci_pop_event()`
- `L335:xhci_wait_cmd()` | `L364:xhci_cmd()` | `L372:xhci_disable_slot()` | `L454:xhci_be32()` | `L459:xhci_msc_bot()`
- `L534:xhci_msc_probe_scsi()` | `L609:xhci_msc_present()` | `L613:xhci_msc_get_info()` | `L622:xhci_msc_read_sectors()` | `L650:xhci_msc_write_sectors()`
- `L678:xhci_msc_read_sector()` | `L682:xhci_msc_write_sector()` | `L686:xhci_msc_flush()` | `L696:xhci_arm_hid()` | `L703:xhci_emit_sc1()`
- `L714:xhci_handle_kbd_report()` | `L795:xhci_handle_mouse_report()` | `L810:xhci_dispatch_hid_event()` | `L833:xhci_calc_interval()` | `L852:xhci_bios_handoff()`
- `L879:struct parsed_hid` | `L887:xhci_enumerate_port()` | `L1260:xhci_probe_controller()` | `L1419:xhci_init()` | `L1434:xhci_active()`
- `L1441:xhci_poll()`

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

## `sdk/include/minios.h` (442 lines)
- `L97:struct minios_stat` | `L105:struct minios_diskinfo` | `L125:struct minios_dirent` | `L134:struct minios_sysinfo` | `L142:struct minios_rtc`
- `L156:struct minios_taskinfo` | `L167:struct minios_canvas_event` | `L181:struct minios_spawn_req` | `L193:minios_rgb()` | `L199:minios_gray()`
- `L204:minios_rgb32()` | `L281:minios_canvas_wait()` | `L290:minios_klog_read()` | `L299:minios_uptime_us()` | `L308:minios_tsc_khz()`
- `L317:minios_disk_info_vol()` | `L326:minios_last_errno()` | `L349:struct minios_netinfo` | `L362:struct minios_udp_req` | `L374:struct minios_dns_req`
- `L383:struct minios_tcp_req` | `L398:struct minios_audio_info` | `L412:minios_audio_info()` | `L419:minios_audio_config()` | `L426:minios_audio_write()`
- `L433:minios_audio_ctl()`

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

## `sdk/include/ui_card.h` (373 lines)
- `L52:ui_theme_sync()` | `L59:ui_is_dark()` | `L60:ui_is_classic()` | `L63:ui_bg()` | `L68:ui_surf()`
- `L73:ui_surf_well()` | `L77:ui_bdr()` | `L82:ui_div()` | `L87:ui_hov()` | `L92:ui_pri()`
- `L97:ui_sec()` | `L102:ui_accent()` | `L107:ui_sel_bg()` | `L112:ui_sel_fg()` | `L117:ui_hit()`
- `L147:ui_bevel()` | `L165:ui_begin_frame()` | `L170:ui_divider()` | `L190:ui_panel()` | `L209:ui_panel_header()`
- `L214:ui_well()` | `L327:ui_statusbar()`

## `sdk/include/ui_kit.h` (1728 lines)
- `L19:ui_bevel_thin()` | `L32:ui_arrow()` | `L57:ui_checkmark()` | `L68:ui_groupbox()` | `L93:ui_toolbar()`
- `L106:ui_label()` | `L110:ui_label_sec()` | `L149:struct UiCtx` | `L180:ui_ctx_init()` | `L188:ui_ctx_next_key()`
- `L202:ui_ctx_event()` | `L261:ui_ctx_begin_frame()` | `L269:ui_ctx_end_frame()` | `L282:ui_ctx_can_interact()` | `L1000:ui_fmt_i32()`
- `L1469:struct UiFileDlg` | `L1482:ui_file_dlg_reload()` | `L1519:ui_file_dlg_open()` | `L1558:ui_file_dlg_build_path()` | `L1574:ui_file_dlg_draw()`

## `sdk/include/unistd.h` (22 lines)
- (no top-level definitions parsed)

## `sdk/include/wchar.h` (64 lines)
- (no top-level definitions parsed)

## `sdk/include/wctype.h` (48 lines)
- (no top-level definitions parsed)

## `sdk/apps/bench/main.c` (66 lines)
- `L16:main()`

## `sdk/apps/calc/main.c` (447 lines)
- `L52:sync_status()` | `L57:fmt_dec()` | `L76:fmt_hex()` | `L90:fmt_bin16()` | `L100:calc_clear()`
- `L108:calc_apply()` | `L133:calc_digit()` | `L153:calc_backspace()` | `L162:calc_op()` | `L174:calc_equals()`
- `L183:calc_action()` | `L233:draw_and_hit()` | `L367:main()`

## `sdk/apps/clock/main.c` (806 lines)
- `L77:is_leap_year()` | `L81:days_in_month()` | `L90:calc_wday()` | `L98:day_of_year()` | `L105:clock_dir()`
- `L124:draw_big_clock_str()` | `L148:cal_clamp_day()` | `L154:cal_shift_month()` | `L164:cal_jump_today()` | `L175:sw_elapsed_ms()`
- `L181:timer_tick()` | `L197:draw_clock_tab()` | `L337:draw_calendar_tab()` | `L437:draw_timer_tab()` | `L601:draw_and_hit()`
- `L640:run_selftest()` | `L675:main()`

## `sdk/apps/edit/main.c` (419 lines)
- `L32:ci_ext()` | `L43:load_file()` | `L97:save_file()` | `L121:render()` | `L190:insert_char()`
- `L200:handle_enter()` | `L213:handle_backspace()` | `L235:handle_delete()` | `L253:run_current_file()` | `L290:main()`

## `sdk/apps/files/main.c` (2841 lines)
- `L43:struct file_item` | `L134:ends_ci()` | `L147:ci_eq_str()` | `L160:ci_path_eq()` | `L173:normalize_name_ex()`
- `L207:is_text_file()` | `L214:is_rw_kind()` | `L218:make_full_path()` | `L235:file_matches_cat()` | `L245:file_type_label()`
- `L257:fmt_u32()` | `L269:fmt_size()` | `L287:ppm_getc()` | `L292:ppm_skip_ws()` | `L307:ppm_read_int()`
- `L322:load_ppm_thumb()` | `L390:load_hex_preview()` | `L435:load_preview()` | `L502:ci_lower_ch()` | `L507:ci_contains()`
- `L522:cmp_name_ci()` | `L535:cmp_file_idx()` | `L557:rebuild_filter()` | `L597:update_win_title()` | `L612:reload_files()`
- `L669:spawn_bg2()` | `L686:spawn_bg()` | `L690:go_drive()` | `L712:go_up()` | `L728:open_selected()`
- `L770:create_new_file()` | `L789:create_new_dir()` | `L810:rename_selected()` | `L836:delete_selected_confirmed()` | `L855:trigger_rename()`
- `L868:trigger_delete()` | `L880:copy_str_bounded()` | `L887:copy_file_stream()` | `L907:make_copy_dest_name()` | `L962:trigger_copy()`
- `L981:paste_clipboard()` | `L1076:copy_selected_to_desktop()` | `L1124:struct desk_item` | `L1130:struct desk_slot` | `L1156:desk_modal_snapshot()`
- `L1208:desk_item_key()` | `L1224:desk_find_slot()` | `L1232:desk_set_slot()` | `L1248:desk_load_layout()` | `L1309:desk_save_layout()`
- `L1337:desk_prune_slots()` | `L1357:desk_assign_slots()` | `L1420:desk_sync_slots_from_grid()` | `L1430:desk_scan_dir()` | `L1469:desk_tile_rect()`
- `L1474:desk_hit_tile()` | `L1485:desk_cell_from_xy()` | `L1496:desk_draw_wallpaper()` | `L1516:desk_draw_glyph()` | `L1572:desk_launch_tile()`
- `L1602:run_desktop()` | `L2078:main()`

## `sdk/apps/games/main.c` (316 lines)
- `L18:rnd()` | `L34:load_hs()` | `L45:save_hs()` | `L57:snake_has()` | `L64:run_snake()`
- `L204:life_randomize()` | `L210:life_step()` | `L230:run_life()` | `L297:main()`

## `sdk/apps/net/main.c` (726 lines)
- (no top-level definitions parsed)

## `sdk/apps/notepad/main.c` (2064 lines)
- `L79:struct undo_snap` | `L147:syn_kw()` | `L268:syn_c_block_before()` | `L304:ends_ci()` | `L317:detect_lang()`
- `L323:is_d_path()` | `L328:normalize_name()` | `L373:file_kind_tag()` | `L380:is_runnable()` | `L384:reset_buffer()`
- `L401:load_file()` | `L476:save_file()` | `L494:save_current()` | `L502:save_and_sync()` | `L516:run_current_file()`
- `L571:max_line_length()` | `L580:clamp_cursor()` | `L589:ensure_cursor_visible()` | `L606:ed_snap_clear()` | `L617:ed_undo_clear()`
- `L623:ed_snap_push()` | `L705:ed_undo_push()` | `L710:ed_undo_pop()` | `L732:ed_redo_pop()` | `L754:ed_insert_char()`
- `L770:ed_enter()` | `L810:ed_backspace()` | `L834:ed_delete()` | `L854:ed_delete_line()` | `L872:ed_dup_line()`
- `L886:is_word_ch()` | `L891:ed_has_sel()` | `L895:ed_sel_bounds()` | `L914:ed_clear_sel()` | `L918:ed_select_all()`
- `L926:ed_delete_sel()` | `L962:ed_copy_sel_or_line()` | `L989:ed_copy_line()` | `L993:ed_cut_line()` | `L1006:ed_paste()`
- `L1034:request_action()` | `L1066:ci_lower_ch()` | `L1072:ci_eq()` | `L1082:fmt_int()` | `L1100:ci_find_in_line()`
- `L1120:ed_find_next()` | `L1159:ed_replace_all()` | `L1241:ed_goto_line()` | `L1254:handle_editor_key()` | `L1485:main()`

## `sdk/apps/paint/main.c` (1095 lines)
- `L86:path_basename()` | `L96:normalize_path()` | `L133:update_title()` | `L141:isqrt_i()` | `L152:hsv_to_rgb24()`
- `L167:build_spectrum()` | `L190:put_px()` | `L195:stamp_brush()` | `L210:draw_line_buf()` | `L223:draw_rect_buf()`
- `L236:draw_circle_buf()` | `L248:flood_fill()` | `L302:clear_canvas_buf()` | `L308:save_undo()` | `L313:do_undo()`
- `L325:start_save_ppm()` | `L352:step_save_ppm()` | `L389:ppm_getc()` | `L398:ppm_read_tok()` | `L424:load_ppm()`
- `L512:tool_btn_y()` | `L519:tool_btn_h()` | `L526:draw_tool_icon()` | `L596:draw_prompt_overlay()` | `L624:redraw_all()`
- `L769:pick_spectrum()` | `L780:start_prompt()` | `L794:main()`

## `sdk/apps/play/main.c` (427 lines)
- `L24:struct wav_info` | `L34:rd16()` | `L38:rd32()` | `L43:parse_wav()` | `L101:base_name()`
- `L109:fmt_mmss()` | `L121:run_cli()` | `L183:run_gui()` | `L395:main()`

## `sdk/apps/settings/main.c` (738 lines)
- `L44:draw_m_logo()` | `L52:fmt_u32()` | `L64:fmt_kb()` | `L75:fmt_mem_kb()` | `L86:fmt_mem_frames()`
- `L97:fmt_uptime()` | `L110:draw_sidebar()` | `L133:draw_appearance()` | `L197:draw_system()` | `L248:draw_keyboard()`
- `L270:draw_storage()` | `L346:play_test_tone()` | `L369:apply_sound_slider()` | `L385:draw_sound()` | `L459:render()`
- `L479:calc_hover()` | `L526:handle_click()` | `L656:main()`

## `sdk/apps/shell/main.c` (2760 lines)
- `L31:struct bg_job` | `L37:struct stage` | `L49:enum sink_kind` | `L56:struct out_sink` | `L66:enum src_kind`
- `L73:struct in_src` | `L105:ci_eq()` | `L115:ci_prefix()` | `L125:ci_has_ext()` | `L133:upper_name()`
- `L142:copy_lfn_comp()` | `L151:shell_path_base()` | `L162:shell_format_prompt()` | `L175:shell_resolve_path()` | `L292:shell_fopen()`
- `L298:is_hd_drv_letter()` | `L302:is_hd_resolved()` | `L306:is_hd_root()` | `L310:shell_is_dir_path()` | `L326:shell_join_dir_base()`
- `L342:trim_inplace()` | `L356:sink_write()` | `L384:sink_puts()` | `L389:sink_printf()` | `L402:sink_flush()`
- `L409:src_read()` | `L431:src_readline()` | `L453:jobs_add()` | `L467:jobs_reap()` | `L485:jobs_remove_pid()`
- `L510:hist_push()` | `L525:hist_get_back()` | `L532:get_console_cols()` | `L570:tab_complete()` | `L701:read_interactive_line()`
- `L877:is_builtin_cmd()` | `L894:ci_strstr()` | `L917:builtin_cat_src()` | `L940:builtin_head_src()` | `L951:builtin_wc_src()`
- `L1797:struct resolved_exec` | `L1805:resolve_external()` | `L1994:expand_vars()` | `L2023:parse_stage()` | `L2109:shell_alloc_pipe()`
- `L2122:shell_close_pipe_both()` | `L2129:run_single_external()` | `L2274:run_pipeline()` | `L2650:run_line_sink()` | `L2686:run_line()`
- `L2690:run_script()` | `L2720:main()`

## `sdk/apps/top/main.c` (517 lines)
- `L22:state_str()` | `L30:state_color()` | `L37:print_snapshot()` | `L74:run_watch()` | `L91:struct top_gui_state`
- `L121:compute_hover_id()` | `L152:fmt_uptime()` | `L339:run_gui()` | `L510:main()`

## `sdk/apps/uikit/main.c` (366 lines)
- `L53:main()`

## `sdk/apps/web/main.c` (1170 lines)
- `L41:struct web_line` | `L48:struct web_link`

## `sdk/apps/xxd/main.c` (110 lines)
- `L17:dump_row()` | `L33:main()`

## `c/mpy_port/syscall.h` (300 lines)
- `L52:struct minios_taskinfo` | `L65:struct minios_stat` | `L70:struct minios_dirent` | `L76:struct minios_sysinfo` | `L81:struct minios_diskinfo`
- `L92:struct minios_canvas_cmd` | `L100:struct minios_canvas_event` | `L109:minios_syscall0()` | `L115:minios_syscall1()` | `L121:minios_syscall2()`
- `L127:minios_syscall3()` | `L138:sys_write_bytes()` | `L142:sys_getchar()` | `L146:sys_ticks_ms()` | `L150:sys_read_file()`
- `L155:sys_spawn()` | `L159:sys_fdc_test()` | `L163:sys_fdc_lock_test()` | `L167:sys_wait()` | `L172:sys_sleep_ms()`
- `L176:sys_yield()` | `L181:sys_exit_status()` | `L188:sys_open_ex()` | `L192:sys_read()` | `L196:sys_write()`
- `L200:sys_seek()` | `L204:sys_close()` | `L208:sys_unlink()` | `L212:sys_brk()` | `L216:sys_stat_file()`
- `L220:sys_readdir_idx()` | `L224:sys_sync_fs()` | `L228:sys_sysinfo()` | `L232:sys_canvas_ctl()` | `L236:sys_canvas_draw()`
- `L240:sys_canvas_event()` | `L244:sys_beep()` | `L248:sys_serial_write()` | `L252:sys_serial_read()` | `L256:sys_poll_ctrl_c()`
- `L260:sys_run_py()` | `L264:sys_getchar_nb()` | `L268:sys_task_info()` | `L272:sys_pipe()` | `L277:sys_rename()`
- `L282:sys_mkdir()` | `L286:sys_rmdir()` | `L290:sys_readdir_path()` | `L295:sys_disk_info_vol()`

## `c/mpy_port/vfs_minios.c` (462 lines)
- `L17:normalize_name()` | `L71:struct _minios_file_obj_t` | `L80:file_check_open()` | `L86:minios_file_read()` | `L110:minios_file_write()`
- `L142:minios_file_ioctl()` | `L167:minios_file_close_method()` | `L177:minios_file_exit()` | `L228:mp_builtin_open()` | `L265:mp_import_stat()`
- `L283:struct _minios_reader_t` | `L287:minios_reader_readbyte()` | `L297:minios_reader_close()` | `L306:mp_lexer_new_from_file()` | `L326:os_listdir()`
- `L358:os_stat_fn()` | `L383:os_unlink_fn()` | `L393:os_mkdir_fn()` | `L403:os_rmdir_fn()` | `L413:os_rename_fn()`
- `L424:os_sync_fn()` | `L431:os_uname_fn()`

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

## `c/minicc/rt/include/minios.h` (442 lines)
- `L97:struct minios_stat` | `L105:struct minios_diskinfo` | `L125:struct minios_dirent` | `L134:struct minios_sysinfo` | `L142:struct minios_rtc`
- `L156:struct minios_taskinfo` | `L167:struct minios_canvas_event` | `L181:struct minios_spawn_req` | `L193:minios_rgb()` | `L199:minios_gray()`
- `L204:minios_rgb32()` | `L281:minios_canvas_wait()` | `L290:minios_klog_read()` | `L299:minios_uptime_us()` | `L308:minios_tsc_khz()`
- `L317:minios_disk_info_vol()` | `L326:minios_last_errno()` | `L349:struct minios_netinfo` | `L362:struct minios_udp_req` | `L374:struct minios_dns_req`
- `L383:struct minios_tcp_req` | `L398:struct minios_audio_info` | `L412:minios_audio_info()` | `L419:minios_audio_config()` | `L426:minios_audio_write()`
- `L433:minios_audio_ctl()`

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

## `c/minicc/rt/include/ui_card.h` (373 lines)
- `L52:ui_theme_sync()` | `L59:ui_is_dark()` | `L60:ui_is_classic()` | `L63:ui_bg()` | `L68:ui_surf()`
- `L73:ui_surf_well()` | `L77:ui_bdr()` | `L82:ui_div()` | `L87:ui_hov()` | `L92:ui_pri()`
- `L97:ui_sec()` | `L102:ui_accent()` | `L107:ui_sel_bg()` | `L112:ui_sel_fg()` | `L117:ui_hit()`
- `L147:ui_bevel()` | `L165:ui_begin_frame()` | `L170:ui_divider()` | `L190:ui_panel()` | `L209:ui_panel_header()`
- `L214:ui_well()` | `L327:ui_statusbar()`

## `c/minicc/rt/include/ui_kit.h` (1728 lines)
- `L19:ui_bevel_thin()` | `L32:ui_arrow()` | `L57:ui_checkmark()` | `L68:ui_groupbox()` | `L93:ui_toolbar()`
- `L106:ui_label()` | `L110:ui_label_sec()` | `L149:struct UiCtx` | `L180:ui_ctx_init()` | `L188:ui_ctx_next_key()`
- `L202:ui_ctx_event()` | `L261:ui_ctx_begin_frame()` | `L269:ui_ctx_end_frame()` | `L282:ui_ctx_can_interact()` | `L1000:ui_fmt_i32()`
- `L1469:struct UiFileDlg` | `L1482:ui_file_dlg_reload()` | `L1519:ui_file_dlg_open()` | `L1558:ui_file_dlg_build_path()` | `L1574:ui_file_dlg_draw()`

## `c/minicc/rt/include/unistd.h` (22 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/wchar.h` (64 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/wctype.h` (48 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/rt_syscall.h` (397 lines)
- `L72:struct minios_taskinfo` | `L83:struct minios_stat` | `L91:struct minios_diskinfo` | `L111:struct minios_dirent` | `L120:struct minios_sysinfo`
- `L128:struct minios_rtc` | `L142:struct minios_spawn_req` | `L153:struct minios_canvas_cmd` | `L163:struct minios_canvas_event` | `L173:minios_syscall0()`
- `L179:minios_syscall1()` | `L188:minios_syscall2()` | `L207:sys_write_bytes()` | `L211:sys_getchar()` | `L215:sys_ticks_ms()`
- `L219:sys_read_file()` | `L224:sys_spawn()` | `L237:sys_wait()` | `L242:sys_sleep_ms()` | `L246:sys_yield()`
- `L251:sys_exit_status()` | `L257:sys_open_ex()` | `L261:sys_read()` | `L266:sys_write()` | `L271:sys_seek()`
- `L276:sys_close()` | `L280:sys_unlink()` | `L284:sys_brk()` | `L288:sys_stat_file()` | `L293:sys_readdir_idx()`
- `L297:sys_sync_fs()` | `L301:sys_sysinfo()` | `L305:sys_canvas_ctl()` | `L309:sys_canvas_draw()` | `L313:sys_canvas_event()`
- `L317:sys_beep()` | `L321:sys_serial_write()` | `L325:sys_serial_read()` | `L329:sys_poll_ctrl_c()` | `L333:sys_run_py()`
- `L337:sys_getchar_nb()` | `L341:sys_task_info()` | `L345:sys_pipe()` | `L350:sys_signal()` | `L354:sys_proc_ctl()`
- `L358:sys_sys_ctl()` | `L362:sys_rtc_get()` | `L366:sys_last_errno()` | `L370:sys_spawn_ex()` | `L374:sys_rename()`
- `L379:sys_mkdir()` | `L383:sys_rmdir()` | `L393:sys_disk_info()`

## `c/minicc/rt/rt_minios.c` (412 lines)
- `L11:minios_ticks_ms()` | `L15:minios_sleep_ms()` | `L19:minios_spawn()` | `L25:minios_spawn_args()` | `L35:minios_wait()`
- `L39:minios_serial_write()` | `L45:minios_serial_read()` | `L51:minios_beep()` | `L55:minios_sync()` | `L59:minios_getchar_nb()`
- `L63:rt_canvas_cmd()` | `L67:minios_canvas_open()` | `L73:minios_canvas_close()` | `L77:minios_canvas_clear()` | `L85:minios_canvas_pixel()`
- `L95:minios_canvas_rect()` | `L107:minios_canvas_line()` | `L119:minios_canvas_box()` | `L131:minios_canvas_circle()` | `L143:minios_canvas_text()`
- `L155:minios_canvas_batch()` | `L159:minios_canvas_present()` | `L163:minios_canvas_event()` | `L169:minios_canvas_size()` | `L185:minios_screen_size()`
- `L201:minios_canvas_blit()` | `L218:minios_canvas_blit32()` | `L235:minios_canvas_capture()` | `L239:minios_canvas_config()` | `L249:minios_canvas_set_title()`
- `L255:minios_clip_set()` | `L264:minios_clip_get()` | `L273:minios_yield()` | `L277:minios_abi_version()` | `L281:minios_getpid()`
- `L285:minios_get_console()` | `L289:minios_kill()` | `L293:minios_stop()` | `L297:minios_cont()` | `L301:minios_reboot()`
- `L305:minios_halt()` | `L309:minios_shutdown()` | `L313:minios_theme()` | `L317:minios_get_theme()` | `L321:minios_open_win()`
- `L325:minios_new_console()` | `L329:minios_console_size()` | `L340:minios_kdiag()` | `L346:minios_rtc_get()` | `L352:minios_spawn_ex()`
- `L358:minios_stat()` | `L364:minios_readdir()` | `L370:minios_mkdir()` | `L376:minios_rmdir()` | `L382:minios_readdir_path()`
- `L388:minios_disk_info()` | `L394:minios_sysinfo()` | `L400:minios_task_list()` | `L406:minios_pipe()` | `L410:minios_poll_ctrl_c()`

## `c/minicc/src/codegen_internal.h` (233 lines)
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

## `c/minicc/src/asm_x86.c` (4414 lines)
- `L35:struct AOp` | `L51:struct AsmLabel` | `L60:struct AsmFix` | `L74:struct AsmEqu` | `L80:struct AsmTopSym`
- `L88:struct AsmCtx` | `L248:struct AsmExpr`

## `c/minicc/src/codegen_atomic.c` (951 lines)
- `L26:at_push_eax()` | `L27:at_pop_eax()` | `L28:at_pop_ecx()` | `L29:at_push_edx()` | `L30:at_pop_edx()`
- `L38:at_mov_ecx_eax()` | `L39:at_mov_edx_eax()` | `L40:at_mov_ecx_edx()` | `L41:at_mov_ebx_eax()` | `L42:at_mov_eax_ebx()`
- `L43:at_mov_edx_ecx()` | `L44:at_mov_edi_eax()` | `L45:at_mov_esi_eax()` | `L47:at_xor_eax_eax()` | `L48:at_xor_edx_edx()`
- `L49:at_xor_ebx_ebx()` | `L50:at_xor_ecx_ecx()` | `L75:at_push_ebx()` | `L76:at_push_esi()` | `L77:at_push_edi()`
- `L78:at_pop_ebx()` | `L79:at_pop_esi()` | `L80:at_pop_edi()`

## `c/minicc/src/codegen_bitint.c` (1156 lines)
- (no top-level definitions parsed)

## `c/minicc/src/codegen_fp.c` (1939 lines)
- `L71:fp_fld_dword_esp()` | `L72:fp_fld_qword_esp()` | `L73:fp_fstp_dword_esp()` | `L74:fp_fstp_qword_esp()` | `L75:fp_fild_dword_esp()`
- `L76:fp_fild_qword_esp()` | `L77:fp_fistp_dword_esp()` | `L78:fp_fistp_qword_esp()` | `L79:fp_fnstcw_esp()` | `L80:fp_fldcw_esp()`
- `L81:fp_fadd_qword_esp()` | `L82:fp_fmul_qword_esp()` | `L83:fp_fsubr_qword_esp()` | `L84:fp_fdivr_qword_esp()` | `L202:fp_drop()`
- `L203:fp_fchs()` | `L204:fp_fldz()` | `L205:fp_fld1()` | `L206:fp_fucompp()` | `L207:fp_fnstsw_ax()`
- `L208:fp_sahf()` | `L985:cx_fld_ebp()` | `L986:cx_fstp_ebp()` | `L987:cx_fld_eax()` | `L988:cx_fstp_eax()`
- `L989:cx_fstp_ecx()`

## `c/minicc/src/codegen_i64.c` (932 lines)
- (no top-level definitions parsed)

## `c/minicc/src/codegen_x86.c` (5057 lines)
- `L27:struct CgName` | `L34:struct CgAddr` | `L42:struct CgCase` | `L265:emit_push_eax()` | `L266:emit_pop_eax()`
- `L267:emit_push_esi()` | `L268:emit_pop_esi()` | `L269:emit_push_edi()` | `L270:emit_pop_edi()` | `L271:emit_pop_ecx()`
- `L272:emit_pop_edx()` | `L298:emit_cdq()`

## `c/minicc/src/consteval.c` (1679 lines)
- `L24:struct CeRef`

## `c/minicc/src/emit_ump1.c` (1044 lines)
- `L378:struct CgElfSym` | `L387:struct CgElfSymTab`

## `c/minicc/src/lexer.c` (2201 lines)
- `L753:struct Lexer`

## `c/minicc/src/main.c` (498 lines)
- (no top-level definitions parsed)

## `c/minicc/src/parser.c` (8297 lines)
- `L21:struct Scope` | `L27:struct ParamDecl` | `L38:enum DeclKind` | `L46:struct Decl` | `L62:struct Parser`
- `L83:struct Attrs` | `L96:struct DeclSpec` | `L1725:struct MemberNameEnt` | `L2256:struct EnumRec` | `L4561:struct InitLevel`

## `c/minicc/src/preproc.c` (4195 lines)
- `L32:struct Cond` | `L460:struct IfEval` | `L492:struct IfVal` | `L1768:struct EmbedParams` | `L2655:struct MacroSave`
- `L3145:struct AsmMacro` | `L3546:struct AsmEval`
