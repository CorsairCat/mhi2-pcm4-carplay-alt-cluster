#define _POSIX_C_SOURCE 200809L
#include "pcm4_ready.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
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
    r->generation=0;r->sequence=0;
    return saved?marker_error("withdraw unlink",saved):0;
}
/* QNX /tmp is shmem and cannot rename. Alternate two names, keeping the
 * previous complete record visible while replacing the other. Readers accept
 * either fresh complete slot. Failure/session withdrawal removes BOTH names. */
int pcm4_ready_publish(void *opaque, uint64_t generation, uint64_t frames)
{
    struct pcm4_ready *r=opaque;
    char text[96],path[sizeof(r->path)+8]; size_t at=0; int fd,n,saved=0;
    if (!r || !r->path[0]) return marker_error("invalid state",EINVAL);
    if (!frames) {
        return withdraw(r);
    }
    if (!generation || generation>INT64_MAX || frames>INT64_MAX) {
        withdraw(r);return marker_error("invalid counters",EINVAL);
    }
    n=snprintf(text,sizeof(text),"PCM4READY1\n%llu\n%llu\n",
               (unsigned long long)generation,(unsigned long long)frames);
    if (n<=0 || (size_t)n>=sizeof(text)) {
        withdraw(r);return marker_error("format overflow",EOVERFLOW);
    }
    if(r->generation!=generation && withdraw(r))return -1;
    snprintf(path,sizeof(path),"%s%s",r->path,r->sequence&1u?".next":"");
    if (unlink(path) && errno!=ENOENT) {saved=errno;withdraw(r);return marker_error("replace unlink",saved);}
    fd=open(path,O_WRONLY|O_CREAT|O_EXCL,0600);
    if (fd<0) {saved=errno;withdraw(r);return marker_error("exclusive open",saved);}
    while (at<(size_t)n) {
        ssize_t wrote=write(fd,text+at,(size_t)n-at);
        if (wrote<0 && errno==EINTR) continue;
        if (wrote<=0) {saved=wrote<0?errno:EIO;break;}
        at+=(size_t)wrote;
    }
    if (close(fd) && !saved) saved=errno;
    if (saved) {
        withdraw(r);
        return marker_error("write/close",saved);
    }
    r->generation=generation;r->sequence++;
    return 0;
}
