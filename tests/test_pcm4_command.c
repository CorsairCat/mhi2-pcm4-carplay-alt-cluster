#define _POSIX_C_SOURCE 200809L
#include "pcm4_command.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <time.h>
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static unsigned refs,calls,types[64],layouts[64],selected_layout;
static int mode,unblock;
static uintptr_t saved_token;
static int sessions[2];
static uint64_t now(void)
{struct timespec t;assert(!clock_gettime(CLOCK_MONOTONIC,&t));return(uint64_t)t.tv_sec*1000+(unsigned)t.tv_nsec/1000000;}
static void pause_ms(void){struct timespec t={0,1000000};nanosleep(&t,NULL);}
static void *retain(void *session)
{pthread_mutex_lock(&lock);refs++;pthread_mutex_unlock(&lock);return session;}
static void release(void *session)
{assert(session);pthread_mutex_lock(&lock);assert(refs);refs--;pthread_mutex_unlock(&lock);}
static int dispatch(void *session,uintptr_t token,unsigned type,unsigned view,unsigned layout)
{
    int selected;(void)session;assert(view==0);
    pthread_mutex_lock(&lock);assert(calls<64);types[calls]=type;layouts[calls++]=layout;selected=mode;saved_token=token;
    if(selected==4)while(!unblock)pthread_cond_wait(&changed,&lock);
    pthread_mutex_unlock(&lock);
    if(selected==1)return -7;
    if(selected!=3 && !(selected==5 && type==ALT111_CMD_KEYFRAME))pcm4_command_complete(token,selected==2?-8:0);
    return 0;
}
static void select_mode(int selected)
{pthread_mutex_lock(&lock);mode=selected;pthread_mutex_unlock(&lock);}
static struct pcm4_command_status await(unsigned dispatched,int exhausted)
{
    struct pcm4_command_status status;uint64_t until=now()+10000;
    do {
        pcm4_command_get_status(&status);
        if(status.dispatched>=dispatched && !status.queued && !status.inflight && !status.dispatching && (int)status.exhausted==exhausted)return status;
        pause_ms();
    }while(now()<until);
    assert(!"Command worker did not reach expected state");return status;
}
static unsigned layout(void)
{unsigned value;pthread_mutex_lock(&lock);value=selected_layout;pthread_mutex_unlock(&lock);return value;}
static void choose_layout(unsigned value)
{pthread_mutex_lock(&lock);selected_layout=value;pthread_mutex_unlock(&lock);}
static void await_layout(unsigned desired)
{struct pcm4_command_status s;uint64_t until=now()+4000;do {pcm4_command_get_status(&s);if(s.layout_desired==desired)return;pause_ms();}while(now()<until);assert(!"layout poll deadline");}
int main(void)
{
    struct pcm4_command_ops ops={retain,release,dispatch,layout};struct pcm4_command_status status;
    uintptr_t late;uint64_t began,until;unsigned before,which;
    assert(pcm4_command_enqueue(&sessions[0])==-1);
    assert(pcm4_command_start(NULL,50)==-1);
    assert(!pcm4_command_start(&ops,50));assert(pcm4_command_start(&ops,50)==-1);
    assert(!pcm4_command_enqueue(&sessions[0]));status=await(2,0);
    assert(status.completed==2 && types[0]==ALT111_CMD_SHOW && types[1]==ALT111_CMD_KEYFRAME);
    /* Same-session explicit reacquire is STOP -> SHOW -> KEYFRAME. */
    assert(!pcm4_command_enqueue(&sessions[0]));status=await(5,0);
    assert(types[2]==ALT111_CMD_STOP && types[3]==ALT111_CMD_SHOW && types[4]==ALT111_CMD_KEYFRAME);
    pcm4_command_hide(&sessions[0]);status=await(6,0);assert(types[5]==ALT111_CMD_STOP);
    pcm4_command_cancel(NULL);(void)await(6,0);
    for(which=1;which<=3;which++) {
        before=status.dispatched;select_mode((int)which);
        assert(!pcm4_command_enqueue(&sessions[0]));status=await(before+3,1);
        assert(status.dispatched==before+3); /* Exactly upstream's attempt limit. */
        if(which==1)assert(status.dispatch_errors==3);
        if(which==2)assert(status.completion_errors==3);
        if(which==3)assert(status.timeouts==3);
        pcm4_command_cancel(NULL);
    }
    pthread_mutex_lock(&lock);late=saved_token;pthread_mutex_unlock(&lock);
    pcm4_command_complete(late,0);pcm4_command_get_status(&status);assert(status.stale==1);
    before=status.dispatched;select_mode(4);assert(!pcm4_command_enqueue(&sessions[0]));until=now()+3000;
    do {pcm4_command_get_status(&status);if(status.dispatching)break;pause_ms();}while(now()<until);
    assert(status.dispatching);
    began=now();pcm4_command_cancel(&sessions[0]);assert(!pcm4_command_enqueue(&sessions[1]));
    assert(now()-began<500); /* Old OEM dispatch cannot block lifecycle callers. */
    pthread_mutex_lock(&lock);mode=0;unblock=1;pthread_cond_signal(&changed);pthread_mutex_unlock(&lock);
    status=await(before+3,0);assert(status.stale==2);
    pcm4_command_cancel(NULL);(void)await(status.dispatched,0);
    /* A real5.5s completion must satisfy KEYFRAME with no overlapping retry.
     * SHOW retains the supplied short timeout used by the earlier fault tests. */
    before=status.dispatched;select_mode(5);assert(!pcm4_command_enqueue(&sessions[0]));until=now()+3000;
    do {pcm4_command_get_status(&status);if(status.dispatched>=before+2 && status.inflight)break;pause_ms();}while(now()<until);
    assert(status.dispatched==before+2 && status.last_type==ALT111_CMD_KEYFRAME);
    {unsigned timeouts=status.timeouts;struct timespec delay={5,500000000};
     nanosleep(&delay,NULL);pcm4_command_get_status(&status);
     assert(status.dispatched==before+2 && status.inflight && status.timeouts==timeouts);
     pthread_mutex_lock(&lock);late=saved_token;pthread_mutex_unlock(&lock);
     pcm4_command_complete(late,0);status=await(before+2,0);assert(status.timeouts==timeouts);
     /* No callback still times out at the bounded10s deadline. */
     pcm4_command_keyframe();until=now()+15000;
     do {pcm4_command_get_status(&status);if(status.timeouts>timeouts)break;pause_ms();}while(now()<until);
     assert(status.timeouts==timeouts+1 && status.dispatched==before+3);
     pcm4_command_cancel(NULL);(void)await(before+3,0);}
    select_mode(0);before=status.dispatched;
    assert(!pcm4_command_enqueue(&sessions[0]));status=await(before+2,0);
    began=now();pcm4_command_release(&sessions[0]);assert(now()-began<800);
    status=await(before+3,0);assert(!status.shown && types[before+2]==ALT111_CMD_STOP);
    /* Hold an OEM dispatch across same-session SETUP. Its reply must be
     * stale immediately, before the worker can issue a replacement STOP. */
    before=status.dispatched;select_mode(4);
    pthread_mutex_lock(&lock);unblock=0;pthread_mutex_unlock(&lock);
    assert(!pcm4_command_enqueue(&sessions[0]));until=now()+3000;
    do {pcm4_command_get_status(&status);if(status.dispatching)break;pause_ms();}while(now()<until);
    assert(status.dispatching);
    pthread_mutex_lock(&lock);late=saved_token;pthread_mutex_unlock(&lock);
    {unsigned stale=status.stale,completed=status.completed,timeouts=status.timeouts;
     assert(!pcm4_command_enqueue(&sessions[0]));
     pcm4_command_complete(late,0);pcm4_command_get_status(&status);
     assert(status.stale==stale+1 && status.completed==completed);
     pthread_mutex_lock(&lock);mode=0;unblock=1;pthread_cond_signal(&changed);pthread_mutex_unlock(&lock);
     status=await(before+4,0);
     assert(status.stale==stale+2 && status.timeouts==timeouts);
     assert(types[before]==ALT111_CMD_SHOW && types[before+1]==ALT111_CMD_STOP &&
            types[before+2]==ALT111_CMD_SHOW && types[before+3]==ALT111_CMD_KEYFRAME);}
    pcm4_command_release(&sessions[0]);status=await(before+5,0);
    /* Live layout changes use SHOW + KEYFRAME on the retained session,
     * with no STOP. Pending keyframe completion precedes the new SHOW. */
    before=status.dispatched;select_mode(0);
    assert(!pcm4_command_enqueue(&sessions[0]));status=await(before+2,0);
    choose_layout(PCM4_CLUSTER_MAP_ONLY);await_layout(PCM4_CLUSTER_MAP_ONLY);
    status=await(before+4,0);
    assert(types[before+2]==ALT111_CMD_SHOW && layouts[before+2]==PCM4_CLUSTER_MAP_ONLY);
    assert(types[before+3]==ALT111_CMD_KEYFRAME && status.layout_acknowledged==PCM4_CLUSTER_MAP_ONLY);
    select_mode(5);pcm4_command_keyframe();until=now()+3000;
    do {pcm4_command_get_status(&status);if(status.dispatched>=before+5 && status.inflight)break;pause_ms();}while(now()<until);
    assert(status.inflight);pthread_mutex_lock(&lock);late=saved_token;pthread_mutex_unlock(&lock);
    choose_layout(PCM4_CLUSTER_MAP_CARD);await_layout(PCM4_CLUSTER_MAP_CARD);
    pcm4_command_get_status(&status);assert(status.dispatched==before+5);
    select_mode(0);pcm4_command_complete(late,0);status=await(before+7,0);
    assert(types[before+5]==ALT111_CMD_SHOW && layouts[before+5]==PCM4_CLUSTER_MAP_CARD);
    assert(status.layout_acknowledged==PCM4_CLUSTER_MAP_CARD);
    /* Failure is bounded, not retried forever by the config poller. A new
     * selection is an explicit operator request and can clear exhaustion. */
    select_mode(2);choose_layout(PCM4_CLUSTER_MAP_ONLY);await_layout(PCM4_CLUSTER_MAP_ONLY);
    status=await(before+10,1);assert(status.dispatched==before+10);
    {struct timespec quiet={1,0};nanosleep(&quiet,NULL);pcm4_command_get_status(&status);assert(status.dispatched==before+10);}
    select_mode(0);choose_layout(PCM4_CLUSTER_MAP_CARD);await_layout(PCM4_CLUSTER_MAP_CARD);
    status=await(before+12,0);assert(status.layout_acknowledged==PCM4_CLUSTER_MAP_CARD);
    pcm4_command_hide(&sessions[0]);status=await(before+13,0);
    choose_layout(PCM4_CLUSTER_MAP_ONLY);await_layout(PCM4_CLUSTER_MAP_ONLY);
    {struct timespec quiet={0,100000000};nanosleep(&quiet,NULL);pcm4_command_get_status(&status);assert(status.dispatched==before+13);}
    pcm4_command_cancel(NULL);(void)await(before+13,0);
    assert(!pcm4_command_enqueue(&sessions[1]));status=await(before+15,0);
    assert(layouts[before+13]==PCM4_CLUSTER_MAP_ONLY && status.layout_acknowledged==PCM4_CLUSTER_MAP_ONLY);
    choose_layout(PCM4_CLUSTER_CARD_ONLY);await_layout(PCM4_CLUSTER_CARD_ONLY);
    status=await(before+17,0);
    assert(types[before+15]==ALT111_CMD_SHOW && layouts[before+15]==PCM4_CLUSTER_CARD_ONLY);
    assert(status.layout_acknowledged==PCM4_CLUSTER_CARD_ONLY);
    before=status.dispatched;
    {unsigned profiles[]={PCM4_CLUSTER_CARD_ONLY|PCM4_CLUSTER_SPEED_ON,
                         PCM4_CLUSTER_CARD_ONLY|PCM4_CLUSTER_SPEED_ON|PCM4_CLUSTER_ETA_OFF|PCM4_CLUSTER_CARD_TOP,
                         PCM4_CLUSTER_CARD_ONLY|PCM4_CLUSTER_SPEED_OFF|PCM4_CLUSTER_ETA_ON|PCM4_CLUSTER_CARD_LEFT,
                         PCM4_CLUSTER_MAP_ONLY|PCM4_CLUSTER_SPEED_OFF|PCM4_CLUSTER_ETA_ON|PCM4_CLUSTER_CARD_RIGHT};
     for(which=0;which<4;which++) {
         choose_layout(profiles[which]);await_layout(profiles[which]);status=await(before+2*(which+1),0);
         assert(types[before+2*which]==ALT111_CMD_SHOW && layouts[before+2*which]==profiles[which]);
         assert(types[before+2*which+1]==ALT111_CMD_KEYFRAME && status.layout_acknowledged==profiles[which]);
     }
     choose_layout(12u);{struct timespec quiet={0,700000000};nanosleep(&quiet,NULL);}
     pcm4_command_get_status(&status);assert(status.dispatched==before+8 && status.layout_desired==profiles[3]);}
    pcm4_command_release(&sessions[1]);(void)await(before+9,0);
    puts("PASS: independent live speed/ETA/turn placement changes, invalid profile rejection, no STOP");
    puts("PASS: live persistent-layout selection serialization, SHOW/keyframe without STOP, bounded rejection, disable and reconnect");
    pthread_mutex_lock(&lock);assert(!refs);pthread_mutex_unlock(&lock);
    puts("PASS: reused Audi lifecycle/retry bounds,5.5s keyframe completion without retry, bounded10s missing-keyframe callback, stale callbacks, cancellation and session references");
    return 0;
}
