/* Host test for hook/wireless/spatial103_core.h and the upstream pieces the
 * PCM4 buffered-media receiver relies on (fold-down, route rules, packet
 * queue). No receiver, socket or device is involved. */
#include "wireless/spatial103_core.h"
#include "audio/media_route.h"
#include "audio/apap_lifecycle.h"
#include <assert.h>
#include <stdio.h>

static void test_offer(void)
{
    char text[32];
    cp103_offer o = cp103_make_offer(0, 1, 1, 1);
    assert(o.count == 0);                                  /* switch off: nothing */
    assert(!strcmp(cp103_offer_text(&o, text, sizeof(text)), "none"));
    o = cp103_make_offer(1, 0, 1, 1); assert(o.count == 0); /* unverified profile */
    o = cp103_make_offer(1, 1, 0, 1); assert(o.count == 0); /* no AAC decoder */
    o = cp103_make_offer(1, 1, 1, 0);                       /* decoder library missing */
    assert(o.count == 1 && o.index[0] == 23 && !cp103_offer_has_apac(&o));
    assert(cp103_buffer_size(&o) == 5000000);
    assert(!strcmp(cp103_offer_text(&o, text, sizeof(text)), "23"));
    o = cp103_make_offer(1, 1, 1, 1);
    assert(o.count == 3 && o.index[0] == 66 && o.index[1] == 65 && o.index[2] == 23);
    assert(cp103_buffer_size(&o) == 21168000);
    assert(!strcmp(cp103_offer_text(&o, text, sizeof(text)), "66,65,23"));
    /* 0.8.6 amplifier file: 19 BOSE, 23 Burmester surround; others stereo. */
    assert(cp103_amplifier_parse("19\n", 3) == 19 && cp103_amplifier_parse(" 23\r\n", 5) == 23);
    assert(cp103_amplifier_parse("3", 1) == 3 && cp103_amplifier_parse("", 0) == -1);
    assert(cp103_amplifier_parse("19x\n", 4) == -1 && cp103_amplifier_parse("\n", 1) == -1);
    assert(cp103_amplifier_parse("123456\n", 7) == -1);
    assert(cp103_surround_amplifier(19) && cp103_surround_amplifier(23));
    assert(!cp103_surround_amplifier(17) && !cp103_surround_amplifier(3) && !cp103_surround_amplifier(-1));
}

static cp103_descriptor good(int64_t index)
{
    cp103_descriptor d;
    memset(&d, 0, sizeof(d));
    d.have_index = 1; d.index = index; d.have_key = 1; d.have_apap = 1; d.apap = 1;
    d.have_spf = 1; d.spf = 1024; d.audio_type = "media";
    d.have_audio_format = 1; d.audio_format = index == 23 ? 0x800000 : 0;
    return d;
}

static void test_validate(void)
{
    cp103_offer full = cp103_make_offer(1, 1, 1, 1), stereo = cp103_make_offer(1, 1, 1, 0),
                none = cp103_make_offer(0, 1, 1, 1);
    cp103_descriptor d = good(66);
    assert(cp103_validate(&d, &full) == 0);
    assert(cp103_validate(&d, &none) != 0);                /* switch off refuses every 103 SETUP */
    assert(cp103_validate(&d, &stereo) != 0);              /* APAC without the library */
    d = good(65); assert(cp103_validate(&d, &full) == 0);
    d = good(64); assert(cp103_validate(&d, &full) == 0 && cp103_validate(&d, &stereo) != 0);
    d = good(23); assert(cp103_validate(&d, &full) == 0 && cp103_validate(&d, &stereo) == 0);
    d = good(22); assert(cp103_validate(&d, &full) != 0);  /* 44.1 kHz never offered */
    d = good(66); d.have_key = 0; assert(cp103_validate(&d, &full) != 0);
    d = good(66); d.apap = 0; assert(cp103_validate(&d, &full) != 0);
    d = good(66); d.have_apap = 0; assert(cp103_validate(&d, &full) != 0);
    d = good(66); d.spf = 480; assert(cp103_validate(&d, &full) != 0);
    d = good(66); d.have_is_media = 1; d.is_media = 0; assert(cp103_validate(&d, &full) != 0);
    d = good(66); d.have_is_media = 1; d.is_media = 1; assert(cp103_validate(&d, &full) == 0);
    d = good(66); d.audio_type = "telephony"; assert(cp103_validate(&d, &full) != 0);
    d = good(66); d.audio_type = NULL; assert(cp103_validate(&d, &full) != 0);
    d = good(66); d.audio_format = 0x800000; assert(cp103_validate(&d, &full) != 0);
    d = good(23); d.audio_format = 0; assert(cp103_validate(&d, &full) != 0);
}

