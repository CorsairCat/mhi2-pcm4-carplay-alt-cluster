#define _POSIX_C_SOURCE 200809L
#include "pcm4_ready.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
int pcm4_ready_init(struct pcm4_ready *r, const char *path)
{
    if (!r || !path || path[0]!='/' || strlen(path)>sizeof(r->path)-64) return -1;
    memset(r,0,sizeof(*r)); strcpy(r->path,path); return 0;
}
static int marker_error(const char *operation,int error)
{
    fprintf(stderr,"PCM4 readiness %s: errno=%d (%s)\n",operation,error,strerror(error));
    errno=error;return -1;
}
static int withdraw(struct pcm4_ready *r)
{
    char next[sizeof(r->path)+8];int saved=0;
    snprintf(next,sizeof(next),"%s.next",r->path);
    if(unlink(r->path) && errno!=ENOENT)saved=errno;
    if(unlink(next) && errno!=ENOENT && !saved)saved=errno;
    r->heartbeat_error=0;
    return saved?marker_error("withdraw unlink",saved):0;
}
static void heartbeat_error(struct pcm4_ready *r,const char *op,int error)
{
    /* A full RAM filesystem must not turn retry logging into unbounded growth. */
    if(!r->heartbeat_error)marker_error(op,error);
    r->heartbeat_error=error;
}
/* One stable RAM object. Failures are diagnosed but do not tear down video;
 * Java expires the last successful heartbeat independently. */
int pcm4_ready_publish(void *opaque, uint64_t generation, uint64_t frames)
{
    struct pcm4_ready *r=opaque;
    char text[96]; size_t at=0; int fd,n,saved=0; struct timespec wall;
    if (!r || !r->path[0]) return marker_error("invalid state",EINVAL);
    if (!frames) return withdraw(r);
    if (!generation || generation>INT64_MAX || frames>INT64_MAX) {
        withdraw(r);return marker_error("invalid counters",EINVAL);
    }
    if (clock_gettime(CLOCK_REALTIME,&wall)) {
        heartbeat_error(r,"wall clock",errno?errno:EINVAL);return 0;
    }
    n=snprintf(text,sizeof(text),"PCM4READY2\n%ld\n%llu\nEND1\n",
               (long)getpid(),(unsigned long long)wall.tv_sec*1000+
               (unsigned long long)wall.tv_nsec/1000000);
    if (n<=0 || (size_t)n>=sizeof(text)) return marker_error("format overflow",EOVERFLOW);
    fd=open(r->path,O_WRONLY|O_CREAT|O_TRUNC,0600);
    if (fd<0) {heartbeat_error(r,"heartbeat open",errno);return 0;}
    while (at<(size_t)n) {
        ssize_t wrote=write(fd,text+at,(size_t)n-at);
        if (wrote<0 && errno==EINTR) continue;
        if (wrote<=0) {saved=wrote<0?errno:EIO;break;}
        at+=(size_t)wrote;
    }
    if (close(fd) && !saved) saved=errno;
    if (saved) heartbeat_error(r,"heartbeat write/close",saved);
    else r->heartbeat_error=0;
    return 0;
}
