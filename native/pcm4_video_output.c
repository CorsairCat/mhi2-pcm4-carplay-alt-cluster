#define _POSIX_C_SOURCE 200809L
#include "pcm4_video_output.h"
#include "pcm4_command.h"
#include "pcm4_profile.h"
#include "pcm4_trace.h"
#include "pcm4_health.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>
static pthread_mutex_t video_lock=PTHREAD_MUTEX_INITIALIZER;
static struct alt111_video video;
#ifdef PCM4_JP_POG24
static unsigned peak_count;
static unsigned jp_notify,jp_wake,jp_idle;
static pthread_cond_t jp_frame=PTHREAD_COND_INITIALIZER;
void pcm4_video_wireless(int paired) {
    pthread_mutex_lock(&video_lock);
    jp_notify=!!paired;
    pthread_mutex_unlock(&video_lock);
}
static size_t peak_bytes;
#endif
static pthread_t thread;
static int started,quitting;
static void (*request_keyframe)(void);
static void video_health(int connected)
{
    char fields[1024];
    pthread_mutex_lock(&video_lock);
    snprintf(fields,sizeof(fields),"phase=output\nstream=%llu\ncodec=%llu\nconsumer=%llu\nactive=%u\nconnected=%d\nconfig_valid=%u\nprimed=%u\nsource_aus=%llu\nsource_idrs=%llu\ndelivered_aus=%llu\ndropped_aus=%llu\nqueued_bytes=%lu\nqueued_aus=%u\n",
        (unsigned long long)video.stream,(unsigned long long)video.codec,(unsigned long long)video.consumer,
        video.active,connected,video.config_valid&&!video.config_blocked,video.consumer_primed,
        (unsigned long long)video.source_aus,(unsigned long long)video.source_idrs,
        (unsigned long long)video.delivered_aus,(unsigned long long)video.dropped_aus,
        (unsigned long)video.queued_bytes,video.count);
    pthread_mutex_unlock(&video_lock);
    pcm4_health_write("/tmp/pcm4-video-health.txt",fields);
}
static uint64_t milliseconds(void)
{struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return(uint64_t)t.tv_sec*1000+(unsigned)t.tv_nsec/1000000;}
static int cancelled(void)
{int stop;pthread_mutex_lock(&video_lock);stop=quitting;pthread_mutex_unlock(&video_lock);return stop;}
static void pause_ms(unsigned ms)
{struct timespec t;t.tv_sec=ms/1000;t.tv_nsec=(long)(ms%1000)*1000000;nanosleep(&t,NULL);}
static int open_consumer(void)
{
    int fd=socket(AF_INET,SOCK_STREAM,0),error,yes=1;struct sockaddr_in a;uint64_t until=milliseconds()+1500;
    if(fd<0)return -1;
    if(fd>=FD_SETSIZE || fcntl(fd,F_SETFL,O_NONBLOCK))goto failed;
    /* Only this private video connection: do not hold a frame behind Nagle's
     * small-write buffering, as in Audi's framed runtime path. */
    if(setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&yes,sizeof(yes)))goto failed;
    memset(&a,0,sizeof(a));a.sin_family=AF_INET;a.sin_port=htons(PCM4_CFG_PORT);a.sin_addr.s_addr=htonl(0x7f000001u);
    if(!connect(fd,(struct sockaddr *)&a,sizeof(a)))return fd;
    if(errno!=EINPROGRESS && errno!=EWOULDBLOCK)goto failed;
    while(!cancelled() && milliseconds()<until) {
        fd_set writes;struct timeval delay={0,100000};socklen_t n=sizeof(error);int rc;
        FD_ZERO(&writes);FD_SET(fd,&writes);rc=select(fd+1,NULL,&writes,NULL,&delay);
        if(rc<0 && errno==EINTR)continue;
        if(rc<0)break;
        if(rc>0){if(!getsockopt(fd,SOL_SOCKET,SO_ERROR,&error,&n) && !error)return fd;break;}
    }
