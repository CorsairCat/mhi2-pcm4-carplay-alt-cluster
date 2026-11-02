#ifndef PCM4_RUNTIME_WATCHDOG_H
#define PCM4_RUNTIME_WATCHDOG_H
/* Dedicated renderer-process watchdog. Never signals OEM or another process.
 * Main-loop progress, not new video frames, is required: idle pictures can hold.
 * A blocked vendor call cannot be safely unwound on another thread, so exit this
 * process and let the bounded supervisor recover it. */
#include <pthread.h>
struct pcm4_runtime_watchdog {
    pthread_mutex_t lock;
    pthread_t thread;
    uint64_t progress_ms, timeout_ms;
    int phase, stopping, started;
};
static uint64_t watchdog_ms(void)
{
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;
    return (uint64_t)t.tv_sec*1000+(uint64_t)t.tv_nsec/1000000;
}
static void watchdog_progress(struct pcm4_runtime_watchdog *w,int phase)
{
    pthread_mutex_lock(&w->lock);
    w->progress_ms=watchdog_ms();w->phase=phase;
    pthread_mutex_unlock(&w->lock);
}
static void *watchdog_run(void *opaque)
{
    struct pcm4_runtime_watchdog *w=opaque;
    for(;;){
        struct timespec pause={0,100000000};
        uint64_t now,last,limit;int phase,stopping;
        pthread_mutex_lock(&w->lock);
        last=w->progress_ms;limit=w->timeout_ms;phase=w->phase;stopping=w->stopping;
        pthread_mutex_unlock(&w->lock);
        if(stopping)return NULL;
        now=watchdog_ms();
        if(last && now>=last && now-last>=limit){
            char record[192];int fd,n;
            pcm4_trace("runtime-watchdog-timeout",phase,now-last);
            /* Preserve the latest fault even when the flight log has filled. */
#ifdef PCM4_HOST_TEST
            const char *fault=getenv("PCM4_TEST_WATCHDOG_FAULT");
#else
            const char *fault="/tmp/pcm4-runtime-fault.txt";
#endif
            n=snprintf(record,sizeof(record),"pid=%ld phase=%d stalled_ms=%llu exit=70\n",
                       (long)getpid(),phase,(unsigned long long)(now-last));
            fd=fault?open(fault,O_WRONLY|O_CREAT|O_TRUNC|O_NONBLOCK,0600):-1;
            if(fd>=0){if(n>0 && (size_t)n<sizeof(record))(void)write(fd,record,(size_t)n);close(fd);}
            _exit(70);
        }
        nanosleep(&pause,NULL);
    }
}
static int watchdog_start(struct pcm4_runtime_watchdog *w)
{
    int rc;memset(w,0,sizeof(*w));w->timeout_ms=15000;
#ifdef PCM4_HOST_TEST
    {const char *value=getenv("PCM4_TEST_WATCHDOG_MS");
     if(value){unsigned long n=strtoul(value,NULL,10);if(n>=500 && n<=60000)w->timeout_ms=n;}}
#endif
    rc=pthread_mutex_init(&w->lock,NULL);if(rc)return rc;
    w->progress_ms=watchdog_ms();w->phase=1;
    rc=pthread_create(&w->thread,NULL,watchdog_run,w);
    if(rc){pthread_mutex_destroy(&w->lock);return rc;}
    w->started=1;return 0;
}
static void watchdog_stop(struct pcm4_runtime_watchdog *w)
{
    if(!w->started)return;
    pthread_mutex_lock(&w->lock);w->stopping=1;pthread_mutex_unlock(&w->lock);
    pthread_join(w->thread,NULL);pthread_mutex_destroy(&w->lock);w->started=0;
}
#endif
