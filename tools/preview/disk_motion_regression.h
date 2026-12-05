/* Read the real composite disk label back in KB/s, including its rounding at the MB boundary. */
static double disk_test_kbs(double value, const char *unit)
{
    assert(!strcmp(unit, "KB/s") || !strcmp(unit, "MB/s"));
    return !strcmp(unit, "MB/s") ? value * 1024 : value;
}

static void verify_disk_readout_frames(void)
{
    fnos_status_t f = {0};
    bool parsed = fnos_status_parse("{\"ready\":true,\"disks\":[{\"dev\":\"x\",\"wr_kbs\":0}]}", &f, NULL);
    assert(parsed && f.ndisks == 1 && f.disks[0].rd_kbs < 0 && f.disks[0].wr_kbs == 0);
    fnos_status_release(&f);

    int page = fnos_ui_page();
    const fnos_status_t *prev = s_override_status;
    preview_state_t state = s_state;
    fill_live(&f);
    s_state = ST_LIVE; s_override_status = &f;
    f.source_seq = 1; f.source_ts_ms = 10000;
    fnos_disk_t *d = &f.disks[0];
    d->rd_kbs = 200; d->wr_kbs = 100;
    fnos_ui_set_page(1); fnos_ui_motion_settle(); regression_tick();
    lv_obj_t *value = visible_text(lv_screen_active(), "↓ 200 KB/s  ↑ 100 KB/s");
    assert(value);
    lv_obj_scroll_to_view_recursive(value, LV_ANIM_OFF); lv_obj_update_layout(value);
    f.source_seq++; f.source_ts_ms += 200; d->rd_kbs = 2200; d->wr_kbs = 1800;
    double last_read = 200, last_write = 100;
    unsigned changes = 0;
    for (int ms = 20; ms <= 1200; ms += 20) {
        if (ms % 200 == 0) { f.source_seq++; f.source_ts_ms += 200; }
        vtick_advance(20); lv_timer_handler(); lv_refr_now(NULL);
        double rd, wr; char ru[8], wu[8];
        int n = sscanf(lv_label_get_text(value), "↓ %lf %7s ↑ %lf %7s", &rd, ru, &wr, wu);
        assert(n == 4);
        rd = disk_test_kbs(rd, ru); wr = disk_test_kbs(wr, wu);
        assert(rd >= last_read && wr >= last_write);
        if (!UK_NUMBER_REDUCED && UK_NUMBER_MS) assert(rd-last_read < 600 && wr-last_write < 510);
        changes += rd != last_read || wr != last_write;
        last_read = rd; last_write = wr;
    }
    fprintf(stderr, "disk: %u changing frames, final %s\n", changes, lv_label_get_text(value));
    assert(!strcmp(lv_label_get_text(value), "↓ 2.1 MB/s  ↑ 1.8 MB/s"));
    if (!UK_NUMBER_REDUCED && UK_NUMBER_MS) assert(changes >= 3);

    d->dev = "other-disk"; d->rd_kbs = 400; d->wr_kbs = 300;
    f.source_seq++; f.source_ts_ms += 200; regression_tick();
    assert(visible_text(lv_screen_active(), "other-disk") && !strcmp(lv_label_get_text(value), "↓ 400 KB/s  ↑ 300 KB/s"));
    d->smart = "failed"; regression_tick();
    assert(!strcmp(lv_label_get_text(value), "SMART 异常"));
    d->smart = "passed"; d->rd_kbs = -1; d->wr_kbs = 0;
    uk_motion_set_reduced(true); f.source_seq++; f.source_ts_ms += 200; regression_tick();
    assert(!strcmp(lv_label_get_text(value), "↓ --  ↑ 0.0 KB/s"));
    uk_motion_set_reduced(false); f.online = false; d->rd_kbs = 51; d->wr_kbs = 41;
    f.source_seq++; f.source_ts_ms += 200; regression_tick();
    assert(!strcmp(lv_label_get_text(value), "↓ 51 KB/s  ↑ 41 KB/s"));
    s_state = state; s_override_status = prev;
    fnos_ui_set_page(page); regression_tick(); fnos_status_release(&f);
}
