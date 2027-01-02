/* stock210 PCM worker boundary. Only authenticated compressed wireless streams
 * use this AU queue. Native AudioStream/QSA, focus and clock callbacks remain
 * in libairplay; ordinary wired/PCM jitter operations fall through unchanged. */
#include "audio_stream.h"
#include "audio_queue.h"
#include "media.h"
#include "stock210_abi.h"
#include "mainhigh_control.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#ifndef HOOK_AUDIO
#define HOOK_AUDIO 1
#endif

DEFINE_LOG_MODULE(WAUDIO);
#define AUDIO_STREAMS 16u
#define AUDIO_GAP_LINE 6u
struct stream {
    void *jitter;
    cp_audio_queue *queue;
    cp_audio_codec *encoder;
    uint64_t format;
    unsigned eff_latency;
    uint64_t instance_id;
    uint64_t generation;
    cp_audio_geometry geometry;
    unsigned input_frames;
    uint32_t input_timestamp;
    /* 0.8.5-rc4: last logged counters and time (RX side, under rx_lock). */
    struct cp_audio_queue_stats logged;
    uint64_t log_ns;
    uint32_t gap_cursor;     /* 0.8.5-rc6: gaps already logged */
    int16_t input_pcm[960];
};
static struct stream streams[AUDIO_STREAMS];
/* rc5: media.c; the main-high (102) stream's retransmit counters, 0 if none. */
int cp_media_audio_retx(void *jitter,struct cp_mh_stats *out);
unsigned cp_media_audio_rejects(void *jitter,struct cp_mh_reject *out,unsigned max);
/* rc5: retransmit counters at each stream's last audio line. Only the thread
 * that claimed a period under rx_lock reports it; this lock keeps the table. */
