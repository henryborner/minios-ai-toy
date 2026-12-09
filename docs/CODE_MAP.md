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

## `c/gui.h` (136 lines)
- `L47:struct gui_canvas_cmd` | `L78:struct gui_canvas_cfg` | `L82:struct gui_canvas_event` | `L122:struct kernel_rtc`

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

## `c/fat32.c` (2184 lines)
- `L12:struct fat32_state` | `L61:struct fat32_ckpt_cache` | `L72:fat32_last_errno()` | `L88:rd16()` | `L92:rd32()`
- `L96:wr16()` | `L101:wr32()` | `L108:zero_bytes()` | `L114:copy_bytes()` | `L121:eq_bytes()`
- `L131:sec_pick_slot()` | `L153:sec_flush_slot()` | `L162:sec_flush_all()` | `L170:sec_sync_range()` | `L186:sec_read()`
- `L208:sec_prep_zero()` | `L224:sec_commit()` | `L235:sec_write_zero()` | `L242:fat_valid_clus()` | `L246:clus_to_lba()`
- `L250:fat_get()` | `L263:fat_set()` | `L280:fat_alloc()` | `L309:fat_free_chain()` | `L334:dos_datetime()`
- `L350:lfn_checksum()` | `L357:valid_83_char()` | `L368:up_ascii()` | `L374:str_len_u32()` | `L381:copy_str_cap()`
- `L392:valid_lfn_name()` | `L423:lfn_name_eq()` | `L435:str_eq_exact()` | `L447:name_is_pure_83()` | `L493:dir_short83_exists()`
- `L524:make_unique_short83()` | `L595:name_from_83()` | `L613:extract_label11()` | `L622:try_mount_vbr()` | `L726:fat32_mount_at()`
- `L779:fat32_mount()` | `L786:fat32_vol_mounted()` | `L792:fat32_vol_blk_index()` | `L798:fat32_mounted()` | `L806:flush_cur_vol()`
- `L846:fat32_flush()` | `L865:fat32_clus_to_kb()` | `L875:fat32_statfs_vol()` | `L890:fat32_statfs()` | `L894:struct dir_loc`
- `L905:de_first_clus()` | `L909:de_set_clus()` | `L914:de_set_mtime()` | `L1212:dir_is_empty()` | `L1244:vol_from_path()`
- `L1255:select_vol_for_path()` | `L1271:strip_hd_prefix()` | `L1281:next_comp()` | `L1382:resolve_path()` | `L1447:sync_dirent()`
- `L1460:ckpt_match()` | `L1468:ckpt_build()` | `L1499:file_clus_at()` | `L1559:fat32_stat()` | `L1575:fat32_open()`
- `L1649:fat32_read()` | `L1707:fat32_write()` | `L1793:fat32_seek()` | `L1814:fat32_close()` | `L1832:fat32_unlink()`
- `L1864:fat32_mkdir()` | `L1938:fat32_rmdir()` | `L1969:fat32_rename()`

## `c/fdc.c` (390 lines)
- `L31:inb()` | `L37:outb()` | `L41:fdc_on_irq()` | `L47:fdc_set_hold()` | `L53:fdc_release_hold()`
- `L58:fdc_invalidate()` | `L64:fdc_inject_fault()` | `L68:fdc_reset_controller()` | `L79:delay_ms()` | `L88:wait_irq()`
- `L101:wait_msr()` | `L114:fdc_write()` | `L121:fdc_read_byte()` | `L127:fdc_sense()` | `L137:dma_prepare()`
- `L151:fdc_recalibrate()` | `L167:fdc_seek()` | `L189:fdc_init()` | `L217:fdc_read_track()` | `L259:fdc_read_sector()`
- `L278:fdc_read_sector_locked()` | `L335:fdc_write_sector()` | `L344:fdc_write_sector_locked()`

