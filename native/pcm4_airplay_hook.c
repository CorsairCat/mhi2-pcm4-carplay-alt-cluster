/* Porsche PCM4 wired receiver hook. See IPHONE_SESSION_HOOKS_MU1476.md.
 * Disabled unless explicitly enabled at process startup. No vendor bytes
 * distributed. Stock calls delegated; no session key or video logging. */
#define _GNU_SOURCE
#include "pcm4_crypto.h"
#include "pcm4_profile.h"
#include "pcm4_ready.h"
#include "pcm4_screen_receiver.h"
#include "pcm4_nv_binding.h"
#include "pcm4_identity.h"
#include "pcm4_arm_hook.h"
#include "pcm4_autostart.h"
#include "pcm4_command.h"
#include "pcm4_zoom.h"
#include "pcm4_video_output.h"
#include "pcm4_trace.h"
#include "pcm4_health.h"
#include "audi_alt111/alt111.h"
#include <arpa/inet.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#ifdef PCM4_STAGE6_DB
#include "pcm4_db_snapshot.h"
#include "pcm4_safe_area.h"
#ifdef PCM4_JP_POG24
#include "pcm4_jp_pause.h"
#endif
#endif

typedef const void *CF;
typedef void *Mutable;
typedef long Index;
typedef int Status;
typedef unsigned char Boolean;
static struct {
    CF (*string)(void *,const char *,uint32_t);
    CF (*data)(void *,const unsigned char *,Index);
    unsigned long (*type)(CF),(*dict_type)(void),(*array_type)(void);
    unsigned char (*equal)(CF,CF);
    Index (*dict_count)(CF),(*array_count)(CF);
    void (*keys)(CF,const void **,const void **);
    CF (*get)(CF,CF),(*at)(CF,Index),(*retain)(CF);
    void (*set)(Mutable,CF,CF),(*remove)(Mutable,CF),(*append)(Mutable,CF),(*release)(CF);
    int64_t (*integer)(CF,CF,Status *);
    void (*set_integer)(Mutable,CF,int64_t);
    Mutable (*dictionary)(void *,Index,const void *,const void *);
    Mutable (*array)(void *,Index,const void *);
    const void *key_callbacks,*value_callbacks,*array_callbacks;CF boolean_false;
} cf;
/* Optional advertisement support; absence never disables passive projection.
 * MU1476 ABI: malloc-owned bytes, size_t length, two Boolean descriptor flags. */
static Status (*knob_descriptor)(unsigned char **,size_t *,const unsigned char *);
static struct pcm4_crypto_api crypto_api;
static Status (*stock_security)(void *,const unsigned char *,const unsigned char *);
static Status (*stock_setup)(void *,CF,CF *);
static Status (*stock_start)(void *,void *);
static void (*stock_teardown)(void *,CF,Status,Boolean *);
static CF (*stock_info)(void *,CF,unsigned char *,Status *);
static Status (*send_command)(void *,CF,void (*)(Status,CF,void *),void *);
static Status (*stock_platform)(void *,uint32_t,CF,CF,CF,CF *);
static Status (*stock_control)(void *,uint32_t,CF,CF,CF,CF *);
static pthread_mutex_t life=PTHREAD_MUTEX_INITIALIZER, lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_t worker;
static int worker_started, worker_live, stopping, listener=-1, client=-1, enabled, key_valid, session_started;
static void *key_session;
/* Wireless (HomeKit-paired) owner: libcarplay_hook.so lends the stream-111
 * ChaCha20-Poly1305 key through an opaque context; no legacy AES master. */
static int paired_mode;
#ifdef PCM4_JP_POG24
/* The SI wrapper retains its PID across exec. Never release a claim from
 * another process or mode. No attempt to recover an interrupted constructor. */
static const char *jp15_owner(void)
{
    const char *requested=getenv("PCM4_JP15_MAP");
    const char *owner=getenv("CARPLAY_DIO_OWNER_MODE");
    const char *path=paired_mode?"/ramdisk/var/run/pcm4-wireless/jp15-wireless.claim":
                                 "/ramdisk/var/run/pcm4-wireless/jp15-wired.claim";
    char expected[32],got[33];int n,fd;ssize_t r;
    if(!requested || !owner || strcmp(requested,owner) ||
       strcmp(owner,paired_mode?"wireless":"wired"))return NULL;
    n=snprintf(expected,sizeof(expected),"%ld\n",(long)getpid());
    if(n<1 || (size_t)n>=sizeof(expected))return NULL;
    fd=open(path,O_RDONLY|O_NONBLOCK);if(fd<0)return NULL;
    r=read(fd,got,sizeof(got));close(fd);
    return r==n && !memcmp(expected,got,n)?path:NULL;
}
#endif
static void *paired_ctx;
static int (*bridge_claim)(void *,uint64_t,void **);
static int (*bridge_open)(void *,const unsigned char *,unsigned char *,uint32_t *);
static void (*bridge_release)(void *);
static unsigned char master[16];
static uint64_t generation;
#ifdef PCM4_JP_POG24
static int jp22_pending_main;
#endif
static const char *uuid="5a924e64-639d-4ac3-bf30-50434d340060";
static const char *layout_url(unsigned mode)
{
    mode &= PCM4_CLUSTER_SCENE_MASK;
    if(mode==PCM4_CLUSTER_MAP_ONLY)return "maps:/car/instrumentcluster/map";
    if(mode==PCM4_CLUSTER_CARD_ONLY)return "maps:/car/instrumentcluster/instructioncard";
    return "maps:/car/instrumentcluster";
}
static unsigned configured_value(const char *name)
{
    char value[32],path[192];ssize_t n;int fd;
#ifdef PCM4_HOST_TEST
    const char *root=getenv("PCM4_TEST_CLUSTER_CONFIG");
    if(!root)return 0;
#else
    const char *root="/mnt/app/root/pcm4-projection";
#endif
    if(snprintf(path,sizeof(path),"%s/%s",root,name)>=(int)sizeof(path))return 0;
    fd=open(path,O_RDONLY|O_NONBLOCK);if(fd<0)return 0;
    n=read(fd,value,sizeof(value));close(fd);
    if(!strcmp(name,"cluster-view")) {
        if(n==9 && !memcmp(value,"map-only\n",9))return PCM4_CLUSTER_MAP_ONLY;
        if(n==10 && !memcmp(value,"card-only\n",10))return PCM4_CLUSTER_CARD_ONLY;
    } else if(!strcmp(name,"turn-card-placement")) {
        if(n==5 && !memcmp(value,"left\n",5))return 1;
        if(n==4 && !memcmp(value,"top\n",4))return 2;
        if(n==6 && !memcmp(value,"right\n",6))return 3;
    } else {
        if(n==3 && !memcmp(value,"on\n",3))return 1;
        if(n==4 && !memcmp(value,"off\n",4))return 2;
    }
    return 0;
}
static unsigned configured_layout(void)
{
#if defined(PCM4_JP_INITIAL_MAP) && !defined(PCM4_STAGE6_DB)
    return PCM4_CLUSTER_MAP_ONLY;
#endif
#ifdef PCM4_STAGE6_DB
    unsigned profile;
    if(pcm4_db_profile(&profile))return profile&255u;
#endif
    return configured_value("cluster-view") | (configured_value("speed-limit")<<2) |
        (configured_value("arrival-info")<<4) | (configured_value("turn-card-placement")<<6);
}
static void profile_url(unsigned profile,char *url,size_t size)
{
    const char *speed,*eta,*placement;int has_speed,has_eta;
#ifdef PCM4_JP_INITIAL_MAP
    if(profile==PCM4_CLUSTER_MAP_ONLY){snprintf(url,size,"%s",PCM4_JP_MAP_URL);return;}
#endif
    if(!pcm4_cluster_profile_valid(profile))profile=PCM4_CLUSTER_MAP_CARD;
    speed=profile&PCM4_CLUSTER_SPEED_ON?"yes":"no";
    eta=profile&PCM4_CLUSTER_ETA_ON?"yes":"no";
    has_speed=(profile&12u)!=0;has_eta=(profile&48u)!=0;
    placement=(profile&192u)==PCM4_CLUSTER_CARD_LEFT?"leftAligned":
        (profile&192u)==PCM4_CLUSTER_CARD_TOP?"topAligned":
        (profile&192u)==PCM4_CLUSTER_CARD_RIGHT?"rightAligned":"";
    snprintf(url,size,"%s%s%s%s%s%s%s",layout_url(profile),
        has_speed?"?showSpeedLimit=":"",has_speed?speed:"",
        has_eta?(has_speed?"&showETA=":"?showETA="):"",has_eta?eta:"",
        *placement?(has_speed||has_eta?"&maneuverLayout=":"?maneuverLayout="):"",placement);
}
static unsigned width=PCM4_CFG_WIDTH,height=PCM4_CFG_HEIGHT,fps=PCM4_CFG_FPS;
/* Limit only the requested instrument video. Never rewrite display zero. */
static unsigned instrument_fps(void)
{
#ifdef PCM4_JP_POG24
    /* R16: offer the same 30 Hz ceiling as the known-good wired panel.
     * Only the type-111 descriptor uses this function. */
    if(paired_mode && fps>30)return 30;
#endif
    return fps;
}
static unsigned safe_x=PCM4_CFG_SAFE_X,safe_y=PCM4_CFG_SAFE_Y,safe_w=PCM4_CFG_SAFE_W,safe_h=PCM4_CFG_SAFE_H;
/* Provisional owner-supplied dimensions from the profile; env overrides remain available. */
static unsigned physical_w=PCM4_CFG_PHYSICAL_WIDTH_MM,physical_h=PCM4_CFG_PHYSICAL_HEIGHT_MM;
#ifdef PCM4_HOOK_TEST
static int test_disabled;
#endif
static int projection_disabled(void)
{
#ifdef PCM4_HOOK_TEST
    int disabled;pthread_mutex_lock(&lock);disabled=test_disabled;pthread_mutex_unlock(&lock);return disabled;
#else
#ifdef PCM4_JP_POG24
    if(pcm4_jp_paused("/tmp/hook_level"))return 1;
#endif
    return !access("/tmp/pcm4-cluster-disable",F_OK);
#endif
}

#ifdef PCM4_STAGE6_DB
/* A preference change applies at the next connection, never halfway through
 * negotiating a session. Retained identity prevents pointer reuse collisions. */
