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

## `c/gui.h` (121 lines)
- `L43:struct gui_canvas_cmd` | `L63:struct gui_canvas_cfg` | `L67:struct gui_canvas_event` | `L107:struct kernel_rtc`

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

## `c/gui.c` (6148 lines)
- `L114:struct console` | `L135:struct window` | `L149:struct canvas_state` | `L172:list_show()` | `L181:list_count()`
- `L188:list_first()` | `L194:list_step()` | `L210:list_height()` | `L219:list_y()` | `L243:gui_font8_glyph()`
- `L322:perf_tsc()` | `L328:perf_reset()` | `L369:outb()` | `L424:set_palette()` | `L465:damage_lock()`
- `L471:damage_unlock()` | `L475:mark_bounds()` | `L481:mark_rect()` | `L493:mark_window()` | `L497:mark_taskbar()`
- `L501:first_console_row()` | `L505:mark_console_rect()` | `L511:mark_cells()` | `L522:mark_clock_rect()` | `L529:clip_full()`
- `L543:clip_set()` | `L564:fill_rect()` | `L597:fill_rect32()` | `L617:blend_rect32()` | `L646:draw_char()`
- `L694:text()` | `L703:text_clip()` | `L713:is_pressed()` | `L717:stroke_rect()` | `L726:draw_card()`
- `L731:draw_shadow()` | `L753:draw_minios_logo()` | `L768:raise_box_col()` | `L777:sunken_box()` | `L786:classic_bevel()`
- `L809:copy_span()` | `L829:blit_rect()` | `L861:two_digits()` | `L866:update_clock()` | `L895:make_uptime()`
- `L911:send_to_back()` | `L924:bring_front()` | `L942:focus_window()` | `L956:gui_focused_console()` | `L961:gui_runtime_keyboard_wanted()`
- `L972:canvas_slot_for_window()` | `L979:canvas_slot_for_owner()` | `L986:__attribute__()` | `L993:canvas_alloc_slot()` | `L1015:canvas_current_slot()`
- `L1023:gui_canvas_keyboard()` | `L1030:gui_canvas_is_open()` | `L1037:gui_canvas_capture()` | `L1043:focus_fallback()` | `L1054:hide_window()`
- `L1065:minimize_window()` | `L1079:gui_irq_save()` | `L1085:gui_irq_restore()` | `L1089:win_tables_grow()` | `L1124:win_add()`
- `L1138:canvas_tables_grow()` | `L1165:init_windows()` | `L1255:term_phys()` | `L1266:sel_normalize()` | `L1289:sel_clear()`
- `L1300:term_copy_selection()` | `L1336:term_copy_line()` | `L1352:term_paste()` | `L1364:gui_console_on_input()` | `L1382:line_len()`
- `L1390:term_clear()` | `L1413:term_newline()` | `L1461:term_scroll_by()` | `L1490:scrollbar_hit()` | `L1500:scrollbar_set_from_y()`
- `L1520:scrollbar_draw()` | `L1536:term_attr_put()` | `L1543:term_sgr()` | `L1578:term_ansi_final()` | `L1673:term_putc_mode()`
- `L1762:term_putc()` | `L1766:term_puts()` | `L1776:gui_theme()` | `L1796:term_u32()` | `L1811:term_init()`
- `L1821:streq()` | `L1829:starts_with()` | `L1837:launch_python()` | `L1879:gui_request_py()` | `L1889:gui_run_pending_py()`
- `L1902:py_stats()` | `L1921:term_attrs_grow()` | `L1952:console_tables_grow()` | `L1980:console_index_for_window()` | `L1994:gui_new_console()`
- `L2051:gui_console_new()` | `L2064:gui_shell_boot()` | `L2079:gui_shell_poll()` | `L2115:gui_shell_exec()` | `L2152:gui_open_syswin()`
- `L2219:gui_console_size()` | `L2244:gui_kdiag()` | `L2549:taskbar_button()` | `L2588:draw_icons()` | `L2602:gui_selftest()`
- `L2620:gui_desktop_theme()` | `L2627:gui_get_desktop_theme()` | `L2631:draw_desktop()` | `L2669:taskbar_show()` | `L2675:taskbar_label()`
- `L2727:title_icon_col()` | `L2777:taskbar_dynamic_hit()` | `L2815:vol_w()` | `L2816:vol_h()` | `L2817:vol_x()`
- `L2818:vol_y()` | `L2820:mark_vol_area()` | `L2825:draw_speaker_icon()` | `L2844:vol_apply_from_x()` | `L2856:draw_taskbar()`
- `L3003:window_frame()` | `L3106:draw_console()` | `L3160:canvas_content_x()` | `L3163:canvas_content_y()` | `L3166:canvas_content_w()`
- `L3169:canvas_content_h()` | `L3173:draw_canvas()` | `L3226:draw_menu()` | `L3327:draw_list()` | `L3399:draw_vol_popup()`
- `L3476:cursor_set()` | `L3491:cursor_draw_art()` | `L3535:ctx_label()` | `L3543:ctx_height()` | `L3547:open_context()`
- `L3573:activate_context()` | `L3602:draw_context()` | `L3649:canvas_col32()` | `L3652:canvas_col8()` | `L3660:canvas_buf_pages_for()`
- `L3665:canvas_ensure_buf()` | `L3742:canvas_mark_screen()` | `L3763:canvas_publish_now()` | `L3772:canvas_circle()` | `L3808:canvas_pixel()`
- `L3820:canvas_push_event()` | `L3838:gui_canvas_has_event()` | `L3844:gui_canvas_w()` | `L3850:gui_canvas_h()` | `L3856:canvas_rect()`
- `L3925:canvas_line_clip()` | `L3977:canvas_line()` | `L4001:gui_canvas_open()` | `L4046:gui_canvas_config()` | `L4124:gui_canvas_set_title()`
- `L4140:gui_clip_set()` | `L4152:gui_clip_get()` | `L4164:gui_canvas_release_owner()` | `L4187:gui_canvas_close()` | `L4211:gui_canvas_batch()`
- `L4233:gui_canvas_present()` | `L4284:gui_canvas_cmd()` | `L4433:gui_canvas_event()` | `L4445:gui_alloc_fb()` | `L4474:rect_nonempty()`
- `L4478:window_zpos()` | `L4485:mark_icon_area()` | `L4490:is_taskbar_hit()` | `L4496:mark_hover_hit()` | `L4513:mark_pressed_button()`
- `L4519:resize_cursor_shape()` | `L4527:cursor_shape_at()` | `L4538:mark_snap_edges()` | `L4556:mark_menu_area()` | `L4560:mark_list_area()`
- `L4565:mark_context_area()` | `L4571:observe_memory()` | `L4591:observe_clock()` | `L4607:observe_caret()` | `L4638:gui_observe()`
- `L4858:gui_compose_rect()` | `L4912:gui_redraw()` | `L4962:gui_dirty_pending()` | `L4966:gui_mark_dirty()` | `L4970:gui_mark_cursor_dirty()`
- `L4974:gui_mark_focus_console_dirty()` | `L4980:gui_mark_clock_dirty()` | `L4984:gui_flush()` | `L4991:inside()` | `L4995:hit_test()`
- `L5139:gui_toggle_maximize()` | `L5186:start_drag()` | `L5207:drag_move()` | `L5228:resize_move()` | `L5304:sync_console_layout()`
- `L5329:__attribute__()` | `L5357:draw_snap_preview()` | `L5373:taskbar_window()` | `L5380:activate_hit()` | `L5484:gui_mouse_wheel()`
- `L5520:gui_mouse_event()` | `L5902:gui_key_ex()` | `L5973:gui_key()` | `L5977:gui_cycle_window()` | `L5992:gui_special()`
- `L6052:gui_sys_write()` | `L6058:gui_prompt_console()` | `L6064:gui_sys_print()` | `L6070:gui_sys_write_console()` | `L6078:gui_sys_print_console()`
- `L6086:gui_init()`

