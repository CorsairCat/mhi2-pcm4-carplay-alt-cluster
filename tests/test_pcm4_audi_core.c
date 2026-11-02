/* Regression checks for the byte-identical upstream Audi core, at adverse
 * completion/generation boundaries. No OEM code, threads, sockets or files. */
#include "audi_alt111/alt111.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
static int fail_video_malloc;
static struct { void *pointer; size_t bytes; } allocations[ALT111_QUEUE_CAP+1];
static size_t live_bytes, peak_bytes;
static unsigned live_allocations, total_allocations;
static void *video_malloc(size_t n)
{
    void *p;unsigned i;
    if(fail_video_malloc)return NULL;
    p=malloc(n);if(!p)return NULL;
    for(i=0;i<ALT111_QUEUE_CAP+1;i++)if(!allocations[i].pointer)break;
    assert(i<ALT111_QUEUE_CAP+1);
    allocations[i].pointer=p;allocations[i].bytes=n;
    live_bytes+=n;live_allocations++;total_allocations++;
    if(live_bytes>peak_bytes)peak_bytes=live_bytes;
    assert(live_bytes<=ALT111_QUEUE_BYTES && live_allocations<=ALT111_QUEUE_CAP);
    return p;
}
static void video_free(void *p)
{
    unsigned i;if(!p)return;
    for(i=0;i<ALT111_QUEUE_CAP+1;i++)if(allocations[i].pointer==p)break;
    assert(i<ALT111_QUEUE_CAP+1);
    live_bytes-=allocations[i].bytes;live_allocations--;
    allocations[i].pointer=NULL;allocations[i].bytes=0;free(p);
}
#define malloc video_malloc
#define free video_free
#include "../native/audi_alt111/alt111_video.c"
#undef malloc
#undef free
static void video_resource_churn(void)
{
    struct alt111_video v;unsigned cycle,i;uint64_t stream;
    static const uint8_t config[]={1,66,0,30,255,225,0,2,0x67,0,1,0,2,0x68,0};
    static const uint8_t idr[]={0,0,0,2,0x65,0xaa};
    alt111_video_init(&v);
    for(cycle=0;cycle<10000;cycle++) {
        stream=alt111_video_begin(&v,cycle+1);
        assert(!alt111_video_config(&v,stream,config,sizeof(config)));
        assert(!alt111_video_attach(&v));
        for(i=0;i<ALT111_QUEUE_CAP;i++)assert(!alt111_video_submit(&v,stream,idr,sizeof(idr),1));
        assert(live_bytes==v.queued_bytes && live_allocations==v.count);
        switch(cycle%5) {
        case 0: assert(!alt111_video_end(&v,stream));break;
        case 1: alt111_video_detach(&v);break;
        case 2: assert(alt111_video_submit(&v,stream,idr,sizeof(idr),1)==ALT111_RESTART_CONSUMER);break;
        case 3: assert(alt111_video_config(&v,stream,config,3)==ALT111_INVALID);break;
        default:
            while(v.count) {
                const uint8_t *bytes;size_t size;struct alt111_output_ticket ticket;
                assert(!alt111_video_peek(&v,&bytes,&size,&ticket));
                assert(!alt111_video_advance(&v,&ticket,1));
            }
        }
        assert(!live_bytes && !live_allocations && !v.queued_bytes && !v.count);
    }
    /* Hit the byte limit independently of the 16-entry limit. */
    {
        const size_t n=1024u*1024u;uint8_t *large=malloc(n);
        assert(large);memset(large,0x55,n);
        large[0]=0;large[1]=15;large[2]=255;large[3]=252;large[4]=0x65;
        stream=alt111_video_begin(&v,10001);
        assert(!alt111_video_config(&v,stream,config,sizeof(config)));
        assert(!alt111_video_attach(&v));
        for(i=0;i<3;i++)assert(!alt111_video_submit(&v,stream,large,n,1));
        assert(live_bytes==v.queued_bytes && live_allocations==3);
        assert(alt111_video_submit(&v,stream,large,n,1)==ALT111_RESTART_CONSUMER);
        assert(!live_bytes && !live_allocations);free(large);
    }
    alt111_video_destroy(&v);
    printf("PASS: 10000 queue lifecycles, %u balanced allocations, peak %lu bytes; drain/end/detach/overflow/invalid-config cleanup\n",total_allocations,(unsigned long)peak_bytes);
}
static void video_faults(void)
{
    struct alt111_video v;struct alt111_output_ticket ticket;const uint8_t *bytes;size_t size;unsigned i;
    static const uint8_t config[]={1,66,0,30,255,225,0,2,0x67,0,1,0,2,0x68,0,0xaa};
    static const uint8_t idr[]={0,0,0,2,0x65,0xaa},predicted[]={0,0,0,2,0x41,0xaa};
    uint64_t stream;alt111_video_init(&v);stream=alt111_video_begin(&v,1);
    assert(!alt111_video_config(&v,stream,config,sizeof(config))); /* Opaque Apple tail. */
    assert(!alt111_video_attach(&v));
    assert(alt111_video_submit(&v,stream,predicted,sizeof(predicted),1)==ALT111_WAIT);
    assert(!alt111_video_submit(&v,stream,idr,sizeof(idr),1));assert(!alt111_video_peek(&v,&bytes,&size,&ticket));
    for(i=1;i<ALT111_QUEUE_CAP;i++)assert(!alt111_video_submit(&v,stream,idr,sizeof(idr),1));
    assert(v.count==ALT111_QUEUE_CAP && v.queued_bytes<=ALT111_QUEUE_BYTES);
    assert(alt111_video_submit(&v,stream,idr,sizeof(idr),1)==ALT111_RESTART_CONSUMER && !v.attached && !v.count);
    assert(alt111_video_advance(&v,&ticket,1)==ALT111_STALE);
    assert(!alt111_video_attach(&v));fail_video_malloc=1;
    assert(alt111_video_submit(&v,stream,idr,sizeof(idr),1)==ALT111_NOMEM && !v.attached);
    fail_video_malloc=0;assert(!alt111_video_attach(&v));
    assert(!alt111_video_submit(&v,stream,idr,sizeof(idr),1));assert(!alt111_video_peek(&v,&bytes,&size,&ticket));
    assert(!alt111_video_advance(&v,&ticket,1) && !v.consumer_primed);
    assert(!alt111_video_peek(&v,&bytes,&size,&ticket));assert(!alt111_video_advance(&v,&ticket,size) && v.consumer_primed);
    assert(alt111_video_config(&v,stream,config,3)==ALT111_INVALID && v.config_blocked && !v.attached);
    assert(!alt111_video_config(&v,stream,config,sizeof(config)) && !v.config_blocked);
    assert(alt111_video_submit(&v,stream,idr,ALT111_AU_LIMIT+1,1)==ALT111_INVALID);
    alt111_video_destroy(&v);
    puts("PASS: unchanged Audi video core: opaque config tail, IDR gate, bounded overflow, stale tickets, allocation failure, partial priming, invalid config and oversized AU");
}
int main(void)
{
    video_faults();
    assert(!live_bytes && !live_allocations);
    video_resource_churn();
    struct alt111_control c;struct alt111_command command;uint64_t generation,old_request;unsigned i;
    struct alt111_resync r;struct alt111_resync_snapshot s={1,1,1,10,2,1,1,1};
    assert(!alt111_control_init(&c,1));generation=alt111_control_begin(&c);
    assert(!alt111_control_intent(&c,1,0));assert(!alt111_control_next(&c,1,&command));
    assert(command.type==ALT111_CMD_SHOW);old_request=command.request;
    assert(!alt111_control_complete(&c,generation,command.request,1,2));
    assert(!alt111_control_next(&c,3,&command) && command.type==ALT111_CMD_KEYFRAME);
    assert(!alt111_control_complete(&c,generation,command.request,1,4));
    assert(alt111_control_next(&c,5,&command)==ALT111_WAIT);
    assert(!alt111_control_reacquire(&c,generation));
    assert(!alt111_control_next(&c,6,&command) && command.type==ALT111_CMD_STOP);
    assert(!alt111_control_complete(&c,generation,command.request,1,7));
    assert(!alt111_control_next(&c,8,&command) && command.type==ALT111_CMD_SHOW);
    for(i=0;i<ALT111_ATTEMPTS;i++){
        assert(!alt111_control_complete(&c,generation,command.request,0,9+i*2000));
        if(i+1<ALT111_ATTEMPTS)assert(!alt111_control_next(&c,2008+i*2000,&command));
    }
    assert(c.exhausted && alt111_control_next(&c,100000,&command)==ALT111_WAIT);
    alt111_control_end(&c,generation);assert(alt111_control_begin(&c)!=generation);
    assert(alt111_control_complete(&c,generation,old_request,1,100001)==ALT111_STALE);
    alt111_resync_init(&r);alt111_resync_set_enabled(&r,1);
    assert(!alt111_resync_arm(&r,1,ALT111_RESYNC_REASON_MANUAL,&s));
    assert(alt111_resync_tick(&r,1,&s)==ALT111_RESYNC_REQUEST_KEYFRAME);
    assert(alt111_resync_tick(&r,1000,&s)==ALT111_RESYNC_NONE);
    assert(alt111_resync_tick(&r,1001,&s)==ALT111_RESYNC_REQUEST_KEYFRAME);
    s.source_idrs++;assert(alt111_resync_tick(&r,1002,&s)==ALT111_RESYNC_COMPLETED);
    assert(!alt111_resync_arm(&r,2000,ALT111_RESYNC_REASON_MANUAL,&s));
    s.consumer++;assert(alt111_resync_tick(&r,2001,&s)==ALT111_RESYNC_CANCELLED);
    assert(r.cancel_reason==ALT111_RESYNC_CANCEL_CONSUMER_GEN);
    assert(!alt111_resync_arm(&r,3000,ALT111_RESYNC_REASON_MANUAL,&s));
    s.stream++;assert(alt111_resync_tick(&r,3001,&s)==ALT111_RESYNC_CANCELLED);
    assert(r.cancel_reason==ALT111_RESYNC_CANCEL_STREAM);
    assert(!alt111_resync_arm(&r,4000,ALT111_RESYNC_REASON_MANUAL,&s));
    s.projection_desired=0;assert(alt111_resync_tick(&r,4001,&s)==ALT111_RESYNC_CANCELLED);
    assert(r.cancel_reason==ALT111_RESYNC_CANCEL_PROJECTION);
    puts("PASS: upstream Audi bounded retry, stale-session rejection, one-view keyframe sequencing, fresh-IDR completion and resync cancellation on consumer/stream/projection changes");
    return 0;
}