static struct { void *jitter; struct cp_mh_stats at; } retx_logged[AUDIO_STREAMS];
static pthread_mutex_t retx_lock = PTHREAD_MUTEX_INITIALIZER;
static int retx_period(void *jitter,struct cp_mh_stats *d)
{
    struct cp_mh_stats now,was;
    unsigned i,slot=0;
    memset(&now,0,sizeof(now));
    memset(d,0,sizeof(*d));
    if(!cp_media_audio_retx(jitter,&now)) return 0;
    pthread_mutex_lock(&retx_lock);
    for(i=0;i<AUDIO_STREAMS;++i) if(retx_logged[i].jitter==jitter){slot=i;break;}
    if(i==AUDIO_STREAMS) {
        for(i=0;i<AUDIO_STREAMS;++i) if(!retx_logged[i].jitter) break;
        slot=i<AUDIO_STREAMS?i:0;
        memset(&retx_logged[slot],0,sizeof(retx_logged[slot]));
        retx_logged[slot].jitter=jitter;
    }
    was=retx_logged[slot].at;
    /* A new session's engine restarts from zero at the same jitter address. */
    if(now.retx_req_tx<was.retx_req_tx || now.retx_resp_rx<was.retx_resp_rx ||
       now.malformed_rx<was.malformed_rx || now.anchor_rx<was.anchor_rx) memset(&was,0,sizeof(was));
    retx_logged[slot].at=now;
    pthread_mutex_unlock(&retx_lock);
    d->retx_req_tx=now.retx_req_tx-was.retx_req_tx;
    d->retx_retry_tx=now.retx_retry_tx-was.retx_retry_tx;
    d->retx_resp_rx=now.retx_resp_rx-was.retx_resp_rx;
    d->retx_futile_rx=now.retx_futile_rx-was.retx_futile_rx;
    d->retx_auth_fail=now.retx_auth_fail-was.retx_auth_fail;
    d->malformed_rx=now.malformed_rx-was.malformed_rx;
    d->anchor_rx=now.anchor_rx-was.anchor_rx;
    d->sync_rx=now.sync_rx-was.sync_rx;
    return 1;
}
static struct {
    int (*init)(void *,int,int,int);
    int (*put_free)(void *,void *);
    int (*put_busy)(void *,void *);
    int (*read)(void *,void *,size_t);
    void (*free)(void *);
    int (*reset)(void *);
    uint32_t (*to_asbd)(uint64_t,uint32_t *,uint32_t *);
} real_jb;
static pthread_once_t jb_once=PTHREAD_ONCE_INIT;
static void resolve_jb(void)
{
    *(void **)(&real_jb.init)=dlsym(RTLD_NEXT,"RTPJitterBufferInit");
    *(void **)(&real_jb.put_free)=dlsym(RTLD_NEXT,"RTPJitterBufferPutFreeNode");
    *(void **)(&real_jb.put_busy)=dlsym(RTLD_NEXT,"RTPJitterBufferPutBusyNode");
    *(void **)(&real_jb.read)=dlsym(RTLD_NEXT,"RTPJitterBufferRead");
    *(void **)(&real_jb.free)=dlsym(RTLD_NEXT,"RTPJitterBufferFree");
    *(void **)(&real_jb.reset)=dlsym(RTLD_NEXT,"RTPJitterBufferReset");
    *(void **)(&real_jb.to_asbd)=dlsym(RTLD_NEXT,"AirPlayAudioFormatToASBD");
}
/* Registry only. RX owns queue/decoder, TX owns encoder/PCM accumulation.
 * Init/free/reset take TX -> RX before changing either side. Media direction
 * gates precede these gates; never call media lifecycle from an emit callback. */
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t tx_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t rx_lock=PTHREAD_MUTEX_INITIALIZER;
static uint64_t stream_generation;
static void stream_mutation_lock(void)
{ pthread_mutex_lock(&tx_lock);pthread_mutex_lock(&rx_lock); }
static void stream_mutation_unlock(void)
{ pthread_mutex_unlock(&rx_lock);pthread_mutex_unlock(&tx_lock); }
static uint64_t now_ns(void)
{ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (uint64_t)t.tv_sec*1000000000u+t.tv_nsec; }
int cp_wireless_audio_enabled(void)
{
    return cp_media_enabled() && cp_wireless_feature_enabled("CP_WIRELESS_AUDIO");
}
int cp_wireless_audio_asbd(uint64_t format,uint32_t *asbd,uint32_t *bits)
{
    cp_audio_geometry g;
    if (!cp_wireless_audio_enabled() || cp_audio_geometry_for(format,&g)) return 0;
    if (!asbd) return 0;
    memset(asbd,0,9*sizeof(*asbd));
    asbd[0]=g.rate; asbd[1]=UINT32_C(0x6c70636d); asbd[2]=12;
    asbd[3]=asbd[5]=g.channels*2; asbd[4]=1; asbd[6]=g.channels; asbd[7]=16;
    if (bits) *bits=16;
    return 1;
}
static struct stream *find(void *jitter)
{ unsigned i; if(!jitter)return NULL;for(i=0;i<AUDIO_STREAMS;++i) if(streams[i].jitter==jitter) return &streams[i]; return NULL; }
struct stream_ticket { struct stream *stream; uint64_t instance_id, generation; };
static struct stream_ticket stream_capture(void *jitter)
{
    struct stream_ticket t={0};
    pthread_mutex_lock(&lock);
    t.stream=find(jitter);
    if(t.stream){t.instance_id=t.stream->instance_id;t.generation=t.stream->generation;}
    pthread_mutex_unlock(&lock);
    return t;
}
static struct stream *stream_begin(struct stream_ticket t,pthread_mutex_t *direction)
{
    int valid;
    if(!t.stream)return NULL;
    pthread_mutex_lock(direction);
    pthread_mutex_lock(&lock);
    valid=t.stream->jitter && t.stream->generation==t.generation;
    pthread_mutex_unlock(&lock);
    if(!valid){pthread_mutex_unlock(direction);return NULL;}
    return t.stream;
}
/* Caller holds both direction gates and the registry lock. A delayed native
 * free/reset must not operate on a replacement at the same jitter address, but
 * an in-place RTPJitterBufferReset on the same instance must never cause a
 * concurrent RTPJitterBufferFree to skip teardown and wedge the slot. */
static int stream_mutation_matches(void *jitter,struct stream_ticket t)
{
    struct stream *current=find(jitter);
    return t.stream ? current==t.stream && current->instance_id==t.instance_id : !current;
}
/* Keep stock/negotiated wireless main-audio jitter buffer (1000 ms from
 * audioLatencyMs) by default: a 320 ms cap starved 2.4 GHz burst/Spotify
 * streams into zero-cushion stuttering. AUDIO_RT_BUFFER_MS=160..1200 can still
 * clamp it explicitly for tuning; 0 or unset leaves it uncapped, while
 * speech/telephony (80 ms) stays untouched. */