static void test_verbs(void)
{
    assert(cp103_verb("SETRATEANCHORTIME", 17, "x", 1) == CP103_VERB_SET_RATE_ANCHOR);
    assert(cp103_verb("POST", 4, "/rateandanchortime", 18) == CP103_VERB_SET_RATE_ANCHOR);
    assert(cp103_verb("SETRATE", 7, "", 0) == CP103_VERB_SET_RATE);
    assert(cp103_verb("GETANCHOR", 9, "", 0) == CP103_VERB_GET_ANCHOR);
    assert(cp103_verb("FLUSHBUFFERED", 13, "", 0) == CP103_VERB_FLUSH);
    assert(cp103_verb("SETMAGICCOOKIE", 14, "", 0) == CP103_VERB_COOKIE);
    /* Everything the stock receiver handles stays with it. */
    assert(cp103_verb("SETUP", 5, "", 0) == CP103_VERB_NONE);
    assert(cp103_verb("RECORD", 6, "", 0) == CP103_VERB_NONE);
    assert(cp103_verb("FLUSH", 5, "", 0) == CP103_VERB_NONE);
    assert(cp103_verb("POST", 4, "/feedback", 9) == CP103_VERB_NONE);
    assert(cp103_verb("POST", 4, "/command", 8) == CP103_VERB_NONE);
    assert(cp103_verb(NULL, 0, NULL, 0) == CP103_VERB_NONE);
}

static void test_time(void)
{
    uint8_t h[15] = { 0 };
    cp103_time base = { 1, 48000, 1000000000, 1000000000 }, out;
    cp103_commit c;
    cp103_net_time n;
    int i;
    /* Value from a real session (upstream note): 46670057988423 / 1e9 s. */
    assert(cp103_media_to_rtp(INT64_C(46670057988423), 1000000000) == 0x85862bdfu);
    assert(cp103_media_to_rtp(48000, 48000) == 48000u);
    assert(cp103_media_to_rtp(-1, 48000) == 0 && cp103_media_to_rtp(1, 0) == 0);
    for (i = 0; i < 8; ++i) h[i] = (uint8_t)(UINT64_C(96000) >> (56 - 8 * i));
    h[8] = 0; h[9] = 0; h[10] = 0xbb; h[11] = 0x80;       /* 48000 */
    h[12] = 0x01; h[13] = 0x02; h[14] = 0x03;
    assert(cp103_packet_rtp(h) == 96000u && cp103_packet_sequence(h) == 0x010203u);
    /* Nothing written yet: the phone's anchor is returned, not "live". */
    memset(&c, 0, sizeof(c));
    assert(cp103_live_anchor(&base, &c, 1, 5, 0, &out) == 0 && out.valid && out.rtp == 48000);
    assert(cp103_live_anchor(NULL, &c, 1, 5, 0, &out) == 0 && !out.valid);
    /* 2 s written, 4800 frames still in the device 50 ms ago. */
    c.have = 1; c.rtp = 48000 + 96000; c.pending = 4800; c.at_ns = UINT64_C(1000000000);
    assert(cp103_live_anchor(&base, &c, 1, UINT64_C(1050000000), 0, &out) == 1);
    assert(out.rtp == 48000 + 96000 - 2400);              /* 50 ms = 2400 frames played since */
    assert(out.scale == 1000000000 && out.value == 1000000000 + INT64_C(1950000000));
    /* Paused: the device queue does not drain. */
    assert(cp103_live_anchor(&base, &c, 0, UINT64_C(1050000000), 0, &out) == 1 && out.rtp == 48000 + 96000 - 4800);
    /* Pause answer: first frame not yet handed over. */
    assert(cp103_live_anchor(&base, &c, 1, UINT64_C(1050000000), 1, &out) == 1 && out.rtp == 48000 + 96000);
    /* Long after the last write the queue is empty, never negative. */
    assert(cp103_live_anchor(&base, &c, 1, UINT64_C(9000000000), 0, &out) == 1 && out.rtp == 48000 + 96000);
    /* RTP wrap. */
    c.rtp = 100; c.pending = 200;
    assert(cp103_live_anchor(NULL, &c, 0, 0, 0, &out) == 1 && (uint32_t)out.rtp == 0xffffff9cu && out.scale == 48000);
    cp103_wall_net_time(0, 500000000, 0, &n);
    assert(n.valid && (uint32_t)n.secs == 2208988800u && n.frac == INT64_C(0x80000000));
    cp103_wall_net_time(0, 900000000, 150, &n);
    assert((uint32_t)n.secs == 2208988801u);
}

