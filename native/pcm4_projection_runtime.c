/* Original separate-process PCM4 renderer. Private plaintext Screen stream on
 * loopback only. --enable explicitly opts in; no phone keys enter this process. */
#define _POSIX_C_SOURCE 200809L
#include "pcm4_screen_receiver.h"
#include "pcm4_nv_binding.h"
#include "pcm4_ready.h"
#include "pcm4_profile.h"
#include "pcm4_panel.h"
#include "pcm4_identity.h"
#include "pcm4_video_output.h"
#include "pcm4_cluster_display.h"
#define PCM4_TRACE_PATH "/tmp/pcm4-runtime.log"
#include "pcm4_trace.h"
#include "pcm4_health.h"
#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
static volatile sig_atomic_t quit;
static pid_t owner,supervisor;
static int owner_alive(void){return (!supervisor || getppid()==supervisor) && (owner<=1 || !kill(owner,0) || errno==EPERM);}
static void stop(int signal_number){(void)signal_number;quit=1;}
static uint64_t milliseconds(void)
{struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return(uint64_t)t.tv_sec*1000+(unsigned)t.tv_nsec/1000000;}
static int plaintext(void *opaque,void *data,size_t size){(void)opaque;(void)data;(void)size;return 0;}
static void runtime_health(const struct pcm4_projection *p,uint64_t generation,int connected,size_t partial,const char *phase)
{
    char fields[1024];const char *path="/tmp/pcm4-runtime-health.txt";
#ifdef PCM4_HOST_TEST
    if(getenv("PCM4_TEST_RUNTIME_HEALTH"))path=getenv("PCM4_TEST_RUNTIME_HEALTH");
#endif
    snprintf(fields,sizeof(fields),"owner_pid=%ld\nsupervisor_pid=%ld\nphase=%s\ngeneration=%llu\nconnected=%d\npartial_au_bytes=%lu\ndecoded_frames=%llu\ndecode_calls=%llu\ndecode_total_us=%llu\ndecode_worst_us=%llu\nlast_frame_ms=%llu\nlast_heartbeat_ms=%llu\nready_published=%u\n",
        (long)owner,(long)supervisor,phase,(unsigned long long)generation,connected,(unsigned long)partial,
        (unsigned long long)p->accepted_frames,(unsigned long long)p->perf_calls,(unsigned long long)p->perf_total_us,
        (unsigned long long)p->perf_worst_us,(unsigned long long)p->last_frame_ms,(unsigned long long)p->last_heartbeat_ms,p->ready_published);
    pcm4_health_write(path,fields);
}
/* standard: the unchanged full-output 448x448 configuration. cayenne: the
 * stream (0.7.7: 480x512) decoded and drawn into 0,0,240x256 of output 0,
 * where the stock Cayenne variant places its cropped kombi map; the video
 * mixer scales by 1/2 in both directions. */
