#define _POSIX_C_SOURCE 200809L
#include "pcm4_projection.h"
#define PCM4_TRACE_PATH "/tmp/pcm4-runtime.log"
#include "pcm4_trace.h"
#include <string.h>
static uint64_t micros(void)
{
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;
    return (uint64_t)t.tv_sec*1000000+(uint64_t)t.tv_nsec/1000;
}
static void perf_report(struct pcm4_projection *p)
{
    if(!p->perf_calls)return;
    pcm4_trace("perf-decode-calls-total-us",p->perf_calls,p->perf_total_us);
    pcm4_trace("perf-decode-worst-us-over-33333",p->perf_worst_us,p->perf_slow_frames);
}
static int take(void *opaque)
{
    struct pcm4_projection *p = opaque;
    return p->take(p->hmi_opaque);
}
static int restore(void *opaque, uint32_t context)
{
    struct pcm4_projection *p = opaque;
    return p->restore(p->hmi_opaque, context);
}
static int visible(void *opaque, int show)
{
    struct pcm4_projection *p = opaque;
    return pcm4_display_set_visible(p->display, show);
}
static int emit(void *opaque, const void *data, size_t length, uint64_t timestamp)
{
    struct pcm4_projection *p = opaque;
    uint64_t began=micros(),ended,elapsed;
    int rc;
#ifdef PCM4_JP_POG24
    if(!p->stream.primed)pcm4_trace("decode-enter",length,p->stream.generation);
#endif
    rc = pcm4_display_decode(p->display, data, length, timestamp);
#ifdef PCM4_JP_POG24
    if(!p->stream.primed || rc)pcm4_trace("decode-return",rc,p->stream.generation);
#endif
    ended=micros();
    if(began && ended>=began) {
        elapsed=ended-began;p->perf_calls++;p->perf_total_us+=elapsed;
        if(elapsed>p->perf_worst_us)p->perf_worst_us=elapsed;
        if(elapsed>33333)p->perf_slow_frames++;
        if(p->perf_calls==1 || p->perf_calls%120==0 || rc){
            pcm4_trace("perf-decode-last-us-bytes",elapsed,length);perf_report(p);
        }
    }
    if (rc) { pcm4_trace("decode-failed",rc,length); return -1; }
    if (p->publish) {
        if (p->accepted_frames==INT64_MAX || pcm4_display_set_visible(p->display,1)) return -1;
        /* Publish first picture immediately; further decoded pictures only renew
         * the heartbeat when 500 ms has elapsed, like the quiet receive loop. */
        if (!p->ready_published || p->now_ms-p->last_heartbeat_ms>=500) {
            if(p->publish(p->publisher,p->stream.generation,p->accepted_frames+1)){
                pcm4_trace("publish-error",p->stream.generation,errno);return -1;
            }
            p->last_heartbeat_ms=p->now_ms;
        }
        p->accepted_frames++;p->last_frame_ms=p->now_ms;
        p->ready_published=1;p->idle_reported=0;return 0;
    }
    return pcm4_handover_frame(&p->handover, p->now_ms);
}
int pcm4_projection_annexb(struct pcm4_projection *p,uint64_t generation,const void *data,size_t n,uint64_t now)
{
    const unsigned char *b=data;size_t at=0;unsigned idr=0,sps=0,pps=0,vcl=0;
    if(!p || !p->stream.emit || p->stream.generation!=generation || !b || !n || n>2u*1024u*1024u+4096u)return -1;
    while(at<n) {
        unsigned type;size_t end;
        if(n-at<5 || memcmp(b+at,"\0\0\0\1",4) || (b[at+4]&0x80))return -1;
        type=b[at+4]&31;idr|=type==5;sps|=type==7;pps|=type==8;vcl|=type==1 || type==5;
        if(type!=1 && type!=5 && type!=6 && type!=7 && type!=8 && type!=9 && type!=10 && type!=11 && type!=12 && type!=13)return -1;
        end=at+5;while(end+4<=n && memcmp(b+end,"\0\0\0\1",4))end++;
        at=end+4<=n?end:n;
    }
    if(!vcl || (!p->stream.primed && !(idr && sps && pps)))return 1;
    p->now_ms=now;if(emit(p,b,n,0))return -1;p->stream.primed=1;return 0;
}
int pcm4_projection_init(struct pcm4_projection *p, struct pcm4_display *display,
                         int (*take_hmi)(void *), int (*restore_hmi)(void *, uint32_t),
                         void *opaque, uint64_t timeout)
{
    struct pcm4_handover_ops ops;
    if (!p || !display || !display->handle || !take_hmi || !restore_hmi || !timeout) return -1;
    memset(p, 0, sizeof(*p)); p->display = display;
    p->take = take_hmi; p->restore = restore_hmi; p->hmi_opaque = opaque;
    ops.take = take; ops.restore = restore; ops.visible = visible; ops.opaque = p;
    return pcm4_handover_init(&p->handover, &ops, timeout);
}
int pcm4_projection_init_external(struct pcm4_projection *p, struct pcm4_display *display,
                                  int (*publish)(void *, uint64_t, uint64_t), void *opaque,
                                  uint64_t timeout)
{
    if (!p || !display || !display->handle || !publish || !timeout) return -1;
    memset(p,0,sizeof(*p)); p->display=display; p->publish=publish;
    p->publisher=opaque; p->timeout_ms=timeout;
    return publish(opaque,0,0);
}
static int withdraw(struct pcm4_projection *p)
{
    int rc=p->publish(p->publisher,p->stream.generation,0);
    p->ready_published=0;p->idle_reported=0;
    p->accepted_frames=0;
    if (pcm4_display_set_visible(p->display,0)) rc=-1;
    return rc;
}
int pcm4_projection_tick(struct pcm4_projection *p, uint64_t now)
{
    if (!p || !p->display) return -1;
    if (!p->publish) return pcm4_handover_tick(&p->handover,now);
    if (p->ready_published) {
        if(now<p->last_heartbeat_ms)return -1;
        if(!p->idle_reported && now>=p->last_frame_ms && now-p->last_frame_ms>=p->timeout_ms){
            p->idle_reported=1;pcm4_trace("renderer-hold-last-frame",now-p->last_frame_ms,p->accepted_frames);
        }
        /* Like Audi, maintain the last decoded surface while this session is
         * valid. Heartbeats renew ownership without inventing decoded frames. */
        /* ready_published proves a picture already decoded. A bounded local
         * transport reconnect may reset primed while that surface is retained;
         * its deadline is enforced by the runtime, not by frame inactivity. */
        if(p->stream.emit && now-p->last_heartbeat_ms>=500){
            if(p->publish(p->publisher,p->stream.generation,p->accepted_frames))return -1;
            p->last_heartbeat_ms=now;
        }
    }
    return 0;
}
int pcm4_projection_begin(struct pcm4_projection *p, uint64_t generation, uint64_t now)
{
    if (!p || !p->display || !generation || generation <= p->stream.generation) return -1;
    if (p->publish) {
        if (withdraw(p)) return -1;
        return pcm4_aux_begin(&p->stream,generation,emit,p);
    }
    if (pcm4_handover_connected(&p->handover, 0, now)) return -1;
    if (pcm4_aux_begin(&p->stream, generation, emit, p)) return -1;
    return pcm4_handover_connected(&p->handover, 1, now);
}
int pcm4_projection_end(struct pcm4_projection *p, uint64_t generation, uint64_t now)
{
    if (!p || generation != p->stream.generation) return -1;
    perf_report(p);
    pcm4_aux_end(&p->stream, generation);
    if (p->publish) return withdraw(p);
    return pcm4_handover_connected(&p->handover, 0, now);
}
int pcm4_projection_configure(struct pcm4_projection *p, uint64_t generation,
                              const void *data, size_t length, uint64_t now)
{
    int rc;
    if (!p || generation != p->stream.generation) return -1;
    /* Reconfiguration drops ownership until a new IDR has decoded. */
    if (p->publish) {
        if (withdraw(p)) { pcm4_aux_end(&p->stream,generation); return -1; }
        rc=pcm4_aux_configure(&p->stream,generation,data,length);
        if (rc) pcm4_aux_end(&p->stream,generation);
        return rc;
    }
    if (pcm4_handover_connected(&p->handover, 0, now)) return -1;
    rc = pcm4_aux_configure(&p->stream, generation, data, length);
    if (rc) { pcm4_aux_end(&p->stream, generation); return rc; }
    return pcm4_handover_connected(&p->handover, 1, now);
}
int pcm4_projection_feed(struct pcm4_projection *p, uint64_t generation,
                         const void *data, size_t length, uint64_t timestamp,
                         uint64_t now, void *scratch, size_t capacity)
{
    int rc;
    if (!p || generation != p->stream.generation) return -1;
    p->now_ms = now;
    rc = pcm4_aux_access_unit(&p->stream, generation, data, length, timestamp, scratch, capacity);
    if (rc < 0) pcm4_projection_end(p, generation, now);
    return rc;
}
