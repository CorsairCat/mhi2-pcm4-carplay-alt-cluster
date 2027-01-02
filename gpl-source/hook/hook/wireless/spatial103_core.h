/* spatial103_core.h - buffered media stream (type 103) on PCM4: the rules that
 * need no receiver, socket or audio device, so they can be tested on a host.
 *
 * The receiver glue is spatial103.c. Packet framing/decryption, the packet
 * queue, the 5.1.2 fold and the route rules are the upstream files
 * ../audio/apap_crypto.c, apap_lifecycle.c, spatial_downmix.c and
 * media_route.h, used unchanged. See docs/SPATIAL_AUDIO_103.md. */
#ifndef CP_SPATIAL103_CORE_H
#define CP_SPATIAL103_CORE_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "../audio/spatial_downmix.h"

#define CP103_STREAM_TYPE        103
#define CP103_RATE               48000u
#define CP103_FRAMES             1024u
#define CP103_AAC_LC_48K         23      /* AAC-LC 48 kHz stereo */
#define CP103_APAC_STEREO        64
#define CP103_APAC_5_1           65
#define CP103_APAC_5_1_2         66
#define CP103_LEGACY_MASK        0x400000
#define CP103_BUFFER_AAC         5000000
#define CP103_BUFFER_APAC        21168000
#define CP103_MASK_5_1           0xFCu   /* L R C LFE Ls Rs */
#define CP103_MASK_STEREO        0xC0u
#define CP103_ANCHOR_LEAD_MS     150u
#define CP103_OUTPUT_LATENCY_MS  180
#define CP103_PRIME_PACKETS      12u     /* about 256 ms before the first sound */
#define CP103_REPRIME_PACKETS    6u
#define CP103_COOKIE_MAX         16u
#define CP103_COOKIE_BYTES_MAX   (1024u * 1024u)

/* ---- offer ------------------------------------------------------------- */
typedef struct { int count; int index[3]; } cp103_offer;

/* 0.8.6: the amplifier type the HMI add-on wrote from DSISound (the stock tone
 * app's AmplifierVariant input), as text. -1 when absent or not a number. */
static inline int cp103_amplifier_parse(const char *text, size_t n)
{
    size_t i = 0; int v = 0, digits = 0;
    while (i < n && (text[i] == ' ' || text[i] == '\t')) ++i;
    for (; i < n && text[i] >= '0' && text[i] <= '9' && digits < 4; ++i, ++digits) v = v * 10 + (text[i] - '0');
    if (!digits) return -1;
    while (i < n && (text[i] == ' ' || text[i] == '\t' || text[i] == '\r' || text[i] == '\n')) ++i;
    return i == n ? v : -1;
}

/* The two Porsche surround amplifiers (stock isAmplifierPorscheSurround):
 * 19 Premium BOSE Porsche, 23 Advanced Burmester Porsche. Only these get the
 * 5.1 (APAC) offer; every other amplifier, or none read, gets stereo. */
static inline int cp103_surround_amplifier(int type) { return type == 19 || type == 23; }

/* Nothing is offered unless the settings switch is on AND this firmware
 * profile is verified. Stereo content on the buffered stream is AAC-LC, so
 * without an AAC decoder there is no usable offer at all; without the APAC
 * library the offer is stereo only. */
static inline cp103_offer cp103_make_offer(int switch_on, int profile_ok,
                                           int have_aac, int have_apac)
{
    cp103_offer o;
    memset(&o, 0, sizeof(o));
    if (!switch_on || !profile_ok || !have_aac) return o;
    if (have_apac) { o.index[o.count++] = CP103_APAC_5_1_2; o.index[o.count++] = CP103_APAC_5_1; }
    o.index[o.count++] = CP103_AAC_LC_48K;
    return o;
}

static inline int cp103_offer_has(const cp103_offer *o, int64_t index)
{
    int i;
    for (i = 0; o && i < o->count; ++i) if (o->index[i] == index) return 1;
    return 0;
}

