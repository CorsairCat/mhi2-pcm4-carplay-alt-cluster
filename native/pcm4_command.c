#define _POSIX_C_SOURCE 200809L
#include "pcm4_command.h"
#include "pcm4_trace.h"
#include "pcm4_zoom.h"
#include <pthread.h>
#include <signal.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef PCM4_JP_POG24
#include "pcm4_jp_pause.h"
#endif
static pthread_mutex_t mutex=PTHREAD_MUTEX_INITIALIZER;
static struct pcm4_command_ops api;
static struct pcm4_command_status stats;
static struct alt111_control control;
static void *owner;
static uintptr_t sequence,active_token;
static uintptr_t handed_token;
static int started;
static uint64_t timeout_ms;
static unsigned layout_desired,layout_sent,layout_acknowledged=PCM4_CLUSTER_UNKNOWN;
static struct pcm4_zoom zoom;
static int zoom_open,zoom_dropped;
#ifdef PCM4_JP_INITIAL_MAP
static int initial_map;
#endif
/* Under mutex: stalled-cluster nudges sent for the current owner. */
static unsigned nudges;
/* Under mutex. Unsent steps never outlive the owner, a hide or a closed gate. */
static void zoom_reset(void)
{zoom_dropped+=pcm4_zoom_clear(&zoom);zoom_open=0;}
static uint64_t monotonic_ms(void)
{struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;return(uint64_t)t.tv_sec*1000+(unsigned)t.tv_nsec/1000000;}
static void finish(int success,uint64_t now)
{
    if(success && now<control.deadline_ms && control.pending.type==ALT111_CMD_SHOW)
        layout_acknowledged=layout_sent;
    (void)alt111_control_complete(&control,control.session,control.pending.request,success,now);
    active_token=0;
}
void pcm4_command_complete(uintptr_t token,int status)
{
    pthread_mutex_lock(&mutex);
    if(!token || token!=active_token || !owner)stats.stale++;
    else {stats.completed++;if(status)stats.completion_errors++;finish(!status,monotonic_ms());}
    pthread_mutex_unlock(&mutex);
    pcm4_trace("command-completion",(long long)token,status);
}
static void *run(void *unused)
{
    uint64_t layout_poll=0,zoom_poll=0;
#ifdef PCM4_JP_POG24
    uint64_t zoom_hot=0;
#endif
    sigset_t blocked;(void)unused;
    sigemptyset(&blocked);sigaddset(&blocked,SIGPIPE);pthread_sigmask(SIG_BLOCK,&blocked,NULL);
    for(;;) {
        struct alt111_command command;void *session=NULL;uintptr_t token=0;int result;
        unsigned selected=PCM4_CLUSTER_UNKNOWN,dispatch_layout=0;
        uint64_t now=monotonic_ms();
        char record[PCM4_ZOOM_RECORD_MAX+1];int record_size=-1,zoom_direction=0,zoom_delta=0,zoom_cleared_now=0;
        void *zoom_session=NULL;unsigned zoom_left=0;
        if(api.layout && now>=layout_poll) {
            selected=api.layout();layout_poll=now+500;
        }
        /* The record is read outside the mutex, only while the gate was open. */
        if(api.zoom && now>=zoom_poll) {
            int open;zoom_poll=now+PCM4_ZOOM_POLL_MS;
#ifdef PCM4_JP_POG24
            if(api.zoom_fast && now<zoom_hot)zoom_poll=now+10;
#endif
            pthread_mutex_lock(&mutex);open=zoom_open;pthread_mutex_unlock(&mutex);
            if(open)record_size=api.zoom_read(record,sizeof(record));
        }
        pthread_mutex_lock(&mutex);
        if(pcm4_cluster_profile_valid(selected))layout_desired=selected;
#if !defined(PCM4_HOST_TEST) && !defined(PCM4_COMMAND_TEST)
        if(owner && (control.desired
#ifdef PCM4_JP_INITIAL_MAP
        || control.initial_video
#endif
        ) && (!access("/tmp/pcm4-cluster-disable",F_OK)
#ifdef PCM4_JP_POG24
            || pcm4_jp_paused("/tmp/hook_level")
#endif
        )) {
#ifdef PCM4_JP_INITIAL_MAP
            initial_map=0;
#endif
            (void)alt111_control_intent(&control,0,0);active_token=0;
        }
#endif
        if(active_token && now>=control.deadline_ms){stats.timeouts++;finish(0,now);pcm4_trace("command-timeout",stats.last_type,stats.timeouts);}
        /* A new operator selection waits for the existing command. Re-show
         * the same UUID without STOP or session churn. Keep the upstream core
         * unchanged; its successful SHOW schedules a keyframe automatically.
         * Only a different selection resets the bounded failure budget. */
        if(owner && control.desired && !active_token && layout_sent!=layout_desired) {
            layout_sent=layout_desired;
            control.shown_ack=0;control.acknowledged_view=-1;
            control.failures=control.exhausted=0;control.retry_at_ms=0;
        }
        if(owner && sequence<UINTPTR_MAX && alt111_control_next(&control,now,&command)==ALT111_OK) {
            uint64_t duration=timeout_ms;
            if(command.type==ALT111_CMD_KEYFRAME && duration<PCM4_COMMAND_KEYFRAME_TIMEOUT_MS)
                duration=PCM4_COMMAND_KEYFRAME_TIMEOUT_MS;
            control.deadline_ms=UINT64_MAX-now<duration?UINT64_MAX:now+duration;
            session=api.retain(owner);
            if(session){token=++sequence;active_token=token;dispatch_layout=layout_sent;stats.dispatched++;stats.dispatching=1;stats.last_type=(unsigned)command.type;}
            else finish(0,now);
        }
        /* Cluster map zoom acts only while this owner session shows CarPlay
         * on the cluster (SHOW acknowledged, no STOP pending). */
        if(api.zoom) {
            int gate=owner && control.desired && control.shown_ack && control.pending.type!=ALT111_CMD_STOP;
#ifdef PCM4_JP_INITIAL_MAP
            /* InitialURL already requests a map. Only the HMI, after a
             * live renderer heartbeat on the map page, emits zoom steps. */
            if(owner && initial_map)gate=1;
#endif
            if(!gate){if(zoom_open || zoom.pending)zoom_reset();}
            else {
                struct pcm4_zoom_record parsed;
                if(!zoom_open){zoom_open=1;record_size=-1;}
                if(record_size==0 && !zoom.based){memset(&zoom.base,0,sizeof(zoom.base));zoom.based=1;}
                else if(record_size>0 && !pcm4_zoom_parse(record,(size_t)record_size,&parsed)) {
                    zoom_delta=pcm4_zoom_observe(&zoom,&parsed);
                    if(zoom_delta)(void)pcm4_zoom_offer(&zoom,zoom_delta,now);
                }
#ifdef PCM4_JP_POG24
                if(api.zoom_fast && zoom_delta){zoom_hot=now+400;zoom_poll=now+10;}
#endif
                if(pcm4_zoom_take(&zoom,now,api.zoom_invert,&zoom_direction)) {
#ifdef PCM4_JP_POG24
                    if(api.zoom_fast)zoom.due_ms=now+40;
#endif
                    zoom_session=api.retain(owner);if(!zoom_session)stats.zoom_errors++;
                }
            }
            zoom_left=(unsigned)(zoom.pending<0?-zoom.pending:zoom.pending);
            zoom_cleared_now=zoom_dropped;zoom_dropped=0;
            stats.zoom_open=(unsigned)zoom_open;stats.zoom_pending=zoom_left;stats.zoom_accepted=zoom.accepted;
            stats.zoom_sent=zoom.sent;stats.zoom_cleared=zoom.cleared;stats.zoom_expired=zoom.expired;
        }
        stats.queued=owner && control.desired && !control.shown_ack && !control.exhausted;
        stats.inflight=active_token!=0;stats.shown=control.shown_ack;stats.exhausted=control.exhausted;
        stats.layout_desired=layout_desired;stats.layout_sent=layout_sent;stats.layout_acknowledged=layout_acknowledged;
        pthread_mutex_unlock(&mutex);
        if(zoom_delta)pcm4_trace("zoom-request",zoom_delta,zoom_left);
        if(zoom_cleared_now)pcm4_trace("zoom-cleared",zoom_cleared_now,0);
        if(zoom_session) {
            result=api.zoom(zoom_session,zoom_direction);
            api.release(zoom_session);
            if(result){pthread_mutex_lock(&mutex);stats.zoom_errors++;pthread_mutex_unlock(&mutex);}
            pcm4_trace("zoom-send",zoom_direction,result);
        }
        if(session) {
            pcm4_trace("command-dispatch",command.type,(long long)token);
            result=api.dispatch(session,token,(unsigned)command.type,command.view,dispatch_layout);
            api.release(session);
            pthread_mutex_lock(&mutex);stats.dispatching=0;if(!result)handed_token=token;
            if(result){stats.dispatch_errors++;if(active_token==token)finish(0,monotonic_ms());}
            pthread_mutex_unlock(&mutex);
            if(result)pcm4_trace("command-dispatch-error",command.type,result);
        }
        {struct timespec delay={0,10000000};nanosleep(&delay,NULL);}
    }
    return NULL;
}
int pcm4_command_start(const struct pcm4_command_ops *ops,uint64_t timeout)
{
    pthread_t thread;pthread_attr_t attr;int result;
    if(!ops || !ops->retain || !ops->release || !ops->dispatch || !timeout || !ops->zoom!=!ops->zoom_read)return -1;
    pthread_mutex_lock(&mutex);
    if(started){pthread_mutex_unlock(&mutex);return -1;}
    api=*ops;timeout_ms=timeout;alt111_control_init(&control,1);pcm4_zoom_init(&zoom);
    result=pthread_attr_init(&attr);
    if(!result){
        result=pthread_attr_setdetachstate(&attr,PTHREAD_CREATE_DETACHED);
        if(!result)result=pthread_create(&thread,&attr,run,NULL);
        pthread_attr_destroy(&attr);
    }
    if(!result)started=1;
    pthread_mutex_unlock(&mutex);return result;
}
#ifdef PCM4_JP_INITIAL_MAP
int pcm4_command_initial_map(void *session)
{
    void *keep,*old;
    pthread_mutex_lock(&mutex);
    if(!started || !session){pthread_mutex_unlock(&mutex);return -1;}
    if(owner==session){int rc=initial_map ? 0 : -1;pthread_mutex_unlock(&mutex);return rc;}
    keep=api.retain(session);
    if(!keep){pthread_mutex_unlock(&mutex);return -1;}
    old=owner;
    if(old)alt111_control_end(&control,control.session);
    active_token=0;zoom_reset();owner=keep;initial_map=1;
    layout_acknowledged=PCM4_CLUSTER_UNKNOWN;nudges=stats.nudges=0;
    alt111_control_begin(&control);
    /* The shared control retains desired across sessions. Clear a previous
     * dynamic session's SHOW intent before the worker sees this owner. */
    (void)alt111_control_intent(&control,0,0);
    /* initialURL has no SHOW token. Permit only IDR commands, never mark
     * the layout visible or acknowledge a picture on behalf of the phone. */
    control.initial_video=1;
    pthread_mutex_unlock(&mutex);
    if(old)api.release(old);
    return 0;
}
#endif
int pcm4_command_enqueue(void *session)
{
    void *keep,*old=NULL;
    pthread_mutex_lock(&mutex);
    if(!started || !session){pthread_mutex_unlock(&mutex);return -1;}
    keep=api.retain(session);if(!keep){pthread_mutex_unlock(&mutex);return -1;}
#ifdef PCM4_JP_INITIAL_MAP
    initial_map=0;
#endif
    if(owner==session){
        old=keep;
        /* Reacquire cancels the core transaction. Invalidate its adapter
         * token too, before an old OEM completion can arrive. BUSY keeps
         * the existing STOP/SHOW transaction and its token intact. */
        if(alt111_control_reacquire(&control,control.session)==ALT111_OK)active_token=0;
    }
    else {old=owner;owner=keep;active_token=0;layout_sent=layout_desired;layout_acknowledged=PCM4_CLUSTER_UNKNOWN;nudges=stats.nudges=0;zoom_reset();alt111_control_begin(&control);}
    (void)alt111_control_intent(&control,1,0);
    pthread_mutex_unlock(&mutex);if(old)api.release(old);return 0;
}
void pcm4_command_hide(void *session)
{pthread_mutex_lock(&mutex);if(owner==session){
#ifdef PCM4_JP_INITIAL_MAP
    initial_map=0;
#endif
    (void)alt111_control_intent(&control,0,0);active_token=0;zoom_reset();}pthread_mutex_unlock(&mutex);}
