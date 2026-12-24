/* Native client-event queue. Capture only on a native lifecycle
 * callback; the IPC worker uses an immutable value copy of its registration.
 * Native helpers copy Unicode fields and transfer event ownership to mediator.
 */
#include "now_playing.h"
#include "dio_symbols.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static uint32_t registration[6];
static int ready;
static void *registered_listener;

typedef void (*set_fn)(void *,const char *,int,unsigned,int);

static void *resolve_listener(const struct dio_symbols *syms, const uint32_t *route) {
    if (syms->np_track_payload)
        return ((void *(*)(uint32_t,uint32_t))(uintptr_t)syms->np_resolve_listener)
            (route[4],route[5]);
    return ((void *(*)(uint32_t,uint16_t))(uintptr_t)syms->np_resolve_listener)
        (route[4],(uint16_t)route[5]);
}

static struct np_update retained;
/* 0.6.12: updates that arrive before the native listener is captured are kept
 * here and replayed; full_sent makes the first delivery after each capture
 * carry the whole retained track and playback state (late-joiner replay). */
static struct np_update early;
static int full_sent;
static unsigned np_calls, np_ok;

/* Returns 1 when the update starts a different track: its persistent ID
 * differs from the retained one, or (only when neither side has an ID) its
 * title differs. A new track drops the previous song's track fields before
 * this update's own fields are copied in, so fields that come with the new
 * ID survive. An update without an ID never wipes fields of an ID'd track:
 * iOS sends title, artist and album in separate frames for the same track. */
static int np_merge(struct np_update *base, const struct np_update *u) {
    const unsigned track_mask=(1u<<NP_STATUS)-1;
    int changed=0;
    if(u->has_pid)
        changed=!base->has_pid || base->pid!=u->pid;
    else if((u->mask&(1u<<NP_TITLE)) && !base->has_pid)
        changed=!(base->mask&(1u<<NP_TITLE)) ||
                strcmp(u->text[NP_TITLE],base->text[NP_TITLE])!=0;
    if(changed) {
        base->mask&=~track_mask;
        for(unsigned i=0;i<NP_STATUS;++i){base->number[i]=0;base->text[i][0]=0;}
    }
    if(u->has_pid){base->pid=u->pid;base->has_pid=1;}
    for(unsigned i=0;i<NP_FIELDS;++i)if(u->mask&(1u<<i)) {
        base->mask|=1u<<i;base->number[i]=u->number[i];
        memcpy(base->text[i],u->text[i],sizeof(base->text[i]));
    }
    return changed;
}

