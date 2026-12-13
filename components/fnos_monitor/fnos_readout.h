#pragma once
#include "fnos_data.h"
#include <math.h>

typedef struct { int64_t seq, source_ms, received_ms; } fnos_sample_clock_t;

/* Only the producer advances this clock. An HTTP reply can carry an already published sample. */
static inline bool fnos_sample_accept(fnos_sample_clock_t *clock, const fnos_status_t *s,
                                      bool restart, uint32_t *interval)
{
    int64_t src = s->source_ts_ms > 0 ? s->source_ts_ms : 0;
    int64_t seq = s->source_seq > 0 ? s->source_seq : 0;
    bool reset = restart || !clock->received_ms || src < clock->source_ms || seq < clock->seq ||
                 (src > 0) != (clock->source_ms > 0);
    if (!reset && ((seq > 0 && seq == clock->seq) || (src > 0 && src == clock->source_ms)))
        return false;
    int64_t dt = src > 0 ? src - clock->source_ms : s->recv_ms - clock->received_ms;
    *interval = !reset && dt > 0 && dt <= UINT32_MAX ? (uint32_t)dt : 0;
    *clock = (fnos_sample_clock_t){seq, src, s->recv_ms};
    return true;
}

/* A zero interval or unavailable predecessor ends the live run. Pad with its first real value. */
static inline float fnos_readout_average(const float *values, const uint32_t *intervals,
                                         int latest, int count, unsigned window_ms)
{
    unsigned left = window_ms;
    double sum = 0;
    float first = values[latest];
    for (int i = latest; count-- > 0 && left && isfinite(values[i]); i = (i ? i : FNOS_HIST_MAX) - 1) {
        first = values[i];
        unsigned part = intervals[i] < left ? intervals[i] : left;
        if (!part) break;
        sum += (double)first * part;
        left -= part;
    }
    return (float)((sum + (double)first * left) / window_ms);
}

/* One publication window: every per-sample history field lives in the same ring slot.
   head is the next write slot and always equals the data layer's history cursor % FNOS_HIST_MAX. */
typedef struct {
    float cpu[FNOS_HIST_MAX], mem[FNOS_HIST_MAX];
    float rx[FNOS_HIST_MAX], tx[FNOS_HIST_MAX], temp_max[FNOS_HIST_MAX];
    int64_t ts[FNOS_HIST_MAX];
    uint32_t interval[FNOS_HIST_MAX];
    int head;   /* next write slot */
    int count;
} fnos_readout_window_t;

typedef struct { fnos_sample_clock_t clock; fnos_readout_window_t window; } fnos_readout_t;

static inline void fnos_readout_store(fnos_readout_window_t *w, int slot,
                                      const fnos_sample_t *sample, uint32_t interval, int64_t ts)
{
    w->cpu[slot] = sample->cpu;
    w->mem[slot] = sample->mem;
    w->rx[slot] = sample->rx_kbs;
    w->tx[slot] = sample->tx_kbs;
    w->temp_max[slot] = sample->temp_max;
    w->ts[slot] = ts;
    w->interval[slot] = interval;
}

/* Keep the ring cursor and the history cursor aligned after a reset or backfill jump. */
static inline void fnos_readout_seek(fnos_readout_window_t *w, int64_t seq)
{
    w->head = (int)(seq % FNOS_HIST_MAX);
}

/* Returns the slot this sample landed in. */
static inline int fnos_readout_push(fnos_readout_window_t *w, const fnos_sample_t *sample,
                                    uint32_t interval, int64_t ts)
{
    int slot = w->head;
    fnos_readout_store(w, slot, sample, interval, ts);
    w->head = (slot + 1) % FNOS_HIST_MAX;
    if (w->count < FNOS_HIST_MAX) w->count++;
    return slot;
}

/* The accepted slot, or -1 when this sample was already published. */
static inline int fnos_readout_accept(fnos_readout_t *r, const fnos_status_t *s, bool restart,
                                      const fnos_sample_t *sample)
{
    uint32_t interval;
    if (!fnos_sample_accept(&r->clock, s, restart, &interval)) return -1;
    int64_t ts = s->source_ts > 1000000000LL && s->source_ts < 4000000000LL ? s->source_ts : 0;
    return fnos_readout_push(&r->window, sample, interval, ts);
}

static inline fnos_readings_t fnos_readout_readings(const fnos_readout_window_t *w)
{
    int latest = (w->head + FNOS_HIST_MAX - 1) % FNOS_HIST_MAX;
    return (fnos_readings_t){
        .cpu = fnos_readout_average(w->cpu, w->interval, latest, w->count, FNOS_CPU_WINDOW_MS),
        .rx = fnos_readout_average(w->rx, w->interval, latest, w->count, FNOS_READOUT_WINDOW_MS),
        .tx = fnos_readout_average(w->tx, w->interval, latest, w->count, FNOS_READOUT_WINDOW_MS),
        .interval_ms = w->count ? w->interval[latest] : 0,
    };
}