## `c/gui.c` (6661 lines)
- `L114:struct console` | `L135:struct window` | `L149:struct canvas_state` | `L176:list_show()` | `L185:list_count()`
- `L192:list_first()` | `L198:list_step()` | `L214:list_height()` | `L223:list_y()` | `L248:gui_font8_glyph()`
- `L327:perf_tsc()` | `L333:perf_reset()` | `L374:outb()` | `L429:set_palette()` | `L470:damage_lock()`
- `L476:damage_unlock()` | `L480:mark_bounds()` | `L486:mark_rect()` | `L498:mark_window()` | `L502:mark_taskbar()`
- `L506:first_console_row()` | `L510:mark_console_rect()` | `L516:mark_cells()` | `L527:mark_clock_rect()` | `L534:clip_full()`
- `L548:clip_set()` | `L569:fill_rect()` | `L602:fill_rect32()` | `L622:blend_rect32()` | `L651:draw_char()`
- `L699:text()` | `L708:text_clip()` | `L718:is_pressed()` | `L722:stroke_rect()` | `L731:draw_card()`
- `L736:draw_shadow()` | `L758:draw_minios_logo()` | `L773:raise_box_col()` | `L782:sunken_box()` | `L791:classic_bevel()`
- `L814:copy_span()` | `L834:blit_rect()` | `L866:two_digits()` | `L871:update_clock()` | `L900:make_uptime()`
- `L916:send_to_back()` | `L929:bring_front()` | `L957:canvas_mouse_clear()` | `L968:canvas_mouse_unlock_all()` | `L973:canvas_mouse_unlock_window()`
- `L982:canvas_focus_leave()` | `L998:focus_window()` | `L1024:gui_focused_console()` | `L1029:gui_runtime_keyboard_wanted()` | `L1041:canvas_slot_for_window()`
- `L1048:canvas_slot_for_owner()` | `L1055:canvas_fullscreen_slot()` | `L1087:canvas_set_fullscreen_window()` | `L1119:canvas_mouse_lock_slot()` | `L1126:gui_canvas_mouse_locked()`
- `L1130:__attribute__()` | `L1137:canvas_alloc_slot()` | `L1159:canvas_current_slot()` | `L1167:gui_canvas_keyboard()` | `L1174:gui_canvas_is_open()`
- `L1181:gui_canvas_capture_state()` | `L1188:gui_canvas_capture()` | `L1214:focus_fallback()` | `L1226:hide_window()` | `L1243:minimize_window()`
- `L1263:gui_irq_save()` | `L1269:gui_irq_restore()` | `L1273:win_tables_grow()` | `L1308:win_add()` | `L1322:canvas_tables_grow()`
- `L1349:init_windows()` | `L1439:term_phys()` | `L1450:sel_normalize()` | `L1473:sel_clear()` | `L1484:term_copy_selection()`
- `L1520:term_copy_line()` | `L1536:term_paste()` | `L1548:gui_console_on_input()` | `L1566:line_len()` | `L1574:term_clear()`
- `L1597:term_newline()` | `L1645:term_scroll_by()` | `L1674:scrollbar_hit()` | `L1684:scrollbar_set_from_y()` | `L1704:scrollbar_draw()`
- `L1720:term_attr_put()` | `L1727:term_sgr()` | `L1762:term_ansi_final()` | `L1857:term_putc_mode()` | `L1946:term_putc()`
- `L1950:term_puts()` | `L1960:gui_theme()` | `L1980:term_u32()` | `L1995:term_init()` | `L2005:streq()`
- `L2013:starts_with()` | `L2021:launch_python()` | `L2063:gui_request_py()` | `L2073:gui_run_pending_py()` | `L2086:py_stats()`
- `L2105:term_attrs_grow()` | `L2136:console_tables_grow()` | `L2164:console_index_for_window()` | `L2178:gui_new_console()` | `L2235:gui_console_new()`
- `L2248:gui_shell_boot()` | `L2263:gui_shell_poll()` | `L2299:gui_shell_exec()` | `L2336:gui_open_syswin()` | `L2403:gui_console_size()`
- `L2428:gui_kdiag()` | `L2733:taskbar_button()` | `L2772:draw_icons()` | `L2786:gui_selftest()` | `L2804:gui_desktop_theme()`
- `L2811:gui_get_desktop_theme()` | `L2815:draw_desktop()` | `L2853:taskbar_show()` | `L2859:taskbar_label()` | `L2911:title_icon_col()`
- `L2961:taskbar_dynamic_hit()` | `L2999:vol_w()` | `L3000:vol_h()` | `L3001:vol_x()` | `L3002:vol_y()`
- `L3004:mark_vol_area()` | `L3009:draw_speaker_icon()` | `L3028:vol_apply_from_x()` | `L3040:draw_taskbar()` | `L3187:window_frame()`
- `L3290:draw_console()` | `L3344:canvas_content_x()` | `L3347:canvas_content_y()` | `L3350:canvas_content_w()` | `L3353:canvas_content_h()`
- `L3357:draw_canvas()` | `L3410:fs_black_rect()` | `L3419:draw_fullscreen_canvas_rect()` | `L3526:draw_menu()` | `L3627:draw_list()`
- `L3699:draw_vol_popup()` | `L3776:cursor_set()` | `L3791:cursor_draw_art()` | `L3835:ctx_label()` | `L3843:ctx_height()`
- `L3847:open_context()` | `L3873:activate_context()` | `L3902:draw_context()` | `L3949:canvas_col32()` | `L3952:canvas_col8()`
- `L3960:canvas_buf_pages_for()` | `L3965:canvas_ensure_buf()` | `L4042:canvas_mark_screen()` | `L4080:canvas_publish_now()` | `L4089:canvas_circle()`
- `L4125:canvas_pixel()` | `L4137:canvas_push_event()` | `L4155:canvas_key_down()` | `L4159:canvas_key_set()` | `L4163:canvas_key_clear()`
- `L4170:canvas_release_keys()` | `L4193:canvas_notify_focus()` | `L4200:canvas_notify_capture_lost()` | `L4207:gui_canvas_has_event()` | `L4213:gui_canvas_w()`
- `L4219:gui_canvas_h()` | `L4225:canvas_rect()` | `L4294:canvas_line_clip()` | `L4346:canvas_line()` | `L4370:gui_canvas_open()`
- `L4418:gui_canvas_config()` | `L4526:gui_canvas_set_title()` | `L4542:gui_clip_set()` | `L4554:gui_clip_get()` | `L4566:gui_canvas_release_owner()`
- `L4595:gui_canvas_close()` | `L4625:gui_canvas_batch()` | `L4647:gui_canvas_present()` | `L4698:gui_canvas_cmd()` | `L4847:gui_canvas_event()`
- `L4859:gui_alloc_fb()` | `L4888:rect_nonempty()` | `L4892:window_zpos()` | `L4899:mark_icon_area()` | `L4904:is_taskbar_hit()`
- `L4910:mark_hover_hit()` | `L4927:mark_pressed_button()` | `L4933:resize_cursor_shape()` | `L4941:cursor_shape_at()` | `L4952:mark_snap_edges()`
- `L4970:mark_menu_area()` | `L4974:mark_list_area()` | `L4979:mark_context_area()` | `L4985:observe_memory()` | `L5005:observe_clock()`
- `L5021:observe_caret()` | `L5052:gui_observe()` | `L5273:gui_compose_rect()` | `L5336:gui_redraw()` | `L5386:gui_dirty_pending()`
- `L5390:gui_mark_dirty()` | `L5394:gui_mark_cursor_dirty()` | `L5398:gui_mark_focus_console_dirty()` | `L5404:gui_mark_clock_dirty()` | `L5408:gui_flush()`
- `L5415:inside()` | `L5419:hit_test()` | `L5563:gui_toggle_maximize()` | `L5610:start_drag()` | `L5631:drag_move()`
- `L5652:resize_move()` | `L5728:sync_console_layout()` | `L5753:__attribute__()` | `L5781:draw_snap_preview()` | `L5797:taskbar_window()`
- `L5804:activate_hit()` | `L5908:gui_mouse_wheel()` | `L5956:gui_mouse_event_ex()` | `L6381:gui_mouse_event()` | `L6388:gui_key_ex2()`
- `L6482:gui_key_ex()` | `L6486:gui_key()` | `L6490:gui_cycle_window()` | `L6505:gui_special()` | `L6565:gui_sys_write()`
- `L6571:gui_prompt_console()` | `L6577:gui_sys_print()` | `L6583:gui_sys_write_console()` | `L6591:gui_sys_print_console()` | `L6599:gui_init()`