/* First call and every 30th: result, reason and which fields (no text). */
static void np_log(int result, const char *reason, unsigned mask, unsigned sent) {
    unsigned n=++np_calls;
    if(result>0)++np_ok;
    if(n==1 || n%30==0 || (result>0 && np_ok==1))
        fprintf(stderr,"[dio-si] np n=%u ok=%u result=%d reason=%s mask=%x sent=%x\n",
                n,np_ok,result,reason,mask,sent);
}
int now_playing_capture(void *manager) {
    const struct dio_symbols *syms=dio_symbols();
    if(!syms)return 0;
    /* Manager ctor registers CIAP2ClientEventListener(manager+8).
     * Its token lives at listener+8 (manager+16).
     * manager+232 instead contains a JOB listener token: it belongs to a
     * different map and must never be used to route client EVENTS.
     * Resolve the token under the native listener-map mutex and require this
     * exact manager's listener base before publishing a snapshot.
     * No registration is manufactured and no native object is modified. */
    uint32_t copy[6]={0};
    if(!manager)return 0;
    memcpy(copy+4,(char *)manager+16,8);
    if(!copy[4])return 0;
    /* The exact route must resolve to this object's native listener. */
    if (!syms->np_track_payload) {
        unsigned target = copy[5] ? (copy[5] & 255) : copy[2];
        if (target != 1) return 0;
        copy[2] = target;
    }
    void *listener = resolve_listener(syms,copy);
    if(listener!=(char *)manager+8)return 0;
    pthread_mutex_lock(&lock);
    int published=!ready;
    if (published || (syms->np_track_payload &&
                      (listener != registered_listener || memcmp(copy,registration,sizeof(copy))))) {
        memcpy(registration,copy,sizeof(copy));
        registered_listener=listener;
        memset(&retained,0,sizeof(retained));
        full_sent=0;
        ready=1;
    }
    pthread_mutex_unlock(&lock);
    if(published)fputs("[dio-si] native Now Playing listener captured\n",stderr);
    return 1;
}
static int submit_pcm4(const struct dio_symbols *syms, const struct np_update *update,
                       const struct np_update *next, unsigned track_mask,
                       unsigned playback_mask, set_fn set_string) {
    /* These native queue methods read only the route and the two owned slots.
     * The payload accessor fills its slot, then the emitter transfers ownership. */
    uint32_t proxy[12] __attribute__((aligned(8))) = {0};
    if (resolve_listener(syms,registration) != registered_listener) {
        fputs("[dio-si] np listener route no longer resolves\n",stderr);
        return 0;
    }
    memcpy(proxy,registration,sizeof(registration));
    if (update->mask & track_mask) {
        unsigned char *payload = ((void *(*)(void *))(uintptr_t)syms->np_track_payload)(proxy);
        const unsigned fields[] = {NP_TITLE,NP_ALBUM,NP_ARTIST,NP_GENRE,NP_COMPOSER};
        const unsigned offsets[] = {0,44,84,124,164};
        if (!payload) { fputs("[dio-si] np track payload slot empty\n",stderr); return 0; }
        for (unsigned i=0;i<5;++i)
            if (next->mask & (1u << fields[i]))
                set_string(payload+offsets[i],next->text[fields[i]],3,0,0);
        memcpy(payload+40,&next->number[NP_DURATION],4);
        ((void (*)(void *))(uintptr_t)syms->np_track)(proxy);
    }
    if (update->mask & playback_mask) {
        unsigned char *payload = ((void *(*)(void *))(uintptr_t)syms->np_playback_payload)(proxy);
        if (!payload) { fputs("[dio-si] np playback payload slot empty\n",stderr); return 0; }
        memcpy(payload,&next->number[NP_STATUS],4);
        memcpy(payload+4,&next->number[NP_SHUFFLE],4);
        memcpy(payload+8,&next->number[NP_REPEAT],4);
        set_string(payload+12,next->text[NP_APP],3,0,0);
        ((void (*)(void *))(uintptr_t)syms->np_playback)(proxy);
    }
    if (update->mask & (1u << NP_ELAPSED))
        ((void (*)(void *,unsigned))(uintptr_t)syms->np_elapsed)(proxy,update->number[NP_ELAPSED]);
    return 1;
}