static void cluster_config(struct pcm4_display_config *c,unsigned profile)
{
    static const struct pcm4_display_config standard=PCM4_PANEL_CONFIG;
    *c=standard;
    if(profile==PCM4_CLUSTER_CAYENNE) {
        c->video.width=PCM4_CAYENNE_STREAM_WIDTH;c->video.height=PCM4_CAYENNE_STREAM_HEIGHT;
        c->destination.width=PCM4_CAYENNE_WIDTH;c->destination.height=PCM4_CAYENNE_HEIGHT;
    }
}
static int cluster_invalid_logged;
static unsigned cluster_current(void)
{
    struct pcm4_cluster_profile c=pcm4_cluster_load();
    if(c.source==2 && !cluster_invalid_logged){cluster_invalid_logged=1;pcm4_trace("cluster-profile-invalid-standard",0,0);}
    return c.profile;
}
int main(int argc,char **argv)
{
    struct sockaddr_in address;int server=-1,fd=-1,rc=1,yes=1,owns_marker=0;
    struct pcm4_ready marker;struct pcm4_nv_binding binding={0};
    struct pcm4_display display={0};struct pcm4_projection p={0};struct pcm4_screen_receiver receiver={0};
    struct pcm4_display_config config=PCM4_PANEL_CONFIG;
    unsigned char *body=NULL,*scratch=NULL,bytes[8192],wire[8];size_t wire_used=0,au_size=0,au_used=0;
    int wire_mode=0;uint64_t generation=0,last_frames=0,last_health=0,reconnect_until=0,assembly_until=0;
    const char *stage="arguments";
    pcm4_trace("runtime-start",PCM4_CFG_OUTPUT,PCM4_CFG_CONTEXT);
    if((argc!=3 && argc!=5 && argc!=7) || strcmp(argv[1],"--enable") || argv[2][0]!='/') {
        fprintf(stderr,"usage: %s --enable /absolute/libnvss_video.so [--owner-pid PID]\n",argv[0]);return 2;
    }
    if(argc>=5){char *end;unsigned long value;
        if(strcmp(argv[3],"--owner-pid") || argv[4][0]<'0' || argv[4][0]>'9')return 2;
        errno=0;value=strtoul(argv[4],&end,10);
        if(errno || *end || value<=1 || value>INT_MAX)return 2;
        owner=(pid_t)value;if(!owner_alive())return 2;
    }
    if(argc==7){char *end;unsigned long value;
        if(strcmp(argv[5],"--supervisor-pid") || argv[6][0]<'0' || argv[6][0]>'9')return 2;
        errno=0;value=strtoul(argv[6],&end,10);if(errno||*end||value<=1||value>INT_MAX)return 2;
        supervisor=(pid_t)value;if(!owner_alive())return 2;
    }
#ifndef PCM4_HOST_TEST
    if(pcm4_identity_file(argv[2],PCM4_CFG_NVSS_HASH)){pcm4_trace("nvss-identity-failed",0,0);return 2;}
#endif
    signal(SIGINT,stop);signal(SIGTERM,stop);signal(SIGPIPE,SIG_IGN);
    if(pcm4_ready_init(&marker,PCM4_CFG_MARKER))return 2;
    stage="listen";server=socket(AF_INET,SOCK_STREAM,0);if(server<0 || server>=FD_SETSIZE)goto done;
    /* Exclusive loopback bind is also the process singleton. No SO_REUSEPORT. */
    setsockopt(server,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof(yes));
    memset(&address,0,sizeof(address));address.sin_family=AF_INET;
    address.sin_addr.s_addr=htonl(0x7f000001u);address.sin_port=htons(PCM4_CFG_PORT);
    if(bind(server,(struct sockaddr *)&address,sizeof(address)) || listen(server,1))goto done;
    owns_marker=1;
    pcm4_ready_publish(&marker,0,0);
    body=malloc(ALT111_AU_LIMIT+ALT111_CODEC_CAP);scratch=malloc(512000);if(!body || !scratch)goto done;
    /* Vendor dependencies and constructors stay in this dedicated process. */
    stage="nvss-bind";pcm4_trace("nvss-bind-begin",0,0);if(pcm4_nv_bind(&binding,argv[2])){fprintf(stderr,"PCM4: %s\n",binding.error);goto done;}
    pcm4_trace("runtime-listening",PCM4_CFG_PORT,0);
    while(!quit && owner_alive()) {
        /* Bound only a started packet, never a quiet gap between packets.
         * The deadline covers header + body and is not extended by trickles. */
        if(fd>=0 && assembly_until && milliseconds()>=assembly_until) {
            pcm4_trace("runtime-partial-frame-timeout",wire_mode,au_used);
            goto transport_end;
        }
        /* EOF does not prove the phone session ended. Keep the decoded surface
         * for one bounded reconnect window, including partial/repeated connects.
         * Only a successfully decoded replacement picture clears this deadline. */
        if(reconnect_until) {
            if(milliseconds()>=reconnect_until){pcm4_trace("runtime-reconnect-expired",generation,0);goto session_end;}
            if(pcm4_projection_tick(&p,milliseconds()))goto session_end;
        }
        if(milliseconds()-last_health>=1000){runtime_health(&p,generation,fd>=0,au_used,stage);last_health=milliseconds();}
        fd_set reads;struct timeval delay={0,200000};int target=fd<0?server:fd,n;
        FD_ZERO(&reads);FD_SET(target,&reads);n=select(target+1,&reads,NULL,NULL,&delay);
        if(n<0){if(errno==EINTR)continue;goto done;}
        if(fd>=0 && ((!n && pcm4_projection_tick(&p,milliseconds())) || !p.stream.emit))goto session_end;
        if(!n)continue;
        if(fd<0) {
            fd=accept(server,NULL,NULL);if(fd<0)continue;
            if(fd>=FD_SETSIZE){close(fd);fd=-1;continue;}
            {struct pcm4_display_config next;cluster_config(&next,cluster_current());
             /* A held picture is only reattached with the same geometry. */
             if(reconnect_until && (next.video.width!=config.video.width || next.video.height!=config.video.height ||
                next.destination.width!=config.destination.width || next.destination.height!=config.destination.height))
                {pcm4_trace("runtime-cluster-profile-changed",generation,0);goto session_end;}
             if(!reconnect_until){config=next;if(next.video.width!=PCM4_CFG_WIDTH)pcm4_trace("runtime-cluster-profile-cayenne",next.video.width,next.video.height);}}
            pcm4_trace("runtime-client-connected",reconnect_until?generation:generation+1,0);
            if(!reconnect_until){if(generation==INT64_MAX)goto done;generation++;}
            stage="display-open";pcm4_trace("display-open-begin",PCM4_CFG_OUTPUT,PCM4_CFG_LAYER);last_frames=0;
            wire_used=au_size=au_used=0;wire_mode=0;assembly_until=0;
            if(!reconnect_until && (pcm4_display_open(&display,&binding.api,&config)||
               pcm4_projection_init_external(&p,&display,pcm4_ready_publish,&marker,PCM4_CFG_TIMEOUT)||
               pcm4_projection_begin(&p,generation,milliseconds())))goto session_end;
            if(pcm4_screen_receiver_init(&receiver,&p,generation,body,512000,scratch,512000,plaintext,NULL))goto session_end;
            pcm4_trace("display-opened",PCM4_CFG_OUTPUT,PCM4_CFG_LAYER);stage="screen-feed";
#ifdef PCM4_JP_POG24
            /* Private loopback protocol. This is permission to send, not
             * proof of a picture. Projection still requires a decoded IDR. */
            if(send(fd,"R",1,0)!=1){pcm4_trace("output-ack-failed",errno,generation);goto session_end;}
#endif
            continue;
        }
        {ssize_t count=recv(fd,bytes,sizeof(bytes),0);
         if(count<0 && errno==EINTR)continue;
         size_t at=0;if(count<=0){
             pcm4_trace(count?"runtime-read-error":"runtime-peer-eof",count?errno:0,generation);
             goto transport_end;
         }
         while(at<(size_t)count) {
             size_t take;
             if(assembly_until && milliseconds()>=assembly_until) {
                 pcm4_trace("runtime-partial-frame-timeout",wire_mode,au_used);
                 goto transport_end;
             }
             if(!assembly_until)assembly_until=milliseconds()+5000;
             if(!wire_mode || (wire_mode==1 && !au_size)) {
                 take=8-wire_used;if(take>(size_t)count-at)take=(size_t)count-at;
                 memcpy(wire+wire_used,bytes+at,take);wire_used+=take;at+=take;
                 if(wire_used<8)continue;
                 if(!memcmp(wire,"P4AU",4)) {
                     wire_mode=1;au_size=(size_t)wire[4]|(size_t)wire[5]<<8|(size_t)wire[6]<<16|(size_t)wire[7]<<24;
                     if(!au_size || au_size>ALT111_AU_LIMIT+ALT111_CODEC_CAP){pcm4_trace("runtime-invalid-au-length",au_size,generation);goto session_end;}
                     au_used=wire_used=0;
                 }else {
                     /* Production reconnects use framed AUs only. Never feed a
                      * legacy config into a decoder retaining an old picture. */
                     if(reconnect_until)goto session_end;
                     if(wire_mode==1)goto session_end;wire_mode=2;
                     if(pcm4_screen_receiver_feed(&receiver,generation,wire,8,milliseconds()))goto session_end;
                     wire_used=0;
                 }
             }else if(wire_mode==1) {
                 take=au_size-au_used;if(take>(size_t)count-at)take=(size_t)count-at;
                 memcpy(body+au_used,bytes+at,take);au_used+=take;at+=take;
                 if(au_used==au_size) {
                     if(reconnect_until && milliseconds()>=reconnect_until)goto session_end;
                     assembly_until=0; /* Decode time is monitored separately. */
                     int result=pcm4_projection_annexb(&p,generation,body,au_size,milliseconds());
                     if(result<0){pcm4_trace("runtime-au-rejected",result,au_size);goto session_end;}
                     if(!result){receiver.accepted_frames++;if(reconnect_until){pcm4_trace("runtime-reconnect-decoded",generation,p.accepted_frames);reconnect_until=0;}}
                     au_size=au_used=0;
                 }
             }else {
                 /* Feed legacy packets at header/body boundaries so a single
                  * recv containing multiple messages gives each its own timer. */
                 take=receiver.header_used<sizeof(receiver.header)?sizeof(receiver.header)-receiver.header_used:receiver.body_size-receiver.body_used;
                 if(take>(size_t)count-at)take=(size_t)count-at;
                 if(pcm4_screen_receiver_feed(&receiver,generation,bytes+at,take,milliseconds()))goto session_end;
                 at+=take;
                 if(!receiver.header_used && !receiver.body_size)assembly_until=0;
             }
         }
         if(receiver.accepted_frames!=last_frames){last_frames=receiver.accepted_frames;
             p.last_frame_ms=milliseconds(); /* Decode completion, not pre-decode receive time. */
             /* Heartbeat time changes only on publication, not on every decode. */
             if(last_frames==1 || last_frames%100==0)pcm4_trace("frames-ready",generation,last_frames);}}
        if(pcm4_projection_tick(&p,milliseconds()) || !p.stream.emit)goto session_end;
        continue;
transport_end:
        assembly_until=0;
        if((wire_mode==1 || reconnect_until) && p.ready_published) {
            if(!reconnect_until)reconnect_until=milliseconds()+3000;
            /* Never carry partial bytes across connections or extend an
             * existing recovery window. Reattach requires SPS/PPS + IDR. */
            close(fd);fd=-1;wire_used=au_size=au_used=0;wire_mode=0;
            p.stream.primed=0;stage="transport-reconnect";
            pcm4_trace("runtime-reconnect-hold",generation,p.accepted_frames);
            continue;
        }
session_end:
        reconnect_until=0;assembly_until=0;
        pcm4_trace(stage,errno,receiver.accepted_frames);
        if(p.stream.generation)pcm4_projection_end(&p,p.stream.generation,milliseconds());
        pcm4_ready_publish(&marker,0,0);
        if(display.handle){pcm4_display_set_visible(&display,0);pcm4_display_close(&display);}
        memset(&p,0,sizeof(p));if(fd>=0)close(fd);fd=-1;
        runtime_health(&p,generation,0,0,"session-ended");
    }
    if(!quit && owner>1)pcm4_trace("runtime-owner-gone",owner,0);
    rc=0;
done:
    pcm4_trace(stage,errno,rc);
    if(owns_marker)pcm4_ready_publish(&marker,0,0);
    if(display.handle){pcm4_display_set_visible(&display,0);pcm4_display_close(&display);}
    pcm4_nv_unbind(&binding);if(fd>=0)close(fd);if(server>=0)close(server);
    if(owns_marker)runtime_health(&p,generation,0,0,"stopped");
    free(body);free(scratch);return rc;
}