## `c/kernel.c` (10157 lines)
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
- `L2160:fs_load_file_to_locked()` | `L2189:fs_load_file_to_raw()` | `L2220:umpz_inflate_stage()` | `L2234:fs_load_file_to()` | `L2242:module_puts()`
- `L2246:module_write()` | `L2250:module_putc()` | `L2257:module_ticks_ms()` | `L2263:run_module()` | `L2351:struct task`
- `L2431:task_set_errno()` | `L2436:task_get_errno()` | `L2444:module_getchar()` | `L2517:struct shared_ro_slot` | `L2531:wake_fdc_tasks()`
- `L2541:kernel_fdc_wake()` | `L2561:kmutex_wake_waiter()` | `L2571:kmutex_lock()` | `L2615:kmutex_trylock()` | `L2630:kmutex_unlock()`
- `L2650:kmutex_release_owner()` | `L2662:kmutex_release_task_all()` | `L2667:kernel_fdc_trace()` | `L2668:kernel_fdc_owner()` | `L2669:kernel_fdc_contends()`
- `L2670:kernel_fdc_lock()` | `L2671:kernel_fdc_unlock()` | `L2672:kernel_fdc_release_owner()` | `L2674:kernel_ata_lock()` | `L2675:kernel_ata_unlock()`
- `L2681:kernel_mod_lock()` | `L2682:kernel_mod_unlock()` | `L2684:kernel_net_lock()` | `L2685:kernel_net_trylock()` | `L2686:kernel_net_unlock()`
- `L2688:kernel_net_idle()` | `L2704:kernel_fdc_wait()` | `L2728:wake_kbd_tasks()` | `L2740:fpu_task_default()` | `L2750:kernel_current_pid()`
- `L2756:kernel_task_console()` | `L2762:current_console_id()` | `L2770:scheduler_active_now()` | `L2774:kernel_runtime_busy()` | `L2780:kernel_console_has_live()`
- `L2784:console_has_live_task()` | `L2794:struct fd_entry` | `L2814:struct kpipe` | `L2824:struct ramfile` | `L2854:set_cr3()`
- `L2858:frame_invlpg()` | `L2862:direct_ptr()` | `L2869:kmap_page()` | `L2893:kunmap_page()` | `L2905:frame_init()`
- `L3014:kernel_mem_fail_after()` | `L3016:frame_alloc_from64()` | `L3062:frame_alloc_pages()` | `L3071:frame_alloc_any_pages()` | `L3080:frame_alloc_low_pages()`
- `L3085:frame_free_pages64()` | `L3111:frame_free_pages()` | `L3115:frame_zero64()` | `L3132:frame_zero()` | `L3136:kernel_free_frames()`
- `L3140:kernel_total_frames()` | `L3146:kernel_mmio_map()` | `L3166:kernel_dma_alloc_low()` | `L3180:kernel_ticks()` | `L3186:kernel_mem_selftest()`
- `L3309:kernel_alloc_pages_zero()` | `L3317:kernel_free_pages_ptr()` | `L3329:kernel_alloc_low_pages_zero()` | `L3337:task_system_init()` | `L3379:task_free_heap()`
- `L3391:__attribute__()` | `L3435:task_tables_grow()` | `L3456:task_tables_init()` | `L3462:task_alloc_slot()` | `L3476:user_pte_ptr()`
- `L3488:user_pte_get()` | `L3493:user_write_u8()` | `L3505:user_write_u32()` | `L3517:user_ensure_table()` | `L3532:user_map_page()`
- `L3545:user_unmap_page()` | `L3558:user_maybe_free_table()` | `L3578:free_user_range()` | `L3587:user_free_tables()` | `L3602:task_fill_pd()`
- `L3620:vbe_init()` | `L3703:task_init_kernel_context()` | `L3714:task_set_name()` | `L3723:task_guard_pte()` | `L3737:task_alloc_runtime()`
- `L3751:task_create()` | `L4145:task_create_big()` | `L4158:start_tasks()` | `L4163:sched_init_task0()` | `L4183:next_ready()`
- `L4207:sched_switch()` | `L4229:module_wait_key()` | `L4243:sched_block_current()` | `L4259:kernel_task0_fdc_blocks()` | `L4263:sched_yield()`
- `L4289:__attribute__()` | `L4302:task_free_frames()` | `L4386:task_reap_done()` | `L4401:find_pid()` | `L4409:wake_parent()`
- `L4443:irq_save_flags()` | `L4449:irq_restore_flags()` | `L4453:task0_wanted()` | `L4465:sched_timer_tick()` | `L4526:task_yield()`
- `L4534:task_release_io_owners()` | `L4542:task_exit()` | `L4578:bsod_putc()` | `L4616:bsod_puts()` | `L4621:bsod_hex()`
- `L4630:crash_disk_dump()` | `L4689:bsod_phys_ptr()` | `L4695:bsod_page_present()` | `L4712:bsod_show()` | `L4808:bsod_entry()`
- `L4812:exception_handler()` | `L4824:ps_str()` | `L4830:ps_u32w()` | `L4849:ps_strw()` | `L4860:task_ps()`
- `L4914:kernel_task_cpu()` | `L4919:task_signal_pid()` | `L4968:console_fg_slot()` | `L4990:kernel_console_has_fg_child()` | `L5000:kernel_console_has_shell()`
- `L5010:console_has_killable_fg_child()` | `L5015:console_kill_fg_child()` | `L5027:task_signal_console()` | `L5046:task_kill_pid()` | `L5095:kernel_kill_console_task()`
- `L5102:task_stop_pid()` | `L5128:task_bg_pid()` | `L5238:image_is_ump1()` | `L5242:ump1_header_ok()` | `L5248:image_is_mex1()`
- `L5253:mex1_header_ok()` | `L5341:name_is_py()` | `L5349:task_spawn_user()` | `L5439:task_spawn_args()` | `L5461:task_wait_block()`
- `L5500:adopt_children()` | `L5508:task_sleep_block()` | `L5519:kernel_wake_canvas_owner()` | `L5535:task_canvas_wait_block()` | `L5556:run_pack_program()`
- `L5581:run_task_demo()` | `L5657:struct warm_module` | `L5671:warm_name_eq()` | `L5685:warm_find()` | `L5693:warm_store()`
- `L5719:warm_copy()` | `L5726:warm_cache_eligible()` | `L5735:stage_module_for_spawn()` | `L5776:stage_and_create()` | `L5787:kernel_spawn_shell()`
- `L5819:kernel_spawn_desktop()` | `L5849:kernel_spawn_bg_app()` | `L5950:run_two_python()` | `L5992:run_three_python()` | `L6037:run_four_python()`
- `L6079:run_n_python()` | `L6128:run_user_module()` | `L6132:run_user_module_args()` | `L6136:exec_file_args()` | `L6175:exec_disk()`
- `L6179:name16_eq()` | `L6193:wake_pipe_tasks()` | `L6205:pipe_free()` | `L6219:pipe_close_write()` | `L6229:pipe_close_read()`
- `L6239:pipe_reset()` | `L6255:pipe_may_use()` | `L6272:kernel_pipe_alloc()` | `L6279:pipe_write()` | `L6301:pipe_read()`
- `L6323:pipe_wait_ready()` | `L6331:pipe_release_task()` | `L6396:pipe_block_op()` | `L6425:kernel_pipe_abort()` | `L6433:kernel_pipe_bind_console()`
- `L6454:ramfiles_grow()` | `L6471:ramfile_ensure_pages()` | `L6492:ramfile_find()` | `L6500:ramfile_free_from()` | `L6517:ramfile_rw()`
- `L6564:ramfile_read_line()` | `L6629:vfs_file_exists()` | `L6660:ramfile_create()` | `L6690:ramfile_delete()` | `L6708:make_demo_script()`
- `L6733:prepare_long_script()` | `L6755:run_demo_n()` | `L6768:make_cpu_script()` | `L6787:prepare_cpu_scripts()` | `L6791:make_pipe_script()`
- `L6809:prepare_pipe_scripts()` | `L6832:prepare_gc_script()` | `L6841:prepare_regress_scripts()` | `L6900:prepare_lockhold_script()` | `L6908:prepare_locktest_script()`
- `L6916:prepare_fdctest_script()` | `L6924:prepare_disk_script()` | `L6934:prepare_proc_scripts()` | `L6962:prepare_full_scripts()` | `L6986:run_four_demo()`
- `L6990:serial_upload_file()` | `L7052:serial_u32_buf()` | `L7064:serial_hex_buf()` | `L7074:serial_upload_binary()` | `L7151:serial_download_file()`
- `L7173:serial_info()` | `L7177:serial_u32()` | `L7185:serial_selftest_result()` | `L7189:serial_metrics()` | `L7209:struct savefs_entry`
- `L7216:struct savefs_header` | `L7226:crc32_bytes()` | `L7235:crc32_finish()` | `L7246:save3_read_header()` | `L7255:save3_check()`
- `L7276:save3_load()` | `L7311:savefs_sync_locked()` | `L7387:savefs_sync()` | `L7397:savefs_restore()` | `L7458:sync_savefs()`
- `L7469:kernel_pipe_reset()` | `L7473:kernel_pipe_ls()` | `L7508:list_ram_files()` | `L7536:fd_alloc_slot()` | `L7546:fd_open()`
- `L7571:fd_open_ex()` | `L7596:fd_read()` | `L7610:fd_write()` | `L7628:struct user_sysinfo` | `L7638:struct user_canvas_event`
- `L7647:struct user_stat` | `L7652:struct user_dirent` | `L7658:struct user_taskinfo` | `L7666:struct user_diskinfo` | `L7677:sys_readdir()`
- `L7723:vfs_c_open_ro()` | `L7760:vfs_c_open_ex()` | `L7815:vfs_c_read()` | `L7861:vfs_c_write()` | `L7887:vfs_c_seek()`
- `L7907:vfs_c_close()` | `L7912:vfs_c_stat()` | `L7944:vfs_c_unlink()` | `L7960:vfs_c_rename()` | `L7992:vfs_c_mkdir()`
- `L7998:vfs_c_rmdir()` | `L8004:vfs_c_readdir()` | `L8029:vfs_fat32_open_common()` | `L8056:vfs_fat32_open_ro()` | `L8061:vfs_fat32_open_ex()`
- `L8066:vfs_fat32_read()` | `L8084:vfs_fat32_write()` | `L8102:vfs_fat32_seek()` | `L8111:vfs_fat32_close()` | `L8132:vfs_fat32_stat()`
- `L8157:vfs_fat32_unlink()` | `L8178:vfs_fat32_rename()` | `L8199:vfs_fat32_mkdir()` | `L8220:vfs_fat32_rmdir()` | `L8241:vfs_fat32_readdir()`
- `L8282:sys_stat()` | `L8296:kernel_unlink_gui()` | `L8300:kernel_readdir_gui()` | `L8315:pc_beep()` | `L8331:brk_invlpg()`
- `L8336:map_heap_pages()` | `L8368:task_brk()` | `L8411:fd_unlink()` | `L8423:fd_rename()` | `L8445:fd_seek()`
- `L8455:fd_close()` | `L8468:user_page_present()` | `L8482:user_page_writable()` | `L8496:user_ptr_ok()` | `L8508:user_ptr_writable()`
- `L8520:user_str_ok()` | `L8533:copy_from_user()` | `L8545:copy_to_user()` | `L8557:copy_str_from_user()` | `L8564:struct user_netinfo`
- `L8577:struct user_udp_req` | `L8589:struct user_dns_req` | `L8598:struct user_tcp_req` | `L8613:sys_print()` | `L8637:sys_exit_now()`
- `L8647:sys_yield_now()` | `L8655:sys_write_console()` | `L8680:sys_getchar()` | `L8685:sys_ticks_ms()` | `L8690:sys_load_file()`
- `L8708:sys_spawn_user()` | `L8717:sys_wait()` | `L8724:sys_sleep()` | `L8729:sys_exit_code()` | `L8736:sys_fd_open()`
- `L8745:sys_fd_read()` | `L8756:sys_fd_close()` | `L8761:sys_fd_seek()` | `L8768:sys_fd_open_ex()` | `L8778:sys_fd_write()`
- `L8789:sys_fd_unlink()` | `L8798:sys_spawn_args()` | `L8810:sys_brk_call()` | `L8815:sys_stat_call()` | `L8826:sys_readdir_call()`
- `L8836:sys_sync_call()` | `L8853:sys_sysinfo_call()` | `L8871:sys_canvas()` | `L8929:sys_canvas_cmd()` | `L8945:sys_canvas_event()`
- `L8967:sys_hw_io()` | `L9040:sys_poll_ctrl_c()` | `L9069:sys_req_py()` | `L9080:sys_poll_key()` | `L9108:sys_task_list()`
- `L9139:sys_pipe_call()` | `L9226:sys_sig_call()` | `L9247:sys_fdc_wait_call()` | `L9258:sys_fdc_lock_wait_call()` | `L9274:sys_proc_ctl()`
- `L9297:sys_sys_ctl()` | `L9392:sys_spawn_ex()` | `L9467:sys_rename_call()` | `L9477:sys_mkdir_call()` | `L9496:sys_rmdir_call()`
- `L9515:sys_readdir_path()` | `L9544:fill_disk_info()` | `L9575:sys_disk_info()` | `L9583:sys_net()` | `L9868:syscall_handler()`
- `L9888:disk_test()` | `L9900:enter_ring3_demo()` | `L9913:cpu_vendor()` | `L9934:kernel_protections_on()` | `L9945:df_tss_init()`
- `L9964:kmain()`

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