static void test_render(void)
{
    float in8[2 * 8] = { 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.2f, 0.4f,
                         1.0f, -1.0f, 0, 0, 0.9f, -0.9f, 0.9f, -0.9f };
    float c71[8] = { 0.3f, 0.1f, 0.2f, 0.5f, 0.6f, 0.4f, 0.2f, 0.4f };  /* C L R Ls Rs LFE Vhl Vhr */
    float in6[6] = { 0.3f, 0.1f, 0.2f, 0.5f, 0.6f, 0.4f };     /* decoder order C L R Ls Rs LFE */
    float in2[2] = { 0.25f, -0.5f }, work[2 * 6];
    int16_t out[2 * 6];
    cp103_limiter lim;
    /* 5.1.2 -> 5.1: each top-middle height at half level into the front and
     * the surround of its side; LFE and centre at unity. No limiter here. */
    assert(cp103_render_apac(in8, 8, SPA_APAC_5_1_2_LAYOUT_TAG, 2, 6, work, out, NULL) == 6);
    assert(out[0] == cp103_s16(0.1f + 0.1f) && out[1] == cp103_s16(0.2f + 0.2f) && out[2] == cp103_s16(0.3f));
    assert(out[3] == cp103_s16(0.4f));
    assert(out[4] == cp103_s16(0.5f + 0.1f) && out[5] == cp103_s16(0.6f + 0.2f));
    assert(out[6] == cp103_s16(1.45f) && out[7] == -32768);    /* saturates, no wrap */
    assert(out[10] == 32767 && out[11] == -32768);
    /* 0x00b80008 (C L R Ls Rs LFE Vhl Vhr): same fold after reordering. */
    assert(cp103_render_apac(c71, 8, CP103_LAYOUT_C_7_1_HEIGHTS, 1, 6, work, out, NULL) == 6);
    assert(out[0] == cp103_s16(0.1f + 0.1f) && out[1] == cp103_s16(0.2f + 0.2f) && out[2] == cp103_s16(0.3f));
    assert(out[3] == cp103_s16(0.4f) && out[4] == cp103_s16(0.5f + 0.1f) && out[5] == cp103_s16(0.6f + 0.2f));
    /* With the limiter, the loud frame is pulled under the ceiling on every
     * channel by the same gain (the image keeps its balance). */
    cp103_limiter_init(&lim);
    assert(cp103_render_apac(in8, 8, SPA_APAC_5_1_2_LAYOUT_TAG, 2, 6, work, out, &lim) == 6);
    assert(lim.blocks == 1 && lim.limited == 1 && lim.min_gain < 0.7f);
    {
        int c;
        for (c = 0; c < 12; ++c) assert(out[c] <= cp103_s16(0.981f) && out[c] >= -cp103_s16(0.981f));
        /* ratio L/R of frame 1 preserved: 1.45 vs -1.45 */
        assert(out[6] == -out[7] || out[6] == -out[7] - 1 || out[6] == -out[7] + 1);
    }
    /* 5.1: decoder order to L R C LFE Ls Rs. */
    assert(cp103_render_apac(in6, 6, SPA_APAC_5_1_LAYOUT_TAG, 1, 6, work, out, NULL) == 6);
    assert(out[0] == cp103_s16(0.1f) && out[1] == cp103_s16(0.2f) && out[2] == cp103_s16(0.3f) &&
           out[3] == cp103_s16(0.4f) && out[4] == cp103_s16(0.5f) && out[5] == cp103_s16(0.6f));
    /* Stereo stays stereo: no upmix. */
    assert(cp103_render_apac(in2, 2, 0, 1, 6, work, out, NULL) == 2);
    assert(out[0] == cp103_s16(0.25f) && out[1] == cp103_s16(-0.5f));
    /* Device refused six channels: 5.1 folded to stereo. */
    assert(cp103_render_apac(in6, 6, SPA_APAC_5_1_LAYOUT_TAG, 1, 2, work, out, NULL) == 2);
    assert(out[0] == cp103_s16(0.7071f * (0.1f + 0.7071f * 0.3f + 0.7071f * 0.5f)));
    assert(out[1] == cp103_s16(0.7071f * (0.2f + 0.7071f * 0.3f + 0.7071f * 0.6f)));
    /* Unknown layouts are not guessed. */
    assert(cp103_render_apac(in8, 8, 0x1234, 2, 6, work, out, NULL) == 0);
    assert(cp103_render_apac(in6, 6, SPA_APAC_5_1_2_LAYOUT_TAG, 1, 6, work, out, NULL) == 0);
    assert(cp103_render_apac(in8, 4, 0, 1, 6, work, out, NULL) == 0);
    assert(cp103_s16(2.0f) == 32767 && cp103_s16(-2.0f) == -32768 && cp103_s16(0) == 0);
}

