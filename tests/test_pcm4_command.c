#define _POSIX_C_SOURCE 200809L
#include "pcm4_command.h"
#include "pcm4_zoom.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static unsigned refs,calls,types[128],layouts[128],selected_layout;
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
    pthread_mutex_lock(&lock);assert(calls<128);types[calls]=type;layouts[calls++]=layout;selected=mode;saved_token=token;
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
/* Cluster map zoom stubs: the HMI record and the sent directions. */
static char zoom_record[128];
static unsigned zoom_calls,zoom_reads;
static int zoom_dirs[64];
static int zoom_read(char *buffer,size_t size)
{
    int n;pthread_mutex_lock(&lock);zoom_reads++;n=(int)strlen(zoom_record);
    if(n && (size_t)n<size)memcpy(buffer,zoom_record,(size_t)n);else if(n)n=-1;
    pthread_mutex_unlock(&lock);return n;
}
static int zoom_send(void *session,int direction)
{assert(session);pthread_mutex_lock(&lock);if(zoom_calls<64)zoom_dirs[zoom_calls]=direction;zoom_calls++;pthread_mutex_unlock(&lock);return 0;}
static void zoom_write(const char *record)
{pthread_mutex_lock(&lock);snprintf(zoom_record,sizeof(zoom_record),"%s",record);pthread_mutex_unlock(&lock);}
static unsigned zoom_count(void){unsigned n;pthread_mutex_lock(&lock);n=zoom_calls;pthread_mutex_unlock(&lock);return n;}
static void quiet_ms(long ms){struct timespec t={ms/1000,(ms%1000)*1000000L};nanosleep(&t,NULL);}
static struct pcm4_command_status await_zoom_open(unsigned open)
{
    struct pcm4_command_status s;uint64_t until=now()+4000;
    do {pcm4_command_get_status(&s);if(s.zoom_open==open)return s;pause_ms();}while(now()<until);
    assert(!"zoom gate deadline");return s;
}
static unsigned await_zoom_calls(unsigned calls)
{
    uint64_t until=now()+4000;unsigned n;
    do {n=zoom_count();if(n>=calls)return n;pause_ms();}while(now()<until);
    assert(!"zoom send deadline");return n;
}
static unsigned layout(void)
{unsigned value;pthread_mutex_lock(&lock);value=selected_layout;pthread_mutex_unlock(&lock);return value;}
static void choose_layout(unsigned value)
{pthread_mutex_lock(&lock);selected_layout=value;pthread_mutex_unlock(&lock);}
static void await_layout(unsigned desired)
{struct pcm4_command_status s;uint64_t until=now()+4000;do {pcm4_command_get_status(&s);if(s.layout_desired==desired)return;pause_ms();}while(now()<until);assert(!"layout poll deadline");}
int main(void)
{
    struct pcm4_command_ops ops={
        .retain=retain, .release=release, .dispatch=dispatch, .layout=layout,
        .zoom_read=zoom_read, .zoom=zoom_send,
#ifdef PCM4_JP_POG24
        .zoom_fast=1,
#endif
    };
    struct pcm4_command_status status;
    {struct pcm4_command_ops half=ops;half.zoom=NULL;assert(pcm4_command_start(&half,50)==-1);}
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
    /* Stalled cluster: nothing to nudge without a shown owner. Then the first
     * nudge is SHOW (no STOP) + KEYFRAME, the second STOP + SHOW + KEYFRAME,
     * a third is refused; in flight is busy; a new owner starts over. */
    select_mode(0);choose_layout(PCM4_CLUSTER_MAP_CARD);await_layout(PCM4_CLUSTER_MAP_CARD);
    assert(pcm4_command_nudge()==-1);pcm4_command_get_status(&status);
    before=status.dispatched;assert(!pcm4_command_enqueue(&sessions[0]));status=await(before+2,0);
    assert(!status.nudges);
    assert(!pcm4_command_nudge());status=await(before+4,0);
    assert(types[before+2]==ALT111_CMD_SHOW && layouts[before+2]==PCM4_CLUSTER_MAP_CARD && types[before+3]==ALT111_CMD_KEYFRAME);
    assert(status.nudges==1 && status.shown);
    assert(!pcm4_command_nudge());status=await(before+7,0);
    assert(types[before+4]==ALT111_CMD_STOP && types[before+5]==ALT111_CMD_SHOW && types[before+6]==ALT111_CMD_KEYFRAME);
    assert(status.nudges==2 && status.shown);
    assert(pcm4_command_nudge()==-1);quiet_ms(100);pcm4_command_get_status(&status);assert(status.dispatched==before+7);
    select_mode(5);pcm4_command_keyframe();until=now()+3000;
    do {pcm4_command_get_status(&status);if(status.dispatched>=before+8 && status.inflight)break;pause_ms();}while(now()<until);
    assert(status.inflight);pcm4_command_cancel(NULL);
    before=status.dispatched;select_mode(0);assert(!pcm4_command_enqueue(&sessions[1]));status=await(before+2,0);
    assert(!status.nudges);
    select_mode(5);pcm4_command_keyframe();until=now()+3000;
    do {pcm4_command_get_status(&status);if(status.dispatched>=before+3 && status.inflight)break;pause_ms();}while(now()<until);
    assert(status.inflight && pcm4_command_nudge()==1);
    pthread_mutex_lock(&lock);late=saved_token;pthread_mutex_unlock(&lock);
    select_mode(0);pcm4_command_complete(late,0);status=await(before+3,0);
    assert(!pcm4_command_nudge());status=await(before+5,0);
    assert(types[before+3]==ALT111_CMD_SHOW && status.nudges==1);
    pcm4_command_release(&sessions[1]);status=await(before+6,0);assert(types[before+5]==ALT111_CMD_STOP);
    assert(pcm4_command_nudge()==-1);
    puts("PASS: stalled-cluster nudge: SHOW, then STOP+SHOW, then refused; busy while in flight; per owner");
    /* Cluster map zoom. No owner session: a record is never read or sent. */
    assert(!zoom_count());
    pthread_mutex_lock(&lock);zoom_reads=0;pthread_mutex_unlock(&lock);
    zoom_write("PCM4ZOOM1\n7 1 1 1\nEND1\n");quiet_ms(200);
    pcm4_command_get_status(&status);assert(!status.zoom_open && !zoom_count() && !zoom_reads);
    /* CarPlay shown on the cluster: the record present before is only the
     * baseline; later records are paced zoom steps in their direction. */
    select_mode(0);choose_layout(PCM4_CLUSTER_MAP_CARD);
    before=status.dispatched;assert(!pcm4_command_enqueue(&sessions[0]));status=await(before+2,0);
    (void)await_zoom_open(1);quiet_ms(200);assert(!zoom_count());
    zoom_write("PCM4ZOOM1\n7 2 3 2\nEND1\n");
    assert(await_zoom_calls(2)==2 && zoom_dirs[0]==1 && zoom_dirs[1]==1);
    zoom_write("PCM4ZOOM1\n7 3 0 -3\nEND1\n");
    assert(await_zoom_calls(5)==5 && zoom_dirs[2]==0 && zoom_dirs[3]==0 && zoom_dirs[4]==0);
    quiet_ms(200);assert(zoom_count()==5);
    puts("PASS: cluster zoom gated on the shown owner session; baseline, direction and pacing");
    /* A jump of 20 steps is bounded to 8 pending. */
    zoom_write("PCM4ZOOM1\n7 4 20 8\nEND1\n");quiet_ms(900);
    {unsigned sent=zoom_count()-5;assert(sent>=1 && sent<=PCM4_ZOOM_PENDING_MAX);}
    pcm4_command_get_status(&status);assert(!status.zoom_pending);
    /* Hide (STOP) closes the gate: pending steps are cleared, new records ignored. */
    {unsigned base=zoom_count();
     zoom_write("PCM4ZOOM1\n7 5 28 8\nEND1\n");(void)await_zoom_calls(base+1);
     before=status.dispatched;pcm4_command_hide(&sessions[0]);status=await(before+1,0);
     status=await_zoom_open(0);assert(!status.zoom_pending);
     base=zoom_count();zoom_write("PCM4ZOOM1\n7 6 36 8\nEND1\n");quiet_ms(300);assert(zoom_count()==base);}
    /* Teardown (cancel) mid-burst clears the queue; nothing is sent afterwards. */
    {unsigned base;
     before=status.dispatched;assert(!pcm4_command_enqueue(&sessions[0]));status=await(before+2,0);
     (void)await_zoom_open(1);quiet_ms(120);base=zoom_count();
     zoom_write("PCM4ZOOM1\n7 7 44 8\nEND1\n");(void)await_zoom_calls(base+1);
     pcm4_command_cancel(&sessions[0]);status=await_zoom_open(0);assert(!status.zoom_pending);
     base=zoom_count();quiet_ms(300);assert(zoom_count()==base);
     assert(status.zoom_cleared>=1);}
    puts("PASS: cluster zoom queue bound, hide and teardown clearing");
#ifdef PCM4_JP_INITIAL_MAP
    {
        unsigned base=zoom_count();
        pcm4_command_get_status(&status);before=status.dispatched;
        assert(!pcm4_command_initial_map(&sessions[0]));
        assert(!pcm4_command_initial_map(&sessions[0]));
        (void)await_zoom_open(1);quiet_ms(180);
        zoom_write("PCM4ZOOM1\n7 8 45 8\nEND1\n");
        (void)await_zoom_calls(base+1);
        pcm4_command_get_status(&status);assert(status.dispatched==before && !status.shown);
        pcm4_command_release(&sessions[0]);status=await_zoom_open(0);
        assert(status.dispatched==before && !status.zoom_pending);
        puts("PASS: JP initialURL zoom without SHOW or synthetic acknowledgment");
    }
#endif
    puts("PASS: live persistent-layout selection serialization, SHOW/keyframe without STOP, bounded rejection, disable and reconnect");
    pthread_mutex_lock(&lock);assert(!refs);pthread_mutex_unlock(&lock);
    puts("PASS: reused Audi lifecycle/retry bounds,5.5s keyframe completion without retry, bounded10s missing-keyframe callback, stale callbacks, cancellation and session references");
    return 0;
}