int now_playing_submit(const uint8_t *frame,size_t length) {
    struct np_update update;
    if(np_decode_live(frame,length,&update)) {
        np_log(-1,"decode",0,0);
        fprintf(stderr,"[dio-si] Now Playing decode failed len=%u head=%02x%02x%02x%02x%02x%02x\n",
                (unsigned)length,
                length>0?frame[0]:0,length>1?frame[1]:0,length>2?frame[2]:0,
                length>3?frame[3]:0,length>4?frame[4]:0,length>5?frame[5]:0);
        return -1;
    }
    typedef void (*ctor_fn)(void *);
    ctor_fn ctor=(ctor_fn)dlsym(RTLD_DEFAULT,"_ZN4util14UnicodeString8C1Ev");
    ctor_fn destroy=(ctor_fn)dlsym(RTLD_DEFAULT,"_ZN4util14UnicodeString8D1Ev");
    set_fn set_string=(set_fn)dlsym(RTLD_DEFAULT,"_ZN4util14UnicodeString89setStringEPKcNS_20UnicodeString_common8EncodingEjb");
    const struct dio_symbols *syms=dio_symbols();
    if (!set_string || !syms || (!syms->np_track_payload && (!ctor || !destroy))) {
        np_log(0,"dlsym",update.mask,0);
        return 0;
    }
    pthread_mutex_lock(&lock);
    if(!ready){
        /* Keep it for the first delivery after the listener is captured. */
        np_merge(&early,&update);
        np_log(0,"not-ready",update.mask,0);
        pthread_mutex_unlock(&lock);
        return 0;
    }
    struct np_update next=retained;
    const unsigned track_mask=(1u<<NP_STATUS)-1;
    const unsigned playback_mask=(1u<<NP_STATUS)|(1u<<NP_SHUFFLE)|(1u<<NP_REPEAT)|(1u<<NP_APP);
    /* When a new track title arrives, drop stale album/artist/duration from the
     * previous song; otherwise preserve retained track fields across partial
     * 0x5001 updates (e.g. duration-only or artwork-ID packets) so DSI never
     * receives empty title/artist and breaks CoverArt.matches(). */
    int track_changed=0;
    if(early.mask||early.has_pid){track_changed|=np_merge(&next,&early);memset(&early,0,sizeof(early));}
    track_changed|=np_merge(&next,&update);
    /* Until one full delivery succeeded after capture, send every retained
     * track and playback field, not only the ones this frame changed: an
     * elapsed-only frame then still fills an empty page. */
    struct np_update send=update;
    if(!full_sent)send.mask|=next.mask&(track_mask|playback_mask);
    /* A new track ID alone still re-sends the track, so the old song's text
     * leaves the cluster even before the new title arrives. */
    if(track_changed)send.mask|=1u<<NP_TITLE;
    int result=1;
    if (syms->np_track_payload) {
        result=submit_pcm4(syms,&send,&next,track_mask,playback_mask,set_string);
        if (result) {
            retained=next;
            if(send.mask&track_mask)full_sent=1;
        }
        np_log(result,result?"ok":"native",update.mask,send.mask);
        pthread_mutex_unlock(&lock);
        return result;
    }
    update=send;
    if(update.mask&track_mask) {
        union {uint64_t alignment;unsigned char bytes[228];} info;
        memset(&info,0,sizeof(info));
        const unsigned fields[]={NP_TITLE,NP_ALBUM,NP_ARTIST,NP_GENRE,NP_COMPOSER};
        const unsigned offsets[]={4,56,100,144,188};
        for(unsigned i=0;i<5;++i) {
            ctor(info.bytes+offsets[i]);
            if(next.mask&(1u<<fields[i])) {
                info.bytes[offsets[i]-4]=1;
                set_string(info.bytes+offsets[i],next.text[fields[i]],3,0,0);
            }
        }
        if(next.mask&(1u<<NP_DURATION)) {
            info.bytes[44]=1;memcpy(info.bytes+48,&next.number[NP_DURATION],4);
        }
        result=((int (*)(void *,const void *))(uintptr_t)syms->np_track)(registration,info.bytes)!=0;
        for(unsigned i=0;i<5;++i)destroy(info.bytes+offsets[i]);
    }
    if(result && (update.mask&playback_mask)) {
        union {uint64_t alignment;unsigned char bytes[52];} info;
        memset(&info,0,sizeof(info));
        memcpy(info.bytes,&next.number[NP_STATUS],4);
        memcpy(info.bytes+4,&next.number[NP_SHUFFLE],4);
        memcpy(info.bytes+8,&next.number[NP_REPEAT],4);
        ctor(info.bytes+12);set_string(info.bytes+12,next.text[NP_APP],3,0,0);
        result=((int (*)(void *,const void *))(uintptr_t)syms->np_playback)(registration,info.bytes)!=0;
        destroy(info.bytes+12);
    }
    if(result && (update.mask&(1u<<NP_ELAPSED)))
        result=((int (*)(void *,unsigned))(uintptr_t)syms->np_elapsed)(registration,update.number[NP_ELAPSED])!=0;
    if(result){
        retained=next;
        if(update.mask&track_mask)full_sent=1;
    }
    np_log(result,result?"ok":"native",update.mask,update.mask);
    pthread_mutex_unlock(&lock);
    if(result)fputs("[dio-si] Now Playing queued through native listener\n",stderr);
    return result;
}