static unsigned wireless_rt_buffer_cap_ms(void)
{
    const char *v=getenv("AUDIO_RT_BUFFER_MS");
    char *end=NULL;
    unsigned long n;
    if(!v || !*v)return 0u;
    n=strtoul(v,&end,0);
    if(end==v || *end)return 0u;
    if(n==0u)return 0u;
    if(n<160u)return 160u;
    if(n>1200u)return 1200u;
    return (unsigned)n;
}
HOOK_EXPORT int RTPJitterBufferInit(void *jitter,int rate,int bpf,int latency)
{
    pthread_once(&jb_once,resolve_jb);
    uint64_t format=cp_media_audio_format(jitter);
    unsigned media_latency=cp_media_audio_latency(jitter);
    unsigned eff_latency=latency<0?0:(unsigned)latency;
    int is_alt=cp_media_audio_is_alt(jitter);
    unsigned rt_cap=wireless_rt_buffer_cap_ms();
    int native_latency=latency;
    if(media_latency>eff_latency)eff_latency=media_latency;
    /* 2.4 GHz Wi-Fi RTT jitter can reach 80-120 ms; raise non-zero wireless
     * AltAudio (slot 101, e.g. 80 ms) floor to 160 ms so brief spikes never
     * drop AUs, without adding 80 ms latency to bidirectional telephony (100). */
    if(eff_latency>0u && eff_latency<160u && is_alt)eff_latency=160u;
    if(rt_cap>0u && !is_alt && cp_media_enabled() &&
       (format || media_latency || latency>=500)) {
        if(eff_latency>rt_cap)eff_latency=rt_cap;
        if(native_latency>(int)rt_cap)native_latency=(int)rt_cap;
    }
    cp_audio_geometry geometry;
    int is_compressed=cp_audio_geometry_for(format,&geometry)==0;
    /* Create codec/queue outside tx_lock/rx_lock so starting AltAudio (101)
     * never stalls an active MainHigh (102) real-time QSA read or UDP RX. */
    cp_audio_queue *new_q=NULL;
    if(is_compressed && rate==(int)geometry.rate && bpf==(int)(geometry.channels*2)) {
        new_q=cp_audio_queue_create(format,eff_latency);
    }
    struct stream *s=NULL;
    unsigned i;
    int err;
    stream_mutation_lock();
    pthread_mutex_lock(&lock);
    int duplicate=find(jitter)!=NULL;
    pthread_mutex_unlock(&lock);
    if(duplicate){
        stream_mutation_unlock();
        if(new_q)cp_audio_queue_destroy(new_q);
        return kStateErr;
    }
    err=real_jb.init?real_jb.init(jitter,rate,bpf,native_latency):kUnsupportedErr;
    if(err || !is_compressed) {
        stream_mutation_unlock();
        if(new_q)cp_audio_queue_destroy(new_q);
        if(!err && native_latency!=latency) {
            LOG_INFO(LOG_MODULE,"pcm stream rate=%d bpf=%d latency=%d eff=%d status=%d",
                     rate,bpf,latency,native_latency,err);
        }
        return err;
    }
    pthread_mutex_lock(&lock);
    for(i=0;i<AUDIO_STREAMS;++i) if(!streams[i].jitter) { s=&streams[i]; break; }
    if(!s || stream_generation==UINT64_MAX || rate!=(int)geometry.rate || bpf!=(int)(geometry.channels*2)) err=kStateErr;
    else if(!new_q) err=kUnsupportedErr;
    else {
        s->queue=new_q; new_q=NULL;
        s->format=format; s->eff_latency=eff_latency; s->geometry=geometry; s->instance_id=++stream_generation;
        s->generation=s->instance_id; s->jitter=jitter;
    }
    pthread_mutex_unlock(&lock);
    if(err) {
        if(real_jb.free) real_jb.free(jitter);
    }
    stream_mutation_unlock();
    if(new_q)cp_audio_queue_destroy(new_q);
    LOG_WARN(LOG_MODULE,"compressed stream format=%#llx rate=%d bpf=%d latency=%d eff=%u status=%d",
             (unsigned long long)format,rate,bpf,latency,eff_latency,err);
    return err;
}
HOOK_EXPORT int RTPJitterBufferPutBusyNode(void *jitter,void *node)
{
    pthread_once(&jb_once,resolve_jb);
    struct stream_ticket ticket=stream_capture(jitter);
    struct stream *s=stream_begin(ticket,&rx_lock);
    if(ticket.stream && !s)return kStateErr;
    /* SocketRecvFrom already queued the authenticated AU before stock's
     * unconditional Swap16Mem. Return this unused native node exactly once. */
    int (*real)(void *,void *)=s?real_jb.put_free:real_jb.put_busy;
    int result=real?real(jitter,node):kUnsupportedErr;
    if(s)pthread_mutex_unlock(&rx_lock);
    return result;
}
HOOK_EXPORT int RTPJitterBufferRead(void *jitter,void *buffer,size_t bytes)
{
    int result;
    pthread_once(&jb_once,resolve_jb);
    struct stream_ticket ticket=stream_capture(jitter);
    struct stream *s=stream_begin(ticket,&rx_lock);
    if(s) {
        result=bytes%2?kParamErr:cp_audio_queue_read(s->queue,buffer,bytes/2,now_ns());
        pthread_mutex_unlock(&rx_lock); return result;
    }
    if(ticket.stream)return kStateErr; /* Never fall through a stale owned call. */
    return real_jb.read?real_jb.read(jitter,buffer,bytes):kUnsupportedErr;
}
HOOK_EXPORT void RTPJitterBufferFree(void *jitter)
{
    pthread_once(&jb_once,resolve_jb);
    struct stream_ticket ticket=stream_capture(jitter);
    cp_audio_queue *old_queue=NULL;
    cp_audio_codec *old_encoder=NULL;
    uint64_t old_format=0;
    unsigned old_rate=0;
    int had_stream=0;
    stream_mutation_lock();
    pthread_mutex_lock(&lock);
    if(!stream_mutation_matches(jitter,ticket)) {
        pthread_mutex_unlock(&lock);stream_mutation_unlock();return;
    }
    struct stream *s=find(jitter);
    if(s) {
        had_stream=1;
        old_queue=s->queue;
        old_encoder=s->encoder;
        old_format=s->format;
        old_rate=s->geometry.rate;
        memset(s,0,sizeof(*s));
    }
    pthread_mutex_unlock(&lock);
    if(real_jb.free) real_jb.free(jitter);
    stream_mutation_unlock();
    /* Destroy codec/queue and log stats outside tx_lock/rx_lock so tearing down
     * AltAudio (101) never stalls an active MainHigh (102) QSA read or UDP RX. */
    if(had_stream) {
        struct cp_audio_queue_stats st;
        cp_audio_queue_get_stats(old_queue, &st);
        unsigned gap_ms = old_rate ? (unsigned)(((uint64_t)st.gap_frames * 1000u) / old_rate) : 0u;
        unsigned dec_avg = st.decodes ? (unsigned)(st.decode_us_sum / st.decodes) : 0u;
        unsigned conceal_ms = old_rate ? (unsigned)(((uint64_t)st.conceal_frames * 1000u) / old_rate) : 0u;
        unsigned fec_ms = old_rate ? (unsigned)(((uint64_t)st.fec_frames * 1000u) / old_rate) : 0u;
        LOG_WARN(LOG_MODULE,"stream end format=%#llx resets=%u late_drops=%u reanchors=%u gaps=%u gap_ms=%u concealed_ms=%u fec_ms=%u empty=%u max_lead_ms=%u decodes=%u dec_err=%u dec_resets=%u dec_avg_us=%u dec_max_us=%u",
                 (unsigned long long)old_format,st.resets,st.late_drops,st.reanchors,
                 st.gap_events,gap_ms,conceal_ms,fec_ms,st.empty_events,st.max_lead_ms,
                 st.decodes,st.decode_errors,st.decoder_resets,dec_avg,st.decode_max_us);
        cp_audio_queue_destroy(old_queue);
        cp_audio_codec_destroy(old_encoder);
    }
}
HOOK_EXPORT int RTPJitterBufferReset(void *jitter)
{
    pthread_once(&jb_once,resolve_jb);
    struct stream_ticket ticket=stream_capture(jitter);
    stream_mutation_lock();
    pthread_mutex_lock(&lock);
    if(!stream_mutation_matches(jitter,ticket)) {
        pthread_mutex_unlock(&lock);stream_mutation_unlock();return kStateErr;
    }
    struct stream *s=find(jitter);
    if(s && stream_generation==UINT64_MAX) {
        pthread_mutex_unlock(&lock);stream_mutation_unlock();return kStateErr;
    }
    if(s)s->generation=++stream_generation;
    pthread_mutex_unlock(&lock);
    if(s) {
        cp_audio_queue_reset(s->queue); cp_audio_codec_reset(s->encoder);
        s->input_frames=0;
    }
    int result=real_jb.reset?real_jb.reset(jitter):kUnsupportedErr;
    stream_mutation_unlock();return result;
}
/* 0.8.5-rc4: every 30 s a stream logs what went wrong since its last line:
 * packets that never came (gaps, played as silence), packets that came after
 * their play time (late), the queue running dry (empty), re-anchors/resets,
 * and decoder errors or a decode slower than 20 ms. A clean period logs
 * nothing. The hook logs only WARN lines in the car. */
