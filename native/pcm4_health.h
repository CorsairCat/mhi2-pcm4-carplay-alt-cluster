#ifndef PCM4_HEALTH_H
#define PCM4_HEALTH_H
/* Latest bounded snapshot, never an ownership/readiness input. QNX shmem
 * cannot rename; END1 marks completion for a concurrent collector. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <time.h>
static void pcm4_health_write(const char *path,const char *fields)
{
    int saved=errno,fd,n;char text[2048];struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t))goto done;
    n=snprintf(text,sizeof(text),"PCM4HEALTH1\npid=%ld\nmonotonic_ms=%llu\n%sEND1\n",
        (long)getpid(),(unsigned long long)t.tv_sec*1000+(unsigned long long)t.tv_nsec/1000000,fields);
    if(n<=0 || (size_t)n>=sizeof(text))goto done;
    fd=open(path,O_WRONLY|O_CREAT|O_TRUNC|O_NONBLOCK,0600);
    if(fd>=0){(void)write(fd,text,(size_t)n);close(fd);}
done:errno=saved;
}
#endif