## `sdk/include/assert.h` (34 lines)
- (no top-level definitions parsed)

## `sdk/include/complex.h` (120 lines)
- (no top-level definitions parsed)

## `sdk/include/ctype.h` (31 lines)
- (no top-level definitions parsed)

## `sdk/include/errno.h` (54 lines)
- (no top-level definitions parsed)

## `sdk/include/fcntl.h` (29 lines)
- (no top-level definitions parsed)

## `sdk/include/fenv.h` (75 lines)
- (no top-level definitions parsed)

## `sdk/include/float.h` (77 lines)
- (no top-level definitions parsed)

## `sdk/include/inttypes.h` (265 lines)
- (no top-level definitions parsed)

## `sdk/include/iso646.h` (24 lines)
- (no top-level definitions parsed)

## `sdk/include/limits.h` (54 lines)
- (no top-level definitions parsed)

## `sdk/include/locale.h` (68 lines)
- `L34:struct lconv`

## `sdk/include/math.h` (229 lines)
- `L219:lrintl()` | `L221:lroundl()`

## `sdk/include/minios.h` (458 lines)
- `L108:struct minios_stat` | `L116:struct minios_diskinfo` | `L136:struct minios_dirent` | `L145:struct minios_sysinfo` | `L153:struct minios_rtc`
- `L167:struct minios_taskinfo` | `L178:struct minios_canvas_event` | `L192:struct minios_spawn_req` | `L204:minios_rgb()` | `L210:minios_gray()`
- `L215:minios_rgb32()` | `L293:minios_canvas_wait()` | `L302:minios_klog_read()` | `L311:minios_uptime_us()` | `L320:minios_tsc_khz()`
- `L329:minios_disk_info_vol()` | `L338:minios_last_errno()` | `L361:struct minios_netinfo` | `L374:struct minios_udp_req` | `L386:struct minios_dns_req`
- `L395:struct minios_tcp_req` | `L410:struct minios_audio_info` | `L424:minios_audio_info()` | `L431:minios_audio_config()` | `L438:minios_audio_write()`
- `L445:minios_audio_ctl()`