static inline int cp103_offer_has_apac(const cp103_offer *o)
{ return cp103_offer_has(o, CP103_APAC_5_1) || cp103_offer_has(o, CP103_APAC_5_1_2); }

/* One receiver buffer for the whole stream: the phone changes codec inside the
 * open connection, so the size follows the largest format in the offer. */
static inline int cp103_buffer_size(const cp103_offer *o)
{ return cp103_offer_has_apac(o) ? CP103_BUFFER_APAC : CP103_BUFFER_AAC; }

/* "66,65,23" for the session log line; "none" when empty. */
static inline const char *cp103_offer_text(const cp103_offer *o, char *out, size_t cap)
{
    size_t n = 0;
    int i;
    if (!out || cap < 16) return "";
    out[0] = 0;
    for (i = 0; o && i < o->count && n + 4 < cap; ++i) {
        int v = o->index[i];
        if (i) out[n++] = ',';
        if (v >= 10) out[n++] = (char)('0' + v / 10 % 10);
        out[n++] = (char)('0' + v % 10);
        out[n] = 0;
    }
    if (!n) { memcpy(out, "none", 5); }
    return out;
}

/* ---- media SETUP descriptor ------------------------------------------- */
typedef struct {
    int have_index;   int64_t index;
    int have_key;                       /* 32-byte stream key present */
    int have_apap;    int64_t apap;     /* packet format flag */
    int have_spf;     int64_t spf;
    int have_is_media; int64_t is_media;
    const char *audio_type;             /* NULL when absent */
    int have_audio_format; int64_t audio_format;
} cp103_descriptor;

/* 0 = acceptable. Anything else refuses the SETUP before stock runs. */
static inline int cp103_validate(const cp103_descriptor *d, const cp103_offer *o)
{
    int apac;
    if (!d || !o || !o->count) return -1;
    if (!d->have_index) return -2;
    apac = d->index == CP103_APAC_5_1 || d->index == CP103_APAC_5_1_2 ||
           d->index == CP103_APAC_STEREO;
    if (d->index == CP103_APAC_STEREO ? !cp103_offer_has_apac(o) : !cp103_offer_has(o, d->index)) return -3;
    if (!d->have_key) return -4;
    if (!d->have_apap || !d->apap) return -5;
    if (!d->have_spf || d->spf != (int64_t)CP103_FRAMES) return -6;
    if (d->have_is_media && !d->is_media) return -7;
    if (!d->audio_type || strcmp(d->audio_type, "media")) return -8;
    if (!d->have_audio_format || d->audio_format != (apac ? 0 : INT64_C(0x800000))) return -9;
    return 0;
}

/* ---- control requests -------------------------------------------------- */
enum { CP103_VERB_NONE = 0, CP103_VERB_SET_RATE_ANCHOR, CP103_VERB_SET_RATE,
       CP103_VERB_GET_ANCHOR, CP103_VERB_FLUSH, CP103_VERB_COOKIE };

static inline int cp103_token(const char *p, size_t n, const char *s)
{ return p && n == strlen(s) && !memcmp(p, s, n); }

static inline int cp103_verb(const char *method, size_t method_len,
                             const char *path, size_t path_len)
{
    if (cp103_token(method, method_len, "SETRATEANCHORTIME")) return CP103_VERB_SET_RATE_ANCHOR;
    if (cp103_token(method, method_len, "SETRATE")) return CP103_VERB_SET_RATE;
    if (cp103_token(method, method_len, "GETANCHOR")) return CP103_VERB_GET_ANCHOR;
    if (cp103_token(method, method_len, "FLUSHBUFFERED")) return CP103_VERB_FLUSH;
    if (cp103_token(method, method_len, "SETMAGICCOOKIE")) return CP103_VERB_COOKIE;
    if (cp103_token(method, method_len, "POST") && cp103_token(path, path_len, "/rateandanchortime"))
        return CP103_VERB_SET_RATE_ANCHOR;
    return CP103_VERB_NONE;
}

/* ---- timeline ---------------------------------------------------------- */
typedef struct { int valid; int64_t rtp, value, scale; } cp103_time;
typedef struct { int valid; int64_t secs, frac, timeline, flags; } cp103_net_time;

