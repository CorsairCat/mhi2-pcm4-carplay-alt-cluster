#ifndef PCM4_ZOOM_H
#define PCM4_ZOOM_H
/* Cluster map zoom (A21 r3): the cluster's own map-menu manual zoom (BAP NavSD
 * MapScale_SetGet, handled by the patched CombiBAPListener.setMapScale in the
 * HMI) becomes CarPlay changeMapZoomLevel commands for the cluster UUID.
 *
 * The HMI hands steps over in /tmp/pcm4-cluster-zoom as one record
 *     PCM4ZOOM1\n<epoch> <seq> <total> <step>\nEND1\n
 * epoch: HMI start (ms), seq: request count, total: running signed sum of the
 * clamped steps, step: the last clamped step. A cumulative total means a
 * missed or half-read record loses nothing; a changed epoch (HMI restart)
 * takes only that record's own step.
 *
 * Pure policy, header-only, no I/O and no locks: the command worker owns the
 * state under its mutex. Numbers only; nothing here identifies a phone, car
 * or person. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define PCM4_ZOOM_PATH "/tmp/pcm4-cluster-zoom"
#define PCM4_ZOOM_RECORD_MAX 96u
#define PCM4_ZOOM_PENDING_MAX 8
#define PCM4_ZOOM_INTERVAL_MS 60u
#define PCM4_ZOOM_TAIL_MS 500u
#define PCM4_ZOOM_POLL_MS 50u

struct pcm4_zoom_record {
    unsigned long long epoch, seq;
    long long total;
    int step;
};
struct pcm4_zoom {
    int based, pending, direction;
    struct pcm4_zoom_record base;
    uint64_t last_input_ms, due_ms;
    unsigned accepted, sent, expired, cleared, dropped;
};

static inline int pcm4_zoom_clamp(long long steps)
{
    return steps > PCM4_ZOOM_PENDING_MAX ? PCM4_ZOOM_PENDING_MAX :
        steps < -PCM4_ZOOM_PENDING_MAX ? -PCM4_ZOOM_PENDING_MAX : (int)steps;
}

static inline int pcm4_zoom_number(const char **p, const char *end, int sign_ok, long long *out)
{
    unsigned long long v = 0;
    int negative = 0, digits = 0;
    if (sign_ok && *p < end && **p == '-') { negative = 1; ++*p; }
    while (*p < end && **p >= '0' && **p <= '9') {
        if (++digits > 15) return -1;
        v = v * 10u + (unsigned)(**p - '0');
        ++*p;
    }
    if (!digits) return -1;
    *out = negative ? -(long long)v : (long long)v;
    return 0;
}

/* 0 for one complete record, -1 otherwise (absent, partial, oversize, junk). */
static inline int pcm4_zoom_parse(const char *text, size_t n, struct pcm4_zoom_record *out)
{
    const char *p, *end;
    long long epoch, seq, total, step;
    if (!text) return -1;
    p = text; end = text + n;
    if (n < 18 || n > PCM4_ZOOM_RECORD_MAX || memcmp(p, "PCM4ZOOM1\n", 10)) return -1;
    p += 10;
    if (pcm4_zoom_number(&p, end, 0, &epoch) || p >= end || *p++ != ' ') return -1;
    if (pcm4_zoom_number(&p, end, 0, &seq) || p >= end || *p++ != ' ') return -1;
    if (pcm4_zoom_number(&p, end, 1, &total) || p >= end || *p++ != ' ') return -1;
    if (pcm4_zoom_number(&p, end, 1, &step) || p >= end || *p++ != '\n') return -1;
    if (end - p != 5 || memcmp(p, "END1\n", 5)) return -1;
    if (!seq || !step || step > PCM4_ZOOM_PENDING_MAX || step < -PCM4_ZOOM_PENDING_MAX) return -1;
    out->epoch = (unsigned long long)epoch; out->seq = (unsigned long long)seq;
    out->total = total; out->step = (int)step;
    return 0;
}

static inline void pcm4_zoom_init(struct pcm4_zoom *z) { memset(z, 0, sizeof(*z)); }

/* Teardown, hide, new owner or the gate closing: drop unsent steps and forget
 * the baseline, so a record written while closed never fires later. Returns
 * the number of steps dropped. */
static inline int pcm4_zoom_clear(struct pcm4_zoom *z)
{
    int dropped = z->pending < 0 ? -z->pending : z->pending;
    if (dropped) ++z->cleared;
    z->based = 0; z->pending = 0; z->direction = 0;
    z->last_input_ms = z->due_ms = 0;
    return dropped;
}

static inline void pcm4_zoom_expire(struct pcm4_zoom *z, uint64_t now)
{
    if (z->pending && (now < z->last_input_ms || now - z->last_input_ms > PCM4_ZOOM_TAIL_MS)) {
        z->pending = 0; z->direction = 0; ++z->expired;
    }
}

/* Signed steps into the bounded intent: clamp per request and in total;
 * a reversal drops the unsent old direction and is due at once. */
static inline int pcm4_zoom_offer(struct pcm4_zoom *z, int steps, uint64_t now)
{
    int direction;
    if (!steps || !now) return -1;
    pcm4_zoom_expire(z, now);
    direction = steps > 0 ? 1 : -1;
    if (z->direction && z->direction != direction) { z->pending = 0; z->due_ms = now; }
    if (!z->pending && z->due_ms < now) z->due_ms = now;
    z->pending = pcm4_zoom_clamp((long long)z->pending + pcm4_zoom_clamp(steps));
    z->direction = direction;
    z->last_input_ms = now;
    ++z->accepted;
    return 0;
}

/* One observed record. The first record after a clear is only the baseline.
 * Returns the steps it adds (0: baseline or unchanged). */
static inline int pcm4_zoom_observe(struct pcm4_zoom *z, const struct pcm4_zoom_record *r)
{
    long long delta;
    if (!z->based) { z->base = *r; z->based = 1; return 0; }
    if (r->epoch == z->base.epoch && r->seq == z->base.seq) return 0;
    if (r->epoch != z->base.epoch || r->seq < z->base.seq) delta = r->step;
    else delta = r->total - z->base.total;
    z->base = *r;
    if (!delta) return 0;
    if (delta > PCM4_ZOOM_PENDING_MAX || delta < -PCM4_ZOOM_PENDING_MAX) ++z->dropped;
    return pcm4_zoom_clamp(delta);
}

/* 1 and *direction (changeMapZoomLevel zoomDirection: 1 out, 0 in) when one
 * paced step is due. Positive MapScale steps are taken as zoom out, as on
 * Audi; invert flips that (car-test knob). */
static inline int pcm4_zoom_take(struct pcm4_zoom *z, uint64_t now, int invert, int *direction)
{
    pcm4_zoom_expire(z, now);
    if (!z->pending || now < z->due_ms) return 0;
    *direction = (z->pending > 0) != (invert != 0) ? 1 : 0;
    z->pending += z->pending > 0 ? -1 : 1;
    if (!z->pending) z->direction = 0;
    z->due_ms = now + PCM4_ZOOM_INTERVAL_MS;
    ++z->sent;
    return 1;
}
#endif