static void *db_session;
static int db_session_enabled;
static int db_session_knob;
#ifdef PCM4_JP_INITIAL_MAP
static unsigned jp_scene;
#endif
static struct pcm4_safe_geometry db_geometry;
static int cluster_session_enabled(void *session)
{
    unsigned profile;int selected;
    pthread_mutex_lock(&life);
    if(!session || db_session!=session) {
        selected=pcm4_db_profile(&profile) && (profile&256u)!=0;
        if(session) {
            if(db_session)cf.release(db_session);
            db_session=(void *)cf.retain(session);db_session_enabled=selected;
#ifdef PCM4_JP_INITIAL_MAP
            jp_scene=selected ? (profile&255u) : PCM4_CLUSTER_UNKNOWN;
#endif
            db_session_knob=configured_value("cluster-knob")==1;
            db_geometry=pcm4_safe_load();
        }
    } else selected=db_session_enabled;
    pthread_mutex_unlock(&life);return selected;
}
static void cluster_session_end(void *session)
{
    pthread_mutex_lock(&life);
    if(db_session==session){cf.release(db_session);db_session=NULL;db_session_enabled=0;}
    pthread_mutex_unlock(&life);
}
static int cluster_knob_enabled(void *session)
{
    int selected;pthread_mutex_lock(&life);
    selected=session && db_session==session?db_session_knob:configured_value("cluster-knob")==1;
    pthread_mutex_unlock(&life);return selected;
}
#else
static int cluster_session_enabled(void *session){(void)session;return 1;}
static void cluster_session_end(void *session){(void)session;}
static int cluster_knob_enabled(void *session){(void)session;return configured_value("cluster-knob")==1;}
#endif

static struct pcm4_crypto cipher;
static void wipe(void *p,size_t n){volatile unsigned char *b=p;while(n--)*b++=0;}
static uint64_t now_ms(void)
{struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000+(unsigned)t.tv_nsec/1000000;}
static int is_type(CF value,unsigned long (*kind)(void))
{return value && cf.type(value)==kind();}
static CF str(const char *s){return cf.string(NULL,s,0x08000100u);}
static CF get(CF d,const char *name)
{CF k=str(name),v;if(!k)return NULL;v=cf.get(d,k);cf.release(k);return v;}
static int get_checked(CF d,const char *name,CF *value)
{CF k;if(!is_type(d,cf.dict_type))return -1;k=str(name);if(!k)return -1;
 *value=cf.get(d,k);cf.release(k);return 0;}
static int put(Mutable d,const char *name,CF value)
{CF k=str(name);if(!k || !value){if(k)cf.release(k);return -1;}cf.set(d,k,value);cf.release(k);return 0;}
static int put_text(Mutable d,const char *name,const char *value)
{CF v=str(value);int rc=put(d,name,v);if(v)cf.release(v);return rc;}
static int put_int(Mutable d,const char *name,int64_t value)
{CF k=str(name);if(!k)return -1;cf.set_integer(d,k,value);cf.release(k);return 0;}
static int64_t integer(CF d,const char *name,int *okay)
{CF k=str(name);Status error=-1;int64_t v=0;if(k){v=cf.integer(d,k,&error);cf.release(k);}if(okay)*okay=!error;return v;}
static Mutable dict(void){return cf.dictionary(NULL,0,cf.key_callbacks,cf.value_callbacks);}
static Mutable array(void){return cf.array(NULL,0,cf.array_callbacks);}
static Mutable clone_dictionary(CF source)
{
    Mutable result; const void **keys,**values;Index i,n;
    if(!is_type(source,cf.dict_type))return NULL;
    result=dict();if(!result)return NULL;n=cf.dict_count(source);
    if(n<0 || n>4096){cf.release(result);return NULL;}
    keys=calloc((size_t)n+1,sizeof(*keys));values=calloc((size_t)n+1,sizeof(*values));
    if(!keys || !values){free(keys);free(values);cf.release(result);return NULL;}
    cf.keys(source,keys,values);for(i=0;i<n;i++)cf.set(result,keys[i],values[i]);
    free(keys);free(values);return result;
}
static Mutable copy_array(CF source)
{
    Mutable result=array();Index i,n=source?cf.array_count(source):0;
    if(!result)return NULL;
    if(n<0 || n>128){cf.release(result);return NULL;}
    for(i=0;i<n;i++)cf.append(result,cf.at(source,i));return result;
}
/* Advertisement only: independently describe a cluster knob on every /info.
 * Never register a HID device, change stock capabilities or emit input reports.
 * The OEM descriptor generator is used even when no stock knob is present. */
static int cluster_input(Mutable info,Mutable alt,int selected)
{
    static const char *knob_uuid="5a924e64-639d-4ac3-bf30-50434d340061";
    /* Match Porsche's stock descriptor settings: acHome=false, acBack=true.
     * The generator reads precisely these two bytes; select/axes are built in. */
    static const unsigned char descriptor_flags[2]={0,1};
    CF devices=NULL,id=NULL,unique=NULL,data=NULL;
    Mutable knob=NULL,all=NULL;Index i,n;int result=-1;Status status;
    unsigned char *bytes=NULL;size_t length=0;
    if(!selected)return 0;
    if(!knob_descriptor || !cf.data)goto unavailable;
    if(get_checked(info,"hidDevices",&devices))goto done;
    if(devices && !is_type(devices,cf.array_type))goto unavailable;
    n=devices?cf.array_count(devices):0;if(n<0 || n>128)goto unavailable;
    unique=str(knob_uuid);if(!unique)goto done;
    for(i=0;i<n;i++){
        CF entry=cf.at(devices,i);
        if(!is_type(entry,cf.dict_type))goto unavailable;
        if(get_checked(entry,"uuid",&id))goto done;
        if(id && cf.equal(id,unique))goto unavailable;
    }
    status=knob_descriptor(&bytes,&length,descriptor_flags);
    if(status || !bytes || !length || length>4096)goto unavailable;
    data=cf.data(NULL,bytes,(Index)length);
    if(!data)goto done;
    knob=dict();all=copy_array(devices);
    if(!knob || !all || put_text(knob,"name","PCM4_ClusterKnob") ||
       put(knob,"uuid",unique) || put_text(knob,"displayUUID",uuid) ||
       put_int(knob,"vendorID",0x1a96) || put_int(knob,"productID",0x2019) ||
       put_int(knob,"countryCode",9) || put(knob,"hidDescriptor",data))goto done;
    cf.append(all,knob);
    if(put(info,"hidDevices",all) || put(alt,"primaryInputDevice",unique) || put_int(alt,"features",2))goto done;
    result=1;goto done;
unavailable:
    pcm4_trace("cluster-knob-unavailable",0,0);result=0;
done:
    free(bytes);if(data)cf.release(data);if(knob)cf.release(knob);
    if(all)cf.release(all);if(unique)cf.release(unique);return result;
}
static CF streams(CF request)
{CF v;if(!is_type(request,cf.dict_type))return NULL;v=get(request,"streams");return is_type(v,cf.array_type)?v:NULL;}
/* -1 malformed descriptor list, otherwise count of requested stream type. */
static int find_stream(CF request,int type,CF *found)
{
    CF a=streams(request);Index i,n=a?cf.array_count(a):0;int count=0,okay;
    if(found)*found=NULL;if(n<0 || n>32)return -1;
    for(i=0;i<n;i++){
        CF d=cf.at(a,i);int64_t value;if(!is_type(d,cf.dict_type))return -1;
        value=integer(d,"type",&okay);if(!okay)return -1;
        if(value==type){if(found)*found=d;count++;}
    }return count;
}
static int features(Mutable d)
{
    CF source;Mutable a;CF alt;
    if(get_checked(d,"enabledFeatures",&source))return -1;
    if(source && !is_type(source,cf.array_type))return -1;
    a=copy_array(NULL);alt=str("altScreen");
    if(!a || !alt){if(a)cf.release(a);if(alt)cf.release(alt);return -1;}
    cf.append(a,alt);cf.release(alt);
    alt=str("viewAreas");if(!alt){cf.release(a);return -1;}cf.append(a,alt);cf.release(alt);
    {int rc=put(d,"enabledFeatures",a);cf.release(a);return rc;}
}
static int safe_area(Mutable alt,void *session)
{
    Mutable view=dict(),safe=dict(),areas=array();int rc=-1;
    unsigned x=safe_x,y=safe_y,w=safe_w,h=safe_h;
#ifdef PCM4_STAGE6_DB
    struct pcm4_safe_geometry g;
    pthread_mutex_lock(&life);
    g=session && db_session==session?db_geometry:pcm4_safe_load();
    pthread_mutex_unlock(&life);
    x=g.x;y=g.y;w=g.w;h=g.h;
#else
    (void)session;
#endif
    if(!view || !safe || !areas)goto done;
    if(put_int(view,"widthPixels",width)||put_int(view,"heightPixels",height)||
       put_int(view,"originXPixels",0)||put_int(view,"originYPixels",0)||
       put_int(safe,"widthPixels",w)||put_int(safe,"heightPixels",h)||
       put_int(safe,"originXPixels",x)||put_int(safe,"originYPixels",y)||
       put(view,"drawUIOutsideSafeArea",cf.boolean_false)||
       put(view,"viewAreaTransitionControl",cf.boolean_false)||put(view,"safeArea",safe))goto done;
    cf.append(areas,view);if(put(alt,"viewAreas",areas)||put_int(alt,"initialViewArea",0))goto done;
    rc=0;
done:
    if(view)cf.release(view);if(safe)cf.release(safe);if(areas)cf.release(areas);return rc;
}
static CF info_hook(void *session,CF properties,unsigned char *mac,Status *error)
{
    CF base=stock_info(session,properties,mac,error),old;Mutable result=NULL,alt=NULL,displays=NULL;unsigned i;char url[192];
    static const char *remove[]={"primaryInputDevice","edid","platformLayer","avcc","xOffset","yOffset","windowWidth","windowHeight","widthPhysical","heightPhysical"};
    if(!enabled || projection_disabled() || !base || (error && *error) || !cluster_session_enabled(session))return base;
    pcm4_trace("info-entry",enabled,error?*error:0);
    old=get(base,"displays");if(!is_type(old,cf.array_type) || cf.array_count(old)<1)return base;
    result=clone_dictionary(base);alt=clone_dictionary(cf.at(old,0));displays=copy_array(old);
    if(!result || !alt || !displays)goto failed;
    for(i=0;i<sizeof(remove)/sizeof(remove[0]);i++){CF k=str(remove[i]);if(!k)goto failed;cf.remove(alt,k);cf.release(k);}
#if defined(PCM4_JP_INITIAL_MAP) && defined(PCM4_STAGE6_DB)
    {unsigned scene;
     pthread_mutex_lock(&life);scene=db_session==session ? jp_scene : PCM4_CLUSTER_UNKNOWN;pthread_mutex_unlock(&life);
     if(scene==PCM4_CLUSTER_UNKNOWN)goto failed;
     profile_url(scene,url,sizeof(url));}
#else
    profile_url(configured_layout(),url,sizeof(url));
#endif
    if(features(result)||put_int(alt,"type",111)||put_int(alt,"maxFPS",instrument_fps())||
       put_int(alt,"features",0)||put_int(alt,"widthPixels",width)||put_int(alt,"heightPixels",height)||
       put_text(alt,"uuid",uuid)||put_text(alt,"initialURL",url)||safe_area(alt,session))goto failed;
    if(physical_w && (put_int(alt,"widthPhysical",physical_w)||put_int(alt,"heightPhysical",physical_h)))goto failed;
    {int input=cluster_input(result,alt,cluster_knob_enabled(session));
     if(input<0)goto failed;
     pcm4_trace("cluster-input-advertised",input?2:0,input);}
    {static const char *roles[]={"maps:/car/instrumentcluster","maps:/car/instrumentcluster/map","maps:/car/instrumentcluster/instructioncard"};
     Mutable urls=array();unsigned index;
     if(!urls)goto failed;
     for(index=0;index<3;index++){CF role=str(roles[index]);if(!role){cf.release(urls);goto failed;}cf.append(urls,role);cf.release(role);}
     if(put(alt,"altScreenSuggestUIURLs",urls)){cf.release(urls);goto failed;}cf.release(urls);}
    cf.append(displays,alt);if(put(result,"displays",displays))goto failed;
#ifdef PCM4_STAGE6_DB
    /* Diagnostic only: one bounded overwritten record, never a liveness gate. */
    {struct pcm4_safe_geometry g;pthread_mutex_lock(&life);
     g=session && db_session==session?db_geometry:pcm4_safe_load();
     pthread_mutex_unlock(&life);pcm4_safe_report(&g);}
#endif
    pcm4_trace("info-advertised",width,height);
    cf.release(alt);cf.release(displays);cf.release(base);return result;
failed:
    if(result)cf.release(result);if(alt)cf.release(alt);if(displays)cf.release(displays);return base;
}
static int stopped(void)
{int value;pthread_mutex_lock(&lock);value=stopping;pthread_mutex_unlock(&lock);return value;}
static int receiver_available(void)
{int value;pthread_mutex_lock(&lock);value=worker_live && listener>=0 && !stopping;pthread_mutex_unlock(&lock);return value;}
/* Receive-worker-owned counters. Independent output snapshot distinguishes a
 * blocked packet read from a stopped local consumer. */