failed:close(fd);return -1;
}
static void *output_worker(void *unused)
{
    int fd=-1;uint64_t retry=0,consumer=0,sequence=0,last_health=0,peer_checked=0;unsigned char header[8];size_t header_sent=0;
#ifdef PCM4_JP_POG24
    uint64_t open_until=0,idr_at=0;
    unsigned attempts=0;
#endif
    sigset_t blocked;(void)unused;sigemptyset(&blocked);sigaddset(&blocked,SIGPIPE);pthread_sigmask(SIG_BLOCK,&blocked,NULL);
    while(!cancelled()) {
        if(milliseconds()-last_health>=1000){video_health(fd>=0);last_health=milliseconds();}
        const uint8_t *bytes;size_t size;struct alt111_output_ticket ticket;int request=0;
        if(fd<0) {
            if(milliseconds()<retry){pause_ms(10);continue;}
            fd=open_consumer();retry=milliseconds()+1000;
            if(fd<0)continue;
            pthread_mutex_lock(&video_lock);
            if(!quitting && alt111_video_attach(&video)==ALT111_OK)consumer=video.consumer;
            else {close(fd);fd=-1;}
            pthread_mutex_unlock(&video_lock);
            if(fd>=0){
                peer_checked=milliseconds();pcm4_trace("renderer-connected",consumer,0);
#ifdef PCM4_JP_POG24
                open_until=peer_checked+5000;attempts=0;idr_at=0;
#else
                request_keyframe();
#endif
            }
            continue;
        }
        pthread_mutex_lock(&video_lock);
        if(quitting || !video.attached || consumer!=video.consumer) {
            pthread_mutex_unlock(&video_lock);close(fd);fd=-1;header_sent=0;continue;
        }
#ifdef PCM4_JP_POG24
        /* Never block the producer or send partial video to a renderer
         * which is still opening. The one-byte reply belongs to this fd. */
        if(open_until) {
            unsigned char ack=0;ssize_t n=recv(fd,&ack,1,0);
            uint64_t now=milliseconds();
            if(n<0 && (errno==EINTR || errno==EAGAIN || errno==EWOULDBLOCK) && now<open_until) {
                pthread_mutex_unlock(&video_lock);pause_ms(10);continue;
            }
            if(n!=1 || ack!='R' || now>=open_until) {
                alt111_video_detach(&video);pthread_mutex_unlock(&video_lock);
                pcm4_trace("output-not-ready",consumer,n);close(fd);fd=-1;header_sent=0;
                retry=now+500;continue;
            }
            open_until=0;idr_at=now+200;
            pcm4_trace("output-ready",consumer,video.count);
        }
        if(video.config_valid && !video.config_blocked && !video.consumer_primed &&
           !video.priming_queued && attempts<4 && milliseconds()>=idr_at) {
            idr_at=milliseconds()+(1500u<<attempts);++attempts;
            pthread_mutex_unlock(&video_lock);
            pcm4_trace("output-wait-idr",consumer,attempts);
            request_keyframe();continue;
        }
#endif
        if(alt111_video_peek(&video,&bytes,&size,&ticket)!=ALT111_OK) {
            /* The renderer may close an incomplete frame while the queue is
             * empty. Detect FIN without waiting for another phone AU/send.
             * This socket is nonblocking and carries video only toward PCM. */
            if(milliseconds()-peer_checked>=200) {
                unsigned char probe;ssize_t n;peer_checked=milliseconds();
                n=recv(fd,&probe,1,MSG_PEEK);
                if(n>=0 || (errno!=EINTR && errno!=EAGAIN && errno!=EWOULDBLOCK)) {
                    alt111_video_detach(&video);close(fd);fd=-1;header_sent=0;request=1;
                }
            }
#ifdef PCM4_JP_POG24
            /* JP17: sleep under the queue predicate, no missed empty -> full
             * transition. The timeout also bounds peer and IDR checks. */
            if(jp_notify && !request && !video.count && video.consumer_primed && !video.opening) {
                struct timespec end;
                if(!clock_gettime(CLOCK_REALTIME,&end)) {
                    end.tv_nsec+=15000000L;
                    if(end.tv_nsec>=1000000000L){end.tv_sec++;end.tv_nsec-=1000000000L;}
                    int w=pthread_cond_timedwait(&jp_frame,&video_lock,&end);
                    if(w==0)jp_wake++;else jp_idle++;
                    pthread_mutex_unlock(&video_lock);
                    if(w!=0 && w!=ETIMEDOUT)pause_ms(5);
                    continue;
                }
            }
#endif
            pthread_mutex_unlock(&video_lock);
            if(request){pcm4_trace("renderer-disconnected-idle",0,0);
#ifndef PCM4_JP_POG24
            request_keyframe();
#endif
        }
            pause_ms(5);continue;
        }
        if(sequence!=ticket.sequence) {
            uint32_t length=(uint32_t)(size+ticket.offset);
            memcpy(header,"P4AU",4);header[4]=(unsigned char)length;header[5]=(unsigned char)(length>>8);
            header[6]=(unsigned char)(length>>16);header[7]=(unsigned char)(length>>24);
            sequence=ticket.sequence;header_sent=0;
        }
        /* Serialize each nonblocking send with generation validation and
         * advance, as Audi does. No borrowed pointer survives an unlock. */
        {ssize_t n;int failed=0,blocked=0;size_t prefix=8-header_sent;
         struct iovec parts[2];struct msghdr message;unsigned primed=video.consumer_primed;
         memset(&message,0,sizeof(message));
         /* Submit the remaining header and body together. A short write can
          * end inside either one; only body bytes advance the queue ticket. */
         parts[0].iov_base=header+header_sent;parts[0].iov_len=prefix;
         parts[1].iov_base=(void *)bytes;parts[1].iov_len=size>65536?65536:size;
         message.msg_iov=parts+(prefix?0:1);message.msg_iovlen=prefix?2:1;
         n=sendmsg(fd,&message,0);
         if(n>0) {
             size_t sent=(size_t)n,h=sent<prefix?sent:prefix;
             header_sent+=h;sent-=h;
             if(sent) {
#ifdef PCM4_JP_POG24
                 unsigned opening=video.opening;
#endif
                 if(alt111_video_advance(&video,&ticket,sent)!=ALT111_OK)failed=1;
#ifdef PCM4_JP_POG24
                 if(opening && !video.opening)pcm4_trace("jp-queue-steady",video.count,video.delivered_aus);
#endif
                 if(!primed && video.consumer_primed)pcm4_trace("consumer-primed",consumer,video.delivered_aus);
             }
         }else if(n<0 && (errno==EAGAIN || errno==EWOULDBLOCK))blocked=1;
         else if(!n || errno!=EINTR)failed=1;
         if(failed){alt111_video_detach(&video);close(fd);fd=-1;header_sent=0;request=1;}
         pthread_mutex_unlock(&video_lock);
         /* A full socket needs a readiness wait, not a spin or a delay after
          * every successful send. Release the core lock before waiting. */
         if(blocked){fd_set writes;struct timeval delay={0,100000};
             FD_ZERO(&writes);FD_SET(fd,&writes);(void)select(fd+1,NULL,&writes,NULL,&delay);}}
        if(request){pcm4_trace("renderer-disconnected",0,0);
#ifndef PCM4_JP_POG24
            request_keyframe();
#endif
        }
    }
    if(fd>=0)close(fd);video_health(0);return NULL;
}
int pcm4_video_begin(uint64_t session,void (*request)(void))
{
    int rc;if(!request)return -1;pcm4_video_end();request_keyframe=request;pthread_mutex_lock(&video_lock);
    alt111_video_init(&video);
#ifdef PCM4_JP_POG24
    peak_count=0;peak_bytes=0;jp_wake=jp_idle=0;
#endif
    alt111_video_begin(&video,session);quitting=0;
    pthread_mutex_unlock(&video_lock);rc=pthread_create(&thread,NULL,output_worker,NULL);
    if(rc){pthread_mutex_lock(&video_lock);alt111_video_destroy(&video);pthread_mutex_unlock(&video_lock);return -1;}
    started=1;return 0;
}
void pcm4_video_end(void)
{
    if(!started)return;
    pthread_mutex_lock(&video_lock);quitting=1;
#ifdef PCM4_JP_POG24
    if(jp_notify)pthread_cond_signal(&jp_frame);
#endif
    pthread_mutex_unlock(&video_lock);
    pthread_join(thread,NULL);started=0;
    pthread_mutex_lock(&video_lock);alt111_video_destroy(&video);pthread_mutex_unlock(&video_lock);
}
int pcm4_video_config(const void *bytes,size_t size)
{int rc;pthread_mutex_lock(&video_lock);rc=alt111_video_config(&video,video.stream,bytes,size);pthread_mutex_unlock(&video_lock);pcm4_trace("video-config",rc,size);return rc;}
int pcm4_video_submit(const void *bytes,size_t size)
{
    int rc;unsigned count,limit;size_t queued;uint64_t before;
    pthread_mutex_lock(&video_lock);
    count=video.count;queued=video.queued_bytes;before=video.source_idrs;
    limit=ALT111_QUEUE_CAP;
#ifdef PCM4_JP_POG24
    if(!video.opening)limit=16;
#endif
    rc=alt111_video_submit(&video,video.stream,bytes,size,1);
#ifdef PCM4_JP_POG24
    if(jp_notify && !count && video.count)pthread_cond_signal(&jp_frame);
    if(video.count>peak_count)peak_count=video.count;
    if(video.queued_bytes>peak_bytes)peak_bytes=video.queued_bytes;
#endif
    if(before!=video.source_idrs && video.source_idrs<=8)
        pcm4_trace("source-idr",video.source_idrs,video.consumer);
    pthread_mutex_unlock(&video_lock);
    if(rc==ALT111_RESTART_CONSUMER)pcm4_trace(count>=limit?"queue-full-count":"queue-full-bytes",count,queued);
    if(rc<0 || rc==ALT111_RESTART_CONSUMER)pcm4_trace("video-submit-reset",rc,size);
    return rc;
}
#ifdef PCM4_JP_POG24
/* Sample peaks under the same lock as the queue. A new stream starts clean. */
void pcm4_video_metrics(unsigned long long out[8])
{
    unsigned n,peak,warm;size_t bytes;uint64_t delivered,dropped;
    pthread_mutex_lock(&video_lock);
    n=video.count;peak=peak_count;bytes=peak_bytes;warm=video.opening;
    delivered=video.delivered_aus;dropped=video.dropped_aus;
    peak_count=n;peak_bytes=video.queued_bytes;
    out[6]=jp_wake;out[7]=jp_idle;jp_wake=jp_idle=0;
    pthread_mutex_unlock(&video_lock);
    out[0]=peak;out[1]=bytes;out[2]=n;out[3]=warm;out[4]=delivered;out[5]=dropped;
}
#endif
void pcm4_video_snapshot(struct alt111_resync_snapshot *s)
{
    pthread_mutex_lock(&video_lock);memset(s,0,sizeof(*s));s->stream=video.stream;s->codec=video.codec;s->consumer=video.consumer;
    s->source_aus=video.source_aus;s->source_idrs=video.source_idrs;s->projection_desired=video.active;
    s->config_valid=video.config_valid && !video.config_blocked;s->consumer_primed=video.consumer_primed;
    pthread_mutex_unlock(&video_lock);
}
