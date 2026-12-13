/* Real labels, independent producer, and both production clocks. */
static double slew_test_rate(lv_obj_t *label)
{
    lv_obj_t *parent = lv_obj_get_parent(label);
    return atof(lv_label_get_text(label)) * (visible_text(parent, "MB/s") ? 1024 : 1);
}

static void verify_readout_slew(void)
{
    if (UK_NUMBER_REDUCED || !UK_NUMBER_MS) return;
    const fnos_status_t *previous = s_override_status;
    preview_state_t state = s_state;
    int page_before = fnos_ui_page();
    int64_t clock_before = s_motion_clock_us;
    bool reduced = uk_motion_reduced();
    fnos_status_t f = {0}; fill_live(&f); f.nmods = 0;
    s_override_status = &f; s_state = ST_LIVE; uk_motion_set_reduced(false);
    const unsigned frames[] = {19, 52, 29}, samples[] = {50, 150, 100, 200};
    for (int page = 0; page <= 2; page += 2) {
        f.online = false; regression_tick();
        f.online = true; f.source_seq = 1; f.source_ts_ms = 1000;
        f.recv_ms = s_motion_clock_us / 1000;
        f.cpu.pct = 30; f.net.rx_kbs = 650; f.net.tx_kbs = 100;
        fnos_ui_set_page(page); fnos_ui_motion_settle(); regression_tick();
        lv_obj_t *cpu = NULL, *rx, *tx, *sum = NULL;
        if (!page) {
            cpu = visible_text(overview_object("CPU", &lv_obj_class), "30.0");
            lv_obj_t *net = overview_object("网络吞吐", &lv_obj_class);
            rx = visible_text(net, "650"); tx = visible_text(net, "100");
        } else {
            rx = visible_text(lv_obj_get_parent(visible_text(lv_screen_active(), "下行速率")), "650");
            tx = visible_text(lv_obj_get_parent(visible_text(lv_screen_active(), "上行速率")), "100");
            sum = visible_text(lv_obj_get_parent(visible_text(lv_screen_active(), "双向合计")), "750");
        }
        assert(rx && tx && (page ? sum != NULL : cpu != NULL));
        double prior_cpu, prior_rx, prior_tx;
        uint32_t cpu_at = fnos_ui_readout_trajectory(&prior_cpu, &prior_rx, &prior_tx);
        assert(prior_cpu == 30 && prior_rx == 650 && prior_tx == 100);
        double peak_cpu = 0, peak_rx = 0, peak_tx = 0;
        unsigned next_frame = frames[0], next_sample = samples[0], fi = 1, si = 1;
        unsigned last_change = 0, visible_changes = 0;
        double shown_rx = 650;
        unsigned checks = 0, last_check = 0, positive = 0, negative = 0;
        for (unsigned ms = 1; ms <= 24000; ms++) {
            vtick_advance(1); s_motion_clock_us += 1000;
            if (ms == next_sample) {
                next_sample += samples[si++ % 4];
                f.source_seq++; f.source_ts_ms = 1000 + ms;
                f.recv_ms = s_motion_clock_us / 1000;
                f.cpu.pct = ms <= 12000 ? 50 : 10;
                f.net.rx_kbs = ms <= 12000 ? 850 : 450;
                f.net.tx_kbs = ms <= 12000 ? 100 + .04f * ms : 1060 - .04f * ms;
                preview_publish(&f);
            }
            if (ms != next_frame) continue;
            next_frame += frames[fi++ % 3];
            if (ms > 10000 && ms < 10400) continue;
            lv_timer_handler(); lv_refr_now(NULL);
            double c, r, t;
            uint32_t cpu_tick = fnos_ui_readout_trajectory(&c, &r, &t);
            double shown = atof(lv_label_get_text(rx));
            if (shown != shown_rx) {
                assert(!last_change || ms - last_change >= 1000);
                assert(fabs(shown - r) <= .501);
                assert(fabs(atof(lv_label_get_text(tx)) - t) <= .501);
                if (cpu) assert(fabs(atof(lv_label_get_text(cpu)) - c) <= .051);
                last_change = ms;
                shown_rx = shown;
                visible_changes++;
            }
            if (page) assert(fabs(slew_test_rate(sum) - shown - atof(lv_label_get_text(tx))) <= 6.5);
            if (ms % 500) continue;
            double dt = (ms - last_check) / 1000.;
            double dc = c - prior_cpu, dr = r - prior_rx, dtx = t - prior_tx;
            /* A label can lag its shown-value clock by one maximum (52 ms) frame. */
            /* KB/s reads fill at ones digit (ADR-0017): one unit of display quantum. */
            const double rx_round = 1 + 12*.052;
            double cpu_dt = (cpu_tick - cpu_at) / 1000.;
            cpu_at = cpu_tick;
            if (fabs(dc) > 8 * cpu_dt + .0001)
                fprintf(stderr, "slew CPU page=%d ms=%u dt=%.3f prior=%.3f value=%.3f delta=%.3f allowed=%.3f\n", page, ms, cpu_dt, prior_cpu, c, dc, 8*cpu_dt);
            assert(fabs(dc) <= 8 * cpu_dt + .0001);
            if (fabs(dr) > 12 * dt + rx_round)
                fprintf(stderr, "slew RX page=%d ms=%u dt=%.3f prior=%.3f value=%.3f delta=%.3f allowed=%.3f\n", page, ms, dt, prior_rx, r, dr, 12*dt+rx_round);
            assert(fabs(dr) <= 12 * dt + rx_round);
            if (cpu) {
                if (last_check >= 500 && ms <= 2500) {
                    assert(fabs(dc - 8*cpu_dt) <= .0001);
                    peak_cpu = fmax(peak_cpu, dc/cpu_dt);
                }
                if (ms >= 3500 && ms <= 12000) assert(fabs(c - 50) < .001);
                if (last_check >= 12500 && ms <= 17000) assert(fabs(dc + 8*cpu_dt) <= .0001);
                if (ms >= 18000) assert(fabs(c - 10) < .001);
            }
            if (last_check >= 6000 && ms <= 12000) {
                assert(fabs(dr - 12*dt) <= rx_round);
                /* TX shares the decade band now: goal 100-580 keeps band 100, cap 12 KB/s. */
                if (ms <= 10000 || last_check >= 11000) assert(fabs(dtx - 12*dt) <= 1 + 12*.052);
                peak_rx = fmax(peak_rx, dr/dt); peak_tx = fmax(peak_tx, dtx/dt); positive++;
            }
            if (last_check >= 20000) {
                assert(fabs(dr + 12*dt) <= rx_round); negative++;
            }
            prior_cpu = c; prior_rx = r; prior_tx = t; last_check = ms; checks++;
        }
        assert(positive >= 8 && negative >= 6 && visible_changes >= 18 && visible_changes <= 24);
        fprintf(stderr, "slew page=%d checks=%u steady=%u reverse=%u CPU<=%.3f pp/s RX<=%.3f KB/s/s TX=%.3f KB/s/s\n",
                page, checks, positive, negative, peak_cpu, peak_rx, peak_tx);
        if (page == 2) {
            /* The larger of goal/shown drives decimal bands; 90% is the downshift boundary. */
            f.source_seq = 1; f.source_ts_ms = 1000; f.net.rx_kbs = 950; f.net.tx_kbs = 0;
            regression_tick();
            assert(fabs(slew_test_rate(rx)-950) < .1);
            double last = 950;
            unsigned fast_up = 0, fast_down = 0, slow_down = 0;
            for (unsigned ms = 20; ms <= 26000; ms += 20) {
                vtick_advance(20); s_motion_clock_us += 20000;
                if (ms % 50 == 0) {
                    f.source_seq++; f.source_ts_ms = 1000 + ms;
                    f.recv_ms = s_motion_clock_us / 1000;
                    f.net.rx_kbs = ms <= 12000 ? 2000 : 600;
                    preview_publish(&f);
                }
                lv_timer_handler(); lv_refr_now(NULL);
                if (ms % 500) continue;
                double c, value, t;
                fnos_ui_readout_trajectory(&c, &value, &t);
                double delta = value-last;
                if (ms >= 2000 && ms <= 6000) { assert(fabs(delta-60) < 12); fast_up++; }
                if (ms >= 14000 && ms <= 18000) { assert(fabs(delta+60) < 12); fast_down++; }
                if (ms >= 23500) { assert(fabs(delta+6) < 1.8); slow_down++; }
                last = value;
            }
            assert(fast_up == 9 && fast_down == 9 && slow_down == 6);
            fprintf(stderr, "RX decimal bands: %u up +120, %u down -120, %u below 900 -12 KB/s/s checks, final %.1f KB/s\n",
                    fast_up, fast_down, slow_down, last);
        }
    }
    s_motion_clock_us = clock_before; s_override_status = previous; s_state = state;
    uk_motion_set_reduced(reduced); fnos_ui_set_page(page_before); regression_tick();
    fnos_status_release(&f);
    puts("checks: readout slew, jitter, dropped frames, reversal, TX and sum PASS");
}