## `sdk/include/setjmp.h` (34 lines)
- (no top-level definitions parsed)

## `sdk/include/signal.h` (36 lines)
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

## `sdk/include/stddef.h` (48 lines)
- (no top-level definitions parsed)

## `sdk/include/stdint.h` (157 lines)
- (no top-level definitions parsed)

## `sdk/include/stdio.h` (112 lines)
- (no top-level definitions parsed)

## `sdk/include/stdlib.h` (131 lines)
- (no top-level definitions parsed)

## `sdk/include/stdnoreturn.h` (11 lines)
- (no top-level definitions parsed)

## `sdk/include/string.h` (88 lines)
- (no top-level definitions parsed)

## `sdk/include/tgmath.h` (125 lines)
- (no top-level definitions parsed)

## `sdk/include/time.h` (77 lines)
- `L37:struct timespec` | `L42:struct tm`

## `sdk/include/uchar.h` (53 lines)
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

## `sdk/include/unistd.h` (31 lines)
- (no top-level definitions parsed)

## `sdk/include/wchar.h` (77 lines)
- (no top-level definitions parsed)

## `sdk/include/wctype.h` (57 lines)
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

## `c/minicc/rt/include/assert.h` (34 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/complex.h` (120 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/ctype.h` (31 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/errno.h` (54 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/fcntl.h` (29 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/fenv.h` (75 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/float.h` (77 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/inttypes.h` (265 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/iso646.h` (24 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/limits.h` (54 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/locale.h` (68 lines)
- `L34:struct lconv`