## `c/kernel.c` (9841 lines)
- `L33:memcpy()` | `L39:memmove()` | `L50:memset()` | `L75:hd_vol_index()` | `L85:is_hd_path()`
- `L88:strip_c_drive()` | `L96:path_basename()` | `L106:copy_cstr()` | `L147:kernel_kbd_resize()` | `L197:gui_special_push()`
- `L205:gui_special_pop()` | `L233:struct k_mouse_ev` | `L243:mouse_q_push()` | `L268:mouse_wheel_pop()` | `L276:mouse_q_pop()`
- `L293:inb()` | `L299:outb()` | `L303:io_wait()` | `L307:wrmsr()` | `L311:rdmsr()`
- `L315:cpu_has_mtrr()` | `L321:cpu_max_phys_mask_hi()` | `L339:mtrr_wc_4m()` | `L380:serial_init()` | `L396:klog_putc()`
- `L403:serial_putc_raw()` | `L410:serial_putc()` | `L415:serial_puts()` | `L420:serial_getc()` | `L430:interrupts_on()`
- `L434:machine_halt()` | `L439:outw()` | `L443:machine_reboot()` | `L448:machine_shutdown()` | `L457:rtc_cmos_read()`
- `L462:rtc_bcd_to_bin()` | `L466:kernel_rtc_read()` | `L542:kmalloc()` | `L554:kbc_wait_input()` | `L565:kbc_wait_output()`
- `L576:kbc_cmd()` | `L581:kbc_data()` | `L586:kbc_read()` | `L592:kbc_flush()` | `L600:mouse_send()`
- `L605:mouse_init()` | `L682:kbd_layout_name()` | `L689:kernel_keymap_set()` | `L710:kernel_keymap_name()` | `L714:kbd_base_char()`
- `L760:kbd_shift_char()` | `L783:key_debug_byte()` | `L791:kernel_key_debug_toggle()` | `L797:keyboard_led_sync()` | `L806:kernel_keyboard_led_poll()`
- `L834:kernel_kbd_inject()` | `L851:kbd_push()` | `L904:shift_char()` | `L922:keyboard_scancode()` | `L1145:mouse_byte()`
- `L1186:irq1_handler()` | `L1198:irq5_handler()` | `L1203:irq6_handler()` | `L1212:irq12_handler()` | `L1226:kernel_inject_scancode()`
- `L1232:kernel_inject_mouse()` | `L1253:struct idt_entry` | `L1261:struct idt_ptr` | `L1287:idt_set_flags()` | `L1295:idt_set()`
- `L1299:idt_set_task_gate()` | `L1311:gui_poll_runtime()` | `L1353:irq0_handler()` | `L1362:pic_remap()` | `L1376:pit_init()`
- `L1390:udiv64_32()` | `L1402:rdtsc64()` | `L1408:cpu_has_tsc()` | `L1422:clock_init()` | `L1463:kernel_uptime_us()`
- `L1489:kernel_udelay()` | `L1495:interrupts_setup()` | `L1520:struct gdt_entry` | `L1529:struct gdt_ptr_t` | `L1534:struct tss_entry`
- `L1564:struct vbe_boot_info` | `L1574:struct vbe2_boot_info` | `L1586:gdt_set()` | `L1595:gdt_install()` | `L1684:init_shared_pae_pds()`
- `L1702:enable_pae()` | `L1710:paging_install()` | `L1754:struct pack_header` | `L1760:struct pack_entry` | `L1774:upper_char()`
- `L1780:pack_init()` | `L1799:pack_name_eq()` | `L1813:pack_find()` | `L1823:list_programs()` | `L1848:struct fs_header`
- `L1854:struct fs_entry` | `L1871:struct mram_boot_info` | `L1885:mram_no_floppy()` | `L1889:minifs_read_sector()` | `L1906:fs_name_eq()`
- `L1920:fs_load_dir()` | `L1941:list_disk_files()` | `L1977:struct module_header` | `L1996:struct mex1_header` | `L2015:struct minios_spawn_req`
- `L2025:struct minios_api` | `L2036:fs_load_file_to_locked()` | `L2065:fs_load_file_to_raw()` | `L2092:fs_load_file_to()` | `L2101:module_puts()`
- `L2105:module_write()` | `L2109:module_putc()` | `L2116:module_ticks_ms()` | `L2122:run_module()` | `L2206:struct task`
- `L2285:task_set_errno()` | `L2290:task_get_errno()` | `L2298:module_getchar()` | `L2368:struct shared_ro_slot` | `L2382:wake_fdc_tasks()`
- `L2392:kernel_fdc_wake()` | `L2412:kmutex_wake_waiter()` | `L2422:kmutex_lock()` | `L2466:kmutex_trylock()` | `L2481:kmutex_unlock()`
- `L2501:kmutex_release_owner()` | `L2513:kmutex_release_task_all()` | `L2518:kernel_fdc_trace()` | `L2519:kernel_fdc_owner()` | `L2520:kernel_fdc_contends()`
- `L2521:kernel_fdc_lock()` | `L2522:kernel_fdc_unlock()` | `L2523:kernel_fdc_release_owner()` | `L2525:kernel_ata_lock()` | `L2526:kernel_ata_unlock()`
- `L2532:kernel_mod_lock()` | `L2533:kernel_mod_unlock()` | `L2535:kernel_net_lock()` | `L2536:kernel_net_trylock()` | `L2537:kernel_net_unlock()`
- `L2539:kernel_net_idle()` | `L2555:kernel_fdc_wait()` | `L2579:wake_kbd_tasks()` | `L2591:fpu_task_default()` | `L2601:kernel_current_pid()`
- `L2607:kernel_task_console()` | `L2613:current_console_id()` | `L2621:scheduler_active_now()` | `L2625:kernel_runtime_busy()` | `L2631:kernel_console_has_live()`
- `L2635:console_has_live_task()` | `L2645:struct fd_entry` | `L2665:struct kpipe` | `L2675:struct ramfile` | `L2705:set_cr3()`
- `L2709:frame_invlpg()` | `L2713:direct_ptr()` | `L2720:kmap_page()` | `L2744:kunmap_page()` | `L2756:frame_init()`
- `L2865:kernel_mem_fail_after()` | `L2867:frame_alloc_from64()` | `L2913:frame_alloc_pages()` | `L2922:frame_alloc_any_pages()` | `L2931:frame_alloc_low_pages()`
- `L2936:frame_free_pages64()` | `L2962:frame_free_pages()` | `L2966:frame_zero64()` | `L2983:frame_zero()` | `L2987:kernel_free_frames()`
- `L2991:kernel_total_frames()` | `L2997:kernel_mmio_map()` | `L3017:kernel_dma_alloc_low()` | `L3031:kernel_ticks()` | `L3037:kernel_mem_selftest()`
- `L3160:kernel_alloc_pages_zero()` | `L3168:kernel_free_pages_ptr()` | `L3180:kernel_alloc_low_pages_zero()` | `L3188:task_system_init()` | `L3230:task_free_heap()`
- `L3242:__attribute__()` | `L3286:task_tables_grow()` | `L3307:task_tables_init()` | `L3313:task_alloc_slot()` | `L3327:user_pte_ptr()`
- `L3339:user_pte_get()` | `L3344:user_write_u8()` | `L3356:user_write_u32()` | `L3368:user_ensure_table()` | `L3383:user_map_page()`
- `L3396:user_unmap_page()` | `L3409:user_maybe_free_table()` | `L3429:free_user_range()` | `L3438:user_free_tables()` | `L3453:task_fill_pd()`
- `L3471:vbe_init()` | `L3554:task_init_kernel_context()` | `L3565:task_set_name()` | `L3574:task_guard_pte()` | `L3588:task_alloc_runtime()`
- `L3602:task_create()` | `L3945:task_create_big()` | `L3958:start_tasks()` | `L3963:sched_init_task0()` | `L3983:next_ready()`
- `L4007:sched_switch()` | `L4029:module_wait_key()` | `L4043:sched_block_current()` | `L4059:kernel_task0_fdc_blocks()` | `L4063:sched_yield()`
- `L4089:__attribute__()` | `L4102:task_free_frames()` | `L4175:task_reap_done()` | `L4190:find_pid()` | `L4198:wake_parent()`
- `L4232:irq_save_flags()` | `L4238:irq_restore_flags()` | `L4242:task0_wanted()` | `L4254:sched_timer_tick()` | `L4315:task_yield()`
- `L4323:task_release_io_owners()` | `L4331:task_exit()` | `L4367:bsod_putc()` | `L4405:bsod_puts()` | `L4410:bsod_hex()`
- `L4419:crash_disk_dump()` | `L4478:bsod_phys_ptr()` | `L4484:bsod_page_present()` | `L4501:bsod_show()` | `L4597:bsod_entry()`
- `L4601:exception_handler()` | `L4613:ps_str()` | `L4619:ps_u32w()` | `L4638:ps_strw()` | `L4649:task_ps()`
- `L4703:kernel_task_cpu()` | `L4708:task_signal_pid()` | `L4757:console_fg_slot()` | `L4779:kernel_console_has_fg_child()` | `L4789:kernel_console_has_shell()`
- `L4799:console_has_killable_fg_child()` | `L4804:console_kill_fg_child()` | `L4816:task_signal_console()` | `L4835:task_kill_pid()` | `L4884:kernel_kill_console_task()`
- `L4891:task_stop_pid()` | `L4917:task_bg_pid()` | `L5027:image_is_ump1()` | `L5031:ump1_header_ok()` | `L5037:image_is_mex1()`
- `L5042:mex1_header_ok()` | `L5130:name_is_py()` | `L5138:task_spawn_user()` | `L5228:task_spawn_args()` | `L5250:task_wait_block()`
- `L5289:adopt_children()` | `L5297:task_sleep_block()` | `L5308:kernel_wake_canvas_owner()` | `L5324:task_canvas_wait_block()` | `L5345:run_pack_program()`
- `L5370:run_task_demo()` | `L5446:struct warm_module` | `L5460:warm_name_eq()` | `L5474:warm_find()` | `L5482:warm_store()`
- `L5508:warm_copy()` | `L5515:warm_cache_eligible()` | `L5524:stage_module_for_spawn()` | `L5565:stage_and_create()` | `L5576:kernel_spawn_shell()`
- `L5608:kernel_spawn_desktop()` | `L5710:run_two_python()` | `L5752:run_three_python()` | `L5797:run_four_python()` | `L5839:run_n_python()`
- `L5888:run_user_module()` | `L5892:run_user_module_args()` | `L5896:exec_file_args()` | `L5935:exec_disk()` | `L5939:name16_eq()`
- `L5953:wake_pipe_tasks()` | `L5965:pipe_free()` | `L5979:pipe_close_write()` | `L5989:pipe_close_read()` | `L5999:pipe_reset()`
- `L6015:pipe_may_use()` | `L6032:kernel_pipe_alloc()` | `L6039:pipe_write()` | `L6061:pipe_read()` | `L6083:pipe_wait_ready()`
- `L6091:pipe_release_task()` | `L6156:pipe_block_op()` | `L6185:kernel_pipe_abort()` | `L6193:kernel_pipe_bind_console()` | `L6214:ramfiles_grow()`
- `L6231:ramfile_ensure_pages()` | `L6252:ramfile_find()` | `L6260:ramfile_free_from()` | `L6277:ramfile_rw()` | `L6360:vfs_file_exists()`
- `L6391:ramfile_create()` | `L6421:ramfile_delete()` | `L6439:make_demo_script()` | `L6464:prepare_long_script()` | `L6486:run_demo_n()`
- `L6499:make_cpu_script()` | `L6518:prepare_cpu_scripts()` | `L6522:make_pipe_script()` | `L6540:prepare_pipe_scripts()` | `L6563:prepare_gc_script()`
- `L6572:prepare_regress_scripts()` | `L6631:prepare_lockhold_script()` | `L6639:prepare_locktest_script()` | `L6647:prepare_fdctest_script()` | `L6655:prepare_disk_script()`
- `L6665:prepare_proc_scripts()` | `L6693:prepare_full_scripts()` | `L6717:run_four_demo()` | `L6721:serial_upload_file()` | `L6783:serial_u32_buf()`
- `L6795:serial_hex_buf()` | `L6805:serial_upload_binary()` | `L6882:serial_download_file()` | `L6904:serial_info()` | `L6908:serial_u32()`
- `L6916:serial_selftest_result()` | `L6920:serial_metrics()` | `L6940:struct savefs_entry` | `L6947:struct savefs_header` | `L6957:crc32_bytes()`
- `L6966:crc32_finish()` | `L6977:save3_read_header()` | `L6986:save3_check()` | `L7007:save3_load()` | `L7042:savefs_sync_locked()`
- `L7118:savefs_sync()` | `L7128:savefs_restore()` | `L7189:sync_savefs()` | `L7200:kernel_pipe_reset()` | `L7204:kernel_pipe_ls()`
- `L7239:list_ram_files()` | `L7267:fd_alloc_slot()` | `L7277:fd_open()` | `L7302:fd_open_ex()` | `L7327:fd_read()`
- `L7341:fd_write()` | `L7359:struct user_sysinfo` | `L7369:struct user_canvas_event` | `L7378:struct user_stat` | `L7383:struct user_dirent`
- `L7389:struct user_taskinfo` | `L7397:struct user_diskinfo` | `L7408:sys_readdir()` | `L7454:vfs_c_open_ro()` | `L7491:vfs_c_open_ex()`
- `L7546:vfs_c_read()` | `L7592:vfs_c_write()` | `L7618:vfs_c_seek()` | `L7638:vfs_c_close()` | `L7643:vfs_c_stat()`
- `L7675:vfs_c_unlink()` | `L7691:vfs_c_rename()` | `L7723:vfs_c_mkdir()` | `L7729:vfs_c_rmdir()` | `L7735:vfs_c_readdir()`
- `L7760:vfs_fat32_open_common()` | `L7787:vfs_fat32_open_ro()` | `L7792:vfs_fat32_open_ex()` | `L7797:vfs_fat32_read()` | `L7815:vfs_fat32_write()`
- `L7833:vfs_fat32_seek()` | `L7842:vfs_fat32_close()` | `L7863:vfs_fat32_stat()` | `L7888:vfs_fat32_unlink()` | `L7909:vfs_fat32_rename()`
- `L7930:vfs_fat32_mkdir()` | `L7951:vfs_fat32_rmdir()` | `L7972:vfs_fat32_readdir()` | `L8013:sys_stat()` | `L8027:kernel_unlink_gui()`
- `L8031:kernel_readdir_gui()` | `L8046:pc_beep()` | `L8062:brk_invlpg()` | `L8066:task_brk()` | `L8113:fd_unlink()`
- `L8125:fd_rename()` | `L8147:fd_seek()` | `L8157:fd_close()` | `L8170:user_page_present()` | `L8184:user_page_writable()`
- `L8198:user_ptr_ok()` | `L8210:user_ptr_writable()` | `L8222:user_str_ok()` | `L8235:copy_from_user()` | `L8247:copy_to_user()`
- `L8259:copy_str_from_user()` | `L8266:struct user_netinfo` | `L8279:struct user_udp_req` | `L8291:struct user_dns_req` | `L8300:struct user_tcp_req`
- `L8315:sys_print()` | `L8339:sys_exit_now()` | `L8349:sys_yield_now()` | `L8357:sys_write_console()` | `L8382:sys_getchar()`
- `L8387:sys_ticks_ms()` | `L8392:sys_load_file()` | `L8410:sys_spawn_user()` | `L8419:sys_wait()` | `L8426:sys_sleep()`
- `L8431:sys_exit_code()` | `L8438:sys_fd_open()` | `L8447:sys_fd_read()` | `L8458:sys_fd_close()` | `L8463:sys_fd_seek()`
- `L8470:sys_fd_open_ex()` | `L8480:sys_fd_write()` | `L8491:sys_fd_unlink()` | `L8500:sys_spawn_args()` | `L8512:sys_brk_call()`
- `L8517:sys_stat_call()` | `L8528:sys_readdir_call()` | `L8538:sys_sync_call()` | `L8555:sys_sysinfo_call()` | `L8573:sys_canvas()`
- `L8629:sys_canvas_cmd()` | `L8645:sys_canvas_event()` | `L8667:sys_hw_io()` | `L8740:sys_poll_ctrl_c()` | `L8768:sys_req_py()`
- `L8779:sys_poll_key()` | `L8803:sys_task_list()` | `L8834:sys_pipe_call()` | `L8921:sys_sig_call()` | `L8942:sys_fdc_wait_call()`
- `L8953:sys_fdc_lock_wait_call()` | `L8969:sys_proc_ctl()` | `L8992:sys_sys_ctl()` | `L9087:sys_spawn_ex()` | `L9162:sys_rename_call()`
- `L9172:sys_mkdir_call()` | `L9191:sys_rmdir_call()` | `L9210:sys_readdir_path()` | `L9239:fill_disk_info()` | `L9270:sys_disk_info()`
- `L9278:sys_net()` | `L9563:syscall_handler()` | `L9583:disk_test()` | `L9595:enter_ring3_demo()` | `L9608:cpu_vendor()`
- `L9629:kernel_protections_on()` | `L9640:df_tss_init()` | `L9659:kmain()`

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