static uint64_t health_last,health_bytes,health_packet,health_video;
static const char *health_phase="idle";
static int health_reason,health_error;
static void source_health(size_t remaining,int force)
{
    uint64_t now=now_ms();char fields[1024];struct pcm4_command_status command;
    if(!force && now-health_last<1000)return;
    health_last=now;pcm4_command_get_status(&command);
    snprintf(fields,sizeof(fields),"phase=%s\nlast_reason=%d\nlast_errno=%d\ngeneration=%llu\nreceived_bytes=%llu\npacket_remaining=%lu\nlast_packet_ms=%llu\nlast_video_ms=%llu\ncommand_dispatching=%u\ncommand_inflight=%u\ncommand_dispatched=%u\ncommand_completed=%u\ncommand_timeouts=%u\ncommand_errors=%u\ncommand_exhausted=%u\ncluster_layout_desired=%u\ncluster_layout_sent=%u\ncluster_layout_acknowledged=%u\ncluster_profile_desired=%u\ncluster_profile_sent=%u\ncluster_profile_acknowledged=%u\n",
        health_phase,health_reason,health_error,(unsigned long long)generation,(unsigned long long)health_bytes,(unsigned long)remaining,
        (unsigned long long)health_packet,(unsigned long long)health_video,command.dispatching,command.inflight,
        command.dispatched,command.completed,command.timeouts,command.dispatch_errors+command.completion_errors,command.exhausted,command.layout_desired&3u,command.layout_sent&3u,command.layout_acknowledged&3u,command.layout_desired,command.layout_sent,command.layout_acknowledged);
    pcm4_health_write("/tmp/pcm4-source-health.txt",fields);
}
struct source_watch {
    struct alt111_resync *resync;
    struct alt111_resync_snapshot *snapshot;
    uint64_t *last_video;
    uint64_t stall_last;
    unsigned stall_arms,stall_done;
};
/* A streaming cluster never arms the idle watchdog; a stalled one arms it
 * about every 1.8 s and sends frames only when forced. After PCM4_STALL_ARMS
 * arms with no gap over PCM4_STALL_GAP_MS, ask the command worker to nudge
 * the phone (bounded there per session); busy asks again at the next arm. */
#define PCM4_STALL_ARMS 3u
#define PCM4_STALL_GAP_MS 4000u
static void stall_note(struct source_watch *watch,uint64_t now)
{
    int result;
    if(watch->stall_done)return;
    if(watch->stall_arms && now-watch->stall_last>PCM4_STALL_GAP_MS)watch->stall_arms=0;
    watch->stall_last=now;
    if(++watch->stall_arms<PCM4_STALL_ARMS)return;
    result=pcm4_command_nudge();
    if(result==1){watch->stall_arms=PCM4_STALL_ARMS-1;return;}
    pcm4_trace("cluster-nudge",result,watch->snapshot->source_aus);
    watch->stall_arms=0;
    if(result<0)watch->stall_done=1;
}
/* Service the existing bounded Audi resync policy even while a phone packet
 * is fragmented. Never discard a partial packet or advance AES before it ends. */
static void source_tick(void *opaque)
{
    struct source_watch *watch=opaque;uint64_t now=now_ms();
    struct alt111_resync_snapshot *snap=watch->snapshot;
    pcm4_video_snapshot(snap);
    if(snap->config_valid && snap->consumer_primed && *watch->last_video &&
       now>=*watch->last_video && now-*watch->last_video>=PCM4_CFG_TIMEOUT)
        if(alt111_resync_arm(watch->resync,now,ALT111_RESYNC_REASON_WATCHDOG,snap)==ALT111_OK)
            {pcm4_trace("source-idle-keyframe",now-*watch->last_video,snap->source_aus);stall_note(watch,now);}
    if(alt111_resync_tick(watch->resync,now,snap)==ALT111_RESYNC_REQUEST_KEYFRAME)pcm4_command_keyframe();
}
static int transfer_progress(int fd,void *data,size_t count,int sending,
                             void (*progress)(void *),void *opaque)
{
    unsigned char *p=data;uint64_t start=now_ms();
    if(fd<0 || fd>=FD_SETSIZE)return -1;
    while(count && !stopped() && !projection_disabled()) {
        if(progress)progress(opaque);
        source_health(count,0);
        fd_set reads,writes;struct timeval timeout={0,200000};int rc;ssize_t n;
#ifdef PCM4_JP_POG24
        /* A wireless 111 client is nonblocking. Consume bytes already in
         * the socket without a second readiness syscall per fragment. */
        if(!sending && paired_mode && progress==source_tick){
            n=recv(fd,p,count,0);
            if(n>0){p+=n;count-=(size_t)n;health_bytes+=(uint64_t)n;continue;}
            if(n==0){errno=0;return -1;}
            if(errno==EINTR)continue;
            if(errno!=EAGAIN && errno!=EWOULDBLOCK)return -1;
        }
#endif
        FD_ZERO(&reads);FD_ZERO(&writes);
        if(sending)FD_SET(fd,&writes);else FD_SET(fd,&reads);
        rc=select(fd+1,&reads,&writes,NULL,&timeout);
        if(rc<0 && errno==EINTR)continue;
        if(rc<0)return -1;
        /* Audi reads a fragmented phone packet until complete or cancelled.
         * A quiet/paused sender must not lose its stream after ten seconds. */
        if(sending && now_ms()-start>10000){errno=ETIMEDOUT;return -1;}
        if(!rc)continue;
        n=sending?send(fd,p,count,0):recv(fd,p,count,0);
        if(n<0 && (errno==EINTR || errno==EAGAIN || errno==EWOULDBLOCK))continue;
        if(n<=0){if(!n)errno=0;return -1;}p+=n;count-=(size_t)n;if(!sending)health_bytes+=(uint64_t)n;
    }
    return count?-1:0;
}
#ifdef PCM4_HOOK_TEST
static int transfer(int fd,void *data,size_t count,int sending)
{return transfer_progress(fd,data,count,sending,NULL,NULL);}
#endif
#ifdef PCM4_JP_POG24
/* Bound burst absorption to the same target as 110. Do not shrink an
 * existing larger window. Socket tuning is optional and wireless-only. */
static void jp_rxbuf(int fd,int listener_fd)
{
    int saved=errno,cur=0,target=262144,rc=0;
    socklen_t n=sizeof(cur);
    if(getsockopt(fd,SOL_SOCKET,SO_RCVBUF,&cur,&n))rc=errno;
    else if(cur<target){
        if(setsockopt(fd,SOL_SOCKET,SO_RCVBUF,&target,sizeof(target)))rc=errno;
        n=sizeof(cur);
        if(getsockopt(fd,SOL_SOCKET,SO_RCVBUF,&cur,&n))rc=errno;
    }
    pcm4_trace(listener_fd?"jp-111-listen":"jp-111-window",cur,rc);
    errno=saved;
}
#endif
#ifdef PCM4_JP_POG24
/* One monotonic stamp and a single append per window. Keep the original
 * numeric events for old readers, without racing eight separate file opens. */