## `c/minicc/rt/include/math.h` (229 lines)
- `L219:lrintl()` | `L221:lroundl()`

## `c/minicc/rt/include/minios.h` (458 lines)
- `L108:struct minios_stat` | `L116:struct minios_diskinfo` | `L136:struct minios_dirent` | `L145:struct minios_sysinfo` | `L153:struct minios_rtc`
- `L167:struct minios_taskinfo` | `L178:struct minios_canvas_event` | `L192:struct minios_spawn_req` | `L204:minios_rgb()` | `L210:minios_gray()`
- `L215:minios_rgb32()` | `L293:minios_canvas_wait()` | `L302:minios_klog_read()` | `L311:minios_uptime_us()` | `L320:minios_tsc_khz()`
- `L329:minios_disk_info_vol()` | `L338:minios_last_errno()` | `L361:struct minios_netinfo` | `L374:struct minios_udp_req` | `L386:struct minios_dns_req`
- `L395:struct minios_tcp_req` | `L410:struct minios_audio_info` | `L424:minios_audio_info()` | `L431:minios_audio_config()` | `L438:minios_audio_write()`
- `L445:minios_audio_ctl()`

## `c/minicc/rt/include/setjmp.h` (34 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/signal.h` (36 lines)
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

## `c/minicc/rt/include/stddef.h` (48 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/stdint.h` (157 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/stdio.h` (112 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/stdlib.h` (131 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/stdnoreturn.h` (11 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/string.h` (88 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/tgmath.h` (125 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/time.h` (77 lines)
- `L37:struct timespec` | `L42:struct tm`

