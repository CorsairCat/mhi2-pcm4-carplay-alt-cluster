/* Native client-event queue. Capture only on a native lifecycle
 * callback; the IPC worker uses an immutable value copy of its registration.
 * Native helpers copy Unicode fields and transfer event ownership to mediator.
 */
#include "now_playing.h"
#include "dio_symbols.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <time.h>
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
/* 0.7.14: the stock SI turns a track sent before the phone's CarPlay screen
 * stream exists into an empty one (US MU1476: the first full track arrives
 * on Bluetooth RFCOMM ~1 s before SETUP and reached the HMI with every field
 * empty; iOS does not repeat it). Track data is kept until the hook sees the
 * main screen stream (type 110) SETUP, then sent in full once. */
static int session_open;
static unsigned held_count, track_logs, skipped_untitled;
static uint64_t held_since_ms;
#define NP_SESSION_WAIT_MS 15000u
static uint64_t np_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return (uint64_t)ts.tv_sec*1000u+(uint64_t)ts.tv_nsec/1000000u;
}

/* Lines for /tmp/carplay_hook.log (field lengths and counts only, never
 * text). Defined in hook/wireless/iap_channel.c; absent in host tests. */
extern void cp_np_log_line(const char *line) __attribute__((weak));
static void np_note(const char *line) { if (line[0] && cp_np_log_line) cp_np_log_line(line); }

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

/* 0.7.14 r2: iOS answers every StartNowPlayingUpdates (0x5000) with a
 * snapshot whose track attributes are all empty (US/CN logs: 214 bytes, every
 * text length 0), and the add-on subscribes 3-4 times per connection (Bluetooth,
 * Wi-Fi tunnel, media-started re-subscribe). Stock mm-ipod merges updates into
 * a stateful PPS object, so an empty attribute never erases a known one; we
 * rebuilt the song from frames, so a later snapshot cleared the song and iOS
 * does not repeat unchanged text. Do the same as stock: a persistent ID of 0
 * is no ID, and without an ID an empty text attribute (and a zero duration)
 * is not an update. A frame whose track group held only such attributes is an
 * empty snapshot. Returns 1 for an empty snapshot. */