/* Limiter: quiet blocks pass untouched, a loud block never exceeds the
 * ceiling, and the gain recovers over later quiet blocks. */
static void test_limiter(void)
{
    static float blk[CP103_FRAMES * 6];
    cp103_limiter l;
    size_t i;
    int k;
    float g1;
    cp103_limiter_init(&l);
    for (i = 0; i < CP103_FRAMES * 6; ++i) blk[i] = 0.5f;
    cp103_limit(&l, blk, CP103_FRAMES, 6);
    for (i = 0; i < CP103_FRAMES * 6; ++i) assert(blk[i] == 0.5f);
    assert(l.gain == 1.0f && l.limited == 0);
    for (i = 0; i < CP103_FRAMES * 6; ++i) blk[i] = (i % 2) ? -1.5f : 1.5f;
    cp103_limit(&l, blk, CP103_FRAMES, 6);
    for (i = 0; i < CP103_FRAMES * 6; ++i) assert(blk[i] <= 0.9801f && blk[i] >= -0.9801f);
    assert(l.limited == 1);
    g1 = l.gain;
    assert(g1 > 0.64f && g1 < 0.66f);
    for (k = 0; k < 40; ++k) {
        for (i = 0; i < CP103_FRAMES * 6; ++i) blk[i] = 0.1f;
        cp103_limit(&l, blk, CP103_FRAMES, 6);
        for (i = 0; i < CP103_FRAMES * 6; ++i) assert(blk[i] <= 0.1f);
    }
    assert(l.gain > 0.99f && l.limited == 1);
}