## `c/minicc/rt/include/uchar.h` (53 lines)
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

## `c/minicc/rt/include/unistd.h` (31 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/wchar.h` (77 lines)
- (no top-level definitions parsed)

## `c/minicc/rt/include/wctype.h` (57 lines)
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

## `c/minicc/rt/rt_minios.c` (416 lines)
- `L11:minios_ticks_ms()` | `L15:minios_sleep_ms()` | `L19:minios_spawn()` | `L25:minios_spawn_args()` | `L35:minios_wait()`
- `L39:minios_serial_write()` | `L45:minios_serial_read()` | `L51:minios_beep()` | `L55:minios_sync()` | `L59:minios_getchar_nb()`
- `L63:rt_canvas_cmd()` | `L67:minios_canvas_open()` | `L73:minios_canvas_close()` | `L77:minios_canvas_clear()` | `L85:minios_canvas_pixel()`
- `L95:minios_canvas_rect()` | `L107:minios_canvas_line()` | `L119:minios_canvas_box()` | `L131:minios_canvas_circle()` | `L143:minios_canvas_text()`
- `L155:minios_canvas_batch()` | `L159:minios_canvas_present()` | `L163:minios_canvas_event()` | `L169:minios_canvas_size()` | `L185:minios_screen_size()`
- `L201:minios_canvas_blit()` | `L218:minios_canvas_blit32()` | `L235:minios_canvas_capture()` | `L239:minios_canvas_capture_state()` | `L243:minios_canvas_config()`
- `L253:minios_canvas_set_title()` | `L259:minios_clip_set()` | `L268:minios_clip_get()` | `L277:minios_yield()` | `L281:minios_abi_version()`
- `L285:minios_getpid()` | `L289:minios_get_console()` | `L293:minios_kill()` | `L297:minios_stop()` | `L301:minios_cont()`
- `L305:minios_reboot()` | `L309:minios_halt()` | `L313:minios_shutdown()` | `L317:minios_theme()` | `L321:minios_get_theme()`
- `L325:minios_open_win()` | `L329:minios_new_console()` | `L333:minios_console_size()` | `L344:minios_kdiag()` | `L350:minios_rtc_get()`
- `L356:minios_spawn_ex()` | `L362:minios_stat()` | `L368:minios_readdir()` | `L374:minios_mkdir()` | `L380:minios_rmdir()`
- `L386:minios_readdir_path()` | `L392:minios_disk_info()` | `L398:minios_sysinfo()` | `L404:minios_task_list()` | `L410:minios_pipe()`
- `L414:minios_poll_ctrl_c()`