static unsigned empty_snapshots;
static int np_drop_empty(struct np_update *u) {
    const unsigned track_mask=(1u<<NP_STATUS)-1;
    const unsigned text_fields=(1u<<NP_TITLE)|(1u<<NP_ALBUM)|(1u<<NP_ARTIST)|
                               (1u<<NP_GENRE)|(1u<<NP_COMPOSER)|(1u<<NP_APP);
    if(u->has_pid && u->pid==0){u->has_pid=0;}
    if(u->has_pid)return 0;
    const unsigned had_track=u->mask&track_mask;
    for(unsigned i=0;i<NP_FIELDS;++i)
        if((text_fields&(1u<<i)) && (u->mask&(1u<<i)) && !u->text[i][0])
            u->mask&=~(1u<<i);
    if((u->mask&(1u<<NP_DURATION)) && !u->number[NP_DURATION])
        u->mask&=~(1u<<NP_DURATION);
    return had_track && !(u->mask&track_mask);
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
    char note[192]="";
    pthread_mutex_lock(&lock);
    if(np_drop_empty(&update) && ++empty_snapshots<=5)
        snprintf(note,sizeof(note),"empty track snapshot ignored (n=%u mask=%x)",
                 empty_snapshots,update.mask);
    if(!session_open && held_count && np_now_ms()-held_since_ms>=NP_SESSION_WAIT_MS) {
        /* Safety: the screen stream SETUP was never seen; stop holding. */
        session_open=1;
        full_sent=0;
        snprintf(note,sizeof(note),"no CarPlay screen stream after %u ms; sending kept track",
                 NP_SESSION_WAIT_MS);
    }
    if(!session_open){
        /* 0.7.14: before the CarPlay screen stream, keep it and accept the
         * frame; now_playing_session(1) sends everything kept. */
        if(!held_count)held_since_ms=np_now_ms();
        np_merge(&early,&update);
        np_log(0,"no-session",update.mask,0);
        if(++held_count==1)
            snprintf(note,sizeof(note),"held until the CarPlay screen stream (mask=%x)",update.mask);
        pthread_mutex_unlock(&lock);
        np_note(note);
        return 1;
    }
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
    /* A new track ID re-sends the track once its title is known. */
    const int titled=(next.mask&(1u<<NP_TITLE)) && next.text[NP_TITLE][0];
    if(track_changed)send.mask|=1u<<NP_TITLE;
    /* 0.7.14: never send a track without a title: the HMI and the cluster
     * keep the last track they got, and an empty one blanks them until the
     * phone happens to send the whole track again. */
    if((send.mask&track_mask) && !titled) {
        send.mask&=~track_mask;
        if(++skipped_untitled<=5)
            snprintf(note,sizeof(note),"track without title not sent (n=%u mask=%x)",
                     skipped_untitled,update.mask);
    }
    int result=1;
    if (syms->np_track_payload) {
        result=submit_pcm4(syms,&send,&next,track_mask,playback_mask,set_string);
        if (result) {
            retained=next;
            /* 0.7.14 r2: the first full delivery counts only once it carried
             * a titled track (or there is no track to carry yet). */
            if((send.mask&track_mask) ||
               ((send.mask&playback_mask) && !(next.mask&track_mask)))full_sent=1;
        }
        if((send.mask&track_mask) && track_logs<10) {
            ++track_logs;
            snprintf(note,sizeof(note),
                     "track send n=%u result=%d title=%u artist=%u album=%u duration=%d",
                     track_logs,result,(unsigned)strlen(next.text[NP_TITLE]),
                     (unsigned)strlen(next.text[NP_ARTIST]),(unsigned)strlen(next.text[NP_ALBUM]),
                     next.number[NP_DURATION]>0);
        }
        np_log(result,result?"ok":"native",update.mask,send.mask);
        pthread_mutex_unlock(&lock);
        np_note(note);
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
        if(update.mask&(track_mask|playback_mask))full_sent=1;
    }
    np_log(result,result?"ok":"native",update.mask,update.mask);
    pthread_mutex_unlock(&lock);
    np_note(note);
    if(result)fputs("[dio-si] Now Playing queued through native listener\n",stderr);
    return result;
}

/* 0.7.15: dio_telephony.c queues through the same native proxy. Copies the
 * captured route into a zeroed proxy when the listener still resolves (and,
 * with need_session, the CarPlay screen stream is up). Returns 1 when usable. */
int now_playing_native_proxy(uint32_t proxy[12], int need_session) {
    const struct dio_symbols *syms=dio_symbols();
    int ok=0;
    memset(proxy,0,12*sizeof(uint32_t));
    if(!syms||!syms->np_track_payload)return 0;
    pthread_mutex_lock(&lock);
    if(ready && (session_open||!need_session) &&
       resolve_listener(syms,registration)==registered_listener) {
        memcpy(proxy,registration,sizeof(registration));
        ok=1;
    }
    pthread_mutex_unlock(&lock);
    return ok;
}
extern void dio_telephony_session(int open) __attribute__((weak));

/* 0.7.14: called by the IAPCH SETUP hook when the phone sets up its main
 * screen stream (open=1) and on full session teardown (open=0). Opening sends
 * every kept track and playback field once, through the normal path. */
void now_playing_session(int open) {
    static const uint8_t empty_frame[6]={'@','@',0,6,0x50,0x01};
    char note[128];
    int flush=0;
    pthread_mutex_lock(&lock);
    if(open && !session_open) {
        session_open=1;
        full_sent=0;
        flush=1;
        snprintf(note,sizeof(note),"CarPlay screen stream up; sending kept track (held=%u title=%u)",
                 held_count,(unsigned)strlen(early.mask?early.text[NP_TITLE]:retained.text[NP_TITLE]));
    } else if(!open && session_open) {
        session_open=0;
        held_count=0;
        snprintf(note,sizeof(note),"CarPlay session closed; track data held again");
    } else note[0]=0;
    pthread_mutex_unlock(&lock);
    np_note(note);
    if(flush)(void)now_playing_submit(empty_frame,sizeof(empty_frame));
    /* 0.7.15: phone state and calls follow the same session (outside lock). */
    if(dio_telephony_session && (flush || note[0]))dio_telephony_session(open);
}
