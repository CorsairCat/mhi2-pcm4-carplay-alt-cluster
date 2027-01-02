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

/* ---- 5.1.2 -> 5.1 fold ----------------------------------------------- */
/* The two extra channels of Apple's 5.1.2 layout (CoreAudio tag 0x00c20008,
 * L R C LFE Ls Rs Ltm Rtm) are top-MIDDLE speakers: above the listener,
 * between the front and surround pairs. Each height goes at half level into
 * both the front and the surround of its side (an equal-power split with a
 * -3 dB height trim, the same total height power as the Dolby AC-4 default
 * fold). LFE and centre pass at unity. Upstream's fold (heights only into
 * the surrounds, LFE halved) is not used: it puts overhead content behind
 * the front seats and gives 5.1.2 tracks 6 dB less bass than 5.1 tracks. */
#define CP103_HEIGHT_TO_FRONT     0.5f
#define CP103_HEIGHT_TO_SURROUND  0.5f
/* AAC_7_1_C (0x00b80008): C L R Ls Rs LFE Vhl Vhr, the one public 8-channel
 * tag that is "the measured 5.1 decoder order plus two heights". */
#define CP103_LAYOUT_C_7_1_HEIGHTS 0x00b80008u

/* `in` is 8-channel float in the order `order` names (indices of L R C LFE
 * Ls Rs Lh Rh); `out` gets 6 channels L R C LFE Ls Rs. */
static inline void cp103_fold_512(const float *in, const unsigned char order[8], size_t frames,
                                  float hf, float hs, float *out)
{
    size_t i;
    for (i = 0; i < frames; ++i) {
        const float *s = in + i * 8;
        float *d = out + i * 6;
        const float lh = s[order[6]], rh = s[order[7]];
        d[0] = s[order[0]] + hf * lh;
        d[1] = s[order[1]] + hf * rh;
        d[2] = s[order[2]];
        d[3] = s[order[3]];
        d[4] = s[order[4]] + hs * lh;
        d[5] = s[order[5]] + hs * rh;
    }
}

/* ---- linked limiter ---------------------------------------------------- */
/* One gain for all channels of a block, so the image never shifts. The block
 * (1024 frames, 21.3 ms) is complete before it is written, so its peak is
 * known before any of it plays: no look-ahead latency. The gain ramps to its
 * new value over the first 64 frames and recovers with a ~150 ms time
 * constant. Saturation in cp103_s16 stays as the last guard. */
#define CP103_LIMIT_CEILING   0.98f
#define CP103_LIMIT_RAMP      64u
#define CP103_LIMIT_RELEASE   0.133f   /* 1 - exp(-21.3 ms / 150 ms) */
typedef struct { float gain; uint64_t blocks, limited; float min_gain; } cp103_limiter;

static inline void cp103_limiter_init(cp103_limiter *l)
{
    memset(l, 0, sizeof(*l));
    l->gain = 1.0f; l->min_gain = 1.0f;
}

static inline void cp103_limit(cp103_limiter *l, float *pcm, size_t frames, unsigned channels)
{
    size_t i, n = frames * channels;
    float peak = 0, target, from, to;
    if (!l || !pcm || !frames) return;
    for (i = 0; i < n; ++i) {
        float a = pcm[i] < 0 ? -pcm[i] : pcm[i];
        if (a > peak) peak = a;
    }
    target = peak > CP103_LIMIT_CEILING ? CP103_LIMIT_CEILING / peak : 1.0f;
    from = l->gain;
    to = target < from ? target : from + (1.0f - from) * CP103_LIMIT_RELEASE;
    if (to > 1.0f) to = 1.0f;
    if (to > target) to = target;
    l->blocks++;
    if (target < 1.0f) l->limited++;
    if (to < l->min_gain) l->min_gain = to;
    if (from >= 1.0f && to >= 1.0f) { l->gain = 1.0f; return; }
    for (i = 0; i < frames; ++i) {
        float g = i < CP103_LIMIT_RAMP ? from + (to - from) * (float)(i + 1) / (float)CP103_LIMIT_RAMP : to;
        unsigned c;
        /* A falling ramp may still exceed the ceiling early in the block:
         * never let any frame above the ceiling through. */
        if (g > target) g = target;
        for (c = 0; c < channels; ++c) pcm[i * channels + c] *= g;
    }
    l->gain = to;
}

/* ---- channel statistics ------------------------------------------------ */
/* Per-channel level, share of energy below ~120 Hz (one-pole low-pass) and
 * pairwise correlation of decoded multichannel PCM, in the decoder's own
 * order. Logged once per stream so the car log shows which channel is the
 * LFE (low share near 100 %) and which channels pair up. */
#define CP103_STATS_CH 8
#define CP103_STATS_BLOCKS 1400u   /* ~30 s of 1024-frame blocks */
typedef struct {
    unsigned channels, blocks, done;
    float lp[CP103_STATS_CH];
    double energy[CP103_STATS_CH], low[CP103_STATS_CH], cross[CP103_STATS_CH][CP103_STATS_CH];
} cp103_chstats;