/* Channel statistics find the LFE and the pairs. */
static void test_chstats(void)
{
    static float blk[CP103_FRAMES * 8];
    cp103_chstats s;
    size_t i;
    unsigned b;
    int done = 0;
    cp103_chstats_reset(&s, 8);
    for (b = 0; b < CP103_STATS_BLOCKS; ++b) {
        for (i = 0; i < CP103_FRAMES; ++i) {
            size_t t = (size_t)b * CP103_FRAMES + i;
            float hi = (t % 2) ? 0.3f : -0.3f;                 /* 24 kHz: all high */
            float lo = ((t / 480) % 2) ? 0.3f : -0.3f;         /* 50 Hz square: ~3/4 below 120 Hz */
            float *x = blk + i * 8;
            x[0] = hi; x[1] = 0.9f * hi; x[2] = 0.5f * hi; x[3] = lo;
            x[4] = -hi; x[5] = -hi; x[6] = 0.2f * hi; x[7] = 0.2f * hi;
        }
        done += cp103_chstats_add(&s, blk, CP103_FRAMES);
    }
    assert(done == 1 && cp103_chstats_add(&s, blk, CP103_FRAMES) == 0);
    assert(cp103_chstats_low_pct(&s, 3) > 60 && cp103_chstats_low_pct(&s, 0) < 5);
    assert(cp103_chstats_corr(&s, 0, 1) == 100 && cp103_chstats_corr(&s, 0, 4) == -100);
    assert(cp103_chstats_corr(&s, 6, 7) == 100);
    assert(cp103_chstats_db10(&s, 0) <= -100 && cp103_chstats_db10(&s, 0) >= -120);  /* 0.3 rms = -10.5 dB */
}

/* Call, Siri and alerts over buffered media, as the player applies them. */
static void test_route(void)
{
    spa_media_route_t r;
    int call, siri, media;
    uint64_t t = UINT64_C(1000000000);
    memset(&r, 0, sizeof(r));
    assert(spa_media_route_can_request(&r, t));                /* idle: the player may claim */
    r.hook_owned = 1;
    /* A call is prepared: registered before stock runs, ownership moves to it. */
    assert(spa_media_route_stock_begin_type(&r, &call, 3) == 1);
    assert(!r.hook_owned && !spa_media_route_can_request(&r, t));
    assert(!spa_media_route_take_release(&r));                  /* no torn-down callback from us */
    /* Siri on top of the call; the call ends first: still blocked. */
    assert(spa_media_route_stock_begin_type(&r, &siri, 4) == 1);
    assert(spa_media_route_stock_end(&r, &call, t) == 1);
    assert(!spa_media_route_can_request(&r, t + UINT64_C(60000000)));
    assert(spa_media_route_stock_end(&r, &siri, t) == 1);
    /* 50 ms settle after the last stock stream. */
    assert(!spa_media_route_can_request(&r, t + UINT64_C(49000000)));
    assert(spa_media_route_can_request(&r, t + UINT64_C(50000000)));
    /* A repeated stop changes nothing. */
    assert(spa_media_route_stock_end(&r, &siri, t + UINT64_C(900000000)) == 0);
    assert(spa_media_route_can_request(&r, t + UINT64_C(50000000)));
    /* Realtime media and alerts block as well: one owner of the device. */
    assert(spa_media_route_stock_begin_type(&r, &media, 1) == 1 && !spa_media_route_can_request(&r, t * 2));
    assert(spa_media_route_stock_begin_type(&r, &media, 2) == 0 && !spa_media_route_can_request(&r, t * 2));
    assert(spa_media_route_stock_end(&r, &media, t * 2) == 1);
    assert(spa_media_route_buffered_ready(&r, 1024, 1024, t * 3));
    assert(!spa_media_route_buffered_ready(&r, 512, 1024, t * 3)); /* not a full period yet */
    r.hook_owned = 1;
    assert(spa_media_route_take_release(&r) && !r.hook_owned);
}