## `sdk/include/minios.h` (434 lines)
- `L89:struct minios_stat` | `L97:struct minios_diskinfo` | `L117:struct minios_dirent` | `L126:struct minios_sysinfo` | `L134:struct minios_rtc`
- `L148:struct minios_taskinfo` | `L159:struct minios_canvas_event` | `L173:struct minios_spawn_req` | `L185:minios_rgb()` | `L191:minios_gray()`
- `L196:minios_rgb32()` | `L273:minios_canvas_wait()` | `L282:minios_klog_read()` | `L291:minios_uptime_us()` | `L300:minios_tsc_khz()`
- `L309:minios_disk_info_vol()` | `L318:minios_last_errno()` | `L341:struct minios_netinfo` | `L354:struct minios_udp_req` | `L366:struct minios_dns_req`
- `L375:struct minios_tcp_req` | `L390:struct minios_audio_info` | `L404:minios_audio_info()` | `L411:minios_audio_config()` | `L418:minios_audio_write()`
- `L425:minios_audio_ctl()`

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

## `c/minicc/rt/include/minios.h` (434 lines)
- `L89:struct minios_stat` | `L97:struct minios_diskinfo` | `L117:struct minios_dirent` | `L126:struct minios_sysinfo` | `L134:struct minios_rtc`
- `L148:struct minios_taskinfo` | `L159:struct minios_canvas_event` | `L173:struct minios_spawn_req` | `L185:minios_rgb()` | `L191:minios_gray()`
- `L196:minios_rgb32()` | `L273:minios_canvas_wait()` | `L282:minios_klog_read()` | `L291:minios_uptime_us()` | `L300:minios_tsc_khz()`
- `L309:minios_disk_info_vol()` | `L318:minios_last_errno()` | `L341:struct minios_netinfo` | `L354:struct minios_udp_req` | `L366:struct minios_dns_req`
- `L375:struct minios_tcp_req` | `L390:struct minios_audio_info` | `L404:minios_audio_info()` | `L411:minios_audio_config()` | `L418:minios_audio_write()`
- `L425:minios_audio_ctl()`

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

