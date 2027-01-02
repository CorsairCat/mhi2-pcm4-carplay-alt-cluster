#include "../hook/wireless/audio_queue.h"
#include <opus.h>
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PACKETS 12u
/* Exercise every storage slot, then reuse it without resetting decoder history.
 * Comparing with an independent sequential decoder detects payload aliasing,
 * ordering mistakes and stale slots across wrap/rebuffer/reset. */
static void exercise_full_queue(unsigned bit,uint32_t base)
{
    enum { FULL=64 };
    uint64_t format=UINT64_C(1)<<bit;
    cp_audio_geometry g;
    assert(!cp_audio_geometry_for(format,&g));
    cp_audio_codec *encoder=cp_audio_codec_create(format,1);
    cp_audio_codec *decoder=cp_audio_codec_create(format,0);
    cp_audio_queue *q=cp_audio_queue_create(format,0);
    assert(encoder && decoder && q);
    uint8_t packets[FULL][CP_AUDIO_AU_MAX];
    unsigned lengths[FULL],order[FULL],frames;
    int16_t input[960],reference[FULL*960],output[FULL*960];
    uint32_t random=UINT32_C(0xa492ef37);
    for(unsigned round=0;round<5;++round) {
        if(round==3) {
            /* Reset a nonempty queue after its permutation has changed. */
            assert(!cp_audio_queue_put(q,base,packets[0],lengths[0],1000));
            cp_audio_queue_reset(q);
            cp_audio_codec_reset(decoder);
        }
        for(unsigned i=0;i<FULL;++i) {
            for(unsigned j=0;j<g.frames;++j)
                input[j]=(int16_t)(9000*sin((round*FULL*g.frames+i*g.frames+j)*0.043));
            int n=cp_audio_codec_encode(encoder,input,g.frames,packets[i],CP_AUDIO_AU_MAX);
            assert(n>0);lengths[i]=(unsigned)n;order[i]=i;
            assert(!cp_audio_codec_decode(decoder,packets[i],n,reference+i*g.frames,g.frames,&frames));
            assert(frames==g.frames);
        }
        for(unsigned i=FULL-1;i;--i) {
            random^=random<<13;random^=random>>17;random^=random<<5;
            unsigned j=random%(i+1),swap=order[i];order[i]=order[j];order[j]=swap;
        }
        for(unsigned i=0;i<FULL;++i) {
            unsigned p=order[i];
            assert(!cp_audio_queue_put(q,base+p*g.frames,packets[p],lengths[p],1000));
            /* Duplicates must not consume a free slot, including when full. */
            assert(!cp_audio_queue_put(q,base+p*g.frames,packets[p],lengths[p],1000));
        }
        unsigned done=0,total=FULL*g.frames;
        while(done<total) {
            unsigned n=137;if(n>total-done)n=total-done;
            assert(!cp_audio_queue_read(q,output+done,n,2000));done+=n;
        }
        assert(!memcmp(output,reference,total*sizeof(*output)));
        assert(!cp_audio_queue_read(q,output,1,2000));assert(output[0]==0);
        base+=FULL*g.frames;
    }
    cp_audio_queue_destroy(q);cp_audio_codec_destroy(encoder);cp_audio_codec_destroy(decoder);
}
static void exercise(unsigned bit,uint32_t base)
{
    cp_audio_geometry g;
    uint64_t format=UINT64_C(1)<<bit;
    int16_t input[960],reference[PACKETS*960],output[PACKETS*960];
    uint8_t packets[PACKETS][CP_AUDIO_AU_MAX];
    unsigned lengths[PACKETS],frames;
    cp_audio_codec *encoder=cp_audio_codec_create(format,1);
    cp_audio_codec *decoder=cp_audio_codec_create(format,0);
    assert(!cp_audio_geometry_for(format,&g));
    assert(encoder && decoder);
    for(unsigned i=0;i<PACKETS;++i) {
        for(unsigned j=0;j<g.frames;++j)
            input[j]=(int16_t)(12000*sin(2*3.141592653589793*440*(i*g.frames+j)/g.rate));
        int n=cp_audio_codec_encode(encoder,input,g.frames,packets[i],CP_AUDIO_AU_MAX);
        assert(n>0); lengths[i]=(unsigned)n;
        assert(!cp_audio_codec_decode(decoder,packets[i],n,reference+i*g.frames,g.frames,&frames));
        assert(frames==g.frames);
    }
    /* Compressed data must not require PCM frame-byte alignment. */
    unsigned odd=0;for(unsigned i=0;i<PACKETS;++i)odd|=lengths[i]&1;
    assert(odd);
    cp_audio_queue *q=cp_audio_queue_create(format,60);
    assert(q);
    const unsigned order[PACKETS]={2,0,1,5,4,3,6,8,7,11,10,9};
    for(unsigned i=0;i<PACKETS;++i) {
        unsigned p=order[i];
        assert(!cp_audio_queue_put(q,base+p*g.frames,packets[p],lengths[p],1000000));
        assert(!cp_audio_queue_put(q,base+p*g.frames,packets[p],lengths[p],1000000));
    }
    memset(output,0x55,sizeof(output));
    assert(!cp_audio_queue_read(q,output,g.frames,2000000));
    for(unsigned i=0;i<g.frames;++i)assert(!output[i]);
    /* Deliberately split output through AU boundaries, like QSA callbacks. */
    unsigned done=0,total=PACKETS*g.frames;
    while(done<total) {
        unsigned n=137;if(n>total-done)n=total-done;
        assert(!cp_audio_queue_read(q,output+done,n,100000000));done+=n;
    }
    assert(!memcmp(output,reference,total*sizeof(*output)));
    /* Retransmitted/late AUs cannot alter predictive decoder history. */
    assert(!cp_audio_queue_put(q,base,packets[0],lengths[0],110000000));
    cp_audio_queue_reset(q);
    assert(!cp_audio_queue_put(q,base,packets[0],lengths[0],200000000));
    assert(!cp_audio_queue_read(q,output,g.frames,300000000));
    cp_audio_codec_reset(decoder);
    assert(!cp_audio_codec_decode(decoder,packets[0],lengths[0],input,g.frames,&frames));
    assert(!memcmp(input,output,g.frames*sizeof(*input)));
    assert(cp_audio_queue_put(q,base,packets[0],CP_AUDIO_AU_MAX+1,300000000));
    /* Force bounded overflow and a forward timestamp discontinuity. */
    for(unsigned i=1;i<200;++i)
        assert(!cp_audio_queue_put(q,base+i*g.frames,packets[i%PACKETS],lengths[i%PACKETS],300000000));
    assert(!cp_audio_queue_read(q,output,g.frames,400000000));
    cp_audio_queue_destroy(q);cp_audio_codec_destroy(encoder);cp_audio_codec_destroy(decoder);
}
int main(void)
{
    cp_audio_geometry g;
    assert(cp_audio_geometry_for(0,&g));assert(cp_audio_geometry_for(3,&g));
    assert(!cp_audio_geometry_for(UINT64_C(1)<<23,&g) && g.channels==2 && g.frames==1024);
    assert(!cp_audio_codec_create(UINT64_C(1)<<23,1));
    for(unsigned bit=28;bit<=30;++bit) {
        exercise(bit,1000);exercise(bit,UINT32_MAX-111);
        exercise_full_queue(bit,UINT32_MAX-12345);
    }
    cp_audio_queue *q=cp_audio_queue_create(UINT64_C(1)<<30,20);assert(q);
    uint32_t random=UINT32_C(0x1268abcd);uint8_t packet[1416];int16_t out[2048];
    for(unsigned i=0;i<5000;++i) {
        random^=random<<13;random^=random>>17;random^=random<<5;
        size_t length=random%sizeof(packet)+1;
        for(size_t j=0;j<length;++j)packet[j]=(uint8_t)(random+j*73);
        assert(!cp_audio_queue_put(q,(uint32_t)(i*960+(random%5)*960),packet,length,(uint64_t)i*20000000));
        assert(!cp_audio_queue_read(q,out,random%2049,(uint64_t)i*20000000+100000000));
        if(i%97==0)cp_audio_queue_reset(q);
    }
    assert(cp_audio_queue_read(q,out,SIZE_MAX,0));
    cp_audio_queue_destroy(q);
    /* Verify transient jitter ride-out with 64-frame micro-ramp fade-out/fade-in
     * on a production latency_ms > 0 queue, and rebuffer drop after >= 200ms empty. */
    {
        uint64_t fmt = UINT64_C(1) << 30; /* 48 kHz mono Opus, 960 frames */
        cp_audio_geometry mg;
        assert(!cp_audio_geometry_for(fmt, &mg));
        cp_audio_codec *enc = cp_audio_codec_create(fmt, 1);
        cp_audio_queue *mq = cp_audio_queue_create(fmt, 60);
        assert(enc && mq);
        int16_t tone[960], buf[960];
        uint8_t pkt[CP_AUDIO_AU_MAX];
        for (unsigned j = 0; j < mg.frames; ++j)
            tone[j] = (int16_t)(16000 * cos(2 * 3.141592653589793 * 200.0 * j / mg.rate));
        /* Feed 3 packets to warm up encoder so last_sample is non-zero. */
        for (unsigned k = 0; k < 3; ++k) {
            int n = cp_audio_codec_encode(enc, tone, mg.frames, pkt, sizeof(pkt));
            assert(n > 0);
            assert(!cp_audio_queue_put(mq, 1000 + k * mg.frames, pkt, (unsigned)n, 1000000));
        }
        for (unsigned k = 0; k < 3; ++k) {
            assert(!cp_audio_queue_read(mq, buf, mg.frames, 100000000));
        }
        int16_t end_sample = buf[mg.frames - 1];
        assert(abs(end_sample) > 1000);
        /* Underrun read: first 64 frames ramp smoothly down from end_sample to 0. */
        assert(!cp_audio_queue_read(mq, buf, mg.frames, 120000000));
        assert(abs(buf[0]) > 0 && abs(buf[0]) < abs(end_sample));
        assert(buf[63] == 0 && buf[64] == 0 && buf[mg.frames - 1] == 0);
        /* Next AU arrives right after the 1-period gap -> fades in over 64 frames without stalling. */
        int n = cp_audio_codec_encode(enc, tone, mg.frames, pkt, sizeof(pkt));
        assert(n > 0);
        assert(!cp_audio_queue_put(mq, 1000 + 4 * mg.frames, pkt, (unsigned)n, 130000000));
        assert(!cp_audio_queue_read(mq, buf, mg.frames, 140000000));
        int32_t peak_after_ramp = 0;
        for (unsigned j = 64; j < mg.frames; ++j)
            if (abs(buf[j]) > peak_after_ramp) peak_after_ramp = abs(buf[j]);
        assert(abs(buf[0]) < 1000 && peak_after_ramp > 4000);
        cp_audio_queue_destroy(mq);
        cp_audio_codec_destroy(enc);
    }
    /* MainHigh buffered burst test (latency_ms=1000): 1.2 s bursts ahead of cursor
     * (total lead 2.2 s > old 2.0 s wipe cliff!) must produce ZERO resets and
     * bit-exact PCM, and a 300 ms Wi-Fi hole must NOT trigger a 1000 ms re-anchor. */
    {
        uint64_t fmt = UINT64_C(1) << 30; /* 48 kHz mono Opus, 960 frames = 20 ms/AU */
        cp_audio_geometry mg;
        assert(!cp_audio_geometry_for(fmt, &mg));
        cp_audio_codec *enc = cp_audio_codec_create(fmt, 1);
        cp_audio_codec *refdec = cp_audio_codec_create(fmt, 0);
        cp_audio_queue *bq = cp_audio_queue_create(fmt, 1000);
        assert(enc && refdec && bq);
        enum { TOTAL_AUS = 200 }; /* 4.0 s of audio in 60-AU (1.2 s) bursts */
        int16_t src[960], ref_pcm[TOTAL_AUS * 960], got_pcm[TOTAL_AUS * 960];
        uint8_t pkts[TOTAL_AUS][CP_AUDIO_AU_MAX];
        unsigned lens[TOTAL_AUS], dec_frames = 0;
        for (unsigned k = 0; k < TOTAL_AUS; ++k) {
            for (unsigned j = 0; j < mg.frames; ++j)
                src[j] = (int16_t)(12000 * sin(2 * 3.141592653589793 * 330.0 * (k * mg.frames + j) / mg.rate));
            int n = cp_audio_codec_encode(enc, src, mg.frames, pkts[k], CP_AUDIO_AU_MAX);
            assert(n > 0);
            lens[k] = (unsigned)n;
            assert(!cp_audio_codec_decode(refdec, pkts[k], (size_t)n, ref_pcm + k * mg.frames, mg.frames, &dec_frames));
            assert(dec_frames == mg.frames);
        }
        uint64_t now = 1000000000ULL;
        /* Burst 1 (AUs 0..109 = 2.2 s delivered upfront at t=0, lead > old 2.0 s wipe!). */
        for (unsigned k = 0; k < 110; ++k)
            assert(!cp_audio_queue_put(bq, 10000u + k * mg.frames, pkts[k], lens[k], now));
        now += 1000000000ULL + 1000000ULL; /* Start playout after 1000 ms latency_ms */
        for (unsigned k = 0; k < 50; ++k) {
            assert(!cp_audio_queue_read(bq, got_pcm + k * mg.frames, mg.frames, now));
            now += 20000000ULL;
        }
        /* Burst 2 (AUs 110..199 = 1.8 s more, pushing lead to 2.8 s!). */
        for (unsigned k = 110; k < TOTAL_AUS; ++k)
            assert(!cp_audio_queue_put(bq, 10000u + k * mg.frames, pkts[k], lens[k], now));
        for (unsigned k = 50; k < TOTAL_AUS; ++k) {
            assert(!cp_audio_queue_read(bq, got_pcm + k * mg.frames, mg.frames, now));
            now += 20000000ULL;
        }
        struct cp_audio_queue_stats st;
        cp_audio_queue_get_stats(bq, &st);
        assert(st.resets == 0);
        assert(st.late_drops == 0);
        assert(st.reanchors == 0);
        assert(st.max_lead_ms >= 2100u);
        assert(!memcmp(got_pcm, ref_pcm, sizeof(ref_pcm)));
        /* 300 ms hole (15 periods of 20 ms) must NOT re-anchor when latency_ms >= 250! */
        int16_t hole_buf[960];
        for (unsigned k = 0; k < 15; ++k) {
            assert(!cp_audio_queue_read(bq, hole_buf, mg.frames, now));
            now += 20000000ULL;
        }
        cp_audio_queue_get_stats(bq, &st);
        assert(st.reanchors == 0);
        /* Duplicate stale retransmits (100 copies of one old timestamp) must NOT reset! */
        for (unsigned k = 0; k < 100; ++k)
            assert(!cp_audio_queue_put(bq, 10000u, pkts[0], lens[0], now));
        cp_audio_queue_get_stats(bq, &st);
        assert(st.resets == 0);
        /* 96 distinct advancing late timestamps DO trigger escape-hatch reset and re-anchor. */
        for (unsigned k = 0; k < 96; ++k)
            assert(!cp_audio_queue_put(bq, 10000u + k * mg.frames, pkts[k % TOTAL_AUS], lens[k % TOTAL_AUS], now));
        cp_audio_queue_get_stats(bq, &st);
        assert(st.resets == 1);
        /* Re-anchor after >= 2.0 s silence (105 periods) clears have_input so resumed
         * stream with restarted/lower timestamps plays cleanly instead of blackholing. */
        now += 1000000000ULL + 1000000ULL;
        for (unsigned k = 0; k < 110; ++k) {
            assert(!cp_audio_queue_read(bq, hole_buf, mg.frames, now));
            now += 20000000ULL;
        }
        cp_audio_queue_get_stats(bq, &st);
        assert(st.reanchors >= 1);
        assert(!cp_audio_queue_put(bq, 500u, pkts[0], lens[0], now));
        now += 1000000000ULL + 1000000ULL;
        assert(!cp_audio_queue_read(bq, hole_buf, mg.frames, now));
        cp_audio_queue_get_stats(bq, &st);
        assert(st.resets == 1);
        cp_audio_queue_destroy(bq);
        cp_audio_codec_destroy(refdec);
        cp_audio_codec_destroy(enc);
    }
    /* Repeated micro-underruns stuck at ~0 ms cushion (e.g. bursts smaller than
     * the 2.0 s total-silence threshold) must re-anchor on the 3rd episode to
     * rebuild latency_ms headroom rather than stuttering indefinitely. */
    {
        uint64_t fmt = UINT64_C(1) << 30;
        cp_audio_geometry mg;
        assert(!cp_audio_geometry_for(fmt, &mg));
        cp_audio_codec *enc = cp_audio_codec_create(fmt, 1);
        cp_audio_queue *sq = cp_audio_queue_create(fmt, 600);
        assert(enc && sq);
        int16_t src[960], out[960];
        uint8_t pkt[CP_AUDIO_AU_MAX];
        for (unsigned j = 0; j < mg.frames; ++j)
            src[j] = (int16_t)(9000 * sin(2 * 3.141592653589793 * 440.0 * j / mg.rate));
        int plen = cp_audio_codec_encode(enc, src, mg.frames, pkt, sizeof(pkt));
        assert(plen > 0);
        uint64_t now = 1000000000ULL;
        uint32_t ts = 50000u;
        assert(!cp_audio_queue_put(sq, ts, pkt, (unsigned)plen, now));
        ts += mg.frames;
        now += 601000000ULL;
        assert(!cp_audio_queue_read(sq, out, mg.frames, now)); /* play 1 AU */
        now += 20000000ULL;
        /* Episode 1: brief empty hole -> no reanchor yet */
        assert(!cp_audio_queue_read(sq, out, mg.frames, now));
        ts += mg.frames;
        now += 20000000ULL;
        struct cp_audio_queue_stats st;
        cp_audio_queue_get_stats(sq, &st);
        assert(st.empty_events == 1 && st.reanchors == 0);
        /* Arrive 1 AU, play it (< 4 s healthy), then Episode 2 -> still no reanchor */
        assert(!cp_audio_queue_put(sq, ts, pkt, (unsigned)plen, now));
        assert(!cp_audio_queue_read(sq, out, mg.frames, now));
        ts += mg.frames;
        now += 20000000ULL;
        assert(!cp_audio_queue_read(sq, out, mg.frames, now));
        ts += mg.frames;
        now += 20000000ULL;
        cp_audio_queue_get_stats(sq, &st);
        assert(st.empty_events == 2 && st.reanchors == 0);
        /* Episode 3 triggers clean re-anchor so new burst rebuilds full cushion. */
        assert(!cp_audio_queue_put(sq, ts, pkt, (unsigned)plen, now));
        assert(!cp_audio_queue_read(sq, out, mg.frames, now));
        ts += mg.frames;
        now += 20000000ULL;
        assert(!cp_audio_queue_read(sq, out, mg.frames, now));
        cp_audio_queue_get_stats(sq, &st);
        assert(st.empty_events == 3 && st.reanchors == 1);
        /* Next incoming burst holds deadline for 600 ms before playing cleanly. */
        assert(!cp_audio_queue_put(sq, ts + mg.frames, pkt, (unsigned)plen, now));
        assert(!cp_audio_queue_read(sq, out, mg.frames, now + 100000000ULL));
        assert(out[0] == 0);
        assert(!cp_audio_queue_read(sq, out, mg.frames, now + 601000000ULL));
        cp_audio_queue_destroy(sq);
        cp_audio_codec_destroy(enc);
    }
    /* Missing-packet gap tests:
     * 1. Multi-packet gap (packets 1 and 2 missing, packet 3 already queued):
     *    reading through packet 1's silence MUST NOT prematurely pop packet 3
     *    and advance input_end, so a late RTCP retransmission of packet 2
     *    arriving before packet 2's playout time is accepted (late_drops == 0)
     *    and played cleanly!
     * 2. 0.8.6: an Opus gap is concealed (no silence) and still counted in
     *    gap_events / gap_frames. */
    {
        uint64_t fmt = UINT64_C(1) << 30; /* 48 kHz mono Opus, 960 frames */
        cp_audio_geometry mg;
        assert(!cp_audio_geometry_for(fmt, &mg));
        cp_audio_codec *enc = cp_audio_codec_create(fmt, 1);
        cp_audio_queue *gq = cp_audio_queue_create(fmt, 60);
        assert(enc && gq);
        int16_t tone[960], buf[960];
        uint8_t pkts[5][CP_AUDIO_AU_MAX];
        unsigned lens[5];
        for (unsigned k = 0; k < 5; ++k) {
            for (unsigned j = 0; j < mg.frames; ++j)
                tone[j] = (int16_t)(16000 * cos(2 * 3.141592653589793 * 200.0 * (k * mg.frames + j) / mg.rate));
            int n = cp_audio_codec_encode(enc, tone, mg.frames, pkts[k], CP_AUDIO_AU_MAX);
            assert(n > 0);
            lens[k] = (unsigned)n;
        }
        /* Queue packets 0, 1, and 4 (packets 2 and 3 initially missing). */
        uint64_t now = 1000000000ULL;
        assert(!cp_audio_queue_put(gq, 2000u + 0u * mg.frames, pkts[0], lens[0], now));
        assert(!cp_audio_queue_put(gq, 2000u + 1u * mg.frames, pkts[1], lens[1], now));
        assert(!cp_audio_queue_put(gq, 2000u + 4u * mg.frames, pkts[4], lens[4], now));
        now += 100000000ULL;
        /* Play packets 0 and 1 so last_sample is hot. */
        assert(!cp_audio_queue_read(gq, buf, mg.frames, now));
        assert(!cp_audio_queue_read(gq, buf, mg.frames, now));
        int16_t pre_gap_sample = buf[mg.frames - 1];
        assert(abs(pre_gap_sample) > 1000);
        /* Read across missing packet 2: concealed, not silence, and packet 4
         * MUST NOT be popped yet. */
        assert(!cp_audio_queue_read(gq, buf, mg.frames, now));
        {
            int32_t peak = 0;
            for (unsigned j = 0; j < mg.frames; ++j) if (abs(buf[j]) > peak) peak = abs(buf[j]);
            assert(peak > 2000);
        }
        /* Retransmitted packet 3 arrives right before packet 3's playout! */
        assert(!cp_audio_queue_put(gq, 2000u + 3u * mg.frames, pkts[3], lens[3], now));
        struct cp_audio_queue_stats st;
        cp_audio_queue_get_stats(gq, &st);
        assert(st.late_drops == 0);
        assert(st.gap_events == 1);
        assert(st.gap_frames == mg.frames);
        assert(st.conceal_frames == mg.frames && st.fec_frames == 0);
        /* Reading packet 3 plays real audio. */
        assert(!cp_audio_queue_read(gq, buf, mg.frames, now));
        int32_t peak_after_ramp = 0;
        for (unsigned j = 64; j < mg.frames; ++j)
            if (abs(buf[j]) > peak_after_ramp) peak_after_ramp = abs(buf[j]);
        assert(peak_after_ramp > 4000);
        /* Packet 4 still plays cleanly right after packet 3. */
        assert(!cp_audio_queue_read(gq, buf, mg.frames, now));
        cp_audio_queue_get_stats(gq, &st);
        assert(st.late_drops == 0 && st.gap_events == 1 && st.gap_frames == mg.frames);
        /* Partial-period empty transition (remaining < RAMP_FRAMES): read 940
         * frames of packet 4, then read 960 frames crossing into empty with
         * remaining = 20 < 64 -> must still fade out and arm fade_in cleanly. */
        cp_audio_queue_reset(gq);
        assert(!cp_audio_queue_put(gq, 9000u, pkts[0], lens[0], now));
        assert(!cp_audio_queue_put(gq, 9000u + mg.frames, pkts[1], lens[1], now));
        now += 100000000ULL;
        assert(!cp_audio_queue_read(gq, buf, mg.frames, now));
        assert(!cp_audio_queue_read(gq, buf, mg.frames - 20u, now));
        int16_t tail_buf[64];
        memset(tail_buf, 0x55, sizeof(tail_buf));
        /* Consumes final 20 frames of packet 1 + 20 empty frames (remaining=20 < 64). */
        assert(!cp_audio_queue_read(gq, tail_buf, 40u, now));
        assert(abs(tail_buf[19]) > 500);
        assert(abs(tail_buf[20]) > 0 && abs(tail_buf[20]) < abs(tail_buf[19]));
        assert(tail_buf[39] == 0);
        /* Next packet arriving after empty must fade in from near zero. */
        assert(!cp_audio_queue_put(gq, 9000u + 2u * mg.frames + 20u, pkts[2], lens[2], now));
        assert(!cp_audio_queue_read(gq, buf, mg.frames, now));
        assert(abs(buf[0]) < 1500);
        cp_audio_queue_destroy(gq);
        cp_audio_codec_destroy(enc);
    }
    /* 0.8.6 (Opus, 16 kHz voice): a lost packet right before a queued one is
     * rebuilt from that packet (FEC path); a 40 ms packet is decoded; a bad
     * packet is concealed and the decoder resets only after 3 in a row; a gap
     * over 200 ms stays silence. */
    {
        uint64_t fmt = UINT64_C(1) << 28;
        cp_audio_geometry vg;
        assert(!cp_audio_geometry_for(fmt, &vg) && vg.rate == 16000 && vg.frames == 320);
        int err = 0;
        OpusEncoder *oe = opus_encoder_create(16000, 1, OPUS_APPLICATION_VOIP, &err);
        assert(!err && oe);
        assert(!opus_encoder_ctl(oe, OPUS_SET_INBAND_FEC(1)) && !opus_encoder_ctl(oe, OPUS_SET_PACKET_LOSS_PERC(20)));
        enum { N = 40 };
        uint8_t pk[N][CP_AUDIO_AU_MAX];
        unsigned len[N];
        int16_t tone[640], buf[640];
        uint32_t ts[N], t = 5000u;
        for (unsigned k = 0; k < N; ++k) {
            unsigned fr = k == 10 ? 640u : 320u;      /* packet 10 is 40 ms */
            for (unsigned j = 0; j < fr; ++j)
                tone[j] = (int16_t)(12000 * sin(2 * 3.141592653589793 * 300.0 * (t - 5000u + j) / 16000.0));
            int n = opus_encode(oe, tone, (int)fr, pk[k], CP_AUDIO_AU_MAX);
            assert(n > 0); len[k] = (unsigned)n; ts[k] = t; t += fr;
        }
        cp_audio_queue *vq = cp_audio_queue_create(fmt, 60);
        assert(vq);
        uint64_t now = 1000000000ULL;
        /* Packets 0-9, 11-14 (the 40 ms packet 10 comes later); 5 is lost. */
        for (unsigned k = 0; k < 15; ++k) if (k != 5 && k != 10) assert(!cp_audio_queue_put(vq, ts[k], pk[k], len[k], now));
        assert(!cp_audio_queue_put(vq, ts[10], pk[10], len[10], now));
        now += 100000000ULL;
        struct cp_audio_queue_stats st;
        for (unsigned k = 0; k < 5; ++k) assert(!cp_audio_queue_read(vq, buf, 320, now));
        assert(!cp_audio_queue_read(vq, buf, 320, now));     /* lost packet 5 */
        {
            int32_t peak = 0;
            for (unsigned j = 0; j < 320; ++j) if (abs(buf[j]) > peak) peak = abs(buf[j]);
            assert(peak > 2000);
        }
        cp_audio_queue_get_stats(vq, &st);
        assert(st.conceal_frames == 320 && st.fec_frames == 320 && st.gap_events == 1);
        for (unsigned k = 6; k < 10; ++k) assert(!cp_audio_queue_read(vq, buf, 320, now));
        assert(!cp_audio_queue_read(vq, buf, 640, now));     /* 40 ms packet 10 */
        cp_audio_queue_get_stats(vq, &st);
        assert(st.decode_errors == 0 && st.gap_events == 1);
        {
            int32_t peak = 0;
            for (unsigned j = 0; j < 640; ++j) if (abs(buf[j]) > peak) peak = abs(buf[j]);
            assert(peak > 4000);
        }
        for (unsigned k = 11; k < 15; ++k) assert(!cp_audio_queue_read(vq, buf, 320, now));
        /* Three bad packets in a row (15-17), then good ones: one decoder reset,
         * the bad packets' time concealed, never silence. */
        uint8_t bad[4] = {0xff, 0xff, 0xff, 0xff};
        for (unsigned k = 15; k < 18; ++k) assert(!cp_audio_queue_put(vq, ts[k], bad, sizeof(bad), now));
        for (unsigned k = 18; k < 22; ++k) assert(!cp_audio_queue_put(vq, ts[k], pk[k], len[k], now));
        for (unsigned k = 15; k < 22; ++k) assert(!cp_audio_queue_read(vq, buf, 320, now));
        cp_audio_queue_get_stats(vq, &st);
        assert(st.decode_errors == 3 && st.decoder_resets == 1);
        /* One bad packet: no reset. */
        assert(!cp_audio_queue_put(vq, ts[22], bad, sizeof(bad), now));
        assert(!cp_audio_queue_put(vq, ts[23], pk[23], len[23], now));
        assert(!cp_audio_queue_read(vq, buf, 320, now));
        assert(!cp_audio_queue_read(vq, buf, 320, now));
        cp_audio_queue_get_stats(vq, &st);
        assert(st.decode_errors == 4 && st.decoder_resets == 1);
        /* A 240 ms hole (packets 24-35) stays silence; the 200 ms cap. */
        uint32_t before = st.conceal_frames;
        assert(!cp_audio_queue_put(vq, ts[36], pk[36], len[36], now));
        assert(!cp_audio_queue_read(vq, buf, 320, now));
        cp_audio_queue_get_stats(vq, &st);
        assert(st.conceal_frames == before);
        for (unsigned j = 64; j < 320; ++j) assert(buf[j] == 0);
        /* The rest of the hole stays silence (no concealment once under 200 ms). */
        for (unsigned k = 25; k < 36; ++k) {
            assert(!cp_audio_queue_read(vq, buf, 320, now));
            for (unsigned j = 0; j < 320; ++j) assert(buf[j] == 0);
        }
        cp_audio_queue_get_stats(vq, &st);
        assert(st.conceal_frames == before && st.gap_frames >= 12u * 320u);
        /* Packet 36 plays again. */
        assert(!cp_audio_queue_read(vq, buf, 320, now));
        {
            int32_t peak = 0;
            for (unsigned j = 64; j < 320; ++j) if (abs(buf[j]) > peak) peak = abs(buf[j]);
            assert(peak > 2000);
        }
        cp_audio_queue_destroy(vq);
        opus_encoder_destroy(oe);
    }
    puts("wireless audio: real Opus encode/decode, reorder, duplicate, wrap, split reads, reset, micro-ramp, MainHigh bursts, gap retx, 0.8.6 concealment/FEC/40 ms/error run/200 ms cap, bounds PASS");
    return 0;
}
