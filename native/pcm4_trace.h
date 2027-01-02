#ifndef PCM4_TRACE_H
#define PCM4_TRACE_H
/* Bounded flat RAM flight log. Numeric counters/errors only; no session keys,
 * payloads, phone identifiers or session pointers. Diagnostics never gate OEM. */
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <time.h>
#include <errno.h>
#ifndef PCM4_TRACE_PATH
#define PCM4_TRACE_PATH "/tmp/pcm4-hook.log"
#endif
static void pcm4_trace(const char *event, long long a, long long b)
{
    int saved=errno,fd=-1,n;struct stat st;struct timespec t;char line[192];
    if(clock_gettime(CLOCK_MONOTONIC,&t)){t.tv_sec=0;t.tv_nsec=0;}
    n=snprintf(line,sizeof(line),"%lld.%03ld pid=%ld %s a=%lld b=%lld\n",
        (long long)t.tv_sec,t.tv_nsec/1000000,(long)getpid(),event,a,b);
    if(n>0 && (size_t)n<sizeof(line)) {
#ifdef PCM4_HOST_TEST
        (void)write(STDERR_FILENO,line,(size_t)n);
#else
        fd=open(PCM4_TRACE_PATH,O_WRONLY|O_CREAT|O_APPEND|O_NONBLOCK,0600);
        if(fd>=0){
#ifdef PCM4_JP_POG24
            if(!fstat(fd,&st) && st.st_size<1048576) {
#else
            if(!fstat(fd,&st) && st.st_size<262144) {
#endif
                (void)write(fd,line,(size_t)n);
            }
            close(fd);
        }
#endif
    }
    (void)fd;(void)st;errno=saved;
}
#endif