void pcm4_command_keyframe(void)
{
    pthread_mutex_lock(&mutex);
    if(owner && control.keyframe_wanted==control.keyframe_done) {
        int rc=alt111_control_keyframe(&control,control.session);
        pcm4_trace("keyframe-request",rc,control.session);
    }
    pthread_mutex_unlock(&mutex);
}
/* A21r2: an iPhone acknowledged showUI at session start yet drew nothing on
 * the cluster (one frame, then frames only when forced) until a reconnect.
 * The receiver asks here when its stream stays idle. The first nudge sends
 * the same showUI again, like a layout change (no STOP); the second sends
 * stopUI then showUI, the explicit reacquire. Never more per owner session. */
int pcm4_command_nudge(void)
{
    int result=-1;
    pthread_mutex_lock(&mutex);
    if(owner && control.desired && control.shown_ack && !control.exhausted && nudges<PCM4_COMMAND_NUDGE_MAX) {
        if(active_token || control.pending.type!=ALT111_CMD_NONE)result=1;
        else if(!nudges) {
            control.shown_ack=0;control.acknowledged_view=-1;
            control.failures=control.exhausted=0;control.retry_at_ms=0;
            result=0;
        }
        else result=alt111_control_reacquire(&control,control.session)==ALT111_OK?0:1;
        if(!result)stats.nudges=++nudges;
    }
    pthread_mutex_unlock(&mutex);return result;
}
void pcm4_command_cancel(void *session)
{
    void *old=NULL;pthread_mutex_lock(&mutex);
    if(owner && (!session || owner==session)){old=owner;owner=NULL;active_token=0;layout_acknowledged=PCM4_CLUSTER_UNKNOWN;nudges=stats.nudges=0;zoom_reset();alt111_control_end(&control,control.session);}
    pthread_mutex_unlock(&mutex);if(old)api.release(old);
}
void pcm4_command_release(void *session)
{
    uint64_t until=monotonic_ms()+500;int done;
    pcm4_command_hide(session);
    do {
        pthread_mutex_lock(&mutex);
        done=owner!=session || !control.may_be_visible ||
             (control.pending.type==ALT111_CMD_STOP && active_token && handed_token==active_token);
        pthread_mutex_unlock(&mutex);
        if(done)break;
        {struct timespec delay={0,5000000};nanosleep(&delay,NULL);}
    }while(monotonic_ms()<until);
    pcm4_trace("command-release",done,0);pcm4_command_cancel(session);
}
void pcm4_command_get_status(struct pcm4_command_status *out)
{if(out){pthread_mutex_lock(&mutex);*out=stats;pthread_mutex_unlock(&mutex);}}
