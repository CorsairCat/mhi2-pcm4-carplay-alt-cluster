/* Bounded AU reorder before decoding: predictive codecs must never be decoded
 * in UDP arrival order. Native QSA consumes the resulting S16 frame timeline. */
#include "audio_queue.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define AU_COUNT 192u /* ~4.46 s @ 44.1 kHz / ~4.09 s @ 48 kHz; fits uint8_t order[] */
#define RAMP_FRAMES 64u /* ~1.3 ms @ 48 kHz micro-fade on jitter silence */
/* Require ~2.1-2.2 s of distinct advancing late AUs before reset so the escape
 * hatch never fights the 2.0 s buffered hold and duplicate retransmits of one
 * stale timestamp can never anchor playout. */
#define CONSEC_LATE_RESET_LIMIT 96u
/* 0.8.6 (Opus): gaps up to this long are concealed, longer ones stay silence;
 * the decoder resets only after this many errors in a row. */
#define CONCEAL_MAX_MS 200u
#define DECODE_ERRORS_RESET 3u
struct au { uint32_t timestamp; unsigned length; uint8_t data[CP_AUDIO_AU_MAX]; };
struct cp_audio_queue {
    cp_audio_codec *codec;
    cp_audio_geometry geometry;
    unsigned count, latency_ms, started, have_input, empty_frames, in_gap;
    unsigned fade_in, consec_late_drops, have_last_late;
    unsigned pcm_concealed, decode_error_run;
    unsigned stutter_events, played_since_empty;
    uint32_t last_late_ts;
    struct cp_audio_queue_stats stats;
    int16_t last_sample[2];
    uint64_t deadline;
    uint32_t cursor, input_end;
    unsigned pcm_frames, pcm_offset;
    uint32_t pcm_stamp;
    uint64_t gap_at_ns[CP_AUDIO_GAP_LOG];
    uint32_t gap_len[CP_AUDIO_GAP_LOG];
    uint32_t gap_count;   /* gaps begun; atomic, the entry is written first */
    int16_t pcm[CP_AUDIO_SAMPLES_MAX];
    struct au au[AU_COUNT];
    /* A permutation of all slots: [0,count) is timestamp ordered, the
     * remainder is free. Moving one-byte indices never relocates AU data. */
    uint8_t order[AU_COUNT];
};
static int32_t distance(uint32_t a,uint32_t b) { return (int32_t)(a-b); }
static uint64_t decode_clock_us(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC,&ts)) return 0;
    return (uint64_t)ts.tv_sec*1000000u+(uint64_t)ts.tv_nsec/1000u;
}
cp_audio_queue *cp_audio_queue_create(uint64_t format,unsigned latency_ms)
{
    cp_audio_queue *q=calloc(1,sizeof(*q));
    if (!q || cp_audio_geometry_for(format,&q->geometry)) goto failed;
    q->codec=cp_audio_codec_create(format,0);
    if (!q->codec) goto failed;
    for (unsigned i=0;i<AU_COUNT;++i) q->order[i]=(uint8_t)i;
    /* Wireless MainHigh AAC-LC (type 102) arrives in bursts with audioLatencyMs=1000;
     * allow up to 1200 ms buffering (192 slots = ~4.46 s @ 44.1 kHz). */
    q->latency_ms=latency_ms>1200?1200:latency_ms;
    return q;
failed:
    cp_audio_queue_destroy(q); return NULL;
}
void cp_audio_queue_destroy(cp_audio_queue *q)
{ if (q) { cp_audio_codec_destroy(q->codec); free(q); } }
void cp_audio_queue_reset(cp_audio_queue *q)
{
    if (!q) return;
    q->count=q->started=q->have_input=q->empty_frames=q->in_gap=q->pcm_frames=q->pcm_offset=0;
    q->pcm_concealed=0; q->decode_error_run=0;
    q->fade_in=0; q->consec_late_drops=0; q->have_last_late=0; q->last_late_ts=0;
    q->stutter_events=0; q->played_since_empty=0;
    q->last_sample[0]=0; q->last_sample[1]=0;
    q->deadline=0;
    cp_audio_codec_reset(q->codec);
}
void cp_audio_queue_get_stats(const cp_audio_queue *q, struct cp_audio_queue_stats *out)
{
    if (!out) return;
    if (!q) { memset(out, 0, sizeof(*out)); return; }
    *out = q->stats;
}
unsigned cp_audio_queue_take_gaps(cp_audio_queue *q, uint32_t *cursor,
                                  uint64_t *at_ns, uint32_t *frames, unsigned max)
{
    uint32_t end, first;
    unsigned n = 0;
    if (!q || !cursor || !at_ns || !frames || !max) return 0;
    end = __atomic_load_n(&q->gap_count, __ATOMIC_ACQUIRE);
    first = *cursor;
    if ((int32_t)(end - first) < 0) first = end;   /* a new queue restarted at 0 */
    if (end - first > CP_AUDIO_GAP_LOG) first = end - CP_AUDIO_GAP_LOG;
    if (end - first > max) first = end - max;
    for (; first != end; ++first, ++n) {
        at_ns[n] = q->gap_at_ns[first % CP_AUDIO_GAP_LOG];
        frames[n] = q->gap_len[first % CP_AUDIO_GAP_LOG];
    }
    *cursor = end;
    return n;
}
uint32_t cp_audio_queue_take_decode_max(cp_audio_queue *q)
{
    return q ? __atomic_exchange_n(&q->stats.decode_period_max_us, 0u, __ATOMIC_RELAXED) : 0u;
}
static void pop(cp_audio_queue *q)
{
    uint8_t slot=q->order[0];
    --q->count;
    memmove(q->order,q->order+1,q->count);
    q->order[q->count]=slot;
}
int cp_audio_queue_put(cp_audio_queue *q,uint32_t timestamp,const void *au,
                       size_t length,uint64_t now)
{
    unsigned i;
    if (!q || !au || !length || length>CP_AUDIO_AU_MAX) return -1;
    if (q->started && distance(timestamp+q->geometry.frames,q->cursor)<=0) {
        if (!q->count && q->pcm_offset>=q->pcm_frames) {
            /* Only count strictly advancing late timestamps (never repeated
             * retransmits of one stale packet). */
            if (!q->have_last_late || distance(timestamp, q->last_late_ts) > 0) {
                q->have_last_late = 1;
                q->last_late_ts = timestamp;
                if (++q->consec_late_drops >= CONSEC_LATE_RESET_LIMIT) {
                    q->stats.resets++;
                    cp_audio_queue_reset(q);
                    /* Fall through to accept this advancing AU as fresh anchor. */
                } else {
                    q->stats.late_drops++;
                    return 0;
                }
            } else {
                q->stats.late_drops++;
                return 0;
            }
        } else {
            q->stats.late_drops++;
            return 0;
        }
    }
    if (q->have_input && distance(timestamp+q->geometry.frames,q->input_end)<=0) {
        if (!q->started && !q->count && q->pcm_offset>=q->pcm_frames) {
            /* Zero-latency stream after underrun (started==0, have_input==1):
             * allow the same advancing-late escape hatch so a timestamp reset
             * never blackholes audio indefinitely while duplicates stay dropped. */
            if (!q->have_last_late || distance(timestamp, q->last_late_ts) > 0) {
                q->have_last_late = 1;
                q->last_late_ts = timestamp;
                if (++q->consec_late_drops >= CONSEC_LATE_RESET_LIMIT) {
                    q->stats.resets++;
                    cp_audio_queue_reset(q);
                    /* Fall through to accept this advancing AU as fresh anchor. */
                } else {
                    q->stats.late_drops++;
                    return 0;
                }
            } else {
                q->stats.late_drops++;
                return 0;
            }
        } else {
            q->stats.late_drops++;
            return 0;
        }
    }
    q->consec_late_drops=0;
    q->have_last_late=0;
    for (i=0;i<q->count;++i) if (q->au[q->order[i]].timestamp==timestamp) return 0;
    /* Forward lead window scales with latency_ms (+2000 ms burst headroom) so
     * MainHigh audioLatencyMs=1000 bursts never wipe the queue at 2.0 s. */
    int32_t fwd_limit=(int32_t)(((uint64_t)q->geometry.rate*(uint64_t)(q->latency_ms+2000u))/1000u);
    int32_t lead=(q->started || q->have_input)?distance(timestamp,q->cursor):0;
    if (lead > 0) {
        uint32_t lead_ms=(uint32_t)(((uint64_t)(uint32_t)lead*1000u)/q->geometry.rate);
        if (lead_ms > q->stats.max_lead_ms) q->stats.max_lead_ms=lead_ms;
    }
    if (q->count==AU_COUNT || ((q->started || q->have_input) && lead>fwd_limit)) {
        q->stats.resets++;
        cp_audio_queue_reset(q);
    }
    uint8_t slot=q->order[q->count];
    for (i=q->count;i && distance(timestamp,q->au[q->order[i-1]].timestamp)<0;--i)
        q->order[i]=q->order[i-1];
    q->order[i]=slot;
    q->au[slot].timestamp=timestamp; q->au[slot].length=(unsigned)length;
    memcpy(q->au[slot].data,au,length); ++q->count;
    if (!q->deadline) q->deadline=now+(uint64_t)q->latency_ms*1000000u+1;
    return 0;
}
static void record_gap(struct cp_audio_queue *q, unsigned n, uint64_t now)
{
    uint32_t g = q->gap_count;
    if (!q->in_gap) {
        q->in_gap = 1;
        q->stats.gap_events++;
        q->gap_at_ns[g % CP_AUDIO_GAP_LOG] = now;
        q->gap_len[g % CP_AUDIO_GAP_LOG] = 0;
        __atomic_store_n(&q->gap_count, g + 1u, __ATOMIC_RELEASE);
        g++;
    }
    if (g) q->gap_len[(g - 1u) % CP_AUDIO_GAP_LOG] += n;
    q->stats.gap_frames += n;
}
/* 0.8.6 (Opus): fill up to one packet of a gap that ends at the queued AU `a`
 * (`ahead` frames before it) with concealment. The last packet before `a` is
 * rebuilt from a's recovery data; earlier ones by plain concealment. The AU
 * stays queued, so a retransmit of a later slot is still taken. */