## `c/minicc/src/codegen_internal.h` (210 lines)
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

## `c/minicc/src/asm_x86.c` (4413 lines)
- `L35:struct AOp` | `L51:struct AsmLabel` | `L60:struct AsmFix` | `L74:struct AsmEqu` | `L80:struct AsmTopSym`
- `L88:struct AsmCtx` | `L248:struct AsmExpr`

## `c/minicc/src/codegen_atomic.c` (921 lines)
- `L26:at_push_eax()` | `L27:at_pop_eax()` | `L28:at_pop_ecx()` | `L29:at_push_edx()` | `L30:at_pop_edx()`
- `L38:at_mov_ecx_eax()` | `L39:at_mov_edx_eax()` | `L40:at_mov_ecx_edx()` | `L41:at_mov_ebx_eax()` | `L42:at_mov_eax_ebx()`
- `L43:at_mov_edx_ecx()` | `L44:at_mov_edi_eax()` | `L45:at_mov_esi_eax()` | `L47:at_xor_eax_eax()` | `L48:at_xor_edx_edx()`
- `L49:at_xor_ebx_ebx()` | `L50:at_xor_ecx_ecx()` | `L75:at_push_ebx()` | `L76:at_push_esi()` | `L77:at_push_edi()`
- `L78:at_pop_ebx()` | `L79:at_pop_esi()` | `L80:at_pop_edi()`

