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
                                         int latest, int count)
{
    unsigned left = FNOS_READOUT_WINDOW_MS;
    double sum = 0;
    float first = values[latest];
    for (int i = latest; count-- > 0 && left && isfinite(values[i]); i = (i ? i : FNOS_HIST_MAX) - 1) {
        first = values[i];
        unsigned part = intervals[i] < left ? intervals[i] : left;
        if (!part) break;
        sum += (double)first * part;
        left -= part;
    }
    return (float)((sum + (double)first * left) / FNOS_READOUT_WINDOW_MS);
}

/* One publication window: the accepted sample sits at head-1, ring slots also serve history. */
typedef struct {
    float cpu[FNOS_HIST_MAX], rx[FNOS_HIST_MAX], tx[FNOS_HIST_MAX];
    uint32_t interval[FNOS_HIST_MAX];
    int head;   /* next write slot */
    int count;
} fnos_readout_window_t;

typedef struct { fnos_sample_clock_t clock; fnos_readout_window_t window; } fnos_readout_t;

/* Returns the slot this sample landed in: the caller stores its other history fields there. */
static inline int fnos_readout_push(fnos_readout_window_t *w, float cpu, float rx, float tx,
                                    uint32_t interval)
{
    int slot = w->head;
    w->cpu[slot] = cpu;
    w->rx[slot] = rx;
    w->tx[slot] = tx;
    w->interval[slot] = interval;
    w->head = (slot + 1) % FNOS_HIST_MAX;
    if (w->count < FNOS_HIST_MAX) w->count++;
    return slot;
}

/* The accepted slot, or -1 when this sample was already published. */
static inline int fnos_readout_accept(fnos_readout_t *r, const fnos_status_t *s, bool restart,
                                      float cpu, float rx, float tx)
{
    uint32_t interval;
    if (!fnos_sample_accept(&r->clock, s, restart, &interval)) return -1;
    return fnos_readout_push(&r->window, cpu, rx, tx, interval);
}

static inline fnos_readings_t fnos_readout_readings(const fnos_readout_window_t *w)
{
    int latest = (w->head + FNOS_HIST_MAX - 1) % FNOS_HIST_MAX;
    return (fnos_readings_t){
        .cpu = fnos_readout_average(w->cpu, w->interval, latest, w->count),
        .rx = fnos_readout_average(w->rx, w->interval, latest, w->count),
        .tx = fnos_readout_average(w->tx, w->interval, latest, w->count),
        .interval_ms = w->count ? w->interval[latest] : 0,
    };
}
