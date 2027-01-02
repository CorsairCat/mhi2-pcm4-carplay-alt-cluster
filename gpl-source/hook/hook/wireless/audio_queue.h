#ifndef CP_WIRELESS_AUDIO_QUEUE_H
#define CP_WIRELESS_AUDIO_QUEUE_H
#include "audio_codec.h"
typedef struct cp_audio_queue cp_audio_queue;
struct cp_audio_queue_stats {
    uint32_t resets;
    uint32_t late_drops;
    uint32_t reanchors;
    uint32_t max_lead_ms;
    uint32_t gap_events;
    uint32_t gap_frames;
    uint32_t empty_events;
    /* 0.8.5-rc4: decoder timing (AAC native/nvmedia or Opus), per stream. */
    uint32_t decodes;
    uint32_t decode_errors;
    uint32_t decode_max_us;
    uint64_t decode_us_sum;
    /* rc5: slowest decode since the last cp_audio_queue_take_decode_max. */
    uint32_t decode_period_max_us;
    /* 0.8.6 (Opus): frames filled by concealment instead of silence, the part
     * of them rebuilt from the next packet's recovery data, and decoder resets
     * (after 3 errors in a row; before 0.8.6 every error reset). */
    uint32_t conceal_frames;
    uint32_t fec_frames;
    uint32_t decoder_resets;
};
cp_audio_queue *cp_audio_queue_create(uint64_t format, unsigned latency_ms);
void cp_audio_queue_destroy(cp_audio_queue *queue);
void cp_audio_queue_reset(cp_audio_queue *queue);
void cp_audio_queue_get_stats(const cp_audio_queue *queue, struct cp_audio_queue_stats *out);
/* rc5: returns the slowest decode since the previous call and starts a new period. */
uint32_t cp_audio_queue_take_decode_max(cp_audio_queue *queue);
/* 0.8.5-rc6: start time (the read clock, ns) and length (frames) of the gaps
 * that began since the caller's *cursor, at most max of the latest ones.
 * Written by the output thread without a lock: log use only. */
#define CP_AUDIO_GAP_LOG 8u
unsigned cp_audio_queue_take_gaps(cp_audio_queue *queue, uint32_t *cursor,
                                  uint64_t *at_ns, uint32_t *frames, unsigned max);
/* Timestamps are in negotiated sample-rate units, time in monotonic ns.
 * Calls are serialized by the owning stream, never by an audio device lock. */
int cp_audio_queue_put(cp_audio_queue *queue, uint32_t timestamp,
                       const void *au, size_t length, uint64_t now_ns);
int cp_audio_queue_read(cp_audio_queue *queue, int16_t *pcm, size_t samples,
                        uint64_t now_ns);
#endif