## `c/minicc/src/codegen_bitint.c` (886 lines)
- (no top-level definitions parsed)

## `c/minicc/src/codegen_fp.c` (1796 lines)
- `L71:fp_fld_dword_esp()` | `L72:fp_fld_qword_esp()` | `L73:fp_fstp_dword_esp()` | `L74:fp_fstp_qword_esp()` | `L75:fp_fild_dword_esp()`
- `L76:fp_fild_qword_esp()` | `L77:fp_fistp_dword_esp()` | `L78:fp_fistp_qword_esp()` | `L79:fp_fnstcw_esp()` | `L80:fp_fldcw_esp()`
- `L81:fp_fadd_qword_esp()` | `L82:fp_fmul_qword_esp()` | `L83:fp_fsubr_qword_esp()` | `L84:fp_fdivr_qword_esp()` | `L202:fp_drop()`
- `L203:fp_fchs()` | `L204:fp_fldz()` | `L205:fp_fld1()` | `L206:fp_fucompp()` | `L207:fp_fnstsw_ax()`
- `L208:fp_sahf()` | `L973:cx_fld_ebp()` | `L974:cx_fstp_ebp()` | `L975:cx_fld_eax()` | `L976:cx_fstp_eax()`
- `L977:cx_fstp_ecx()`

## `c/minicc/src/codegen_i64.c` (838 lines)
- (no top-level definitions parsed)

## `c/minicc/src/codegen_x86.c` (4907 lines)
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

## `c/minicc/src/parser.c` (8266 lines)
- `L21:struct Scope` | `L27:struct ParamDecl` | `L38:enum DeclKind` | `L46:struct Decl` | `L62:struct Parser`
- `L83:struct Attrs` | `L96:struct DeclSpec` | `L1725:struct MemberNameEnt` | `L2256:struct EnumRec` | `L4527:struct InitLevel`

## `c/minicc/src/preproc.c` (4195 lines)
- `L32:struct Cond` | `L460:struct IfEval` | `L492:struct IfVal` | `L1768:struct EmbedParams` | `L2655:struct MacroSave`
- `L3145:struct AsmMacro` | `L3546:struct AsmEval`