static void jp17_window(const unsigned long long *v) {
    static const char *const tags[]={"jp-queue-peak","jp-queue-current","jp-queue-out",
        "jp-111-wake","jp-111-wait","jp-111-count","jp-111-time","jp-111-work","jp-111-stats"};
    int saved=errno;
    char lines[1280]; size_t len=0;
    struct timespec ts;
    if(!clock_gettime(CLOCK_MONOTONIC,&ts)){
        long pid=(long)getpid();
        for(unsigned i=0;i<9;i++) {
            int n=snprintf(lines+len,sizeof(lines)-len,"%lld.%03ld pid=%ld %s a=%llu b=%llu\n",
                (long long)ts.tv_sec,ts.tv_nsec/1000000,pid,tags[i],v[i*2],v[i*2+1]);
            if(n<=0 || (size_t)n>=sizeof(lines)-len){errno=saved;return;}
            len+=(size_t)n;
        }
#ifdef PCM4_HOST_TEST
        (void)write(STDERR_FILENO,lines,len);
#else
        int fd=open(PCM4_TRACE_PATH,O_WRONLY|O_CREAT|O_APPEND|O_NONBLOCK,0600);
        if(fd>=0){
            struct stat st;
            if(!fstat(fd,&st) && st.st_size>=0 && (uint64_t)st.st_size+len<=1048576)
                (void)write(fd,lines,len);
            close(fd);
        }
#endif
    }
    errno=saved;
}
static unsigned jp16_zoom_ms;
static unsigned jp16_zoom_next(unsigned now)
{
    unsigned stamp=__atomic_load_n(&jp16_zoom_ms,__ATOMIC_ACQUIRE);
    unsigned elapsed=now-stamp;
    if(!stamp || elapsed>60000u)return 0;
    if(!__atomic_compare_exchange_n(&jp16_zoom_ms,&stamp,0,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return 0;
    return elapsed+1;
}
#endif
static void *receive_worker(void *unused)
{
    unsigned char header[128],*body=malloc(PCM4_SCREEN_BODY_LIMIT);
    int fd=-1,listen_fd,reason=0,error=0;uint64_t last_video=0;
#ifdef PCM4_JP_POG24
    uint64_t metric_start=0,metric_bytes=0,metric_frames=0;
    unsigned seen_header=0,seen_cfg=0,seen_frame=0;
    unsigned long_gaps=0;uint64_t header_start=0,max_header=0;
    __atomic_store_n(&jp16_zoom_ms,0,__ATOMIC_RELEASE);
    uint64_t body_start=0,max_body=0,max_gap=0,max_submit=0;
#endif
    struct alt111_resync resync;struct alt111_resync_snapshot snap;
    struct source_watch watch={&resync,&snap,&last_video,0,0,0};
    sigset_t blocked;(void)unused;memset(&snap,0,sizeof(snap));
    alt111_resync_init(&resync);alt111_resync_set_enabled(&resync,1);
    health_reason=health_error=0;health_bytes=health_packet=health_video=health_last=0;health_phase="await-phone";source_health(0,1);
    sigemptyset(&blocked);sigaddset(&blocked,SIGPIPE);pthread_sigmask(SIG_BLOCK,&blocked,NULL);
    pthread_mutex_lock(&lock);listen_fd=listener;pthread_mutex_unlock(&lock);
    if(!body){reason=3;error=ENOMEM;goto done;}
    pcm4_trace("receiver-await-phone",0,0);
    while(!stopped() && !projection_disabled()) {
        fd_set reads;struct timeval timeout={0,200000};int rc;
        source_health(0,0);
        FD_ZERO(&reads);FD_SET(listen_fd,&reads);rc=select(listen_fd+1,&reads,NULL,NULL,&timeout);
        if(rc<0 && errno==EINTR)continue;if(rc<0){reason=4;error=errno;goto done;}if(!rc)continue;
        pthread_mutex_lock(&lock);if(!stopping){fd=accept(listen_fd,NULL,NULL);client=fd;}pthread_mutex_unlock(&lock);
        if(fd>=0)break;
        if(stopped() || errno==EINTR || errno==EAGAIN || errno==EWOULDBLOCK)continue;
        reason=5;error=errno;goto done;
    }
    if(fd<0)goto done;
    if(fd>=FD_SETSIZE){reason=6;error=EMFILE;goto done;}
    pcm4_trace("receiver-phone-connected",0,0);
#ifdef PCM4_JP_POG24
    if(paired_mode)jp_rxbuf(fd,0);
    header_start=metric_start=now_ms();
#endif
    if(fcntl(fd,F_SETFL,O_NONBLOCK)){reason=7;error=errno;goto done;}
    while(!stopped() && !projection_disabled()) {
        size_t size;fd_set reads;struct timeval timeout={0,200000};int ready;
        health_phase="await-header";source_health(0,0);
        source_tick(&watch);
#ifdef PCM4_JP_POG24
        /* With nonblocking wireless 111 the transfer loop already waits
         * on EAGAIN, including idle watchdog ticks. Drain buffered headers
         * immediately, without a second select or a speculative read-ahead. */
        if(!paired_mode)
#endif
        {
        FD_ZERO(&reads);FD_SET(fd,&reads);ready=select(fd+1,&reads,NULL,NULL,&timeout);
        if(ready<0 && errno==EINTR)continue;if(ready<0){reason=4;error=errno;break;}if(!ready)continue;
        }
        health_phase="read-header";errno=0;if(transfer_progress(fd,header,sizeof(header),0,source_tick,&watch)){reason=8;error=errno;break;}
        size=(size_t)header[0]|(size_t)header[1]<<8|(size_t)header[2]<<16|(size_t)header[3]<<24;
#ifdef PCM4_JP_POG24
        {uint64_t h=now_ms();
         if(h>=header_start && h-header_start>max_header)max_header=h-header_start;}
        if(!seen_header){pcm4_trace("jp-first-header",header[4],size);seen_header=1;}
#endif
        if(size>PCM4_SCREEN_BODY_LIMIT) {
            reason=9;pcm4_trace("screen-header-rejected",header[4],size);break;}
        /* Audi ignores zero-body CONFIG/FRAME packets. They carry no codec or
         * encrypted AU: preserve config/AES state and keep reading headers. */
        if(!size){pcm4_trace("screen-empty",header[4],header[6]);continue;}
#ifdef PCM4_JP_POG24
        body_start=now_ms();
#endif
        health_phase="read-body";errno=0;if(transfer_progress(fd,body,size,0,source_tick,&watch)){reason=8;error=errno;break;}
        health_packet=now_ms();
#ifdef PCM4_JP_POG24
        header_start=health_packet;
#endif
#ifdef PCM4_JP_POG24
        if(!seen_cfg && header[4]==1){pcm4_trace("jp-config-in",size,0);seen_cfg=1;}
        if(!seen_frame && header[4]==0)pcm4_trace("jp-frame-in",size,0);
#endif
        if(header[4]==0) {
            if(paired_ctx) {
                uint32_t plain=(uint32_t)size;int rc=bridge_open(paired_ctx,header,body,&plain);
                if(rc){reason=10;pcm4_trace("decrypt-failed",1,rc);break;}
                size=plain;
            }else if(pcm4_crypto_decrypt(&cipher,body,size)){reason=10;pcm4_trace("decrypt-failed",0,0);break;}
#ifdef PCM4_JP_POG24
            if(!seen_frame){
                int result;
                pcm4_trace("jp-submit-in",size,0);
                result=pcm4_video_submit(body,size);
                pcm4_trace("jp-submit-out",result,size);seen_frame=1;
            } else
#endif
            (void)pcm4_video_submit(body,size);
#ifdef PCM4_JP_POG24
            if(health_packet-body_start>max_body)max_body=health_packet-body_start;
            if(last_video && health_packet>=last_video){
                uint64_t gap=health_packet-last_video;
                if(gap>max_gap)max_gap=gap;
                if(gap>=100)long_gaps++;
            }
            {unsigned lag=jp16_zoom_next((unsigned)health_packet);
             if(lag)pcm4_trace("jp-zoom-next",lag-1,size);}
#endif
            last_video=now_ms();health_video=last_video;
#ifdef PCM4_JP_POG24
            header_start=last_video;
#endif
#ifdef PCM4_JP_POG24
            /* Post-receive payload, excluding framing. No SD I/O or frame dumps. */
            if(last_video-health_packet>max_submit)max_submit=last_video-health_packet;
            metric_frames++;metric_bytes+=size;
            if(last_video>=metric_start+2000){
                uint64_t elapsed=last_video-metric_start;
                unsigned long long v[18]={0};
                pcm4_video_metrics(v);
                v[8]=max_header;v[9]=long_gaps;v[10]=metric_frames;v[11]=metric_bytes;
                v[12]=elapsed;v[13]=max_gap;v[14]=max_body;v[15]=max_submit;
                v[16]=metric_frames*10000/elapsed;v[17]=metric_bytes*8/elapsed;
                jp17_window(v);
                max_header=0;long_gaps=0;max_body=max_gap=max_submit=0;
                metric_start=last_video;metric_bytes=metric_frames=0;
            }
#endif
            pcm4_video_snapshot(&snap);
            if(snap.source_aus==1 || (snap.source_aus && snap.source_aus%100==0))pcm4_trace("source-video",snap.source_aus,snap.source_idrs);
        }else if(header[4]==1) {
            uint64_t codec=snap.codec;
            (void)pcm4_video_config(body,size);pcm4_trace("source-codec",size,0);
            pcm4_video_snapshot(&snap);
            /* A repeated identical avcC is not a new codec epoch. Keep the
             * current bounded IDR retry instead of cancel/rearm per CONFIG. */
            if(codec!=snap.codec || !snap.config_valid)alt111_resync_cancel(&resync,ALT111_RESYNC_CANCEL_CODEC);
        }else if(header[4]>5)pcm4_trace("screen-unknown-skipped",header[4],size);
    }
done:
    if(stopped())reason=1;else if(projection_disabled())reason=2;
    if(error)pcm4_trace("receiver-error",reason,error);
    pcm4_trace("receiver-ended",reason,snap.source_aus);
    health_reason=reason;health_error=error;health_phase="receiver-ended";source_health(0,1);
    pcm4_video_end();pcm4_crypto_end(&cipher);free(body);
    pthread_mutex_lock(&lock);if(fd>=0)close(fd);client=-1;
    if(listener>=0)close(listener);listener=-1;worker_live=0;pthread_mutex_unlock(&lock);
    return NULL;
}
/* life mutex serializes security/setup/teardown, lock protects descriptors. */
static void stop_receiver(void)
{
    pthread_mutex_lock(&lock);stopping=1;
    if(client>=0)shutdown(client,SHUT_RDWR);
    if(listener>=0)shutdown(listener,SHUT_RDWR);
    pthread_mutex_unlock(&lock);
    if(worker_started){pthread_join(worker,NULL);worker_started=0;}
    pthread_mutex_lock(&lock);
    if(listener>=0){close(listener);listener=-1;}
    pthread_mutex_unlock(&lock);
    pcm4_video_end();pcm4_crypto_end(&cipher);
    if(paired_ctx){bridge_release(paired_ctx);paired_ctx=NULL;}
}
#include "pcm4_ports.h"
/* Try only saved-policy candidates. Preserve the successful socket until SETUP
 * publication. EADDRINUSE never falls back to IPv4 on the same candidate. */
static int phone_listener(int *port)
{
    unsigned i;int fd,error;
    for(i=0;i<sizeof(pcm4_aux_ports)/sizeof(pcm4_aux_ports[0]);i++){
        *port=pcm4_aux_ports[i];
        fd=pcm4_port_bind(AF_INET6,(unsigned)*port,1);
        if(fd>=0){pcm4_trace("phone-listener",6,*port);return fd;}
        error=errno;pcm4_trace("phone-port-ipv6-failed",*port,error);
        if(error==EADDRINUSE)continue;
        /* Only an unavailable IPv6 stack or dual-stack option allows IPv4.
         * Resource, bind or policy errors must not be hidden by a family retry. */
        if(error!=EAFNOSUPPORT && error!=EPROTONOSUPPORT && error!=ENOPROTOOPT && error!=EINVAL)break;
        fd=pcm4_port_bind(AF_INET,(unsigned)*port,1);
        if(fd>=0){pcm4_trace("phone-listener",4,*port);return fd;}
        error=errno;pcm4_trace("phone-port-ipv4-failed",*port,error);
        if(error!=EADDRINUSE)break;
    }
    errno=error;return -1;
}
static int start_receiver(uint64_t id,void *paired)
{
    int port,fd;
    stop_receiver();
    if(generation==INT64_MAX || (!paired && !key_valid)){if(paired)bridge_release(paired);return -1;}
    if(paired)paired_ctx=paired;
    else if(pcm4_crypto_begin(&cipher,&crypto_api,master,id))return -1;
    fd=phone_listener(&port);
    if(fd<0){pcm4_trace("phone-listener-failed",errno,0);goto failed;}
#ifdef PCM4_JP_POG24
    if(paired_mode)jp_rxbuf(fd,1);
#endif
#ifdef PCM4_JP_POG24
    pcm4_video_wireless(paired_mode);
#endif
    if(pcm4_video_begin(generation+1,pcm4_command_keyframe)){close(fd);goto failed;}
    pthread_mutex_lock(&lock);listener=fd;stopping=0;worker_live=1;generation++;pthread_mutex_unlock(&lock);
    if(pthread_create(&worker,NULL,receive_worker,NULL)){
        pthread_mutex_lock(&lock);close(fd);listener=-1;worker_live=0;pthread_mutex_unlock(&lock);goto failed;}
    worker_started=1;return port;
failed:pcm4_video_end();pcm4_crypto_end(&cipher);
    if(paired_ctx){bridge_release(paired_ctx);paired_ctx=NULL;}return -1;
}
static Status security_hook(void *session,const unsigned char *key,const unsigned char *iv)
{
    Status result=stock_security(session,key,iv);void *retired=NULL;
    pcm4_trace("security-result",result,key!=NULL);
    if(!enabled || paired_mode)return result;
    pthread_mutex_lock(&life);
    if(key_session)pcm4_command_cancel(key_session);
    stop_receiver();
    wipe(master,sizeof(master));key_valid=0;
#ifdef PCM4_JP_POG24
    jp22_pending_main=0;
#endif
    if(key_session!=session)session_started=0;
    retired=key_session;key_session=NULL;
    if(!result && key){key_session=(void *)cf.retain(session);memcpy(master,key,16);key_valid=1;}
    pthread_mutex_unlock(&life);
    /* Session references are never dropped under life: a last release runs
     * stock's finalizer, which re-enters TearDown (and so teardown_hook). */
    if(retired)cf.release(retired);return result;
}
static void command_completion(Status status,CF response,void *opaque)
{(void)response;pcm4_command_complete((uintptr_t)opaque,status);}
static int dispatch_projection(void *session,uintptr_t token,unsigned type,unsigned view,unsigned layout)
{
    Mutable command=dict(),params=dict();Status result=-1;char url[192];
    profile_url(layout,url,sizeof(url));
    const char *name=type==ALT111_CMD_SHOW?"showUI":type==ALT111_CMD_STOP?"stopUI":
        type==ALT111_CMD_VIEW?"updateViewArea":type==ALT111_CMD_KEYFRAME?"forceKeyFrame":NULL;
    if(name && command && params && !put_text(command,"type",name) &&
       !put_text(params,"uuid",uuid) &&
       (type!=ALT111_CMD_SHOW || !put_text(params,"url",url)) &&
       (type!=ALT111_CMD_VIEW || (!put_int(params,"viewAreaIndex",view) && !put_int(params,"animationDurationMillis",0))) &&
       !put(command,"params",params))
        result=send_command(session,command,command_completion,(void *)token);
    if(command)cf.release(command);if(params)cf.release(params);
    return result;
}

/* Cluster map zoom: one changeMapZoomLevel for our cluster UUID. Like the
 * other uuid commands it goes only to the owner session the command worker
 * retained; its completion is only traced. */
static void zoom_completion(Status status,CF response,void *opaque)
{
    (void)response;
#ifdef PCM4_JP_POG24
    pcm4_trace("zoom-completion",status,(unsigned)now_ms()-(unsigned)(uintptr_t)opaque);
#else
    (void)opaque;if(status)pcm4_trace("zoom-completion",status,0);
#endif
}
static int dispatch_zoom(void *session,int direction)
{
    Mutable command=dict(),params=dict();Status result=-1;
    if(command && params && !put_text(command,"type","changeMapZoomLevel") &&
       !put_text(params,"uuid",uuid) && !put_int(params,"zoomDirection",direction?1:0) &&
       !put(command,"params",params))
#ifdef PCM4_JP_POG24
    {
        unsigned stamp=(unsigned)now_ms();
        result=send_command(session,command,zoom_completion,(void *)(uintptr_t)stamp);
        /* Most recent successful step to next completed packet. This
         * measures arrival only, never claim a particular frame changed. */
        if(!result)__atomic_store_n(&jp16_zoom_ms,stamp,__ATOMIC_RELEASE);
    }
#else
        result=send_command(session,command,zoom_completion,NULL);
#endif
    if(command)cf.release(command);if(params)cf.release(params);
    return result;
}
/* The HMI record (pcm4_zoom.h): bytes read, 0 when absent, -1 otherwise. */
static int zoom_read(char *buffer,size_t size)
{
    int fd;ssize_t n;struct stat st;
#ifdef PCM4_HOST_TEST
    const char *path=getenv("PCM4_TEST_ZOOM_PATH");
    if(!path)return 0;
#else
    const char *path=PCM4_ZOOM_PATH;
#endif
    fd=open(path,O_RDONLY|O_NONBLOCK);
    if(fd<0)return errno==ENOENT?0:-1;
    if(fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size>(off_t)PCM4_ZOOM_RECORD_MAX){close(fd);return -1;}
    n=read(fd,buffer,size);close(fd);
    return n<0 || (size_t)n>=size?-1:(int)n;
}
/* Receivers reviewed for changeMapZoomLevel (AirPlayReceiverSessionSendCommand
 * exported, uuid commands already in use): CN K0816 / MU0815 and US K5186_1 /
 * MU1476. Every other row keeps the feature off. */
static const char *const zoom_firmware[]={
#ifdef PCM4_JP_POG24
    PCM4_CFG_AIRPLAY_HASH, /* Same command API in the JP/MU1394 library. */
#endif
    "193a4fd9101ec2aa05e7159cfa307b96500810d379ca74a194f172adc13a46b5",
    "bd0fff7f7345d58493611d637bd6bce6362ca01d3b44c5be1e320c4f5c9c3c9c",
};
static int zoom_supported(const char *sha256,int has_send)
{
    size_t i;
    if(!sha256 || !has_send)return 0;
    for(i=0;i<sizeof(zoom_firmware)/sizeof(zoom_firmware[0]);i++)if(!strcmp(sha256,zoom_firmware[i]))return 1;
    return 0;
}
static void zoom_configure(struct pcm4_command_ops *commands,const char *sha256,const char *firmware)
{
    if(zoom_supported(sha256,send_command!=NULL)) {
#ifdef PCM4_JP_POG24
        commands->zoom_fast=paired_mode;
#endif
        commands->zoom_read=zoom_read;commands->zoom=dispatch_zoom;
        commands->zoom_invert=configured_value("cluster-zoom-invert")==1;
        pcm4_trace("cluster-zoom-on",commands->zoom_invert,0);
    } else {
        commands->zoom_read=NULL;commands->zoom=NULL;commands->zoom_invert=0;
        pcm4_trace("cluster-zoom-off",sha256!=NULL,send_command!=NULL);
        fprintf(stderr,"PCM4: cluster map zoom off for %s (receiver not reviewed for changeMapZoomLevel).\n",firmware?firmware:"unknown receiver");
    }
}
static void request_projection(void *session)
{
    int result=0;
#if defined(PCM4_JP_INITIAL_MAP) && !defined(PCM4_STAGE6_DB)
    /* The 971 can switch to a grey card if showUI follows initialURL. */
    (void)session;
    return;
#endif
    pthread_mutex_lock(&life);
    if(enabled && !projection_disabled() && key_session==session && session_started && receiver_available()) {
#if defined(PCM4_JP_INITIAL_MAP) && defined(PCM4_STAGE6_DB)
        if(db_session!=session || !db_session_enabled){pthread_mutex_unlock(&life);return;}
        if((jp_scene&PCM4_CLUSTER_SCENE_MASK)==PCM4_CLUSTER_MAP_ONLY)
            result=pcm4_command_initial_map(session);
        else
#endif
        result=pcm4_command_enqueue(session);
    }
    pthread_mutex_unlock(&life);
    pcm4_trace("projection-intent",result,0);
    if(result)fprintf(stderr,"PCM4: showUI queue unavailable; stock session retained.\n");
}
static void *command_retain(void *session){return (void *)cf.retain(session);}
static void command_release(void *session){cf.release(session);}
static int command_is(CF command,const char *name)
{CF text=str(name);int match=text && command && cf.equal(command,text);if(text)cf.release(text);return match;}
static Status platform_hook(void *session,uint32_t flags,CF command,CF qualifier,CF params,CF *out)
{
    Status rc=stock_platform(session,flags,command,qualifier,params,out);int active=0;
    pcm4_trace("platform-control-result",rc,0);
#if defined(PCM4_JP_INITIAL_MAP) && !defined(PCM4_STAGE6_DB)
    /* Preserve the stock response to suggestUI for the initial map. */
    return rc;
#endif
    if(enabled && !projection_disabled() && command_is(command,"suggestUI")) {
        pthread_mutex_lock(&life);active=key_session==session && session_started && receiver_available();
#if defined(PCM4_JP_INITIAL_MAP) && defined(PCM4_STAGE6_DB)
        if(db_session!=session || !db_session_enabled || (jp_scene&PCM4_CLUSTER_SCENE_MASK)==PCM4_CLUSTER_MAP_ONLY)active=0;
#endif
        pthread_mutex_unlock(&life);
        pcm4_trace("suggest-ui",rc,active);if(active)return 0;
    }
    return rc;
}
static Status control_hook(void *session,uint32_t flags,CF command,CF qualifier,CF params,CF *out)
{
    Status rc=stock_control(session,flags,command,qualifier,params,out);
    pcm4_trace("session-control-result",rc,0);
    if(enabled && !projection_disabled() && command_is(command,"modesChanged"))pcm4_trace("modes-changed",rc,0);
    return rc;
}
#if defined(PCM4_JP_POG24) && !defined(PCM4_HOST_TEST)
/* Called under life. No screen operation here. Replace a small event in RAM
 * instead of trying to infer current ownership from the diagnostic tail. */
#define JP21_SCREEN "/ramdisk/var/run/pcm4-wireless/jp21-main"
static void jp21_screen(unsigned event)
{
    int saved=errno,fd,n,ok=0;struct timespec now;char path[80],line[112];
    long pid=(long)getpid();
    if(clock_gettime(CLOCK_REALTIME,&now))goto done;
    snprintf(path,sizeof(path),JP21_SCREEN ".%ld",pid);
    n=snprintf(line,sizeof(line),"%ld %llu %llu %d %u\n",pid,(unsigned long long)generation,
       (unsigned long long)now.tv_sec*1000+now.tv_nsec/1000000,paired_mode?1:0,event);
    if(n<=0 || n>=(int)sizeof(line))goto done;
    fd=open(path,O_CREAT|O_EXCL|O_WRONLY|O_NONBLOCK,0600);
    if(fd<0)goto done;
    ok=write(fd,line,n)==n;
    if(close(fd))ok=0;
    if(ok)ok=rename(path,JP21_SCREEN)==0;
    if(!ok)unlink(path);
done:
    if(!ok)unlink(JP21_SCREEN);
    pcm4_trace("jp21-screen",event,ok?(paired_mode?1:0):-1);
    errno=saved;
}
/* life is held. Main SETUP, START and the auxiliary receiver may arrive
 * in either order. Publish once, and only for the current USB session. */
static void jp22_publish(void *session)
{
    if(jp22_pending_main && !paired_mode && key_session==session && key_valid &&
       session_started && receiver_available()){
        jp22_pending_main=0;
        jp21_screen(2);
    }
}
#else
#define jp22_publish(x) ((void)0)
#define jp21_screen(x) ((void)0)
#endif
static Status setup_hook(void *session,CF request,CF *out)
{
    CF base=NULL,descriptor=NULL,old;Mutable result=NULL,a=NULL,desc=NULL;Status error;
    int count,okay,port=-1,show=0;uint64_t id;void *paired=NULL,*retired=NULL;
#ifdef PCM4_JP_POG24
    int jp22_main=enabled && find_stream(request,110,NULL)!=0;
    if(jp22_main){
        pthread_mutex_lock(&life);
        /* Cancel an old release receipt immediately. A pending USB SETUP
         * cannot yet authorize the optional guidance helper. */
        jp22_pending_main=0;
        jp21_screen(paired_mode?2:0);
        pthread_mutex_unlock(&life);
    }
#endif
    error=stock_setup(session,request,&base);
#ifdef PCM4_JP_POG24
    if(jp22_main && !error && base){
        pthread_mutex_lock(&life);
        if(!paired_mode && key_session==session && key_valid){
            jp22_pending_main=1;
            jp22_publish(session);
        }
        pthread_mutex_unlock(&life);
    }
#endif
    pcm4_trace("setup-stock-result",error,base!=NULL);
    if(error || !enabled || projection_disabled() || !cluster_session_enabled(session))goto done;
    if(paired_mode) {
        /* A paired session never calls SetSecurityInfo with a key: adopt it on
         * its first successful SETUP so START can mark it and request showUI. */
        pthread_mutex_lock(&life);
        if(key_session!=session) {
            if(key_session){pcm4_command_cancel(key_session);stop_receiver();retired=key_session;}
            key_session=(void *)cf.retain(session);session_started=0;
            pcm4_trace("paired-session-adopted",0,0);
        }
        pthread_mutex_unlock(&life);
        if(retired){cf.release(retired);retired=NULL;}
    }
    /* Audi ordering: advertise root capabilities on the initial successful
     * SETUP too, before waiting for the phone to select auxiliary stream111.
     * Clone so allocation failures leave the OEM response untouched. */
    result=clone_dictionary(base);
    if(result && !features(result)){cf.release(base);base=result;result=NULL;pcm4_trace("setup-capabilities",1,0);}
    else {if(result)cf.release(result);result=NULL;pcm4_trace("setup-capabilities-failed",0,0);}
    count=find_stream(request,111,&descriptor);pcm4_trace("setup-stream111-count",count,0);if(count!=1)goto done;
    id=(uint64_t)integer(descriptor,"streamConnectionID",&okay);if(!okay || !id)goto done;
    pthread_mutex_lock(&life);
    if(paired_mode) {
        int rc;
        if(key_session!=session){pcm4_trace("setup-key-session-unavailable",2,0);goto unlock;}
        rc=bridge_claim(session,id,&paired);
        pcm4_trace("setup-paired-claim",rc,paired!=NULL);
        if(rc || !paired){paired=NULL;goto unlock;}
    }else if(!key_valid || key_session!=session){pcm4_trace("setup-key-session-unavailable",key_valid,key_session==session);goto unlock;}
    result=clone_dictionary(base);desc=clone_dictionary(descriptor);
    if(!result || !desc || get_checked(result,"streams",&old) ||
       (old && !is_type(old,cf.array_type)))goto unlock;
    a=copy_array(old);if(!a)goto unlock;
    port=start_receiver(id,paired);paired=NULL;if(port<0)goto unlock;
    if(put_int(desc,"dataPort",port)||put_int(desc,"streamID",111)){stop_receiver();port=-1;goto unlock;}
    cf.append(a,desc);if(put(result,"streams",a)){stop_receiver();port=-1;goto unlock;}
    jp22_publish(session);
    show=session_started;if(show)cf.retain(session);
unlock:
    if(paired){bridge_release(paired);paired=NULL;}
    pthread_mutex_unlock(&life);
    if(port>0){cf.release(base);base=result;result=NULL;pcm4_trace("setup-stream111-ready",port,session_started);}
    if(show){request_projection(session);cf.release(session);}
done:
    if(result)cf.release(result);if(a)cf.release(a);if(desc)cf.release(desc);
    if(out)*out=base;else if(base)cf.release(base);return error;
}
static Status start_hook(void *session,void *info)
{
    Status rc=stock_start(session,info);int active;
    pcm4_trace("session-start",rc,0);
    pthread_mutex_lock(&life);
    if(enabled && !rc && key_session==session)session_started=1;
    active=enabled && !rc && key_session==session && receiver_available();
    if(active)jp22_publish(session);
    if(active)cf.retain(session);
    pthread_mutex_unlock(&life);
    if(active){request_projection(session);cf.release(session);}return rc;
}
/* Stock TearDown takes no lock, and a full one clears session->clock (+0x13d0)
 * only after AirTunesClock_Finalize (stop flag, pthread_join, free) returns.
 * dio_manager's tearDownTheSession (CDIOManager thread) and the HTTP
 * connection close (stock queue) can fully tear down one session at once:
 * both finalize the same clock. One frees it twice (abort in free) or frees it
 * while the other still joins the clock thread, which then locks a freed mutex
 * (SIGSEGV in the clock thread). CN cores 0.6.2-0.6.5 show both.
 * So only one thread tears a session down at a time; re-entry on the owning
 * thread passes through. A teardown that meets another thread's teardown of the
 * same session waits for it (bounded), so its caller cannot drop a reference
 * mid-teardown. If that one was full, it ended every stream: the waiter
 * returns without calling stock, also when the wait times out. */
#define PCM4_TEARDOWN_SLOTS 8
#define PCM4_TEARDOWN_WAIT_MS 3000u
static pthread_mutex_t teardown_lock=PTHREAD_MUTEX_INITIALIZER;
static struct {void *session;pthread_t owner;unsigned depth;int full;} teardown_slots[PCM4_TEARDOWN_SLOTS];
enum {TEARDOWN_UNTRACKED=-1,TEARDOWN_SKIP=-2};
static int teardown_enter(void *session,int full)
{
    uint64_t until=now_ms()+PCM4_TEARDOWN_WAIT_MS;int i,busy,waited=0,covered=0;
    pthread_t self=pthread_self();
    if(!session)return TEARDOWN_UNTRACKED;
    pthread_mutex_lock(&teardown_lock);
    for(;;) {
        int free_slot=-1;busy=-1;
        for(i=0;i<PCM4_TEARDOWN_SLOTS;i++) {
            if(!teardown_slots[i].session){if(free_slot<0)free_slot=i;continue;}
            if(teardown_slots[i].session==session){busy=i;break;}
        }
        if(busy>=0 && pthread_equal(teardown_slots[busy].owner,self)) {
            teardown_slots[busy].depth++;teardown_slots[busy].full|=full;
            pthread_mutex_unlock(&teardown_lock);return busy;
        }
        if(busy>=0 && teardown_slots[busy].full)covered=1;
        if(busy<0 && covered) {
            pthread_mutex_unlock(&teardown_lock);
            pcm4_trace("teardown-concurrent-skip",full,waited);return TEARDOWN_SKIP;
        }
        if(busy<0) {
            if(free_slot<0){pthread_mutex_unlock(&teardown_lock);pcm4_trace("teardown-untracked",full,0);return TEARDOWN_UNTRACKED;}
            teardown_slots[free_slot].session=session;teardown_slots[free_slot].owner=self;
            teardown_slots[free_slot].depth=1;teardown_slots[free_slot].full=full;
            pthread_mutex_unlock(&teardown_lock);
            if(waited)pcm4_trace("teardown-serialized",full,waited);
            return free_slot;
        }
        if(now_ms()>=until) {
            pthread_mutex_unlock(&teardown_lock);
            pcm4_trace("teardown-wait-timeout",full,covered);
            return covered?TEARDOWN_SKIP:TEARDOWN_UNTRACKED;
        }
        pthread_mutex_unlock(&teardown_lock);
        {struct timespec delay={0,5000000};nanosleep(&delay,NULL);}waited++;
        pthread_mutex_lock(&teardown_lock);
    }
}
static void teardown_exit(int slot)
{
    if(slot<0)return;
    pthread_mutex_lock(&teardown_lock);
    if(teardown_slots[slot].depth && !--teardown_slots[slot].depth)
        memset(&teardown_slots[slot],0,sizeof(teardown_slots[slot]));
    pthread_mutex_unlock(&teardown_lock);
}
static void *teardown_session(void *session,CF request,Status reason,Boolean *done);
/* Stock ends every stream when the request is NULL or names no streams. A
 * failed lookup counts as selective: that waits instead of skipping. */
static int teardown_is_full(CF request)
{
    CF requested=NULL;
    if(!request)return 1;
    if(get_checked(request,"streams",&requested))return 0;
    return !requested || (is_type(requested,cf.array_type) && cf.array_count(requested)==0);
}
static void teardown_hook(void *session,CF request,Status reason,Boolean *done)
{
    int full=teardown_is_full(request),slot=teardown_enter(session,full);
    void *retired;
    if(slot==TEARDOWN_SKIP){if(done)*done=(Boolean)full;return;}
    retired=teardown_session(session,request,reason,done);
    teardown_exit(slot);
    /* Our reference may be the last one (the server can drop its own first).
     * Releasing it before stock returned would finalize the session inside
     * this teardown: stock's finalizer frees the AirTunes clock, then stock's
     * own teardown frees it a second time. Released after the slot is free, so
     * a session reallocated at this address is never mistaken for this one. */
    if(retired)cf.release(retired);
}
/* Returns the hook's retired key_session reference for the caller to drop. */
static void *teardown_session(void *session,CF request,Status reason,Boolean *done)
{
    CF requested_streams=NULL,type_key=NULL;Index i,n=0;int full,aux=0,main_stream=0;
    int64_t types[32];void *retired=NULL;
    /* Read once: an allocation failure must not turn an array into NULL at a
     * later count(), or turn a missing lookup into a false full-session end. */
    if(!enabled)goto stock;
    if(request && get_checked(request,"streams",&requested_streams))goto stock;
    if(requested_streams) {
        if(!is_type(requested_streams,cf.array_type))goto stock;
        n=cf.array_count(requested_streams);if(n<0 || n>32)goto stock;
        if(n){type_key=str("type");if(!type_key)goto stock;}
        for(i=0;i<n;i++) {
            CF d=cf.at(requested_streams,i);Status error=0;
            if(!is_type(d,cf.dict_type)){cf.release(type_key);goto stock;}
            types[i]=cf.integer(d,type_key,&error);
            if(error){cf.release(type_key);goto stock;}
            if(types[i]==111)aux++;if(types[i]==110)main_stream++;
        }
        if(type_key)cf.release(type_key);
    }
    full=request==NULL;pcm4_trace("teardown",full,aux);
    if(full)cluster_session_end(session);
    if(enabled){pthread_mutex_lock(&life);
#ifdef PCM4_JP_POG24
        if(session==key_session && (full || aux || main_stream))jp22_pending_main=0;
#endif
        if(session==key_session && (full || aux || main_stream))
            jp21_screen(!full && !aux && main_stream==1 && n==1 && session_started &&
                receiver_available() && !projection_disabled() ? 1 : 0);
        if(session==key_session && (full || aux!=0)){
            pcm4_command_release(session);
            stop_receiver();if(full){wipe(master,16);key_valid=0;session_started=0;retired=key_session;key_session=NULL;}
        }pthread_mutex_unlock(&life);}
    if(main_stream && !full && !aux)pcm4_trace("teardown-main-preserve-111",0,0);
    if(enabled && aux>0) {
        Mutable filtered,kept;
        if(n==aux){if(done)*done=0;return retired;}
        filtered=clone_dictionary(request);kept=array();
        if(filtered && kept) {
            for(i=0;i<n;i++)if(types[i]!=111)cf.append(kept,cf.at(requested_streams,i));
            if(!put(filtered,"streams",kept)) {stock_teardown(session,filtered,reason,done);cf.release(filtered);cf.release(kept);return retired;}
        }
        if(filtered)cf.release(filtered);if(kept)cf.release(kept);
    }
stock:
    stock_teardown(session,request,reason,done);
    return retired;
}
/* Audi tries RTLD_NEXT before the global namespace. A dependency-scoped
 * candidate additionally keeps same-name wrappers outside libairplay from
 * choosing our patch site. Selection NEVER substitutes a computed address:
 * a loader-returned pointer must equal the exact reviewed image offset. */
static void *resolve_hook(void *module,const char *name,uintptr_t image,uintptr_t offset,unsigned slot)
{
    void *next=dlsym(RTLD_NEXT,name),*specific=dlsym(module,name),*global=dlsym(RTLD_DEFAULT,name);
    uintptr_t expected=image+offset;
    pcm4_trace("resolve-next",slot,next?(long long)((intptr_t)next-(intptr_t)image):-1);
    pcm4_trace("resolve-module",slot,specific?(long long)((intptr_t)specific-(intptr_t)image):-1);
    pcm4_trace("resolve-global",slot,global?(long long)((intptr_t)global-(intptr_t)image):-1);
    if(next && (uintptr_t)next==expected)return next;
    if(specific && (uintptr_t)specific==expected)return specific;
    if(global && (uintptr_t)global==expected)return global;
    return NULL;
}
static int bind_api(void *module)
{
    const void **false_slot;
#define LOAD(destination,name) do{*(void **)(&(destination))=dlsym(module,name);if(!(destination)){pcm4_trace("api-missing",__LINE__,0);return -1;}}while(0)
    LOAD(cf.string,"CFStringCreateWithCString");LOAD(cf.type,"CFGetTypeID");
    LOAD(cf.equal,"CFEqual");LOAD(false_slot,"kCFLBooleanFalse");cf.boolean_false=*false_slot;if(!cf.boolean_false)return -1;
    LOAD(cf.dict_type,"CFDictionaryGetTypeID");LOAD(cf.array_type,"CFArrayGetTypeID");
    LOAD(cf.dict_count,"CFDictionaryGetCount");LOAD(cf.keys,"CFDictionaryGetKeysAndValues");
    LOAD(cf.get,"CFDictionaryGetValue");LOAD(cf.set,"CFDictionarySetValue");LOAD(cf.remove,"CFDictionaryRemoveValue");
    LOAD(cf.array_count,"CFArrayGetCount");LOAD(cf.at,"CFArrayGetValueAtIndex");LOAD(cf.append,"CFArrayAppendValue");
    LOAD(cf.retain,"CFRetain");LOAD(cf.release,"CFRelease");LOAD(cf.integer,"CFDictionaryGetInt64");
    LOAD(cf.set_integer,"CFDictionarySetInt64");LOAD(cf.dictionary,"CFDictionaryCreateMutable");LOAD(cf.array,"CFArrayCreateMutable");
    LOAD(cf.key_callbacks,"kCFLDictionaryKeyCallBacksCFLTypes");LOAD(cf.value_callbacks,"kCFLDictionaryValueCallBacksCFLTypes");LOAD(cf.array_callbacks,"kCFLArrayCallBacksCFLTypes");
    LOAD(crypto_api.derive,"AirPlay_DeriveAESKeySHA512ForScreen");LOAD(crypto_api.init,"AES_CTR_Init");
    LOAD(crypto_api.update,"AES_CTR_Update");LOAD(crypto_api.final,"AES_CTR_Final");LOAD(send_command,"AirPlayReceiverSessionSendCommand");
#undef LOAD
    *(void **)(&knob_descriptor)=dlsym(module,"HIDKnobCreateDescriptor");
    *(void **)(&cf.data)=dlsym(module,"CFDataCreate");
    return 0;
}
/* One library serves every listed firmware: the receiver is identified by the
 * sha256 of its libairplay.so, and only that row's offsets are used. Each
 * entry is also checked word by word (words[] below) before it is patched;
 * no match installs no hooks. Rows are verified offline against each
 * firmware by tools/validate_pcm4_hooks.py. */
struct airplay_profile {
    const char *firmware;
    const char *sha256;
    uintptr_t entries[7];
    uintptr_t crypto[4]; /* derive, init, update, final */
};

static const struct airplay_profile airplay_profiles[] = {
    {"CN K0816 / MU0815", "193a4fd9101ec2aa05e7159cfa307b96500810d379ca74a194f172adc13a46b5",
     {0x25b54,0x1ef5c,0x24058,0x21f80,0x23868,0x1be98,0x25c80},
     {0x2a39c,0x2e8a4,0x2e5a0,0x2e558}},
    {"EU K5126_1 / MU1394", "816f1fa8b333ca091676cea65d405f36adb82ceee5119eb6f8f99538678b527a",
     {0x25ac4,0x1ef64,0x23fc8,0x21f88,0x23870,0x1bea0,0x25bf0},
     {0x2a30c,0x2e814,0x2e510,0x2e4c8}},
    {"US K5186_1 / MU1476", "bd0fff7f7345d58493611d637bd6bce6362ca01d3b44c5be1e320c4f5c9c3c9c",
     {0x25ab4,0x1ef54,0x23fb8,0x21f78,0x23860,0x1be90,0x25be0},
     {0x2a2fc,0x2e804,0x2e500,0x2e4b8}},
};

static const struct airplay_profile *find_airplay_profile(const char *path)
{
    char digest[65];
    size_t i;
    if (pcm4_identity_digest(path,digest)) return NULL;
#ifdef PCM4_JP_POG24
    if (strcmp(digest,PCM4_CFG_AIRPLAY_HASH)) return NULL;
#endif
    for (i=0; i<sizeof(airplay_profiles)/sizeof(airplay_profiles[0]); i++)
        if (!strcmp(digest,airplay_profiles[i].sha256)) return &airplay_profiles[i];
    return NULL;
}
#ifndef PCM4_HOOK_TEST

__attribute__((constructor)) static void initialize(void)
{
    static struct pcm4_arm_hook hooks[7];unsigned i,installed=0;void *entries[7],*replacements[7];
    const char *names[]={"AirPlayReceiverSessionSetSecurityInfo","AirPlayCopyServerInfo","AirPlayReceiverSessionSetup","AirPlayReceiverSessionStart","AirPlayReceiverSessionTearDown","AirPlayReceiverSessionPlatformControl","AirPlayReceiverSessionControl"};
    const uint32_t words[7][2]={{0xe92d41f0,0xe28050bc},{0xe92d4ff0,0xe24dde4d},{0xe92d4ff0,0xed2d8b02},{0xe92d4ff0,0xed2d8b02},{0xe92d4ff0,0xed2d8b02},{0xe92d4ff0,0xed2d8b04},{0xe92d4ff0,0xe1a06002}};
    const char *opt=getenv("PCM4_ENABLE"),*airplay=getenv("PCM4_AIRPLAY_LIBRARY");
    const struct airplay_profile *profile;
    static void *airplay_module;
    pcm4_trace("initialize",0,0);
    if((!opt || strcmp(opt,"1")) && access("/mnt/app/root/pcm4-projection/enabled",F_OK)) {
        pcm4_trace("disabled",0,0);
        fprintf(stderr,"PCM4: auxiliary candidate loaded, disabled; no hooks installed.\n");return;
    }
    {const char *w=getenv("PCM4_PHYSICAL_WIDTH_MM"),*h=getenv("PCM4_PHYSICAL_HEIGHT_MM");
     if(w || h){char *end;unsigned long n;
        if(!w || !h || !w[0] || !h[0])return;
        errno=0;n=strtoul(w,&end,10);if(errno || *end || !n || n>1000)return;physical_w=(unsigned)n;
        errno=0;n=strtoul(h,&end,10);if(errno || *end || !n || n>1000)return;physical_h=(unsigned)n;}}

    {const char *mode=getenv("CARPLAY_DIO_OWNER_MODE");
     if(mode && !strcmp(mode,"wireless")) {
        *(void **)(&bridge_claim)=dlsym(RTLD_DEFAULT,"cp_pcm4_alt_claim");
        *(void **)(&bridge_open)=dlsym(RTLD_DEFAULT,"cp_pcm4_alt_open");
        *(void **)(&bridge_release)=dlsym(RTLD_DEFAULT,"cp_pcm4_alt_release");
        /* Without the bridge the wireless hook would also refuse our patched
         * entries: leave libairplay untouched so wireless CarPlay still runs. */
        if(!bridge_claim || !bridge_open || !bridge_release) {
            pcm4_trace("wireless-bridge-missing",0,0);
            fprintf(stderr,"PCM4: wireless owner without paired 111 bridge; no hooks installed.\n");return;
        }
        paired_mode=1;pcm4_trace("wireless-paired-mode",0,0);
     }}
    if(!airplay)airplay="/eso/lib/libairplay.so";
#ifdef PCM4_JP_POG24
    /* The JP wired trial uses stock SI, which restarts the receiver with
     * the same environment. Claim exactly once per RAM boot, before any
     * change to the player. A collision or unavailable RAM keeps stock. */
    if(getenv("PCM4_JP15_MAP")){
        if(!jp15_owner()){pcm4_trace("jp-owner-refused",paired_mode,0);return;}
        pcm4_trace("jp-integrated",paired_mode,0);
    }else if(!paired_mode){
        int claim=open("/ramdisk/var/run/pcm4-wireless/jp13-wired.claim",
                       O_WRONLY|O_CREAT|O_EXCL,0600);
        if(claim<0){pcm4_trace("jp-usb-stock",errno,0);return;}
        close(claim);
        pcm4_trace("jp-usb-once",1,0);
    }
    pcm4_trace("jp-identity",0,0);
#endif
    profile=find_airplay_profile(airplay);
#ifdef PCM4_JP_POG24
    pcm4_trace("jp-profile",profile!=NULL,0);
    pcm4_trace("jp-alt-fps",instrument_fps(),paired_mode);
#endif
    if(!profile) {
        pcm4_trace("airplay-identity-failed",0,0);return;
    }
    /* NOLOAD acquires only an existing dependency; never load a new module
     * or invoke its constructors here. Retain it for the process lifetime. Its
     * resolved entries/trampolines must never outlive the module reference. */
#ifdef PCM4_JP_POG24
    pcm4_trace("jp-module",0,0);
#endif
    airplay_module=dlopen(airplay,RTLD_NOLOAD|RTLD_LAZY);
    if(!airplay_module && !strcmp(airplay,"/eso/lib/libairplay.so") &&
       !pcm4_identity_file("/mnt/app/eso/lib/libairplay.so",profile->sha256))
        airplay_module=dlopen("/mnt/app/eso/lib/libairplay.so",RTLD_NOLOAD|RTLD_LAZY);
    if(!airplay_module || bind_api(airplay_module)) {
        pcm4_trace("identity-api-failed",errno,0);
        fprintf(stderr,"PCM4: AirPlay identity/API gate failed; projection disabled.\n");return;
    }
#ifdef PCM4_JP_POG24
    pcm4_trace("jp-api-ready",0,0);
#endif
    replacements[0]=(void *)security_hook;replacements[1]=(void *)info_hook;replacements[2]=(void *)setup_hook;
    replacements[3]=(void *)start_hook;replacements[4]=(void *)teardown_hook;
    replacements[5]=(void *)platform_hook;replacements[6]=(void *)control_hook;
    {const uintptr_t *offsets=profile->entries;
     const uintptr_t *crypto=profile->crypto;
     void *anchor=dlsym(airplay_module,names[0]);
     uintptr_t image;
     if(!anchor || (uintptr_t)anchor<offsets[0]){pcm4_trace("hook-anchor-failed",0,0);return;}
     image=(uintptr_t)anchor-offsets[0];
     for(i=0;i<7;i++)entries[i]=resolve_hook(airplay_module,names[i],image,offsets[i],i);
     for(i=0;i<7;i++)if(!entries[i] || (uintptr_t)entries[i]!=image+offsets[i]){pcm4_trace("hook-offset-failed",i,0);return;}
     if((uintptr_t)crypto_api.derive!=image+crypto[0] || (uintptr_t)crypto_api.init!=image+crypto[1] ||
        (uintptr_t)crypto_api.update!=image+crypto[2] || (uintptr_t)crypto_api.final!=image+crypto[3]){pcm4_trace("crypto-offset-failed",0,0);return;}}
#ifdef PCM4_JP_POG24
    pcm4_trace("jp-prepare",0,0);
#endif
    for(i=0;i<7;i++){if(pcm4_arm_prepare(&hooks[i],entries[i],replacements[i],words[i][0],words[i][1])) {
        pcm4_trace("hook-preflight-failed",i,errno);
        while(i){i--;pcm4_arm_discard(&hooks[i]);}
        fprintf(stderr,"PCM4: hook preflight failed; projection disabled.\n");return;}}
    *(void **)(&stock_security)=hooks[0].trampoline;*(void **)(&stock_info)=hooks[1].trampoline;
    *(void **)(&stock_setup)=hooks[2].trampoline;*(void **)(&stock_start)=hooks[3].trampoline;*(void **)(&stock_teardown)=hooks[4].trampoline;
    *(void **)(&stock_platform)=hooks[5].trampoline;*(void **)(&stock_control)=hooks[6].trampoline;
#ifdef PCM4_JP_POG24
    pcm4_trace("jp-install",0,0);
#endif
    for(i=0;i<7;i++){if(pcm4_arm_install(&hooks[i])) {
        pcm4_trace("hook-install-failed",i,errno);fprintf(stderr,"PCM4: text permission/install failed: %s; restoring prior entries.\n",names[i]);break;}installed++;}
    if(installed!=7){while(installed){installed--;if(pcm4_arm_restore(&hooks[installed]))_exit(126);}
        for(i=0;i<7;i++)pcm4_arm_discard(&hooks[i]);return;}
    {struct pcm4_command_ops commands;
     memset(&commands,0,sizeof(commands));
     commands.retain=command_retain;commands.release=command_release;
     commands.layout=configured_layout;
     commands.dispatch=dispatch_projection;
     zoom_configure(&commands,profile->sha256,profile->firmware);
     if(pcm4_command_start(&commands,1500))fprintf(stderr,"PCM4: command worker unavailable; no inline fallback.\n");}
    enabled=1;pcm4_trace("hooks-initialized",7,0);
#ifdef PCM4_JP_POG24
    /* Empty Wi-Fi probes need no media to give back their startup slot. */
    {const char *claim=jp15_owner();
     if(claim)pcm4_trace("jp-owner-ready",paired_mode,unlink(claim));}
#endif
#ifdef PCM4_JP_POG24
    fprintf(stderr,"PCM4: %s auxiliary hook initialized (output%d/displayable%d/context%d)%s.\n",
        profile->firmware,PCM4_CFG_OUTPUT,PCM4_CFG_LAYER,PCM4_CFG_CONTEXT,paired_mode?" for paired wireless":"");
#else
    fprintf(stderr,"PCM4: %s auxiliary hook initialized (output0/displayable60/context900)%s.\n",profile->firmware,paired_mode?" for paired wireless":"");
#endif
    if(!access("/mnt/app/root/pcm4-projection/autostart",F_OK)) {
        int rc=pcm4_autostart_request();
        pcm4_trace("autostart-request",rc,0);
    } else pcm4_trace("autostart-off",errno,0);
}
#endif