## `c/minicc/src/codegen_internal.h` (258 lines)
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

## `c/minicc/src/codegen_atomic.c` (964 lines)
- `L26:at_push_eax()` | `L27:at_pop_eax()` | `L28:at_pop_ecx()` | `L29:at_push_edx()` | `L30:at_pop_edx()`
- `L38:at_mov_ecx_eax()` | `L39:at_mov_edx_eax()` | `L40:at_mov_ecx_edx()` | `L41:at_mov_ebx_eax()` | `L42:at_mov_eax_ebx()`
- `L43:at_mov_edx_ecx()` | `L44:at_mov_edi_eax()` | `L45:at_mov_esi_eax()` | `L47:at_xor_eax_eax()` | `L48:at_xor_edx_edx()`
- `L49:at_xor_ebx_ebx()` | `L50:at_xor_ecx_ecx()` | `L75:at_push_ebx()` | `L76:at_push_esi()` | `L77:at_push_edi()`
- `L78:at_pop_ebx()` | `L79:at_pop_esi()` | `L80:at_pop_edi()`

## `c/minicc/src/codegen_bitint.c` (1079 lines)
- (no top-level definitions parsed)

## `c/minicc/src/codegen_fp.c` (1850 lines)
- `L71:fp_fld_dword_esp()` | `L72:fp_fld_qword_esp()` | `L73:fp_fstp_dword_esp()` | `L74:fp_fstp_qword_esp()` | `L75:fp_fild_dword_esp()`
- `L76:fp_fild_qword_esp()` | `L77:fp_fistp_dword_esp()` | `L78:fp_fistp_qword_esp()` | `L79:fp_fnstcw_esp()` | `L80:fp_fldcw_esp()`
- `L81:fp_fadd_qword_esp()` | `L82:fp_fmul_qword_esp()` | `L83:fp_fsubr_qword_esp()` | `L84:fp_fdivr_qword_esp()` | `L202:fp_drop()`
- `L203:fp_fchs()` | `L204:fp_fldz()` | `L205:fp_fld1()` | `L206:fp_fucompp()` | `L207:fp_fnstsw_ax()`
- `L208:fp_sahf()` | `L911:cx_fld_ebp()` | `L912:cx_fstp_ebp()` | `L913:cx_fld_eax()` | `L914:cx_fstp_eax()`
- `L915:cx_fstp_ecx()`

## `c/minicc/src/codegen_i64.c` (945 lines)
- (no top-level definitions parsed)

## `c/minicc/src/codegen_x86.c` (5317 lines)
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

## `c/minicc/src/parser.c` (8295 lines)
- `L21:struct Scope` | `L27:struct ParamDecl` | `L38:enum DeclKind` | `L46:struct Decl` | `L62:struct Parser`
- `L83:struct Attrs` | `L96:struct DeclSpec` | `L1725:struct MemberNameEnt` | `L2256:struct EnumRec` | `L4559:struct InitLevel`

## `c/minicc/src/preproc.c` (4195 lines)
- `L32:struct Cond` | `L460:struct IfEval` | `L492:struct IfVal` | `L1768:struct EmbedParams` | `L2655:struct MacroSave`
- `L3145:struct AsmMacro` | `L3546:struct AsmEval`