/* floor(value / scale * 48000) modulo 2^32, without floating point. */
static inline uint32_t cp103_media_to_rtp(int64_t value, int64_t scale)
{
    uint64_t whole, rest;
    if (value < 0 || scale <= 0) return 0;
    whole = (uint64_t)value / (uint64_t)scale;
    rest = (uint64_t)value % (uint64_t)scale;
    return (uint32_t)(whole * CP103_RATE + (rest * CP103_RATE) / (uint64_t)scale);
}

static inline uint32_t cp103_packet_rtp(const uint8_t *h)
{
    uint64_t v = 0; uint32_t s;
    int i;
    for (i = 0; i < 8; ++i) v = (v << 8) | h[i];
    s = ((uint32_t)h[8] << 24) | ((uint32_t)h[9] << 16) | ((uint32_t)h[10] << 8) | h[11];
    return cp103_media_to_rtp((int64_t)v, (int64_t)(int32_t)s);
}

static inline uint32_t cp103_packet_sequence(const uint8_t *h)
{ return ((uint32_t)h[12] << 16) | ((uint32_t)h[13] << 8) | h[14]; }

/* What the device has been given and when. `pending` is how many of the
 * committed frames were still unplayed at commit time. */
typedef struct {
    int have;
    uint32_t rtp;          /* RTP time of the next frame to be written */
    uint64_t pending;
    uint64_t at_ns;
} cp103_commit;

/* The position that is sounding now (future == 0) or the first frame not yet
 * handed to the device (future != 0, used for a pause). Falls back to the
 * phone's last anchor while nothing has been written. Returns 1 when the
 * answer comes from real output. */
static inline int cp103_live_anchor(const cp103_time *base, const cp103_commit *c,
                                    int playing, uint64_t now_ns, int future,
                                    cp103_time *out)
{
    uint32_t live;
    memset(out, 0, sizeof(*out));
    if (!c || !c->have) {
        if (base && base->valid) *out = *base;
        return 0;
    }
    if (future) live = c->rtp;
    else {
        uint64_t pending = c->pending;
        if (playing && pending && now_ns > c->at_ns) {
            uint64_t gone = ((now_ns - c->at_ns) / 1000u) * CP103_RATE / 1000000u;
            pending = pending > gone ? pending - gone : 0;
        }
        live = c->rtp - (uint32_t)pending;
    }
    out->valid = 1;
    out->rtp = (int64_t)live;
    if (base && base->valid && base->scale > 0) {
        int64_t delta = (int64_t)(int32_t)(live - (uint32_t)base->rtp);
        out->value = base->value + (delta / (int64_t)CP103_RATE) * base->scale +
                     ((delta % (int64_t)CP103_RATE) * base->scale) / (int64_t)CP103_RATE;
        out->scale = base->scale;
    } else {
        out->value = (int64_t)live;
        out->scale = CP103_RATE;
    }
    return 1;
}

/* Wall clock as NTP seconds/fraction, `lead_ms` in the future. Used only when
 * the session clock cannot be read. */
static inline void cp103_wall_net_time(int64_t unix_sec, long nsec, uint32_t lead_ms, cp103_net_time *out)
{
    uint64_t ns = (uint64_t)nsec + (uint64_t)lead_ms * UINT64_C(1000000);
    uint32_t secs = (uint32_t)((uint64_t)unix_sec + UINT64_C(2208988800) + ns / UINT64_C(1000000000));
    memset(out, 0, sizeof(*out));
    out->valid = 1;
    out->secs = (int64_t)(int32_t)secs;
    out->frac = (int64_t)(((ns % UINT64_C(1000000000)) << 32) / UINT64_C(1000000000));
}

/* ---- decoded PCM -> device PCM ----------------------------------------- */
static inline int16_t cp103_s16(float v)
{
    float s = v * 32767.0f;
    if (s >= 32767.0f) return 32767;
    if (s <= -32768.0f) return -32768;
    return (int16_t)(s < 0 ? s - 0.5f : s + 0.5f);
}

