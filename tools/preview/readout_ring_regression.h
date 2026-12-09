/* The publish window belongs to the firmware: preview must only call it, and its ring must wrap.
   Every preview run proves the shared implementation (firmware uses the same inline code). */
static void verify_readout_ring(void)
{
    static fnos_readout_t r;
    fnos_status_t s = {0};
    const int n = FNOS_HIST_MAX + 3;
    const int k = FNOS_READOUT_WINDOW_MS / 1000;
    for (int i = 1; i <= n; i++) {
        s.source_seq = i;
        s.source_ts_ms = 1000 + i * 1000;
        s.source_ts = 1700000000 + i;
        s.recv_ms = s.source_ts_ms;
        fnos_sample_t sample = { .cpu=(float)i, .mem=4.0f*i, .rx_kbs=2.0f*i,
                                 .tx_kbs=3.0f*i, .temp_max=5.0f*i };
        int slot = fnos_readout_accept(&r, &s, false, &sample);
        assert(slot == (i - 1) % FNOS_HIST_MAX);
    }
    fnos_sample_t dup = { .cpu=99, .rx_kbs=99, .tx_kbs=99 };
    assert(fnos_readout_accept(&r, &s, false, &dup) == -1);   /* same sample published twice */
    fnos_readings_t v = fnos_readout_readings(&r.window);
    double sum = 0;
    for (int i = 0; i < k; i++) sum += n - i;
    double mean = sum / k;
    assert(fabs(v.cpu - mean) < 1e-3);
    assert(fabs(v.rx - 2 * mean) < 1e-3);
    assert(fabs(v.tx - 3 * mean) < 1e-3);
    assert(v.interval_ms == 1000);
    assert(r.window.count == FNOS_HIST_MAX);
    int last = (n - 1) % FNOS_HIST_MAX;
    assert(r.window.mem[last] == 4.0f * n && r.window.temp_max[last] == 5.0f * n);
    assert(r.window.ts[last] == 1700000000 + n);   /* history fields travel with their slot */
}