#define AUDIO_LOG_NS UINT64_C(30000000000)
#define AUDIO_SLOW_DECODE_US 20000u
int cp_wireless_audio_receive(void *jitter,uint32_t timestamp,const void *au,size_t length)
{
    int err=kStateErr,report=0;
    struct cp_audio_queue_stats now_st,was;
    uint64_t format=0,t=now_ns(),period_ms=0;
    unsigned rate=0,latency=0,dec_max=0,ngap=0;
    uint64_t gap_at[AUDIO_GAP_LINE];
    uint32_t gap_len[AUDIO_GAP_LINE];
    struct stream *s=stream_begin(stream_capture(jitter),&rx_lock);
    if(s) {
        err=cp_audio_queue_put(s->queue,timestamp,au,length,t);
        if(!s->log_ns) s->log_ns=t;
        else if(t-s->log_ns>=AUDIO_LOG_NS) {
            cp_audio_queue_get_stats(s->queue,&now_st);
            was=s->logged; s->logged=now_st;
            period_ms=(t-s->log_ns)/UINT64_C(1000000); s->log_ns=t;
            format=s->format; rate=s->geometry.rate; latency=s->eff_latency;
            dec_max=cp_audio_queue_take_decode_max(s->queue);
            ngap=cp_audio_queue_take_gaps(s->queue,&s->gap_cursor,gap_at,gap_len,AUDIO_GAP_LINE);
            report=1;
        }
        pthread_mutex_unlock(&rx_lock);
    }
    if(report) {
        /* Peaks are since the stream began; a period reports them only when
         * they grew in it. */
        unsigned gaps=now_st.gap_events-was.gap_events;
        unsigned gap_ms=rate?(unsigned)(((uint64_t)(now_st.gap_frames-was.gap_frames)*1000u)/rate):0u;
        unsigned late=now_st.late_drops-was.late_drops;
        unsigned empty=now_st.empty_events-was.empty_events;
        unsigned reanchors=now_st.reanchors-was.reanchors;
        unsigned resets=now_st.resets-was.resets;
        unsigned dec_err=now_st.decode_errors-was.decode_errors;
        unsigned decodes=now_st.decodes-was.decodes;
        unsigned dec_avg=decodes?(unsigned)((now_st.decode_us_sum-was.decode_us_sum)/decodes):0u;
        /* 0.8.6 (Opus): concealed and recovered (FEC) time, decoder resets. */
        unsigned conceal_ms=rate?(unsigned)(((uint64_t)(now_st.conceal_frames-was.conceal_frames)*1000u)/rate):0u;
        unsigned fec_ms=rate?(unsigned)(((uint64_t)(now_st.fec_frames-was.fec_frames)*1000u)/rate):0u;
        unsigned dec_resets=now_st.decoder_resets-was.decoder_resets;
        /* rc5: music (102) also reports its retransmit requests: req sent,
         * retry re-sent, ok answered, futile answered as unavailable.
         * rc6: auth failed, anchor (PT 215), sync (PT 212) and rejected
         * control packets, the rejects' heads and each gap's start. */
        struct cp_mh_stats d;
        int retx=retx_period(jitter,&d);
        char retx_text[192]="";
        if(retx) snprintf(retx_text,sizeof(retx_text),
                          " retx_req=%u retx_retry=%u retx_ok=%u retx_futile=%u retx_auth_fail=%u ctl_sync=%u ctl_anchor=%u ctl_rejected=%u",
                          d.retx_req_tx,d.retx_retry_tx,d.retx_resp_rx,d.retx_futile_rx,
                          d.retx_auth_fail,d.sync_rx,d.anchor_rx,d.malformed_rx);
        if(gaps || late || empty || reanchors || resets || dec_err || dec_max>=AUDIO_SLOW_DECODE_US ||
           d.retx_req_tx || d.retx_futile_rx || d.malformed_rx || d.retx_auth_fail)
            LOG_WARN(LOG_MODULE,"audio %llums format=%#llx eff=%u: gaps=%u gap_ms=%u concealed_ms=%u fec_ms=%u late=%u empty=%u reanchors=%u resets=%u decodes=%u dec_err=%u dec_resets=%u dec_avg_us=%u dec_max_us=%u%s",
                     (unsigned long long)period_ms,(unsigned long long)format,latency,
                     gaps,gap_ms,conceal_ms,fec_ms,late,empty,reanchors,resets,decodes,dec_err,dec_resets,dec_avg,dec_max,retx_text);
        if(ngap) {
            char text[AUDIO_GAP_LINE*24]="";
            size_t used=0;
            unsigned k;
            for(k=0;k<ngap && used<sizeof(text);++k) {
                uint64_t ago=t>gap_at[k]?(t-gap_at[k])/UINT64_C(1000000):0;
                unsigned ms=rate?(unsigned)(((uint64_t)gap_len[k]*1000u)/rate):0u;
                int w=snprintf(text+used,sizeof(text)-used," -%llu.%03llus:%ums",
                               (unsigned long long)(ago/1000u),(unsigned long long)(ago%1000u),ms);
                if(w<0) break;
                used+=(size_t)w;
            }
            LOG_WARN(LOG_MODULE,"audio gaps (start before this line:length):%s",text);
        }
        if(retx && d.malformed_rx) {
            struct cp_mh_reject r[4];
            unsigned n=cp_media_audio_rejects(jitter,r,4),k,b;
            for(k=0;k<n;++k) {
                char hex[CP_MH_REJECT_HEAD*3+1];
                size_t used=0;
                for(b=0;b<CP_MH_REJECT_HEAD && b<r[k].length;++b)
                    used+=(size_t)snprintf(hex+used,sizeof(hex)-used,"%02x ",r[k].head[b]);
                hex[used]=0;
                LOG_WARN(LOG_MODULE,"control packet rejected: len=%u reason=%u head=%s",
                         r[k].length,r[k].reason,hex);
            }
        }
    }
    return err;
}
int cp_wireless_audio_encode(void *jitter,uint32_t timestamp,const uint8_t *pcm_be,
                             size_t length,cp_audio_emit emit,void *context)
{
    int err=kStateErr;
    size_t i;
    uint8_t au[CP_AUDIO_AU_MAX];
    if(!pcm_be || length%2 || !emit) return kParamErr;
    struct stream *s=stream_begin(stream_capture(jitter),&tx_lock);
    if(!s)return err;
    if(!s->geometry.opus) goto exit;
    if(!s->encoder) s->encoder=cp_audio_codec_create(s->format,1);
    if(!s->encoder) goto exit;
    if(s->input_frames && s->input_timestamp+s->input_frames!=timestamp) {
        s->input_frames=0; cp_audio_codec_reset(s->encoder);
    }
    err=0;
    for(i=0;i<length;i+=2) {
        if(!s->input_frames) s->input_timestamp=timestamp+(uint32_t)(i/2);
        s->input_pcm[s->input_frames++]=(int16_t)(((uint16_t)pcm_be[i]<<8)|pcm_be[i+1]);
        if(s->input_frames==s->geometry.frames) {
            int n=cp_audio_codec_encode(s->encoder,s->input_pcm,s->input_frames,au,sizeof(au));
            s->input_frames=0;
            if(n<=0 || emit(context,au,(size_t)n,s->input_timestamp)) { err=kStateErr; break; }
        }
    }
exit:
    pthread_mutex_unlock(&tx_lock);
    return err;
}
#if !HOOK_AUDIO
HOOK_EXPORT uint32_t AirPlayAudioFormatToASBD(uint64_t fmt,uint32_t *asbd,uint32_t *bits)
{
    pthread_once(&jb_once,resolve_jb);
    if(cp_wireless_audio_asbd(fmt,asbd,bits)) return 0;
    return real_jb.to_asbd?real_jb.to_asbd(fmt,asbd,bits):(uint32_t)kUnsupportedErr;
}
#endif