static void test_lifecycle(void)
{
    spa_apap_lifecycle_t l;
    spa_apap_flush_range_t range;
    uint8_t packet[100] = { 7 };
    const uint8_t *p;
    size_t n = 0, removed = 0, bytes = 0;
    uint32_t seq = 0, rtp = 0;
    int crossed = 0, i;
    spa_apap_lifecycle_init(&l, 400);
    for (i = 0; i < 4; ++i)
        assert(spa_apap_lifecycle_enqueue(&l, packet, sizeof(packet), 10 + i, 1024u * i, &crossed) == SPA_APAP_ENQUEUE_QUEUED);
    /* Receiver buffer full: the reader must stop (TCP back-pressure). */
    assert(spa_apap_lifecycle_enqueue(&l, packet, sizeof(packet), 14, 4096, &crossed) == SPA_APAP_ENQUEUE_FULL);
    /* Rate 0: queued audio is held, nothing is handed to the decoder. */
    assert(!spa_apap_lifecycle_playing(&l) && !spa_apap_lifecycle_take(&l, &n, &seq, &rtp));
    spa_apap_lifecycle_set_rate(&l, 1);
    p = spa_apap_lifecycle_take(&l, &n, &seq, &rtp);
    assert(p && n == sizeof(packet) && seq == 10 && rtp == 0);
    /* A flush while a packet is being decoded: marked, not freed under it.
     * The upper boundary is inclusive. */
    memset(&range, 0, sizeof(range));
    range.have_until_sequence = 1; range.until_sequence = 12;
    spa_apap_lifecycle_begin_flush(&l, &range, &removed, &bytes);
    assert(l.inflight_discard && removed == 3 && bytes == 300);
    spa_apap_lifecycle_finish(&l, 0);
    p = spa_apap_lifecycle_take(&l, &n, &seq, &rtp);
    assert(p && seq == 13);
    spa_apap_lifecycle_finish(&l, 0);
    /* A late packet from before the boundary is dropped on arrival; the
     * first one after it ends the flush. */
    assert(spa_apap_lifecycle_enqueue(&l, packet, sizeof(packet), 11, 1024, &crossed) == SPA_APAP_ENQUEUE_DROPPED_FLUSH);
    assert(spa_apap_lifecycle_enqueue(&l, packet, sizeof(packet), 14, 4096, &crossed) == SPA_APAP_ENQUEUE_QUEUED && crossed);
    /* Pause keeps what is queued; resume continues with it. */
    spa_apap_lifecycle_set_rate(&l, 0);
    assert(!spa_apap_lifecycle_take(&l, &n, &seq, &rtp) && l.queued_packets == 1);
    spa_apap_lifecycle_set_rate(&l, 1);
    p = spa_apap_lifecycle_take(&l, &n, &seq, &rtp);
    assert(p && seq == 14);
    spa_apap_lifecycle_finish(&l, 0);
    assert(!spa_apap_lifecycle_take(&l, &n, &seq, &rtp));
    spa_apap_lifecycle_dispose(&l);
}

static void test_profile(void)
{
    static uint8_t image[0x45000];
    size_t i;
    const char on[] = "region=mu1476\nspatial_audio=on\nvdata_port=1\n", off[] = "region=mu1502\nspatial_audio=off\n",
               none[] = "region=mu0815\n", near[] = "xspatial_audio=on\nspatial_audio=on \n";
    for (i = 0; i < sizeof(cp103_mu1476_words) / sizeof(cp103_mu1476_words[0]); ++i)
        memcpy(image + cp103_mu1476_words[i].offset, &cp103_mu1476_words[i].word, 4);
    assert(cp103_fingerprint_ok(image, CP103_PREPARE_OFFSET));
    assert(!cp103_fingerprint_ok(image, CP103_PREPARE_OFFSET + 4));   /* relinked image */
    image[0x44954] ^= 1;
    assert(!cp103_fingerprint_ok(image, CP103_PREPARE_OFFSET));       /* one word differs */
    assert(!cp103_fingerprint_ok(NULL, CP103_PREPARE_OFFSET));
    assert(cp103_region_allows(on, sizeof(on) - 1));
    assert(!cp103_region_allows(off, sizeof(off) - 1));
    assert(!cp103_region_allows(none, sizeof(none) - 1));
    assert(!cp103_region_allows(near, sizeof(near) - 1));
    assert(!cp103_region_allows(NULL, 0));
}

int main(void)
{
    test_offer(); test_validate(); test_verbs(); test_time(); test_render(); test_limiter(); test_chstats();
    test_route(); test_lifecycle(); test_profile();
    puts("OK  offer gate, amplifier, SETUP descriptor, control verbs, timeline, 5.1.2/5.1/stereo output, route priority, flush/rate, profile gate");
    return 0;
}