static inline void cp103_chstats_reset(cp103_chstats *s, unsigned channels)
{
    memset(s, 0, sizeof(*s));
    s->channels = channels > CP103_STATS_CH ? CP103_STATS_CH : channels;
}

/* Returns 1 once when enough blocks have been seen to log. */
static inline int cp103_chstats_add(cp103_chstats *s, const float *in, size_t frames)
{
    size_t i;
    unsigned a, b, n = s->channels;
    const float k = 0.0155f;   /* one-pole low-pass, fc ~120 Hz at 48 kHz */
    if (!n || s->done || !in) return 0;
    for (i = 0; i < frames; ++i) {
        const float *x = in + i * n;
        for (a = 0; a < n; ++a) {
            s->lp[a] += k * (x[a] - s->lp[a]);
            s->low[a] += (double)s->lp[a] * s->lp[a];
            for (b = a; b < n; ++b) s->cross[a][b] += (double)x[a] * x[b];
        }
    }
    for (a = 0; a < n; ++a) s->energy[a] = s->cross[a][a];
    if (++s->blocks < CP103_STATS_BLOCKS) return 0;
    s->done = 1;
    return 1;
}

/* Integer hundredths, for a log line without floating-point printf. */
static inline int cp103_chstats_corr(const cp103_chstats *s, unsigned a, unsigned b)
{
    double ea = s->energy[a], eb = s->energy[b], c;
    if (a > b) { unsigned t = a; a = b; b = t; }
    if (ea <= 0 || eb <= 0) return 0;
    c = s->cross[a][b];
    {
        /* sqrt without libm: Newton on ea*eb */
        double p = ea * eb, r = p > 1 ? p : 1;
        int it;
        for (it = 0; it < 60; ++it) r = 0.5 * (r + p / r);
        return (int)(100.0 * c / r + (c >= 0 ? 0.5 : -0.5));
    }
}

static inline int cp103_chstats_low_pct(const cp103_chstats *s, unsigned ch)
{
    return s->energy[ch] > 0 ? (int)(100.0 * s->low[ch] / s->energy[ch] + 0.5) : 0;
}

/* Mean-square level in tenths of dBFS (integer, no libm). */
static inline int cp103_chstats_db10(const cp103_chstats *s, unsigned ch)
{
    double ms = s->blocks ? s->energy[ch] / ((double)s->blocks * CP103_FRAMES) : 0;
    int db10 = 0;
    if (ms <= 0) return -999;
    while (ms < 1.0 && db10 > -1200) { ms *= 1.2589254; db10 -= 10; }   /* 1 dB steps */
    return db10;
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
 *   8 channels, 5.1.2 (0x00c20008, L R C LFE Ls Rs Ltm Rtm): fold above
 *   8 channels, 0x00b80008 (C L R Ls Rs LFE Vhl Vhr): same fold, reordered
 *   6 channels, 5.1 layout:   decoder order C L R Ls Rs LFE -> L R C LFE Ls Rs
 *   2 channels:               stereo
 * Six-channel output goes through the linked limiter `lim` (may be NULL).
 * `sink_channels` is what the device accepted: 6, or 2 when it refused six
 * channels (then 5.1 is folded to stereo). `work` holds frames*6 floats.
 * Returns the channel count written (6 or 2), 0 for an unsupported layout. */
static inline unsigned cp103_render_apac(const float *in, unsigned channels, uint32_t layout,
                                         size_t frames, unsigned sink_channels,
                                         float *work, int16_t *out, cp103_limiter *lim)
{
    static const unsigned char kAtmos512[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
    static const unsigned char kC71[8]      = { 1, 2, 0, 5, 3, 4, 6, 7 };
    size_t i;
    const float *six = NULL;
    if (!in || !out || !work) return 0;
    if (channels == 2) {
        for (i = 0; i < frames * 2; ++i) out[i] = cp103_s16(in[i]);
        return 2;
    }
    if (channels == SPA_PCM_5_1_2_CHANNELS && layout == SPA_APAC_5_1_2_LAYOUT_TAG) {
        cp103_fold_512(in, kAtmos512, frames, CP103_HEIGHT_TO_FRONT, CP103_HEIGHT_TO_SURROUND, work);
        six = work;
    } else if (channels == SPA_PCM_5_1_2_CHANNELS && layout == CP103_LAYOUT_C_7_1_HEIGHTS) {
        cp103_fold_512(in, kC71, frames, CP103_HEIGHT_TO_FRONT, CP103_HEIGHT_TO_SURROUND, work);
        six = work;
    } else if (channels == SPA_PCM_5_1_CHANNELS && layout == SPA_APAC_5_1_LAYOUT_TAG) {
        spa_reorder_5_1_decoder_to_declared_f32(in, frames, work);
        six = work;
    }
    if (!six) return 0;
    if (sink_channels >= 6) {
        cp103_limit(lim, work, frames, 6);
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