static int conceal_gap(struct cp_audio_queue *q, const struct au *a, unsigned ahead, uint64_t now)
{
    unsigned step = q->geometry.rate / 400u, chunk, got = 0;
    int fec;
    if (!cp_audio_codec_is_opus(q->codec) || !q->have_input || !step) return 0;
    /* A gap that began as silence stays silence to its end. */
    if (q->in_gap && !q->pcm_concealed) return 0;
    if ((uint64_t)ahead * 1000u > (uint64_t)q->geometry.rate * CONCEAL_MAX_MS) return 0;
    chunk = ahead < q->geometry.frames ? ahead : q->geometry.frames;
    chunk -= chunk % step;
    if (!chunk) return 0;
    fec = chunk == ahead;
    if (cp_audio_codec_conceal(q->codec, fec ? a->data : NULL, fec ? a->length : 0u, chunk,
                               q->pcm, CP_AUDIO_SAMPLES_MAX, &got) || got != chunk)
        return 0;
    record_gap(q, chunk, now);
    q->stats.conceal_frames += chunk;
    if (fec) q->stats.fec_frames += chunk;
    q->pcm_stamp = q->cursor; q->pcm_frames = chunk; q->pcm_offset = 0;
    q->pcm_concealed = 1;
    return 1;
}
static void emit_gap_silence(struct cp_audio_queue *q, int16_t *out,
                             unsigned n, unsigned channels, uint64_t now)
{
    q->pcm_concealed = 0;
    record_gap(q, n, now);
    if (n && (q->last_sample[0] || q->last_sample[1])) {
        unsigned ramp = n < RAMP_FRAMES ? n : RAMP_FRAMES;
        for (unsigned f = 0; f < ramp; ++f) {
            int32_t scale = (int32_t)(ramp - 1u - f);
            for (unsigned c = 0; c < channels; ++c) {
                int32_t v = q->last_sample[c < 2u ? c : 0u];
                out[f * channels + c] = (int16_t)((v * scale) / (int32_t)ramp);
            }
        }
        q->last_sample[0] = 0;
        q->last_sample[1] = 0;
    }
    q->fade_in = RAMP_FRAMES;
}
int cp_audio_queue_read(cp_audio_queue *q,int16_t *out,size_t samples,uint64_t now)
{
    size_t remaining;
    unsigned channels;
    if (!q || !out || samples>65536 || samples%q->geometry.channels) return -1;
    memset(out,0,samples*sizeof(*out));
    channels=q->geometry.channels; remaining=samples/channels;
    if (!q->started) {
        if (!q->count || now<q->deadline) return 0;
        q->cursor=q->au[q->order[0]].timestamp;
        q->started=1;
        q->empty_frames=0;
        q->in_gap=0;
    }
    while (remaining) {
        unsigned n;
        if (q->pcm_offset<q->pcm_frames) {
            int32_t gap=distance(q->pcm_stamp+q->pcm_offset,q->cursor);
            n=q->pcm_frames-q->pcm_offset;
            if(gap<0) {
                unsigned skip=0u-(uint32_t)gap;if(skip>n)skip=n;
                q->pcm_offset+=skip;continue;
            }
            if(gap>0) {
                n=(uint32_t)gap;if(n>remaining)n=(unsigned)remaining;
                emit_gap_silence(q,out,n,channels,now);
                q->cursor+=n;out+=n*channels;remaining-=n;continue;
            }
            /* Concealed audio belongs to the gap it fills (one gap event). */
            if (!q->pcm_concealed) q->in_gap=0;
            if (n>remaining) n=(unsigned)remaining;
            memcpy(out,q->pcm+q->pcm_offset*channels,n*channels*sizeof(*out));
            if (q->fade_in) {
                unsigned ramp = n < q->fade_in ? n : q->fade_in;
                for (unsigned f = 0; f < ramp; ++f) {
                    unsigned pos = (RAMP_FRAMES - q->fade_in) + f + 1u;
                    for (unsigned c = 0; c < channels; ++c) {
                        int32_t v = out[f * channels + c];
                        out[f * channels + c] = (int16_t)((v * (int32_t)pos) / (int32_t)RAMP_FRAMES);
                    }
                }
                q->fade_in -= ramp;
            }
            if (n) {
                q->last_sample[0] = out[(n - 1u) * channels];
                q->last_sample[1] = channels > 1u ? out[(n - 1u) * channels + 1u] : out[(n - 1u) * channels];
            }
            q->pcm_offset+=n; q->cursor+=n;
            if (n) {
                q->played_since_empty += n;
                if (q->played_since_empty >= 4u * q->geometry.rate)
                    q->stutter_events = 0;
            }
        } else if (!q->count) {
            /* A zero-latency queue has no jitter ride-out window; drop straight
             * back to rebuffer so the next AU re-locks cleanly. */
            if (!q->latency_ms) {
                q->started=0; q->deadline=0; q->empty_frames=0; q->in_gap=0;
                q->fade_in=0; q->last_sample[0]=0; q->last_sample[1]=0;
                q->stutter_events=0; q->played_since_empty=0;
                return 0;
            }
            /* Ride out transient Wi-Fi jitter with silence for this read rather
             * than stalling a full latency_ms rebuffer on a single late packet.
             * On full audio periods (>= RAMP_FRAMES), micro-ramp out/in over 64
             * frames (~1.3 ms) to avoid clicks; drop back to rebuffer after 2.0 s
             * of continuous emptiness OR if 3 separate underrun episodes occur
             * without 4 s of clean playback (escapes zero-cushion stutter loops). */
            if (!q->empty_frames) {
                q->stats.empty_events++;
                if (q->latency_ms >= 250u) {
                    if (q->played_since_empty >= 4u * q->geometry.rate)
                        q->stutter_events = 1;
                    else
                        q->stutter_events++;
                    q->played_since_empty = 0;
                }
            }
            if (remaining && (q->last_sample[0] || q->last_sample[1])) {
                unsigned ramp = remaining < RAMP_FRAMES ? (unsigned)remaining : RAMP_FRAMES;
                for (unsigned f = 0; f < ramp; ++f) {
                    int32_t scale = (int32_t)(ramp - 1u - f);
                    for (unsigned c = 0; c < channels; ++c) {
                        int32_t v = q->last_sample[c < 2u ? c : 0u];
                        out[f * channels + c] = (int16_t)((v * scale) / (int32_t)ramp);
                    }
                }
                q->last_sample[0] = 0;
                q->last_sample[1] = 0;
            }
            q->fade_in = RAMP_FRAMES;
            q->cursor+=(uint32_t)remaining;
            q->empty_frames+=(unsigned)remaining;
            /* Short-latency streams re-anchor after 200 ms; buffered MainHigh
             * (>= 250 ms) holds timeline up to 2.0 s across a single stall,
             * or re-anchors earlier once repeated underruns show 0 ms cushion. */
            unsigned empty_limit = q->latency_ms < 250u ? (q->geometry.rate / 5u) : (2u * q->geometry.rate);
            if (q->empty_frames >= empty_limit ||
                (q->latency_ms >= 250u && q->stutter_events >= 3u)) {
                q->stats.reanchors++;
                cp_audio_queue_reset(q);
            }
            return 0;
        } else {
            struct au *a=&q->au[q->order[0]];
            int32_t ahead=distance(a->timestamp,q->cursor);
            unsigned frames=0;
            q->empty_frames=0;
            /* Never pop/decode a future AU while missing packets precede it:
             * advancing input_end early would reject RTCP retransmissions for
             * the remaining gap slots that still have time before playout. */
            if (ahead>0) {
                if (conceal_gap(q,a,(unsigned)ahead,now)) continue;
                n=(uint32_t)ahead;if(n>remaining)n=(unsigned)remaining;
                emit_gap_silence(q,out,n,channels,now);
                q->cursor+=n;out+=n*channels;remaining-=n;continue;
            }
            /* Never feed a retransmitted/overlapping AU to a predictive
             * decoder after a later source timestamp. */
            if(q->have_input && distance(a->timestamp,q->input_end)<0) { pop(q);continue; }
            q->pcm_stamp=a->timestamp;q->pcm_concealed=0;
            q->have_input=1;q->input_end=a->timestamp+q->geometry.frames;
            uint64_t t0=decode_clock_us();
            int err=cp_audio_codec_decode(q->codec,a->data,a->length,q->pcm,
                                          CP_AUDIO_SAMPLES_MAX,&frames);
            uint64_t t1=decode_clock_us();
            pop(q);
            if(t1>=t0) {
                uint64_t us=t1-t0;
                q->stats.decodes++; q->stats.decode_us_sum+=us;
                uint32_t us32=us>UINT32_MAX?UINT32_MAX:(uint32_t)us;
                if(us32>q->stats.decode_max_us) q->stats.decode_max_us=us32;
                if(us32>__atomic_load_n(&q->stats.decode_period_max_us,__ATOMIC_RELAXED))
                    __atomic_store_n(&q->stats.decode_period_max_us,us32,__ATOMIC_RELAXED);
            }
            if(cp_audio_codec_is_opus(q->codec)) {
                /* 0.8.6: an Opus packet may be 2.5-120 ms; a bad one is
                 * concealed like a lost one (the next AU sees the gap), and
                 * the decoder resets only after 3 errors in a row. */
                if(err || !frames) {
                    q->stats.decode_errors++;
                    if(++q->decode_error_run>=DECODE_ERRORS_RESET) {
                        q->decode_error_run=0; q->stats.decoder_resets++;
                        cp_audio_codec_reset(q->codec);
                    }
                    continue;
                }
                q->decode_error_run=0;
                q->input_end=a->timestamp+frames;
            } else if(err || (frames && frames!=q->geometry.frames)) {
                q->stats.decode_errors++;
                q->stats.decoder_resets++;
                cp_audio_codec_reset(q->codec);continue;
            }
            /* The native AAC canary suppresses the first priming AU. An
             * independent FFmpeg decode confirms the next output belongs
             * to the CURRENT AU, not to the suppressed predecessor. Keep
             * its own RTP timestamp; any missing interval stays silence. */
            q->pcm_frames=frames;q->pcm_offset=0;
            continue;
        }
        out+=n*channels; remaining-=n;
    }
    return 0;
}