/* APAC float PCM in the decoder's own order -> S16 for the device.
 *   8 channels, 5.1.2 layout: upstream fold to 5.1 (L R C LFE Ls Rs)
 *   6 channels, 5.1 layout:   decoder order C L R Ls Rs LFE -> L R C LFE Ls Rs
 *   2 channels:               stereo
 * `sink_channels` is what the device accepted: 6, or 2 when it refused six
 * channels (then 5.1 is folded to stereo). `work` holds frames*6 floats.
 * Returns the channel count written (6 or 2), 0 for an unsupported layout. */
static inline unsigned cp103_render_apac(const float *in, unsigned channels, uint32_t layout,
                                         size_t frames, unsigned sink_channels,
                                         float *work, int16_t *out)
{
    size_t i;
    const float *six = NULL;
    if (!in || !out || !work) return 0;
    if (channels == 2) {
        for (i = 0; i < frames * 2; ++i) out[i] = cp103_s16(in[i]);
        return 2;
    }
    if (channels == SPA_PCM_5_1_2_CHANNELS && layout == SPA_APAC_5_1_2_LAYOUT_TAG) {
        spa_downmix_5_1_2_f32(in, frames, work);
        six = work;
    } else if (channels == SPA_PCM_5_1_CHANNELS && layout == SPA_APAC_5_1_LAYOUT_TAG) {
        spa_reorder_5_1_decoder_to_declared_f32(in, frames, work);
        six = work;
    }
    if (!six) return 0;
    if (sink_channels >= 6) {
        for (i = 0; i < frames * 6; ++i) out[i] = cp103_s16(six[i]);
        return 6;
    }
    for (i = 0; i < frames; ++i) {
        const float *s = six + i * 6;
        out[i * 2]     = cp103_s16(0.7071f * (s[0] + 0.7071f * s[2] + 0.7071f * s[4]));
        out[i * 2 + 1] = cp103_s16(0.7071f * (s[1] + 0.7071f * s[2] + 0.7071f * s[5]));
    }
    return 2;
}

/* ---- firmware profile -------------------------------------------------- */
/* Instruction words of the stock receiver library at the addresses this
 * module relies on (MU1476, 210.81). A different image never matches. */
typedef struct { uint32_t offset, word; } cp103_fingerprint;
#define CP103_STREAM_TYPE_OFFSET   108u
#define CP103_STREAM_AUDIO_OFFSET  112u
#define CP103_SESSION_FAMILY       85u
#define CP103_SESSION_CLOCK        5072u
#define CP103_PREPARE_OFFSET       0x44910u
static const cp103_fingerprint cp103_mu1476_words[] = {
    { 0x44954u, 0xe594306cu },   /* stream type at +108 */
    { 0x44980u, 0xe5940070u },   /* audio type at +112 */
    { 0x24a44u, 0xe5d80055u },   /* session address family at +85 */
    { 0x20a08u, 0xe30123d0u },   /* session clock slot +5072 */
};

static inline int cp103_fingerprint_ok(const uint8_t *base, size_t prepare_offset)
{
    size_t i;
    if (!base || prepare_offset != CP103_PREPARE_OFFSET) return 0;
    for (i = 0; i < sizeof(cp103_mu1476_words) / sizeof(cp103_mu1476_words[0]); ++i) {
        uint32_t w;
        memcpy(&w, base + cp103_mu1476_words[i].offset, sizeof(w));
        if (w != cp103_mu1476_words[i].word) return 0;
    }
    return 1;
}

/* region.conf text: the profile switch is the line "spatial_audio=on". */
static inline int cp103_region_allows(const char *text, size_t length)
{
    static const char want[] = "spatial_audio=on";
    size_t i = 0, n = sizeof(want) - 1;
    while (text && i < length) {
        size_t e = i;
        while (e < length && text[e] != '\n' && text[e] != '\r') ++e;
        if (e - i == n && !memcmp(text + i, want, n)) return 1;
        i = e + 1;
    }
    return 0;
}
#endif
